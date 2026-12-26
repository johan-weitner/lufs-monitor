# LUFS Monitor

A loudness plugin for the mix bus (VST3 and AU, macOS). Set a target integrated
loudness, play the song, and the arc meter shows how far the mix is from the
target: green within ±1 LU, yellow in between, red from ±4 LU.

It can also get you there. Load your limiter inside LUFS Monitor, press Auto,
play the song once, and it finds the limiter setting that puts the song on
target. Without a limiter loaded, the audio passes through untouched.

## Auto

1. **Load plugin** and pick your limiter. It now runs inside LUFS Monitor, so
   remove it from the channel's own insert slots. **Open** shows its window; set
   the ceiling and everything else there as usual.
2. Choose the control that makes the song louder. Master Plan 2 (`Loud`) and
   Limit Pro (`Gain`) are recognised and chosen for you. For other plugins,
   move the knob in the plugin's window, or pick it from the list. The list
   shows the plugin's internal names, which can differ from the knob labels.
3. Optionally narrow the search range.
4. Press **Auto**, play the song from start to end, and stop. LUFS Monitor
   records the pass, tries settings on a private copy of the plugin in the
   background, and sets the best one within a few seconds.

Good to know:

- The result is one fixed setting, not automation.
- Only VST3 plugins can be loaded. The DAW's built-in effects cannot.
- If Auto says the control does not change the loudness or makes the song
  quieter, a switch in the limiter is usually in the way: Gain Match in Limit
  Pro, Legacy in Master Plan 2.
- The plugin, its settings, the control and the range are saved with the
  project. If the plugin is missing when the project opens, its settings are
  kept.

## How it measures

- Integrated loudness per ITU-R BS.1770-4 / EBU R128 (K-weighting, 400 ms
  blocks, −70 LUFS absolute gate, −10 LU relative gate).
- Measures only while the host is playing. Stop pauses; playing again from
  where you stopped continues the same measurement. Starting from anywhere
  else, a loop restart, or the Reset button starts a fresh one.
- The readout shows `--.-` until there is about half a second of audio above
  the gate.

With a limiter loaded, all readings are taken after it.

## Build

Needs CMake 3.22+, Ninja and the Xcode command line tools. JUCE 9.0.7 and
Catch2 are fetched automatically.

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
```

```bash
cmake --build build
```

```bash
ctest --test-dir build --output-on-failure
```

Building installs the plugin to `~/Library/Audio/Plug-Ins/VST3/LUFS Monitor.vst3`
and `~/Library/Audio/Plug-Ins/Components/LUFS Monitor.component`. Rescan
plugins in your DAW afterwards.

To render the editor to PNG files for a visual check, set `LUFS_SNAPSHOT_DIR`
to an existing folder when running the tests.

The tests build a small VST3, TestLimiter, to test hosting against a real
plugin. It stays in the build folder and is never installed. To run the whole
Auto flow on one of your own limiters:

```bash
LUFS_REAL_LIMITER="/Library/Audio/Plug-Ins/VST3/Limit Pro.vst3" build/tests/lufs_plugin_tests "[real]"
```

## Layout

- `src/core` — loudness meter, transport rules, colour function, history,
  recording and target search. No JUCE dependency, so it can also run offline.
- `src/plugin` — JUCE processor and editor, plugin hosting, Auto.
- `tests` — Catch2 tests, including the EBU Tech 3341 integrated-loudness cases.
- `docs/superpowers` — design and build plan.

## Licence note

JUCE is dual-licensed (AGPLv3 or the commercial JUCE licence). This project
uses it under AGPLv3, which covers personal use and open-source distribution.
Distributing a closed-source build requires a JUCE commercial licence.

## License

Copyright (C) 2026 Johan Weitner

LUFS Monitor is free software under the [GNU Affero General Public License,
version 3](LICENSE). It comes with no warranty. It is built with
[JUCE](https://juce.com), used here under the same license.
