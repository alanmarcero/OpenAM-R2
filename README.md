# OpenAM-R2

A bi-timbral polysynth in the spirit of the Prophet Rev2. It comes with Alan's 128 Prophet '08 programs, which play
in an '08 mode, and it reads the '08's and the Rev2's SysEx program dumps.

Unofficial: not made, endorsed or supported by Sequential. Built on
[REEVES](https://github.com/swtdr34mz-afk/REEVES) by swtdr34mz (its engine, Rev2 SysEx reader and build pipeline).

![OpenAM-R2 editor](docs/screenshots/preview.png)

[Download the latest release](https://github.com/alanmarcero/OpenAM-R2-releases/releases/latest) · [Install with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager-releases/releases/latest)

## Beta

All of these plugins are in beta. The macOS and Linux builds may not always be up to date, so the Windows build is the main release target for now. A plugin can change dramatically from one release to the next, but the goal is for each one to keep getting better.

[The lit FRONT page, the EDIT page's three views, and how to make the pictures.](docs/SCREENSHOTS.md)

## Features

- Two layers, A and B, played one at a time, stacked (STACK A+B) or split at a key (SPLIT A|B). Each layer has two
  oscillators with SHAPE MOD and SYNC, SUB OCTAVE and NOISE, the low-pass filter with 2 or 4 poles and AUDIO MOD,
  three envelopes, four LFOs, eight mod slots, an effect, a clock with the arpeggiator, a gated sequencer and a
  poly sequencer.
- 24 voices, 12 a layer in STACK and SPLIT; the global POLYPHONY setting (parameter `voices`) picks 8, 16 or 24.
  UNISON stacks 2 to 24 voices (at most the layer's share) with the Rev2's KEY MODE and CHORD, and UNISON DETUNE
  spreads them. Their VOICES and DETUNE encoders sit by the UNISON key.
- '08 mode: a program from an '08 dump plays with the '08's oscillator shapes, glide, LFO rates, modulation
  destinations and unison, as the '08 manual gives them. `docs/ENGINE.md` lists each difference and how sure it is.
- The panel has two pages. FRONT is the Rev2 desktop module's face, with the sequencer section, the display with
  PARAMETER and VALUE, PROGRAM and BANK, and PREV and NEXT. EDIT gives every parameter of either layer its own
  control and readout, in three views.
- PREV and NEXT step through the programs; they wrap round and repeat while held. On the program page, a click on
  the display lists every program, and the mouse wheel over it steps through them.

## Programs and SysEx

- The factory bank is Alan's 128 '08 programs (`presets/Alan-M_Prophet_08_Patches_rev4.syx`), numbered 2-001 to
  2-128, since the dumps come from the '08's Bank 2. An '08 program plays in '08 mode, where the engine follows the
  '08's manual wherever it differs from the Rev2.
- MIDI program change n selects program n of the factory bank. Bank select (CC 0 and 32) counts in banks of 128,
  and the user programs follow the factory bank from bank 1.
- The user programs are the files in `Documents/OpenAM-R2/Programs` (or in the user's application data folder, if
  the plugin cannot write to Documents): the plugin's own `.oamr2` program files, and '08 and Rev2 program dumps
  (`.syx` and `.mid`). IMPORT copies these files into the folder. A zip's files go into a folder named after the
  zip, and the list shows that folder as a bank after the loose files.
- A SysEx dump on the plugin's MIDI input is saved in the folder as `Received <time>.syx`. Program dumps less than
  2 s apart share one file, as a bank. An edit buffer dump, or the first dump of a run, plays at once. A dump that
  a DAW track sends again is saved again on each playback.
- WRITE saves the sound as an `.oamr2` file. A program that came from an '08 also gets its '08 dump and its slot
  in `08 SysEx/08 bank.syx`, which starts as the factory bank. After the save, a message lists what the '08 dump
  cannot hold.
- `docs/SYSEX.md` describes both dump formats. `tests/sysex_tests` checks that all 128 programs decode and encode
  again byte for byte.

## MIDI

- The Rev2's CC chart and NRPN numbers, and MIDI CC mapping by right-click as in REEVES. A mapping takes its CC
  away from the chart and is saved with the project.
- CC 7 is a MIDI volume that scales MASTER VOLUME, and CC 121 resets the controllers.
- Poly pressure reaches the voices that its key plays, and CC 74 opens the filter.

## Measured, documented, estimated

`docs/ENGINE.md` lists each value of the engine with its source, how sure it is, and the code that holds it.

- Measured: what the factory banks, the firmware images and users' published measurements show. This covers the
  Basic Program's values, the filter's key tracking (the Filter Test program in both factory banks), the ATTACK
  times, the modulation depths on pitch and cutoff, the 64 Trip clock divide, and the '08's OSC SLOP scale
  (Sequential's own '08 imports).
- Documented: the ranges, choices, routes, key modes, sequencers and MIDI chart, from the Rev2 guide and the '08
  manual. ENGINE.md cites each by page.
- Estimated: the rest, and each line marked `estimate` in the code. The main groups are the curves between the
  documented ends (DECAY, RELEASE, glide, the LFO rates between the manuals' points, the effects' parameters), what
  SHAPE MOD does to the saw and the triangle, the 4-pole's resonance curve, the unison detune table, the velocity and
  pressure sums, the gain staging, and '08 mode's noise level and unison stacks.

The last table of ENGINE.md names the measurement on a Rev2 that would settle each main estimate.

## Building

```
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```
JUCE 8.0.9 comes from GitHub (or `-DOPENAMR2_JUCE_DIR=/path/to/JUCE`).

- The tests, without JUCE:
  ```
  cmake -S tests -B build-tests -DCMAKE_BUILD_TYPE=Release && cmake --build build-tests
  build-tests/sysex_tests presets/Alan-M_Prophet_08_Patches_rev4.syx
  build-tests/engine_tests
  build-tests/midi_tests
  ```
  Each also takes the '08 and Rev2 factory banks from Sequential's support pages as two more arguments, and skips
  their checks without them. They are not in the repository.
- The host checks and the panel as a picture: `-DOPENAMR2_SNAPSHOT=ON`, then
  `build/OpenAMR2Shot_artefacts/Release/OpenAMR2Shot panel.png 1` (`docs/SCREENSHOTS.md` has the other views).

## Licence

MPL-2.0 (LICENSE), as REEVES. Font: Saira, SIL Open Font License (fonts/).
