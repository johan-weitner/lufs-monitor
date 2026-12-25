# LUFS Monitor — v1 design

Date: 2026-12-25. Status: approved by Johan in conversation.

## Intent

A meter-only plugin for the mix bus. The user sets a target integrated loudness
(LUFS-I), plays the song, and sees at a glance how far the mix is from the
target. The reading (my interpretation, not contradicted): landing one's own
masters on a streaming loudness target without guessing.

Primary host: **Studio Pro 8** (the user's DAW). Studio One 7, Cubase 12 and
REAPER are installed and serve as secondary checks.

## Goals

- Measure integrated loudness the same way other meters and streaming services
  do (ITU-R BS.1770-4 with EBU R128 gating).
- Show deviation from target on an arc meter: green at target, blending through
  yellow to red on both the under and over side.
- Audio passes through bit-identical.

## Non-goals (v1)

- True peak, short-term and momentary readouts.
- Presets, an in-plugin bypass button (the DAW has one).
- Windows/Linux builds.
- Controlling another plugin (that is v2, see below).

## Anti-goals

- A number that disagrees with reference meters. If the engine fails the EBU
  test signals, v1 is not done, however good it looks.
- Any change to the audio.

## What the user sees

Layout follows `ui-ideas/ui-3.png`, with the straight bar replaced by the arc
meter from `ui-ideas/ui-2.png`. Dark theme as in the mockups. Top to bottom:

1. **Header:** plugin name, Reset button.
2. **Target / reading row:** target knob with numeric field and −/+ buttons
   on the left, a "MEASURING" / "PAUSED" status light below it; on the right a
   large measured LUFS-I readout with the delta below ("Δ −0.2 LU").
3. **Arc meter:** scale −8 … +8 LU relative to target, needle at the delta,
   clamped at the ends. "UNDER" on the left, "OVER" on the right, "TARGET" at
   centre.
4. **History graph:** LUFS-I over time for the current pass, with a dashed
   line at the target.
5. **Footer:** integrated time (mm:ss).

## Rules

- **Target:** −30.0 to −6.0 LUFS, default −14.0, 0.1 steps. A host-automatable
  parameter, saved with the project. −/+ step by 0.1.
- **Colour:** green when |Δ| ≤ 1 LU, yellow by |Δ| = 4 LU at the latest, red
  beyond. Colours blend continuously; the same colour function tints the
  needle region, the delta text and the big readout.
- **Transport:** measures only while the host reports playing. Stopping pauses
  (reading is kept). The measurement resets when (a) Reset is pressed, or
  (b) playback starts from a position different from where it last stopped,
  or the position jumps during playback (loop, locate). Resuming from the
  exact stop position continues the same measurement. If the host gives no
  transport information, measure whenever audio is processed.
- **No reading yet:** show "--.-" and a centred, grey needle until at least
  one gating block (400 ms) has passed the absolute gate.
- **Channels:** mono and stereo. Channel weights 1.0 each.
- **Sample rates:** any; K-weighting filter coefficients are derived for the
  actual sample rate, not hard-coded for 48 kHz.

## Approaches

**Framework**

- *JUCE (C++), CMake* — chosen. Mature, handles VST3 + AU from one codebase,
  good host compatibility including PreSonus hosts, straightforward custom
  drawing for the arc meter. Free for personal use / AGPL; a paid licence is
  needed only to sell closed-source. My call; Johan accepted it.
- *Raw VST3 SDK + VSTGUI* — no licence question, but much more boilerplate and
  no AU for free.
- *Rust (nih-plug)* — pleasant, but v2 needs to host another VST3 inside the
  plugin, which JUCE supports out of the box and nih-plug does not.

**Loudness engine**

- *Own implementation* — chosen. BS.1770 is small (two biquads, 400 ms blocks
  with 75 % overlap, absolute gate at −70 LUFS, relative gate at −10 LU), and
  owning it lets v2 run the same engine offline on recorded audio.
- *libebur128* — proven, but an extra dependency for ~200 lines of logic.

## Architecture (decided)

- `LoudnessMeter` — a plain C++ class with **no JUCE dependency**: feed it
  sample blocks at a given sample rate, ask it for integrated loudness, reset
  it. Must be usable both in the real-time audio callback and offline on a
  buffer (this is what v2 will reuse). No allocation or locks in `process`.
- `TransportTracker` — plain class deciding measure / pause / reset from
  (isPlaying, position) per block. Unit-testable without a host.
- `deltaToColour(deltaLU)` — pure function, unit-testable.
- Plugin processor — owns the above, exposes the target parameter, publishes
  the latest reading and history to the editor lock-free (atomics / FIFO).
- Editor — custom-drawn components: arc meter, readouts, history graph,
  target knob. Repaint on a ~30 Hz timer.

## Verification

- Unit tests for `LoudnessMeter` against the EBU Tech 3341 integrated-loudness
  cases (generated sine signals: e.g. 1 kHz stereo sine at −23 dBFS for 20 s →
  −23.0 ±0.1 LUFS; the gating cases 3–5), at 44.1 and 48 kHz.
- Unit tests for the transport rules and colour function.
- Null test: output equals input.
- `pluginval` at strictness 5+ on the built VST3.
- Manual check in Studio Pro 8: loads on the main bus, target automates and
  recalls, transport rules behave as specified.

## Left to the builder

- Exact visual styling (fonts, glow, spacing) within the mockups' spirit.
- History graph resolution and maximum length (suggest one point per 100 ms,
  capped at about an hour, then decimate).
- Window size and whether it is resizable (suggest fixed ~900×650 for v1).
- Plugin/manufacturer codes and name ("LUFS Monitor" unless told otherwise).
- Build detail: `xcode-select` currently points at CommandLineTools although
  Xcode.app is installed; choose a generator that works with that (Ninja or
  Makefiles) rather than changing the user's system setting.

## v2 outlook (not part of this build)

A plugin cannot change a neighbouring plugin's parameters or write automation
for it; hosts isolate plugins. The planned route is for LUFS Monitor to host
the mastering plugin inside itself: record one playback pass of the mix, then
replay that recording through the hosted plugin offline at different settings
of its loudness parameter, searching until the result lands on target. This is
why `LoudnessMeter` must run offline as well as in real time. v2 gets its own
design.
