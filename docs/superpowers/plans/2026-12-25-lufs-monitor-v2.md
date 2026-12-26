# LUFS Monitor v2 Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** LUFS Monitor hosts one third-party VST3 (a limiter), records one playback pass, and sets one chosen parameter of that plugin so the song's integrated loudness lands within 0.1 LU of the target.

**Architecture:** Two new JUCE-free core classes (`TargetSearch`, `CaptureBuffer`) carry the logic that can be unit-tested without a plugin. The plugin layer adds `PluginSlot` (live hosted instance), `OfflineRenderer` (recording → loudness at one parameter value) and `AutoGain` (state machine + background thread). A fixture plugin, TestLimiter, is built as a real VST3 by the test build so hosting is tested against an actual binary.

**Tech Stack:** unchanged from v1 — C++20, CMake + Ninja, JUCE 9.0.7, Catch2 v3.16.1. New: `JUCE_PLUGINHOST_VST3=1`.

**Spec:** `docs/superpowers/specs/2026-12-25-lufs-monitor-v2-design.md` — read it first. The v1 spec and plan sit beside it and still apply.

## Global Constraints

- With no plugin loaded, output is bit-identical to input and `processBlock` does not write to the buffer (v1's null test must keep passing unchanged).
- No allocation, blocking lock, or I/O on the audio thread. The only lock the audio thread may touch is a `juce::SpinLock` via `ScopedTryLockType`; on failure it passes the block through untouched.
- `src/core/` includes no JUCE header.
- Hosted formats: VST3 only. `JUCE_PLUGINHOST_VST3=1`, everything else off.
- Hosted-plugin instances are created, destroyed, and have their state set **on the message thread only**.
- Search: tolerance 0.1 LU, at most 10 renders. Capture: minimum 3.0 s, maximum 30 minutes.
- Editor size 900×740.
- State: the v1 APVTS tree stays the root; v2 adds one child `HOSTED`. A v1 state (no `HOSTED` child) must load.
- Status-line strings are exactly those in the spec's state table and Failed list.
- Plugin identity unchanged (`Wtnr`/`Lufm`, `com.weitner.lufsmonitor`). Bump `project(... VERSION 2.0.0)`.
- Do not change `xcode-select`; build with Ninja against CommandLineTools.
- JUCE 9 moved hosting classes into `juce_audio_processors_headless` and deleted `AudioPluginFormatManager::addDefaultFormats()`. Read the fetched source (`build/_deps/juce-src/modules/juce_audio_processors*`, and `examples/Plugins/HostPluginDemo.h` as the reference for hosting inside a plugin) before using any hosting API from memory.
- Never stop or kill processes this session did not start (e.g. `AudioComponentRegistrar`).
- Build and test commands: `cmake --build build` then `ctest --test-dir build --output-on-failure`.

## Review Focus

1. **Session reopened where the hosted plugin is missing or fails to load** — strip shows "Missing: <name>", audio passes through, and saving again writes back the original `HOSTED` child byte-for-byte. (Test in Task 6.)
2. **Hosted plugin cannot run in LUFS Monitor's channel layout** (stereo-only plugin on a mono bus) — load is refused with a message, the previous slot content is untouched. (Test in Task 4.)
3. **Sample rate changes between capture and search, or mid-capture** — Auto goes to Failed "Sample rate changed — record again"; no render at the wrong rate. (Test in Task 5.)
4. **Target not reachable in the range, or loudness not monotonic over it** — Out of range with the closest try applied; never more than 10 renders; never a value outside the range or between steps. (Tests in Task 1.)
5. **User removes or swaps the plugin, or closes the editor, while Searching** — search is cancelled and joined before the instance is destroyed; no use-after-free, no dangling hosted window. (Tests in Task 5 and Task 7.)

---

## Amendments (2026-12-26, approved by Johan) — these override the task text below

A1. **Known plugins** (Tasks 4, 6). New `src/plugin/KnownPlugins.h`:
    `struct KnownPlugin { const char* plugin; const char* control; const char* hint; };`
    `const KnownPlugin* findKnownPlugin (const juce::String& pluginName);`
    `LufsMonitorProcessor::loadHosted` selects the known control after a
    successful load. Tests: name lookup, exact-name match (`Loud`, never
    `mp1_Loud`), unknown plugin selects nothing, restored state keeps its control.
A2. **Control must work** (Tasks 1, 5). `TargetSearch` adds
    `double lufsAtLo() const; double lufsAtHi() const;` (NaN until tried).
    `AutoFailure` adds `NoEffect`, `Quieter`; `AutoGain::arm` takes a
    `juce::String controlHint` and `bool expectRising`. The live control is
    restored on both. Tests: stepped "Mode" control → NoEffect; a rising-expected
    control that falls → Quieter; a falling control without the expectation is
    searched normally. TestLimiter gains a third parameter, index 2, id "match",
    name "Match" (off/on): when on, output is divided by gain squared, so
    loudness falls as gain rises.
A3. **Move the knob** (Tasks 4, 6, 7). `PluginSlot::Listener` adds
    `slotControlTouched (const juce::String& controlId)`, from the parameter
    change-gesture begin. Processor: `bool learning() const; void setLearning (bool);`
    — on after loading an unknown plugin, off after the first touch or any
    choice. The Control menu's first item is "Move a knob to choose…".
A4. **Waiting in tests** (Tasks 4–7). `MessageManager::runDispatchLoopUntil` needs
    `JUCE_MODAL_LOOPS_PERMITTED`, which would change the shipped plugin. Tests
    pump with `CFRunLoopRunInMode` instead.
A5. Test counts in `Expected:` lines grow accordingly; the requirement is all
    pass, none skipped. The Task 5 test "stepped control ends on a real step"
    is replaced by the NoEffect test (Mode has no audible effect).

---

## File Structure

```
src/core/TargetSearch.{h,cpp}        new — search stepper
src/core/CaptureBuffer.{h,cpp}       new — RT-safe chunked recorder
src/core/CMakeLists.txt              modify — add the two .cpp
src/plugin/PluginSlot.{h,cpp}        new — live hosted instance
src/plugin/OfflineRenderer.{h,cpp}   new — capture → LUFS at a parameter value
src/plugin/AutoGain.{h,cpp}          new — state machine + worker thread
src/plugin/PluginProcessor.{h,cpp}   modify — signal path, latency, state v2
src/plugin/PluginEditor.{h,cpp}      modify — size, strip, hosted window
src/plugin/ui/LimiterStrip.{h,cpp}   new — the strip component
src/plugin/ui/HostedWindow.{h,cpp}   new — DocumentWindow for the hosted editor
src/plugin/CMakeLists.txt            modify — sources, JUCE_PLUGINHOST_VST3=1
tests/fixtures/TestLimiter/          new — CMakeLists.txt, TestLimiter.{h,cpp}
tests/TargetSearchTests.cpp          new
tests/CaptureBufferTests.cpp         new
tests/HostingTests.cpp               new — slot, renderer, auto, state (plugin test exe)
tests/ProcessorTests.cpp             modify — editor size, strip tests
tests/CMakeLists.txt                 modify
README.md                            modify
```

---

### Task 1: `TargetSearch`

**Files:**
- Create: `src/core/TargetSearch.h`, `src/core/TargetSearch.cpp`
- Modify: `src/core/CMakeLists.txt`, `tests/CMakeLists.txt`
- Test: `tests/TargetSearchTests.cpp`

**Interfaces:**
- Consumes: nothing.
- Produces (namespace `lufs`):

```cpp
struct SearchConfig {
    double target;              // LUFS
    double lo, hi;              // normalised parameter range, 0 <= lo < hi <= 1
    int    numSteps = 0;        // 0 = continuous; N >= 2 = values are k/(N-1)
    double tolerance = 0.1;     // LU
    int    maxTries  = 10;
};
enum class SearchStatus { NeedsTry, Done, OutOfRange };
class TargetSearch {
public:
    explicit TargetSearch (const SearchConfig&);
    SearchStatus status() const noexcept;
    double nextValue() const noexcept;        // valid while NeedsTry
    void   report (double lufs) noexcept;     // result of rendering nextValue()
    int    triesUsed() const noexcept;
    double bestValue() const noexcept;        // closest try so far
    double bestLufs() const noexcept;
};
```

Behaviour: try 1 = `lo`, try 2 = `hi` (both snapped to steps). If either is within tolerance → `Done`. If the target is not between the two results → `OutOfRange` with the nearer end as best. Otherwise Illinois false-position on `lufs − target`, each new value clamped strictly inside the current bracket and snapped to a step; if snapping yields a value already tried, or the bracket is narrower than `1e-4` (continuous) or one step (stepped), or `maxTries` is reached → `OutOfRange` with the closest try. `Done` whenever a try is within tolerance. `bestValue()` is always a value that was actually tried.

- [ ] **Step 1: Write the failing tests** in `tests/TargetSearchTests.cpp`. A helper `run(cfg, f)` loops `while (s.status() == NeedsTry) s.report(f(s.nextValue()))` and records every value tried.

```cpp
TEST_CASE("rising linear curve lands within tolerance")         // f(x) = -30 + 24x, target -14
  → status Done, |bestLufs + 14| <= 0.1, bestValue ≈ 0.6667 ± 0.005, triesUsed <= 4
TEST_CASE("falling curve works (louder is down)")               // f(x) = -6 - 24x, target -14
  → Done, bestValue ≈ 0.3333 ± 0.005
TEST_CASE("limiter-shaped curve converges in at most 8 tries")  // f(x) = -8 - 22*exp(-4x), target -10
  → Done, triesUsed <= 8
TEST_CASE("target above the reachable range is OutOfRange at the top")   // f = -30 + 10x, target -14
  → OutOfRange, bestValue == 1.0, triesUsed == 2
TEST_CASE("target below the reachable range is OutOfRange at the bottom") // f = -12 + 10x, target -14
  → OutOfRange, bestValue == 0.0, triesUsed == 2
TEST_CASE("sub-range is respected")                             // lo 0.25, hi 0.5, f = -30 + 24x, target -14
  → OutOfRange, bestValue == 0.5, every tried value in [0.25, 0.5]
TEST_CASE("stepped parameter only tries real steps")            // numSteps 11, f = -30 + 24x, target -14
  → every tried value v satisfies |v*10 - round(v*10)| < 1e-9; OutOfRange; bestValue == 0.7 (−13.2 is nearer than −15.6 at 0.6)
TEST_CASE("never exceeds maxTries")                             // f = -30 + 24x + 3*sin(40x), target -14
  → triesUsed <= 10, status != NeedsTry
TEST_CASE("non-monotonic curve returns the closest try")        // same f
  → bestLufs equals the tried result with the smallest |lufs + 14|
TEST_CASE("first try on target finishes after one try")         // f = -14 everywhere
  → Done, triesUsed == 1
```

- [ ] **Step 2: Run to verify they fail**

Run: `cmake --build build 2>&1 | tail -5`
Expected: compile error, `TargetSearch.h` not found.

- [ ] **Step 3: Implement `TargetSearch`** as specified. Add `TargetSearch.cpp` to `lufs_core` and `TargetSearchTests.cpp` to `lufs_tests`.

- [ ] **Step 4: Run to verify they pass**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: 80/80.

- [ ] **Step 5: Commit**

```bash
git add src/core/TargetSearch.h src/core/TargetSearch.cpp src/core/CMakeLists.txt tests/TargetSearchTests.cpp tests/CMakeLists.txt
git commit -m "Core: target search stepper"
```

---

### Task 2: `CaptureBuffer`

**Files:**
- Create: `src/core/CaptureBuffer.h`, `src/core/CaptureBuffer.cpp`
- Modify: `src/core/CMakeLists.txt`, `tests/CMakeLists.txt`
- Test: `tests/CaptureBufferTests.cpp`

**Interfaces:**
- Consumes: nothing.
- Produces (namespace `lufs`):

```cpp
class CaptureBuffer {
public:
    static constexpr int kMaxChannels = 2;
    /** Non-RT. Frees everything, sets format. chunkFrames = frames per chunk. */
    void configure (double sampleRate, int numChannels, std::int64_t maxFrames, int chunkFrames);
    /** Non-RT. Allocates and zero-fills chunks until at least headroomFrames are
        writable beyond the current length (or maxFrames is covered).
        Returns false if allocation failed. */
    bool ensureHeadroom (std::int64_t headroomFrames);
    /** RT. Appends; returns frames actually written (fewer when headroom or maxFrames ran out). */
    int write (const float* const* channels, int numChannels, int numFrames) noexcept;
    /** Any thread. */
    std::int64_t length() const noexcept;      // frames recorded
    bool isFull() const noexcept;              // reached maxFrames
    bool overran() const noexcept;             // a write was cut short by missing headroom
    double sampleRate() const noexcept;
    int numChannels() const noexcept;
    /** Non-RT, only while nothing is writing. Copies [start, start+numFrames) into dest. */
    void read (std::int64_t start, float* const* dest, int numFrames) const noexcept;
    /** Non-RT. Length back to zero, keeps allocated chunks and format, clears overran. */
    void clear() noexcept;
};
```

Design pinned: chunk pointers live in a fixed `std::array` sized at compile time (max 256 chunks); `ensureHeadroom` publishes the allocated-chunk count through an atomic, `write` reads it. `write` with one source channel and two configured channels copies the channel to both; extra source channels are ignored.

- [ ] **Step 1: Write the failing tests**

```cpp
TEST_CASE("round trip across chunk boundaries")
  // configure(48000, 2, 10000, 1000); ensureHeadroom(10000); write a ramp in blocks of 333
  → length()==10000 after enough writes; read(0,…,10000) equals the ramp exactly
TEST_CASE("write stops at maxFrames and reports full")
  → writing 12000 frames returns a total of 10000, isFull()==true, overran()==false
TEST_CASE("write without headroom is cut short and flags overrun")
  // configure(…, 10000, 1000); ensureHeadroom(1500) → 2 chunks; write 2500
  → total written 2000, overran()==true, isFull()==false
TEST_CASE("ensureHeadroom tops up ahead of the write position")
  // after writing 2000 of 2000, ensureHeadroom(1500) then write 1000 → 1000 written
TEST_CASE("clear keeps chunks and resets length and overrun")
  → length()==0, overran()==false, a following write of 500 succeeds with no ensureHeadroom call
TEST_CASE("mono source into stereo buffer duplicates the channel")
TEST_CASE("configure discards previous content and format")
  → after configure(96000, 1, …): length()==0, sampleRate()==96000, numChannels()==1
```

- [ ] **Step 2: Run to verify they fail** — `cmake --build build 2>&1 | tail -5`; Expected: compile error, `CaptureBuffer.h` not found.

- [ ] **Step 3: Implement `CaptureBuffer`.**

- [ ] **Step 4: Run to verify they pass** — `cmake --build build && ctest --test-dir build --output-on-failure`; Expected: 87/87.

- [ ] **Step 5: Commit**

```bash
git add src/core/CaptureBuffer.h src/core/CaptureBuffer.cpp src/core/CMakeLists.txt tests/CaptureBufferTests.cpp tests/CMakeLists.txt
git commit -m "Core: real-time-safe capture buffer"
```

---

### Task 3: TestLimiter fixture plugin and `OfflineRenderer`

**Files:**
- Create: `tests/fixtures/TestLimiter/CMakeLists.txt`, `tests/fixtures/TestLimiter/TestLimiter.h`, `tests/fixtures/TestLimiter/TestLimiter.cpp`
- Create: `src/plugin/OfflineRenderer.h`, `src/plugin/OfflineRenderer.cpp`
- Modify: `tests/CMakeLists.txt`, `src/plugin/CMakeLists.txt`
- Test: `tests/HostingTests.cpp` (new file, added to `lufs_plugin_tests`; it shares that exe's existing `main()`)

**Interfaces:**
- Consumes: `lufs::CaptureBuffer` (Task 2), `lufs::LoudnessMeter` (v1).
- Produces:

```cpp
// tests/fixtures/TestLimiter/TestLimiter.h — also compiled directly into the test exe
class TestLimiterProcessor final : public juce::AudioProcessor {
public:
    static constexpr int kLatencySamples = 64;
    // Parameters, in this order:
    //   index 0  id "gain"   name "Gain"   0 … 24 dB, default 0, continuous
    //   index 1  id "mode"   name "Mode"   choice {"A","B","C"}, default "A" (no audible effect)
    // DSP: delay by kLatencySamples, apply gain, hard-clip to ±1.0.
    // Layouts: stereo in/out only. setLatencySamples(kLatencySamples) in the constructor.
    // State: both parameters, via getStateInformation/setStateInformation.
    // hasEditor() == false.
};

// src/plugin/OfflineRenderer.h
namespace lufs {
struct RenderResult { float lufs; bool cancelled; };
/** Renders `capture` through `processor` with `parameter` at `normalisedValue`
    and returns the integrated loudness of the result. Re-prepares the
    processor (releaseResources + prepareToPlay at the capture's sample rate,
    blockSize) before rendering so every call starts from the same state.
    Discards the first getLatencySamples() output samples and feeds that many
    samples of silence at the end, so exactly capture.length() samples are
    measured. Checks `shouldCancel` once per block. */
RenderResult renderLoudness (juce::AudioProcessor& processor,
                             juce::AudioProcessorParameter& parameter,
                             float normalisedValue,
                             const CaptureBuffer& capture,
                             int blockSize,
                             const std::function<bool()>& shouldCancel);
}
```

Fixture build: `juce_add_plugin(TestLimiter … FORMATS VST3 COPY_PLUGIN_AFTER_BUILD FALSE PLUGIN_MANUFACTURER_CODE Wtnr PLUGIN_CODE Tlim PRODUCT_NAME "TestLimiter" BUNDLE_ID com.weitner.testlimiter)`. `tests/CMakeLists.txt` adds `add_subdirectory(fixtures/TestLimiter)`, makes `lufs_plugin_tests` depend on `TestLimiter_VST3`, compiles `TestLimiter.cpp` into the test exe (guard the `createPluginFilter()` definition with `#if ! LUFS_TEST_LIMITER_IN_TESTS`), and passes the built bundle's path as the compile definition `LUFS_TEST_LIMITER_VST3="<path>"`. Find the JUCE target property that holds the built bundle path in `build/_deps/juce-src/extras/Build/CMake/JUCEUtils.cmake` (search `ARTEFACT`).

- [ ] **Step 1: Write the failing tests** in `tests/HostingTests.cpp`. Helper `makeSineCapture(sampleRate, dBFS, seconds)` fills a stereo `CaptureBuffer` with a 1 kHz sine (reuse `tests/SignalHelpers.h`).

```cpp
TEST_CASE("TestLimiter: unity gain delays by its latency and nothing else")
  → output[n + 64] == input[n] for a ramp below ±1
TEST_CASE("renderLoudness: -23 dBFS sine at 0 dB gain reads -23.0")
  // TestLimiterProcessor in-process, parameter index 0, value 0.0f, 20 s at 48 kHz, blockSize 512
  → lufs == Approx(-23.0).margin(0.1), cancelled == false
TEST_CASE("renderLoudness: +6 dB gain reads -17.0")
  // value 0.25f (6/24)
  → Approx(-17.0).margin(0.1)
TEST_CASE("renderLoudness: repeated renders are identical")
  → two calls at 0.25f return bit-equal lufs
TEST_CASE("renderLoudness: hard clipping holds loudness below the unclipped value")
  // -6 dBFS sine at +24 dB → less than -6 + 24 = +18, and greater than -3
TEST_CASE("renderLoudness: silent capture returns NaN")
TEST_CASE("renderLoudness: cancel returns promptly with cancelled == true")
  // shouldCancel returns true on its 3rd call → cancelled, and shouldCancel was called fewer than 10 times
TEST_CASE("renderLoudness: odd block size gives the same result")
  // blockSize 480 vs 512 → equal within 0.01
```

- [ ] **Step 2: Run to verify they fail** — `cmake --build build 2>&1 | tail -5`; Expected: compile error, `OfflineRenderer.h` / `TestLimiter.h` not found.

- [ ] **Step 3: Implement TestLimiter and its CMake.** Confirm `build/…/TestLimiter.vst3` exists after the build and that nothing was copied to `~/Library/Audio/Plug-Ins`.

- [ ] **Step 4: Implement `renderLoudness`.** Add `OfflineRenderer.cpp` to the `LufsMonitor` target.

- [ ] **Step 5: Run to verify they pass** — `cmake --build build && ctest --test-dir build --output-on-failure`; Expected: 95/95.

- [ ] **Step 6: Commit**

```bash
git add tests/fixtures tests/HostingTests.cpp tests/CMakeLists.txt src/plugin/OfflineRenderer.h src/plugin/OfflineRenderer.cpp src/plugin/CMakeLists.txt
git commit -m "TestLimiter fixture and offline renderer"
```

---

### Task 4: `PluginSlot`

**Files:**
- Create: `src/plugin/PluginSlot.h`, `src/plugin/PluginSlot.cpp`
- Modify: `src/plugin/CMakeLists.txt` (add source; add `JUCE_PLUGINHOST_VST3=1` to the PUBLIC compile definitions)
- Test: `tests/HostingTests.cpp`

**Interfaces:**
- Consumes: JUCE hosting (`juce::AudioPluginFormatManager`, `juce::VST3PluginFormat`, `juce::AudioPluginInstance`, `juce::HostedAudioProcessorParameter::getParameterID()`).
- Produces:

```cpp
namespace lufs {
class PluginSlot final : private juce::AudioProcessorListener {
public:
    struct Listener { virtual ~Listener() = default;
                      virtual void slotLatencyChanged (int samples) = 0; };   // message thread
    explicit PluginSlot (Listener&);
    ~PluginSlot() override;

    // ---- message thread ----
    /** VST3 bundles in the standard folders, sorted by file name, without loading
        any. Bundles whose file name is "LUFS Monitor.vst3" are left out. */
    static juce::Array<juce::File> listBundles();
    /** Plugins inside one bundle (usually one). Empty + error if unreadable. */
    juce::Array<juce::PluginDescription> describe (const juce::File& bundle, juce::String& error);
    /** Replaces the slot content. On any failure returns false, sets error, and
        leaves the previous content in place. Applies `state` if not empty. */
    bool load (const juce::PluginDescription&, juce::AudioChannelSet layout,
               double sampleRate, int blockSize,
               const juce::MemoryBlock& state, juce::String& error);
    void unload();
    bool isLoaded() const noexcept;
    juce::String name() const;                               // "" when empty
    juce::PluginDescription description() const;
    juce::AudioPluginInstance* instance() const noexcept;    // for the editor window; may be null
    juce::MemoryBlock saveState() const;                     // empty when not loaded
    /** A second, independent instance with the same state, prepared for
        non-realtime use. Null + error on failure. */
    std::unique_ptr<juce::AudioPluginInstance> createCopy (double sampleRate, int blockSize,
                                                           juce::String& error);
    juce::Array<juce::AudioProcessorParameter*> controls() const;   // automatable parameters, in plugin order
    static juce::String controlId (const juce::AudioProcessorParameter&);  // HostedAudioProcessorParameter id, else index as string
    juce::AudioProcessorParameter* findControl (const juce::String& id) const;   // null if absent

    // ---- host / audio thread ----
    void prepare (double sampleRate, int blockSize);         // takes the lock
    void release();
    /** Processes in place. Returns false and leaves the buffer untouched when
        the slot is empty or the lock is contended. */
    bool process (juce::AudioBuffer<float>&, bool bypassed) noexcept;
    int latencySamples() const noexcept;                     // 0 when empty; atomic
};
}
```

Rules pinned: `load` sets the instance's layout to `layout` on the main in/out buses with every other bus disabled, and refuses with error `"<name> cannot run in mono"` / `"… in stereo"` when the instance rejects it. Error text for a load failure is the format manager's own message. `process(…, bypassed = true)` calls the instance's `processBlockBypassed`. `saveState`/`createCopy`/`unload` are message-thread only; instance swap happens under the spin lock, destruction of the old instance outside it. Latency changes reported by the instance (`audioProcessorChanged` with latency flag) are forwarded to the listener on the message thread.

- [ ] **Step 1: Write the failing tests.** `fixture()` returns `juce::File (LUFS_TEST_LIMITER_VST3)`; `loadFixture(slot)` runs `describe` then `load` with stereo, 48000, 512.

```cpp
TEST_CASE("slot: describe finds TestLimiter in its bundle")
  → one description, name == "TestLimiter", pluginFormatName == "VST3"
TEST_CASE("slot: empty slot does not touch the buffer")
  → process() returns false, buffer unchanged, latencySamples() == 0, name() == ""
TEST_CASE("slot: loaded plugin processes audio and reports latency")
  → latencySamples() == 64; listener got slotLatencyChanged(64); with Gain at 0.25 a 0.1 input yields ≈ 0.1995 (±0.001) 64 samples later
TEST_CASE("slot: bypassed processing leaves level unchanged but keeps the delay")
  → output[n + 64] == input[n] with Gain at 1.0
TEST_CASE("slot: refuses a plugin that cannot run in mono and keeps what was loaded")
  → load(… mono …) false, error contains "mono"; a previously loaded stereo instance is still loaded and still processes
TEST_CASE("slot: load failure for a missing file leaves the slot unchanged")
  → describe(nonexistent) empty with non-empty error
TEST_CASE("slot: state round trip restores parameter values")
  → set Gain 0.5, Mode "C"; saveState; unload; load with that state → Gain 0.5 ±1e-4, Mode text "C"
TEST_CASE("slot: createCopy has the same settings and is independent")
  → copy's Gain equals original's; changing the copy does not change the original
TEST_CASE("slot: controls are found by id")
  → controls().size() == 2; findControl(controlId(*controls()[0])) == controls()[0]; findControl("nope") == nullptr
TEST_CASE("slot: unload returns latency to zero and notifies")
TEST_CASE("slot: listBundles never includes LUFS Monitor itself")
  → no file named "LUFS Monitor.vst3" (the installed v1 is present on this machine)
```

- [ ] **Step 2: Run to verify they fail** — Expected: compile error, `PluginSlot.h` not found.

- [ ] **Step 3: Implement `PluginSlot`.** Register only `juce::VST3PluginFormat` with the format manager.

- [ ] **Step 4: Run to verify they pass** — `cmake --build build && ctest --test-dir build --output-on-failure`; Expected: 106/106, and no new compiler warnings from `src/plugin`.

- [ ] **Step 5: Commit**

```bash
git add src/plugin/PluginSlot.h src/plugin/PluginSlot.cpp src/plugin/CMakeLists.txt tests/HostingTests.cpp
git commit -m "PluginSlot: host one VST3"
```

---

### Task 5: `AutoGain`

**Files:**
- Create: `src/plugin/AutoGain.h`, `src/plugin/AutoGain.cpp`
- Modify: `src/plugin/CMakeLists.txt`
- Test: `tests/HostingTests.cpp`

**Interfaces:**
- Consumes: `TargetSearch`, `CaptureBuffer`, `renderLoudness`, `PluginSlot::createCopy/findControl`, `lufs::TransportAction` (v1).
- Produces:

```cpp
namespace lufs {
enum class AutoState { Idle, Armed, Capturing, Searching, Done, OutOfRange, Failed };
enum class AutoFailure { None, TooShort, Silent, CopyFailed, SampleRateChanged, OutOfMemory };

struct AutoSnapshot {            // everything the editor needs, read on the message thread
    AutoState state; AutoFailure failure;
    double capturedSeconds;      // while Capturing
    int tryNumber, maxTries;     // while Searching (tryNumber starts at 1)
    float lastTryLufs;           // NaN before the first try completes
    float resultValue;           // normalised; valid in Done / OutOfRange
    float resultLufs;            // predicted loudness; valid in Done / OutOfRange
};

class AutoGain final : private juce::Thread, private juce::Timer {
public:
    explicit AutoGain (PluginSlot&);
    ~AutoGain() override;                       // cancels and joins

    // ---- message thread ----
    /** Idle/Done/OutOfRange/Failed → Armed. Remembers the control's current
        value for cancel(). No-op (returns false) without a loaded plugin or if
        controlId is not found. */
    bool arm (const juce::String& controlId, float rangeLo, float rangeHi, float targetLufs);
    void finishCapture();                       // Capturing → Searching/Failed (the "Finish" button)
    void cancel();                              // any state → Idle; restores the remembered value
    void slotChanged();                         // plugin loaded/unloaded/swapped → cancel() and drop the recording
    AutoSnapshot snapshot() const noexcept;
    static juce::String statusText (const AutoSnapshot&, const juce::String& valueText);

    // ---- host / audio thread ----
    void prepare (double sampleRate, int numChannels);
    /** Call once per block with the *unprocessed* input, before the slot processes it. */
    void audioBlock (const float* const* input, int numChannels, int numFrames,
                     bool hasTransport, bool isPlaying, TransportAction action) noexcept;
};
}
```

Rules pinned:
- `prepare` with a sample rate different from the recording's while Armed/Capturing/Searching → Failed `SampleRateChanged` (set a flag; the timer performs the transition). In other states it only reconfigures the capture.
- Armed → Capturing on the first block where `isPlaying` (or `!hasTransport`). Capturing ends when `action == Pause`, when `action == ResetThenMeasure` on any block after the first captured one, when the buffer is full, or on `finishCapture()`. The audio thread only sets an atomic "capture ended" flag; the 20 Hz timer does every state transition and `ensureHeadroom` (headroom ≥ 5 s) — capture `overran()` → Failed `OutOfMemory`.
- Capture: `configure(sampleRate, channels, 30 min of frames, 10 s of frames)`.
- Capturing → Searching needs `length ≥ 3.0 s` else Failed `TooShort`. On entering Searching the timer (message thread) calls `PluginSlot::createCopy` (null → Failed `CopyFailed`) and starts the thread.
- Thread: `TargetSearch` with `numSteps` from the control (`isDiscrete()` ? `getNumSteps()` : 0), tolerance 0.1, maxTries 10; each try is `renderLoudness(copy, sameControlOnCopy, value, capture, 512, threadShouldExit)`. A NaN result on the first try → Failed `Silent`. On finish it hands the result to the message thread, which sets the live control (`setValueNotifyingHost` semantics: begin/set/end gesture so the hosted UI and host see it), destroys the copy, and enters Done or OutOfRange.
- `cancel()`, `slotChanged()` and the destructor signal the thread, wait for it (`stopThread (5000)`), and destroy the copy on the message thread.
- `statusText` returns exactly the spec strings; `valueText` is the control's own text for the value shown. Times as `m:ss`. LUFS with one decimal and a real minus sign "−" as v1's `formatLufs` does.

- [ ] **Step 1: Write the failing tests.** Helper `Rig` owns a `PluginSlot` with TestLimiter loaded, an `AutoGain`, and `feed(seconds, dBFS, playing)` which calls `audioBlock` in 512-sample blocks with a `TransportTracker`-derived action and pumps the message loop (`juce::MessageManager::getInstance()->runDispatchLoopUntil (…)`) between blocks. `waitFor(state, timeoutMs)` pumps until the snapshot shows the state.

```cpp
TEST_CASE("auto: status text matches the spec for every state")
  → Idle "Play the song once, then stop."; Armed "Waiting for playback…";
    Capturing 83 s "Recording 1:23 — stop to finish"; Searching 3/10 "Try 3 of 10";
    Done "Set to +7.4 dB — predicted −14.0 LUFS";
    OutOfRange "Closest: −15.2 LUFS at +18.0 dB (range limit)";
    Failed: "Recording too short", "Recording is silent", "Plugin could not be copied for the search",
            "Sample rate changed — record again", "Ran out of memory while recording"
TEST_CASE("auto: arm without a plugin does nothing")            → arm() false, state Idle
TEST_CASE("auto: arm with an unknown control does nothing")
TEST_CASE("auto: full run sets the control so the song lands on target")
  // arm("…gain id…", 0, 1, -14); feed 20 s of -23 dBFS playing, then one stopped block
  → waitFor(Done, 20000); live Gain normalised == Approx(0.375).margin(0.006);
    snapshot.resultLufs == Approx(-14.0).margin(0.1); tryNumber <= 10
TEST_CASE("auto: prediction matches a real pass through the live plugin")
  // after the run above, process the same 20 s through slot.process + LoudnessMeter
  → measured == Approx(snapshot.resultLufs).margin(0.1)
TEST_CASE("auto: unreachable target ends OutOfRange at the range limit")
  // range 0 … 0.25 (max +6 dB), -23 dBFS input, target -14
  → OutOfRange; live Gain == 0.25; resultLufs ≈ -17.0
TEST_CASE("auto: recording shorter than 3 s fails as too short")
  → Failed/TooShort; live Gain unchanged from before arm
TEST_CASE("auto: silent recording fails as silent")
TEST_CASE("auto: a position jump ends the capture and starts the search")   // loop restart after 10 s
TEST_CASE("auto: no transport — capture starts on arm and ends on finishCapture()")
TEST_CASE("auto: cancel while searching restores the control and returns to Idle")
  // set Gain 0.1, arm, feed 20 s, stop, cancel() as soon as state == Searching
  → Idle, live Gain == 0.1 ±1e-4, no thread running (destructor returns promptly)
TEST_CASE("auto: unloading the plugin while searching is safe")
  // slot.unload(); autoGain.slotChanged() during Searching → Idle, no crash; the test repeats the whole sequence 20 times
TEST_CASE("auto: sample-rate change while capturing fails with the right reason")
  // prepare(96000, 2) mid-capture → Failed/SampleRateChanged
TEST_CASE("auto: stepped control ends on a real step")
  // control "mode" (3 steps), any outcome → live value is 0, 0.5 or 1
TEST_CASE("auto: capturing does not alter what the slot outputs")
  // slot output during Capturing equals slot output with AutoGain idle, sample for sample
```

- [ ] **Step 2: Run to verify they fail** — Expected: compile error, `AutoGain.h` not found.

- [ ] **Step 3: Implement `AutoGain`.**

- [ ] **Step 4: Run to verify they pass** — `cmake --build build && ctest --test-dir build --output-on-failure`; Expected: 121/121. Run the hosting tests three times in a row (`ctest --test-dir build -R auto --repeat until-fail:3`) → no failure.

- [ ] **Step 5: Commit**

```bash
git add src/plugin/AutoGain.h src/plugin/AutoGain.cpp src/plugin/CMakeLists.txt tests/HostingTests.cpp
git commit -m "AutoGain: capture, search, apply"
```

---

### Task 6: Processor integration and saved state

**Files:**
- Modify: `src/plugin/PluginProcessor.h`, `src/plugin/PluginProcessor.cpp`, top-level `CMakeLists.txt` (version 2.0.0)
- Test: `tests/HostingTests.cpp`, `tests/ProcessorTests.cpp` (existing tests must pass unmodified except where they assert the editor size — that is Task 7)

**Interfaces:**
- Consumes: `PluginSlot`, `AutoGain`.
- Produces, added to `LufsMonitorProcessor` (which now also implements `lufs::PluginSlot::Listener`):

```cpp
lufs::PluginSlot& slot() noexcept;
lufs::AutoGain&   autoGain() noexcept;

// message thread
bool loadHosted (const juce::PluginDescription&, juce::String& error);   // uses current layout/rate/block size; clears "missing"
void removeHosted();
juce::String controlId() const;                 // "" = none chosen
void setControlId (const juce::String&);        // resets range to 0…1, calls autoGain().slotChanged()
juce::Range<float> controlRange() const;
void setControlRange (juce::Range<float>);      // clamped to 0…1, lo < hi
bool startAuto();                               // autoGain().arm (controlId, range, targetLufs())
juce::String missingPluginName() const;         // "" unless a saved plugin failed to load
juce::String lastLoadError() const;
```

Rules pinned:
- `processBlock` order: `ScopedNoDenormals`; read transport and get the `TransportAction` (as v1); `autoGain_.audioBlock (input before processing …)`; `slot_.process (buffer, false)`; then v1's measuring on the buffer as it now is. With an empty slot nothing writes to the buffer.
- `processBlockBypassed`: v1 behaviour plus `slot_.process (buffer, true)`.
- `prepareToPlay`: `slot_.prepare`, `autoGain_.prepare`, then v1's work. `releaseResources`: `slot_.release()`.
- `slotLatencyChanged (n)` → `setLatencySamples (n)`.
- `isBusesLayoutSupported` unchanged (mono/stereo, in == out).
- `getTailLengthSeconds` returns the hosted instance's tail, or 0.
- State: root is still the APVTS tree. `getStateInformation` appends one child:

```xml
<HOSTED controlId="…" rangeLo="0.0" rangeHi="1.0">
  <PLUGIN …/>            <!-- juce::PluginDescription::createXml() -->
  <STATE>base64…</STATE> <!-- PluginSlot::saveState() -->
</HOSTED>
```

  No child when the slot is empty and nothing is "missing". `setStateInformation` restores APVTS as v1, then — on the message thread (directly if already there, otherwise `juce::MessageManager::callAsync` guarded by a `juce::WeakReference`/alive flag) — loads the described plugin with the saved state, or unloads when there is no child. If loading fails, the processor keeps the `HOSTED` child verbatim, sets `missingPluginName()` to the description's name, and writes that same child back in `getStateInformation` until the user loads or removes a plugin.
- The APVTS `replaceState` must not carry the `HOSTED` child into the live APVTS tree (strip it before, keep it separately).

- [ ] **Step 1: Write the failing tests** (processor created on the test's message thread; `prepareToPlay (48000, 512)`).

```cpp
TEST_CASE("processor: no plugin loaded — output still bit-identical")       // v1 null test, re-asserted here with the v2 code path
TEST_CASE("processor: hosted plugin is in the signal path and the meter reads its output")
  // TestLimiter Gain 0.25; 20 s of -23 dBFS → integratedLufs() == Approx(-17.0).margin(0.1); output peak ≈ input peak × 1.995
TEST_CASE("processor: reports the hosted plugin's latency, and zero after removal")
  → getLatencySamples() == 64, then 0
TEST_CASE("processor: bypass passes level unchanged through the hosted bypass")
TEST_CASE("processor: state round trip restores plugin, its settings, control and range")
  // load, Gain 0.5, setControlId(gain), setControlRange({0.1f, 0.6f}); getState → new processor setState; pump message loop
  → slot().name() == "TestLimiter", Gain 0.5, controlId equal, range {0.1, 0.6}
TEST_CASE("processor: v1 state loads with an empty slot and the saved target")
  // state bytes produced by an APVTS-only tree with target -9.5
  → targetLufs() == -9.5f, slot().isLoaded() == false, missingPluginName() == ""
TEST_CASE("processor: missing plugin keeps and re-saves its saved state")
  // take a saved state, rewrite the PLUGIN element's fileOrIdentifier to "/nonexistent/Gone.vst3" and name to "Gone"
  → after setState + pump: isLoaded() false, missingPluginName() == "Gone", audio bit-identical;
    getState again → HOSTED child XML equals the one fed in (string compare)
TEST_CASE("processor: removing a missing plugin clears it from the saved state")
TEST_CASE("processor: startAuto runs end to end through processBlock")
  // host playhead stub playing; 20 s of -23 dBFS; stop → Done; Gain ≈ 0.375 ±0.006
TEST_CASE("processor: changing the control cancels a running Auto")
TEST_CASE("processor: setStateInformation from a non-message thread does not create the plugin on that thread")
  // call from a std::thread, join, then pump → plugin appears only after pumping
```

- [ ] **Step 2: Run to verify they fail** — Expected: compile errors for the new members.

- [ ] **Step 3: Implement.** Update the class comment in `PluginProcessor.h` (it still says "Never modifies the audio").

- [ ] **Step 4: Run to verify they pass** — `cmake --build build && ctest --test-dir build --output-on-failure`; Expected: 132/132. The editor is still 900×650 at this point; its size changes in Task 7.

- [ ] **Step 5: Commit**

```bash
git add CMakeLists.txt src/plugin/PluginProcessor.h src/plugin/PluginProcessor.cpp tests/HostingTests.cpp tests/ProcessorTests.cpp
git commit -m "Processor: hosted plugin in the signal path, saved state v2"
```

---

### Task 7: Editor — limiter strip and hosted window

**Files:**
- Create: `src/plugin/ui/LimiterStrip.h`, `src/plugin/ui/LimiterStrip.cpp`, `src/plugin/ui/HostedWindow.h`, `src/plugin/ui/HostedWindow.cpp`
- Modify: `src/plugin/PluginEditor.h`, `src/plugin/PluginEditor.cpp`, `src/plugin/CMakeLists.txt`
- Test: `tests/ProcessorTests.cpp`

**Interfaces:**
- Consumes: everything Task 6 added to `LufsMonitorProcessor`; `AutoGain::snapshot/statusText`; `PluginSlot::listBundles/describe/controls/controlId/instance`.
- Produces:

```cpp
class LimiterStrip final : public juce::Component {
public:
    explicit LimiterStrip (LufsMonitorProcessor&);
    void refresh();                              // called from the editor's 30 Hz timer
    // test accessors
    juce::String shownPluginName() const;        // "" when empty, "Missing: X" when missing
    juce::String shownStatus() const;
    juce::String autoButtonText() const;         // "Auto" | "Cancel" | "Finish"
    bool autoEnabled() const;
    juce::StringArray controlNames() const;
    juce::String rangeText() const;              // e.g. "0.0 dB … 24.0 dB"
    void chooseBundleForTest (const juce::File&);    // same path as picking it from the menu
    void chooseControlForTest (int index);
    void clickAuto();
    void clickOpen();
    void clickRemove();
    bool hostedWindowOpen() const;
};

class HostedWindow final : public juce::DocumentWindow {   // owns the hosted editor (or a GenericAudioProcessorEditor)
public:
    HostedWindow (juce::AudioPluginInstance&, std::function<void()> onClose);
};
```

Rules pinned:
- Editor size 900×740; the strip is 90 px high directly under the header; everything below moves down by 90 px. Styling from `ui/Theme.h`.
- Auto button text: "Auto" in Idle/Done/OutOfRange/Failed; "Cancel" in Armed/Searching and in Capturing when the host reports transport; "Finish" in Capturing without transport. Enabled only with a loaded plugin and a chosen control.
- While `state == Searching` and `lastTryLufs` is a number, the editor's big readout, delta and needle show `lastTryLufs` instead of the live reading; in Done/OutOfRange they return to the live reading at once.
- Load-plugin menu: `PluginSlot::listBundles()` file names without extension; bundles with more than one description open a second `juce::PopupMenu` of names. A failed load shows `lastLoadError()` on the status line until the next action.
- Loading a plugin selects no control; the Control box shows "Choose control…".
- The hosted window is closed and destroyed **before** the instance goes away: on Remove, on loading another plugin, when the processor reports the slot content changed (compare `slot().instance()` each refresh), and in the editor's destructor.
- Range slider: two-value `juce::Slider` over 0…1; `rangeText()` uses the control's `getText (value, 32)` plus its label for both ends, joined by " … ".

- [ ] **Step 1: Write the failing tests** (extend the existing editor tests; they already own the JUCE GUI initialiser).

```cpp
TEST_CASE("editor: window is 900 by 740")                       // replaces v1's 900×650 assertion
TEST_CASE("strip: empty slot shows only the hint and a disabled Auto")
  → shownPluginName()=="" , autoEnabled()==false, autoButtonText()=="Auto"
TEST_CASE("strip: choosing the fixture bundle loads it and lists its controls")
  → shownPluginName()=="TestLimiter", controlNames()=={"Gain","Mode"}, autoEnabled()==false
TEST_CASE("strip: choosing a control enables Auto and shows the range in the control's units")
  → autoEnabled()==true, rangeText() contains "0" and "24" and "dB"
TEST_CASE("strip: Auto → Cancel returns to Auto and the idle status")
  → after clickAuto(): autoButtonText()=="Cancel", shownStatus()=="Waiting for playback…"; after clickAuto() again: "Auto", "Play the song once, then stop."
TEST_CASE("strip: missing plugin is shown by name")              // processor restored from the "Gone" state of Task 6
  → shownPluginName()=="Missing: Gone"
TEST_CASE("strip: Open shows the hosted window and Remove closes it")
  → hostedWindowOpen() true then false; slot().isLoaded()==false
TEST_CASE("strip: hosted window closes when the plugin is swapped from outside the strip")
  // processor.removeHosted() directly, then refresh()
TEST_CASE("editor: destroying the editor with the hosted window open is safe")
TEST_CASE("editor: during a search the big readout shows the latest try")
  // drive a run with a long capture; while Searching and lastTryLufs finite → shownReadingText() == formatLufs(lastTryLufs)
TEST_CASE("editor: snapshot with a loaded plugin renders")       // writes strip-loaded.png when LUFS_SNAPSHOT_DIR is set; asserts 900×740 and that the strip area is not a single flat colour
```

- [ ] **Step 2: Run to verify they fail** — Expected: compile errors / size assertion fails with 650.

- [ ] **Step 3: Implement the strip, the window and the editor changes.**

- [ ] **Step 4: Run to verify they pass** — `cmake --build build && ctest --test-dir build --output-on-failure`; Expected: 142/142.

- [ ] **Step 5: Look at it.** `LUFS_SNAPSHOT_DIR=build/snap ctest --test-dir build -R snapshot`, then open `build/snap/strip-loaded.png` and the v1 snapshots and check: nothing overlaps, the strip matches the v1 theme, v1 elements are intact 90 px lower.

- [ ] **Step 6: Commit**

```bash
git add src/plugin/ui/LimiterStrip.h src/plugin/ui/LimiterStrip.cpp src/plugin/ui/HostedWindow.h src/plugin/ui/HostedWindow.cpp src/plugin/PluginEditor.h src/plugin/PluginEditor.cpp src/plugin/CMakeLists.txt tests/ProcessorTests.cpp
git commit -m "Editor: limiter strip, hosted plugin window, Auto"
```

---

### Task 8: README and release checks

**Files:**
- Modify: `README.md`

- [ ] **Step 1: Update `README.md`** — what v2 does in three sentences, how to use Auto (load, choose control, press Auto, play once, stop), the limits (VST3 only, one static value, built-in DAW effects cannot be hosted), and that the tests build a fixture plugin that is never installed.

- [ ] **Step 2: Full test run**

Run: `cmake --build build && ctest --test-dir build --output-on-failure`
Expected: `100% tests passed, 0 tests failed out of 142`.

- [ ] **Step 3: Confirm the fixture was not installed**

Run: `ls ~/Library/Audio/Plug-Ins/VST3 | grep -i testlimiter; echo "exit=$?"`
Expected: no output, `exit=1`.

- [ ] **Step 4: Audio Unit validation**

Run: `auval -v aufx Lufm Wtnr 2>&1 | tail -3`
Expected: `AU VALIDATION SUCCEEDED.` (If the new build is not picked up, tell the user; do not kill `AudioComponentRegistrar`.)

- [ ] **Step 5: pluginval**

Run: `pluginval --strictness-level 5 --validate-in-process --validate "$HOME/Library/Audio/Plug-Ins/VST3/LUFS Monitor.vst3" 2>&1 | tail -3`
Expected: `SUCCESS`.

- [ ] **Step 6: Commit**

```bash
git add README.md
git commit -m "README for v2"
```

- [ ] **Step 7: Hand the manual check to the user** (Studio Pro 8, with their real limiter):
  1. A v1 project opens and behaves as before.
  2. Load plugin lists the limiter; it loads; Open shows its window.
  3. Playback sounds limited; a parallel unprocessed track stays in time (latency compensated).
  4. Choose the control, press Auto, play the song, stop → Done with a value and a prediction.
  5. Play the song again → the live reading is within about 0.2 LU of the prediction.
  6. Narrow the range so the target is out of reach → "Closest: …".
  7. Cancel mid-search restores the old value.
  8. Save, close, reopen → plugin, its settings, control and range are back.
  9. Bypass LUFS Monitor → unprocessed sound, still in time.

---

## Self-review notes (plan author)

- Spec coverage: signal path, latency, channels → Tasks 4, 6. Auto states and strings → Task 5. Saved state incl. missing plugin and v1 → Task 6. Strip, window, try display → Task 7. Verification list → Tasks 1–8. "Reuse the kept recording" is left to the builder by the spec and has no task; the default is to record again.
- Test counts in the Expected lines assume v1's 70 plus the tests named here; if a count differs because a test was split or merged, the requirement is "all pass, none skipped", not the exact number.
