# LUFS Monitor v2 — hosted limiter with automatic loudness

Status: approved by Johan on 2026-12-25 (conversation). Builds on
`2026-12-25-lufs-monitor-design.md` (v1), which stays in force except where
this document says otherwise.

## Intent

v1 tells you how far the mix is from the loudness target. Getting there is
still manual: play the song, nudge the limiter, play again. v2 removes that
loop. LUFS Monitor loads the limiter (or other mastering plugin) inside
itself, records one playback pass of the mix, and then finds the setting of
one chosen control that puts the song on target.

A plugin cannot reach a neighbouring plugin's parameters, which is why the
limiter has to live inside LUFS Monitor rather than next to it.

## Goals

- Load one third-party VST3 into LUFS Monitor; the mix runs through it and
  then through the meter.
- Pick one of its parameters as "the loudness control" and a range to search.
- One press of Auto plus one playback pass sets that control so the measured
  integrated loudness is within 0.1 LU of the target.
- With no plugin loaded, LUFS Monitor behaves exactly as v1.
- v1 sessions open unchanged.

## Non-goals

- Writing automation, or a setting that changes over the song. The result is
  one static value.
- Hosting more than one plugin, or a chain.
- Hosting AU, VST2 or the DAW's own built-in effects (Studio Pro's native
  limiter is not available to other plugins).
- Exposing the hosted plugin's parameters to the DAW for automation.
- True-peak measurement or ceiling control; the hosted plugin keeps whatever
  ceiling the user set in it.
- Windows or Linux builds.

## Anti-goals

- A predicted loudness that the next real playback contradicts by more than
  the tolerance for a deterministic limiter.
- Losing the hosted plugin's settings: on save and reopen, on a machine where
  the plugin is missing, or when Auto fails.
- Audio glitches while the search runs in the background.
- Any change to the audio when no plugin is loaded.

## What the user sees

The window grows from 900×650 to 900×740. A new **limiter strip** sits
between the header and the target row:

```
[ Load plugin ▾ ]  Pro-L 2            [ Open ] [ Remove ]
Control: [ Gain ▾ ]   Range: [====|--------|====]  0.0 dB … +18.0 dB
[ Auto ]   Play the song once, then stop.
```

- **Load plugin** lists the VST3 bundles found in the standard VST3 folders,
  by file name, without opening any of them. LUFS Monitor itself is left out.
  Choosing one loads it. A bundle that contains several plugins shows a
  second menu to pick one.
- **Open** shows the hosted plugin's own window (a generic slider view if it
  has none). **Remove** unloads it.
- **Control** lists the hosted plugin's automatable parameters by name. These
  are the plugin's internal names, which can differ from the labels on its
  knobs. See "Choosing the control" below.
  **Range** is a two-ended slider over that parameter; its ends are shown in
  the parameter's own units. Default: the full range.
- **Auto** is enabled when a plugin is loaded and a control is chosen. The
  line beside it is the status line (states below).
- While searching, the arc needle and the big readout show each try's result,
  and the status line reads "Try 3 of 10".
- With no plugin loaded the strip shows only Load plugin and a one-line hint.

## Rules

**Signal path.** input → hosted plugin → meter → output. The meter and all v1
displays show the loudness after the hosted plugin. Host bypass of LUFS
Monitor bypasses the hosted plugin through the hosted plugin's own bypass
processing, so latency stays compensated.

**Latency.** LUFS Monitor reports the hosted plugin's latency to the host and
updates it when the hosted plugin changes it.

**Channels.** The hosted plugin must accept LUFS Monitor's own layout (mono or
stereo, main bus only; side-chain and extra buses disabled). If it cannot, the
load is refused with a message and the slot stays as it was.

**Choosing the control.** Three ways, in this order:

1. *Known plugins.* Loading one of these selects its control automatically:
   Master Plan 2 → `Loud` (not `mp1_Loud`), Limit Pro → `Gain` (its window
   says "Limiter Gain"). Matched by exact plugin and parameter name; if the
   parameter is not there, nothing is selected.
2. *Move the knob.* While no control is chosen, or after picking "Move a knob
   to choose…" at the top of the Control menu, the first parameter the user
   grabs in the hosted plugin's window becomes the control. This happens once;
   after that, moving knobs never changes the choice.
3. *The list.*

A session's saved control always wins over 1.

**Auto states** (status line text in quotes):

| State | Entered when | Status line |
|---|---|---|
| Idle | start; Cancel; plugin or control changed | "Play the song once, then stop." |
| Armed | Auto pressed | "Waiting for playback…" |
| Capturing | host starts playing while Armed | "Recording 1:23 — stop to finish" |
| Searching | capture ended with ≥ 3 s recorded | "Try 3 of 10" |
| Done | a try landed within 0.1 LU | "Set to +7.4 dB — predicted −14.0 LUFS" |
| Out of range | target not reachable inside the range | "Closest: −15.2 LUFS at +18.0 dB (range limit)" |
| Failed | see below | the reason |

- While Armed, Capturing or Searching the button reads **Cancel**. Cancel
  returns to Idle and restores the control to its value before Auto.
- **Capture** records the *unprocessed* input while the user hears the mix
  through the hosted plugin as normal. It ends when the host stops, when the
  playback position jumps (loop or locate — so a looped section can be used),
  or when the user presses the button (shown as **Finish** while capturing in
  a host that reports no transport).
- Capture limits: shorter than 3 s → Failed "Recording too short". Longer
  than 30 minutes → capture ends there and the search runs on what was
  recorded.
- **Search** replays the recording through a *second, private copy* of the
  hosted plugin (same settings) off the audio thread, so playback is
  unaffected. Each try sets the control, renders the whole recording, and
  measures it with the v1 loudness engine. At most 10 tries; stops at the
  first try within 0.1 LU of the target.
- The search assumes loudness changes in one direction across the range (it
  works whether louder is up or down). If it does not, the closest try wins.
- Stepped parameters are only ever set to real steps.
- **Result.** In Done and Out of range, the hosted plugin's control is set to
  the winning value. Nothing else in the hosted plugin is touched.
- **The control must work.** If the two ends of the range measure within 0.1 LU
  of each other and neither is on target → Failed "<control> does not change
  the loudness". If a known plugin's control measures more than 0.1 LU quieter
  at the top of the range than at the bottom → Failed "<control> makes the song
  quieter". For known plugins the usual cause is added: " — is Legacy on?"
  (Master Plan 2), " — is Gain Match on?" (Limit Pro). For other plugins a
  falling control is legitimate (a threshold) and is searched normally.
- **Failed** reasons: the two above, "Recording too short", "Recording is silent",
  "Plugin could not be copied for the search", "Mode has no setting inside this range" (a stepped
  control, refused before recording), "Sample rate changed — record
  again", "Ran out of memory while recording". On Failed the control keeps
  its value from before Auto.
- Changing the target after Done does not re-run the search; press Auto
  again. (The recording is kept until the next Arm, plugin change or
  sample-rate change, so a second Auto with a new target could reuse it — see
  "Left to the builder".)

**Saved with the project.** Which plugin, its complete state, the chosen
control, the range. If the plugin cannot be found or loaded on reopen, the
strip shows "Missing: <name>", audio passes through unprocessed, and the saved
plugin state is kept and written back on the next save.

**v1 rules unchanged:** target parameter, colours, transport rules for the
live measurement, Reset, mono/stereo, sample rates.

## Approaches

**Where the search runs**

- *Offline on a recording, with a private copy of the plugin* — chosen. One
  real-time pass, then a few seconds of background work; playback is never
  disturbed; every try hears identical audio, so tries are comparable.
- *Live feedback: nudge the control while the song loops* — no recording
  needed, but each try costs a full real-time pass and tries are not
  comparable unless the loop is identical.
- *Analytic estimate from one measurement* (raise gain by the shortfall) —
  instant, but wrong as soon as the limiter is actually limiting, which is
  the case that matters.

**Finding the plugin**

- *List bundle file names from the standard folders, open only the chosen
  one* — chosen. Instant, and a broken plugin elsewhere on the system cannot
  crash the DAW.
- *Full scan like a DAW's plugin manager* — nicer names and categories, but
  slow and loads every plugin's code into the DAW process.
- *File chooser* — simplest, but clumsy for something done often.

**Search method**

- *Bracket both ends of the range, then false-position with a bisection
  safeguard (Illinois)* — chosen. Typically 4–6 renders for a smooth limiter
  curve, never worse than bisection, and the two end renders directly answer
  "is the target reachable".
- *Plain bisection* — simpler, about 8–10 renders for 0.1 LU.

## Architecture (decided)

- `lufs_core` (no JUCE) gains two classes:
  - `TargetSearch` — pure stepper: gives the next control value to try, takes
    the measured loudness back, reports done / out of range / result.
  - `CaptureBuffer` — real-time-safe recorder into pre-allocated chunks that
    a non-real-time caller tops up ahead of the write position.
- Plugin layer gains:
  - `PluginSlot` — owns the live hosted instance: list bundles, load, unload,
    process (try-lock; passes audio through untouched if it cannot get the
    lock), latency, layout, state in/out, chosen control and range.
  - `OfflineRenderer` — renders a `CaptureBuffer` through any
    `juce::AudioProcessor` at a given value of one parameter and returns the
    integrated loudness. Knows nothing about slots or threads.
  - `AutoGain` — the state machine above; owns the capture, the private copy
    and the background thread; publishes state for the editor through atomics.
- `LufsMonitorProcessor` wires them together and owns saving and loading.
- Editor gains the limiter strip and the hosted-plugin window.
- Tests use a small fixture plugin, **TestLimiter** (gain then hard clip,
  fixed reported latency), built as a real VST3 by the test build and never
  installed, so loading, state, latency and the search are tested against an
  actual plugin binary.

## Verification

- Unit tests for `TargetSearch` (rising, falling, stepped, unreachable,
  non-monotonic curves) and `CaptureBuffer`.
- Plugin tests against TestLimiter: load, refuse bad layout, latency
  reported, state round trip, missing-plugin round trip, v1 state loads,
  no-plugin output still bit-identical, full Auto run lands within 0.1 LU.
- v1's 70 tests keep passing.
- `auval` and `pluginval` (strictness 5; `pluginval` is in `~/.local/bin`).
- Manual check in Studio Pro 8 with a real limiter: load, Open, Auto on a
  song, confirm the next playback reads within about 0.2 LU of the
  prediction, save and reopen, bypass, latency compensated against a parallel
  track.

## Left to the builder

- Visual styling of the strip within the v1 theme.
- Whether a second Auto with a changed target reuses the kept recording
  (suggest: yes, offered as "Auto (reuse recording)" only if trivial;
  otherwise always record again).
- Chunk size and top-up cadence of `CaptureBuffer` within "30 minutes max, no
  allocation on the audio thread".
- Block size used for offline rendering (suggest 512).
- Whether the control is set on the private copy from the render thread or
  via the message thread, depending on what JUCE 9's hosted VST3 parameters
  guarantee — read the JUCE source before choosing.

## Measured on the intended limiters (2026-12-26)

Throwaway JUCE host, 8 s synthetic signal, 48 kHz. Master Plan 2 1.0.8 and
Limit Pro 2.6.49 both load in mono and stereo, copy their state to a second
instance, give identical results on repeated offline renders, and rise steadily
in loudness over the control's range. Latency 8176 and 390 samples. About 22 ms
and 10 ms of rendering per second of audio (Limit Pro oversampled: 47 ms).

## Known risks (accepted)

- A plugin that does not report knob grabs to its host cannot use "move the
  knob"; the list is the fallback.

- Some limiters behave differently offline than live, or are not
  deterministic. The prediction can then be off; the next real playback is
  the truth and the meter shows it.
- Plugins with licence dialogs or slow start-up block the DAW's UI briefly
  when loaded, as they do in any host.
- A hosted plugin that crashes takes the DAW with it, as any plugin does.
- State restore creates the hosted plugin on the message thread a moment
  after the host hands over the state; a host that renders immediately after
  loading could process a few blocks without it.
