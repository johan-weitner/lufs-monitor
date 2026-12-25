# LUFS Monitor

A meter-only plugin for the mix bus (VST3 and AU, macOS). Set a target
integrated loudness, play the song, and the arc meter shows how far the mix is
from the target: green within ±1 LU, yellow in between, red from ±4 LU.

The audio passes through untouched.

## How it measures

- Integrated loudness per ITU-R BS.1770-4 / EBU R128 (K-weighting, 400 ms
  blocks, −70 LUFS absolute gate, −10 LU relative gate).
- Measures only while the host is playing. Stop pauses; playing again from
  where you stopped continues the same measurement. Starting from anywhere
  else, a loop restart, or the Reset button starts a fresh one.
- The readout shows `--.-` until there is about half a second of audio above
  the gate.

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

## Layout

- `src/core` — loudness meter, transport rules, colour function, history. No
  JUCE dependency, so it can also run offline.
- `src/plugin` — JUCE processor and editor.
- `tests` — Catch2 tests, including the EBU Tech 3341 integrated-loudness cases.
- `docs/superpowers` — design and build plan.

## Licence note

JUCE is dual-licensed (AGPLv3 or the commercial JUCE licence). This project
uses it under AGPLv3, which covers personal use and open-source distribution.
Distributing a closed-source build requires a JUCE commercial licence.
