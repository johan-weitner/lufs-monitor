# LUFS Monitor v1 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A pass-through mix-bus plugin (VST3 + AU, macOS) that measures integrated loudness and shows the deviation from a user-set target on a green/yellow/red arc meter.

**Architecture:** A JUCE-free core library (`lufs_core`: loudness meter, transport rules, colour function) with Catch2 unit tests, wrapped by a thin JUCE processor that publishes readings to a custom-drawn editor through atomics. The core must run offline as well as in real time because v2 will reuse it.

**Tech Stack:** C++20, CMake + Ninja, JUCE 9.0.7 and Catch2 v3.16.1 via `FetchContent`.

**Spec:** `docs/superpowers/specs/2026-12-25-lufs-monitor-design.md` — read it first; `ui-ideas/ui-3.png` (layout) and `ui-ideas/ui-2.png` (arc meter) are the visual references.

## Global Constraints

- Audio output is bit-identical to input. `processBlock` never writes to the buffer.
- No allocation, locks, or I/O on the audio thread.
- `src/core/` includes no JUCE header.
- Target parameter: ID `target`, range −30.0 … −6.0 LUFS, default −14.0, step 0.1.
- Meter scale: −8 … +8 LU relative to target, needle clamped.
- Colour: green when |Δ| ≤ 1 LU, yellow in between, red when |Δ| ≥ 4 LU, continuous blend.
- Loudness: ITU-R BS.1770-4, 400 ms blocks, 100 ms step, absolute gate −70 LUFS, relative gate −10 LU. Tolerance against EBU Tech 3341 cases: ±0.1 LU.
- Mono and stereo only. Any sample rate ≥ 22.05 kHz; filter coefficients are computed for the actual rate.
- Do not change `xcode-select`; build with Ninja (`/Users/johanweitner/.local/bin/ninja`) against CommandLineTools.
- Plugin name "LUFS Monitor", manufacturer "Weitner", manufacturer code `Wtnr`, plugin code `Lufm`, bundle id `com.weitner.lufsmonitor`.
- JUCE 9 is newer than most reference material: check the JUCE 9 docs (Context7 or the fetched source under `build/_deps/juce-src`) before using any JUCE API from memory.

## Review Focus

1. **A whole pass of digital silence** — the readout stays "--.-", the needle stays centred and grey; no `-inf`, `NaN`, or "-nan" text reaches the UI. (Tests in Task 2 and Task 5.)
2. **Host reports no transport, or an offline bounce** — measurement runs whenever audio is processed; continuous positions in a faster-than-real-time bounce do not trigger resets. (Tests in Task 3.)
3. **Odd buffer sizes** — 1-sample and 8192-sample blocks, and block sizes that do not divide 100 ms, give the same loudness as one large call. (Test in Task 2.)
4. **Sample-rate change mid-session** (`prepareToPlay` called again at 96 kHz after 44.1 kHz) — filters are re-derived and the measurement resets; readings stay correct. (Tests in Task 2 and Task 4.)
5. **Sessions longer than the history capacity** — the history decimates rather than overflowing or stopping; integrated time and loudness keep counting. (Test in Task 4.)

---

## File Structure

```
CMakeLists.txt                  top-level: fetches JUCE + Catch2, adds subdirs
src/core/CMakeLists.txt         static lib lufs_core (no JUCE)
src/core/LoudnessMeter.{h,cpp}  BS.1770 integrated loudness
src/core/TransportTracker.{h,cpp}  measure / pause / reset decisions
src/core/MeterColour.{h,cpp}    delta → RGB
src/core/History.h              fixed-capacity decimating history (header-only)
src/plugin/CMakeLists.txt       juce_add_plugin target LufsMonitor
src/plugin/PluginProcessor.{h,cpp}
src/plugin/PluginEditor.{h,cpp}
src/plugin/ui/ArcMeter.{h,cpp}
src/plugin/ui/Readout.{h,cpp}         big LUFS-I number + delta
src/plugin/ui/HistoryGraph.{h,cpp}
src/plugin/ui/Theme.h                 colours, fonts
tests/CMakeLists.txt
tests/SignalHelpers.h           sine generators for EBU cases
tests/LoudnessMeterTests.cpp
tests/TransportTrackerTests.cpp
tests/MeterColourTests.cpp
tests/HistoryTests.cpp
tests/ProcessorTests.cpp        links the plugin's shared code; null test etc.
```

Build and test commands used throughout:

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

---

### Task 1: Project skeleton that builds and runs one test

**Files:**
- Create: `CMakeLists.txt`, `src/core/CMakeLists.txt`, `tests/CMakeLists.txt`, `.gitignore`, `tests/MeterColourTests.cpp`, `src/core/MeterColour.{h,cpp}`

**Interfaces:**
- Produces: CMake targets `lufs_core` (static lib, include dir `src/core`) and `lufs_tests` (Catch2 executable registered with `catch_discover_tests`); and

```cpp
// MeterColour.h
namespace lufs {
struct Rgb { std::uint8_t r, g, b; };
inline constexpr Rgb kGreen {0x3D,0xDC,0x84}, kYellow {0xF5,0xC5,0x42}, kRed {0xE5,0x48,0x4D}, kGrey {0x6B,0x72,0x80};
Rgb deltaToColour (float deltaLU);   // NaN → kGrey
}
```

- [ ] **Step 1:** `git init`; write `.gitignore` (`build/`, `.DS_Store`). Commit the existing `docs/` and `ui-ideas/`.
- [ ] **Step 2:** Top-level `CMakeLists.txt`: `cmake_minimum_required(3.22)`, project `LufsMonitor` VERSION 1.0.0, C++20, `CMAKE_OSX_DEPLOYMENT_TARGET 11.0`, `CMAKE_OSX_ARCHITECTURES "arm64;x86_64"`. `FetchContent` Catch2 `v3.16.1` (JUCE is added in Task 4). `enable_testing()`, add `src/core` and `tests`.
- [ ] **Step 3: Write the failing tests** in `tests/MeterColourTests.cpp`:

```cpp
TEST_CASE("colour is green within 1 LU")  { for (float d : {0.f, 1.f, -1.f, 0.5f}) CHECK(deltaToColour(d) == kGreen); }
TEST_CASE("colour is yellow at 2.5 LU")   { CHECK(deltaToColour(2.5f) == kYellow); CHECK(deltaToColour(-2.5f) == kYellow); }
TEST_CASE("colour is red from 4 LU")      { for (float d : {4.f, -4.f, 8.f, -30.f}) CHECK(deltaToColour(d) == kRed); }
TEST_CASE("colour blends between stops")  { auto c = deltaToColour(1.75f); CHECK(c.r > kGreen.r); CHECK(c.r < kYellow.r); }
TEST_CASE("colour is symmetric")          { CHECK(deltaToColour(3.1f) == deltaToColour(-3.1f)); }
TEST_CASE("NaN gives grey")               { CHECK(deltaToColour(std::nanf("")) == kGrey); }
```

(Give `Rgb` a defaulted `operator==`.)
- [ ] **Step 4:** Build; expected: compile error, `deltaToColour` undefined.
- [ ] **Step 5:** Implement `deltaToColour`: linear RGB interpolation green→yellow over |Δ| 1…2.5, yellow→red over 2.5…4.
- [ ] **Step 6:** Build and run `ctest`; expected: 6 tests pass.
- [ ] **Step 7:** Commit: "Project skeleton, colour function".

---

### Task 2: `LoudnessMeter`

**Files:**
- Create: `src/core/LoudnessMeter.{h,cpp}`, `tests/SignalHelpers.h`, `tests/LoudnessMeterTests.cpp`

**Interfaces:**
- Produces:

```cpp
namespace lufs {
class LoudnessMeter {
public:
    static constexpr int kMaxChannels = 2;
    void prepare (double sampleRate, int numChannels);          // computes filters, resets. May allocate.
    void reset() noexcept;                                      // clears measurement, keeps filters
    void process (const float* const* channels, int numChannels, int numSamples) noexcept;  // RT-safe
    float  integratedLufs() const noexcept;                     // NaN until a block passes the absolute gate
    double measuredSeconds() const noexcept;                    // audio time fed since reset
};
}
```

- Test helper: `std::vector<float> sine (double fs, double freqHz, double dbfsPeak, double seconds)` and `void feed (LoudnessMeter&, const std::vector<float>& mono, int channels, int blockSize)` (same signal on every channel).

**Algorithm (the signature and tests do not determine this):**

K-weighting is two biquads per channel, coefficients derived per sample rate (double precision, transposed direct form II):

```
Stage 1 (shelf):  f0 = 1681.974450955533, G = 3.999843853973347 dB, Q = 0.7071752369554196
  K = tan(pi*f0/fs); Vh = 10^(G/20); Vb = Vh^0.4996667741545416; a0 = 1 + K/Q + K*K
  b0 = (Vh + Vb*K/Q + K*K)/a0;  b1 = 2*(K*K - Vh)/a0;  b2 = (Vh - Vb*K/Q + K*K)/a0
  a1 = 2*(K*K - 1)/a0;          a2 = (1 - K/Q + K*K)/a0
Stage 2 (high-pass): f0 = 38.13547087602444, Q = 0.5003270373238773
  K = tan(pi*f0/fs); a0 = 1 + K/Q + K*K
  b = [1, -2, 1];  a1 = 2*(K*K - 1)/a0;  a2 = (1 - K/Q + K*K)/a0
```

At 48 kHz stage 1 must come out as b = [1.53512485958697, −2.69169618940638, 1.19839281085285], a1 = −1.69065929318241, a2 = 0.73248077421585 — assert this in a test.

Gating: accumulate the sum of squared K-weighted samples (all channels, weight 1.0) in 100 ms sub-blocks (`round(fs/10)` samples). Each time a sub-block completes and four are available, the 400 ms block energy is the mean of the last four; block loudness `l = -0.691 + 10*log10(energy)`. Blocks with `l < -70` are dropped. Kept blocks go into a histogram: 1000 bins of 0.1 LU covering −70 … +30 LUFS, each bin storing `uint64 count` and `double energySum` (fixed memory, no allocation, hours of audio). `integratedLufs()`: mean energy over all bins → relative threshold = that loudness − 10 LU → mean energy over bins at or above the threshold → loudness. The getter is called from the audio thread only (Task 4 caches it in an atomic).

- [ ] **Step 1: Write the failing tests** (`fs` ∈ {44100, 48000, 96000} via `GENERATE` for the EBU cases; all 1 kHz stereo sines; tolerance `Catch::Approx(x).margin(0.1)`):

```cpp
TEST_CASE("48k shelf coefficients match BS.1770")      // values above, margin 1e-9; expose via a free function
                                                       // lufs::detail::shelfCoefficients(double fs) -> std::array<double,5> {b0,b1,b2,a1,a2}
TEST_CASE("EBU 3341 case 1: -23 dBFS 20 s -> -23.0")
TEST_CASE("EBU 3341 case 2: -33 dBFS 20 s -> -33.0")
TEST_CASE("EBU 3341 case 3: -36/10s, -23/60s, -36/10s -> -23.0")
TEST_CASE("EBU 3341 case 4: -72/10s, -36/10s, -23/60s, -36/10s, -72/10s -> -23.0")
TEST_CASE("EBU 3341 case 5: -26/20s, -20/20.1s, -26/20s -> -23.0")
TEST_CASE("mono -23 dBFS sine reads -26.0")            // one channel carries half the energy
TEST_CASE("no reading before 400 ms")                  // feed 390 ms -> std::isnan(integratedLufs())
TEST_CASE("digital silence never produces a reading")  // 30 s of zeros -> isnan; measuredSeconds() == Approx(30)
TEST_CASE("block size does not change the result")     // case 1 fed with blockSize 1, 480, 441, 8192 -> all within 0.001 of each other
TEST_CASE("reset clears the measurement")              // case 1, reset(), -> isnan and measuredSeconds()==0; then case 2 -> -33.0
TEST_CASE("prepare at a new sample rate resets and stays correct") // case 1 at 44.1k, prepare(96000,2), case 2 at 96k -> -33.0
TEST_CASE("three hours of audio does not drift")       // case 1 signal looped for 10800 s at 44.1k using a reused 1 s buffer -> -23.0
```

- [ ] **Step 2:** Build; expected: compile error, `LoudnessMeter` undefined.
- [ ] **Step 3:** Implement `LoudnessMeter` per the algorithm above. `process` with `numChannels > kMaxChannels` uses the first two.
- [ ] **Step 4:** `ctest`; expected: all pass.
- [ ] **Step 5:** Commit: "BS.1770 integrated loudness meter".

---

### Task 3: `TransportTracker` and `History`

**Files:**
- Create: `src/core/TransportTracker.{h,cpp}`, `src/core/History.h`, `tests/TransportTrackerTests.cpp`, `tests/HistoryTests.cpp`

**Interfaces:**
- Produces:

```cpp
namespace lufs {
enum class TransportAction { Pause, Measure, ResetThenMeasure };

class TransportTracker {
public:
    // Call once per audio block. positionSamples is the host timeline position of the block start.
    TransportAction update (bool hasTransport, bool isPlaying, std::int64_t positionSamples, int numSamples) noexcept;
    void forget() noexcept;   // after a manual reset or prepare: next start does not compare positions
};

// Single-writer (audio thread) history; the reader may see a momentarily inconsistent
// picture during decimation, which is acceptable for a graph.
template <int Capacity>
class History {
public:
    void clear() noexcept;
    void push (float value) noexcept;        // called every baseInterval; when full, keeps every 2nd point and doubles stride
    int   size() const noexcept;             // atomic
    float at (int i) const noexcept;
    int   stride() const noexcept;           // 1, 2, 4 … : each point spans stride * base interval
    std::uint32_t generation() const noexcept; // bumps on clear()
};
}
```

Rule for `update` (from the spec): no transport → `Measure`. Not playing → `Pause` and remember the position where playback stopped. Playing: if the previous block was also playing and `positionSamples` differs from previous position + previous `numSamples` by more than 2 samples → `ResetThenMeasure` (loop/locate). If the previous block was not playing and there is a remembered stop position that differs from `positionSamples` by more than 2 samples → `ResetThenMeasure`. Otherwise `Measure`. The very first playing block after construction or `forget()` → `Measure`.

- [ ] **Step 1: Write the failing tests:**

```cpp
// TransportTracker
TEST_CASE("no transport info always measures")
TEST_CASE("stopped transport pauses")
TEST_CASE("first play measures without reset")
TEST_CASE("contiguous blocks keep measuring")                 // 0,512,1024 … -> Measure
TEST_CASE("resume from the stop position continues")          // play to 48000, stop at 48000, play from 48000 -> Measure
TEST_CASE("starting from a new position resets")              // stop at 48000, play from 0 -> ResetThenMeasure, then Measure
TEST_CASE("a loop jump during playback resets")               // …, 95488, then 0 -> ResetThenMeasure
TEST_CASE("an offline bounce with large contiguous blocks never resets") // 8192-sample blocks, 10 000 of them -> all Measure
TEST_CASE("forget() suppresses the next position comparison")
TEST_CASE("varying block sizes are still contiguous")         // 512, 37, 1024 with matching positions -> Measure
// History<8>
TEST_CASE("history stores pushed values in order")
TEST_CASE("history decimates when full")   // push 0..8 -> size()==5, stride()==2, values 0,2,4,6,8
TEST_CASE("after decimation only every stride-th push is stored")
TEST_CASE("clear empties and bumps generation")
```

- [ ] **Step 2:** Build; expected: compile errors.
- [ ] **Step 3:** Implement both.
- [ ] **Step 4:** `ctest`; expected: all pass.
- [ ] **Step 5:** Commit: "Transport rules and history buffer".

---

### Task 4: Plugin processor

**Files:**
- Create: `src/plugin/CMakeLists.txt`, `src/plugin/PluginProcessor.{h,cpp}`, `src/plugin/PluginEditor.{h,cpp}` (placeholder editor: fixed 900×650, dark fill, plugin name), `tests/ProcessorTests.cpp`
- Modify: `CMakeLists.txt` (FetchContent JUCE `9.0.7`, add `src/plugin`), `tests/CMakeLists.txt` (link `LufsMonitor` shared-code target so processor tests can instantiate it)

**Interfaces:**
- Consumes: `LoudnessMeter`, `TransportTracker`, `TransportAction`, `History` as defined above.
- Produces:

```cpp
class LufsMonitorProcessor : public juce::AudioProcessor {
public:
    static constexpr int kHistoryCapacity = 36000;            // 1 h at 100 ms
    juce::AudioProcessorValueTreeState apvts;                 // one parameter: "target"

    float  targetLufs() const noexcept;                       // current parameter value
    float  integratedLufs() const noexcept;                   // atomic; NaN = no reading
    float  measuredSeconds() const noexcept;                  // atomic
    bool   isMeasuring() const noexcept;                      // atomic; true if the last block was measured
    void   requestReset() noexcept;                           // UI thread; consumed at the next block
    const lufs::History<kHistoryCapacity>& history() const noexcept;  // one point per 100 ms of measured audio
};
```

`juce_add_plugin(LufsMonitor …)`: FORMATS `VST3 AU`, `IS_SYNTH FALSE`, `NEEDS_MIDI_INPUT FALSE`, `COPY_PLUGIN_AFTER_BUILD TRUE`, codes and names from Global Constraints, `VST3_CATEGORIES Fx Analyzer`, AU type `kAudioUnitType_Effect`. Buses: mono→mono and stereo→stereo only (`isBusesLayoutSupported`).

`processBlock`: read playhead (position in samples, isPlaying; missing position ⇒ `hasTransport = false`), consume the reset flag (reset meter + history, `tracker.forget()`), ask the tracker, act on the result, feed the meter from the **read-only** buffer pointers, push `integratedLufs()` to history each time `measuredSeconds()` crosses a 100 ms boundary (only non-NaN readings), update atomics. `prepareToPlay` calls `meter.prepare`, clears history, `tracker.forget()`. State save/restore via `apvts` XML. `ScopedNoDenormals` at the top.

- [ ] **Step 1:** Before writing any JUCE code, look up in the JUCE 9 docs: `juce_add_plugin` arguments, `AudioPlayHead::getPosition()` / `PositionInfo`, `AudioProcessorValueTreeState` + `AudioParameterFloat` construction, and how a console test executable links a plugin's shared-code target. Also read JUCE 9's `LICENSE.md` in the fetched source and note in the commit message whether personal/free use is still permitted as the spec assumes; if it is not, stop and report.
- [ ] **Step 2: Write the failing tests** (`ProcessorTests.cpp`; a `juce::ScopedJuceInitialiser_GUI` at file scope; a small fake `AudioPlayHead` whose position/isPlaying the test sets):

```cpp
TEST_CASE("output is bit-identical to input")              // random stereo buffer, processBlock, memcmp == 0
TEST_CASE("target parameter range and default")            // -30, -6, default -14, interval 0.1
TEST_CASE("state round-trips the target")                  // set -9.5, getStateInformation, new instance, setStateInformation -> -9.5
TEST_CASE("measures a -23 LUFS sine while playing")        // 20 s, 512-sample blocks -> integratedLufs() ≈ -23.0 ±0.1, isMeasuring()
TEST_CASE("stopped transport pauses and keeps the reading")
TEST_CASE("no playhead measures anyway")                   // setPlayHead(nullptr)
TEST_CASE("requestReset clears reading and history")
TEST_CASE("silence leaves the reading NaN and history empty")
TEST_CASE("prepareToPlay at a new rate resets and measures correctly") // 44.1k case then 96k -33 dBFS -> -33.0
TEST_CASE("history gains one point per 100 ms and decimates past capacity")
    // 2 s of tone -> size() in [15,17] (first reading needs 400 ms); then feed 3700 s more (reuse one buffer) -> size() <= capacity, stride()==2
TEST_CASE("mono and stereo layouts are accepted, others rejected")
```

- [ ] **Step 3:** Build; expected: compile errors.
- [ ] **Step 4:** Implement the processor and placeholder editor.
- [ ] **Step 5:** `ctest`; expected: all pass. Confirm `build/src/plugin/LufsMonitor_artefacts/Release/VST3/LUFS Monitor.vst3` exists and was copied to `~/Library/Audio/Plug-Ins/VST3/`.
- [ ] **Step 6:** Commit: "Plugin processor with transport-aware measurement".

---

### Task 5: Editor

**Files:**
- Create: `src/plugin/ui/Theme.h`, `src/plugin/ui/ArcMeter.{h,cpp}`, `src/plugin/ui/Readout.{h,cpp}`, `src/plugin/ui/HistoryGraph.{h,cpp}`
- Modify: `src/plugin/PluginEditor.{h,cpp}`, `src/plugin/CMakeLists.txt`, `tests/ProcessorTests.cpp`

**Interfaces:**
- Consumes: `LufsMonitorProcessor` getters from Task 4; `lufs::deltaToColour`.
- Produces (pure helpers, in `Readout.h` / `ArcMeter.h`, so they can be tested without a window):

```cpp
juce::String formatLufs  (float lufs);     // NaN -> "--.-";  -14.23 -> "-14.2"
juce::String formatDelta (float deltaLU);  // NaN -> "";  -0.2 -> "Δ -0.2 LU";  0.0 -> "Δ 0.0 LU";  1.26 -> "Δ +1.3 LU"
juce::String formatTime  (float seconds);  // 84.3 -> "01:24"; 3725 -> "62:05"
float needlePosition (float deltaLU);      // -8..+8 -> 0..1, clamped; NaN -> 0.5
```

Layout (fixed 900×650, not resizable), top to bottom as in the spec: header (name left, Reset button right) · target knob + numeric field + −/+ buttons + status light ("MEASURING" green / "PAUSED" grey) on the left, `Readout` on the right · `ArcMeter` · `HistoryGraph` · footer "INTEGRATED TIME mm:ss". Take colours, proportions and typography from `ui-3.png`; take the arc (tick labels −8…+8, UNDER/OVER/TARGET captions, numeric delta under the arc) from `ui-2.png`. The arc band is painted by sampling `deltaToColour` along its length; the readout digits and delta text use `deltaToColour(delta)`; with no reading everything is `kGrey` and the needle sits at centre. Target knob is a `juce::Slider` (rotary) attached with `SliderAttachment`; the numeric field is its text box (editable, 1 decimal, suffix " LUFS"); −/+ step by 0.1 inside begin/end change gestures so the host records them. `HistoryGraph` y-range is target ±8 LU with a dashed line at the target, x spans the whole pass. A 30 Hz `juce::Timer` in the editor pulls processor values and repaints only components whose values changed. Reset calls `processor.requestReset()`.

- [ ] **Step 1: Write the failing tests** (append to `ProcessorTests.cpp`):

```cpp
TEST_CASE("formatLufs")      // "--.-" for NaN and for ±inf; "-14.2"; "-9.0"
TEST_CASE("formatDelta")     // cases above; never prints "-0.0" (‑0.04 -> "Δ 0.0 LU")
TEST_CASE("formatTime")      // cases above; 0 -> "00:00"
TEST_CASE("needlePosition")  // 0 -> 0.5; -8 -> 0; +8 -> 1; -20 -> 0; +20 -> 1; NaN -> 0.5
TEST_CASE("editor constructs, paints and destroys headlessly")
    // createEditor(), setSize, createComponentSnapshot(getLocalBounds()) with NaN reading and with a -23 reading; no crash; 900x650
```

- [ ] **Step 2:** Build; expected: compile errors.
- [ ] **Step 3:** Implement the helpers, components and editor.
- [ ] **Step 4:** `ctest`; expected: all pass.
- [ ] **Step 5:** Render a snapshot of the editor to `build/editor.png` (extend the headless test to write the PNG when env var `LUFS_SNAPSHOT_DIR` is set), open it, and compare against `ui-3.png` / `ui-2.png`. Fix anything that is misaligned, clipped or unreadable, and re-render until it is clean.
- [ ] **Step 6:** Commit: "Editor: arc meter, readouts, history graph".

---

### Task 6: Verification in hosts

**Files:**
- Create: `README.md` (what it is, build commands, where the plugin is installed)

- [ ] **Step 1:** Validate the AU: `auval -v aufx Lufm Wtnr`; expected: "AU VALIDATION SUCCEEDED".
- [ ] **Step 2:** `pluginval` is not installed. Ask Johan before downloading it (Tracktion's GitHub release). With his OK: `pluginval --strictness-level 5 --validate "<path to LUFS Monitor.vst3>"`; expected: "SUCCESS". Without it, skip and say so in the final report.
- [ ] **Step 3:** Ask Johan to do the Studio Pro 8 check (it needs his ears and his session), giving him this list: plugin appears after a rescan and loads on the main bus; playing a song moves the needle and fills the graph; stop pauses; play from the same spot continues; play from elsewhere or a loop restart resets; Reset clears; target knob automates and its value survives save/reopen; the bypassed/unbypassed sound is identical.
- [ ] **Step 4:** Fix anything he reports, with a failing test first where the behaviour is testable.
- [ ] **Step 5:** Write `README.md`; commit: "README".
