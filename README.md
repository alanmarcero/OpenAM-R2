# OpenAM-R2

Bi-timbral clean-room polysynth plugin modeled on the Prophet Rev2, pre-loaded with Alan Marcero's 128 Prophet '08 programs. No proprietary firmware or ROM files are required. It plays '08 dumps in a dedicated '08 mode and reads both Prophet '08 and Prophet Rev2 SysEx program dumps.

Unofficial clean-room project: unaffiliated with and not endorsed or supported by any hardware manufacturer.

![OpenAM-R2 front panel](docs/screenshots/preview.png)

[Download the latest release](https://github.com/alanmarcero/OpenAM-R2/releases/latest) | [Install with OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager/releases/latest) | [All plugins at alanmarcero.com/plugins](https://alanmarcero.com/plugins)

## Beta status

All plugins in this collection are in beta. The Windows build is the main release target for now; macOS and Linux builds may lag behind. Behavior and layout can change between releases as the engine improves.

## Features

- Two independent layers (A and B) playable in Single, Stack (`STACK A+B`), or Split (`SPLIT A|B`) mode.
- Per-layer voice engine: two oscillators with hardware-calibrated diode-folder triangle and integrator saw waveshapers, SHAPE MOD, and Pin-6 over-discharged hard SYNC, SUB OCTAVE, Gaussian NOISE, 4-voice SIMD-batched hardware-calibrated Zero-Delay Feedback (TPT) PA397 OTA low-pass filter (2-pole or 4-pole with `< 2.5 ms` self-oscillation startup, high-frequency `1..6 kHz` OTA GBW sub-Hopf `Q` boost, `2x/4x` substep-interpolated swept cutoff, low-IMD wide-headroom OTA stages, AUDIO MOD, high-Q OTA output-buffer harmonics, and 8-voice component tolerances), PA397 VCA fast-attack control-voltage thump, three envelopes with per-sample smooth asymptotic release tails below `-96 dB`, four LFOs, eight modulation slots with audio-rate modulation, onboard effect, clock, arpeggiator, gated sequencer, and poly sequencer.
- Selectable global polyphony of 8, 16, or 24 voices (12 per layer in Stack and Split modes), plus mono and polyphonic UNISON (1 to 24 voices, or CHORD) with direct front-panel `UNISON`, `POLY`, `ANALOG`, `VOICES`, `DETUNE`, and `SPREAD` controls, Rev2 KEY MODE, and CHORD memory.
- Front-panel `ANALOG` unison mode button (and **Extended Settings → Tuning & Voice → Unison Model**): left-click cycles **Analog 60%** (default for new instances), **Analog Full**, and **Classic** (recalled for legacy sessions without `unisonModel`); right-click configures Model, **Unison Body**, and **Unison Vintage**. Free-running unison starts with two voices (`±0.7071` equal-power stereo spread with centered low end), while CHORD memory and oscillator resets work independently.
- Dedicated '08 mode: programs loaded from Prophet '08 dumps follow the Prophet '08 manual for oscillator shapes, OSC SLOP scaling, glide, LFO rates, modulation destinations, and unison behavior.
- Two-page interface: FRONT replicates the Rev2 panel with OLED display, sequencer controls, and rotary encoders; EDIT spreads every parameter of Layer A or B across three tabbed views. Both pages sit above a Prophet Rev2 61-key onscreen keyboard (C1-C6) with full-height walnut end cheeks and matte-black knurled PITCH and MOD wheels.
- Right-click or Alt-click any control for Lock Param, CC Assignment, and Value submenus.

## Screenshots

Illuminated FRONT panel with active ARP, PLAY, 4 POLE, and CUTOFF display readout:

![OpenAM-R2 illuminated front panel](docs/screenshots/lit.png)

EDIT page, view 1 (Oscillators, Filter, Amplifier):

![OpenAM-R2 EDIT page Oscillators, Filter, and Amplifier](docs/screenshots/edit.png)

EDIT page, view 2 (LFOs, Modulation Matrix, Effect):

![OpenAM-R2 EDIT page LFOs, Modulation, and Effect](docs/screenshots/edit2.png)

EDIT page, view 3 (Gated Sequencer, Poly Sequencer, Arpeggiator, Global):

![OpenAM-R2 EDIT page Sequencers, Arpeggiator, and Global](docs/screenshots/edit3.png)

See [docs/SCREENSHOTS.md](docs/SCREENSHOTS.md) for deterministic snapshot generation instructions.

## Formats and installation

Install automatically with [OpenVST Manager](https://github.com/alanmarcero/alan-m-OpenVSTManager/releases/latest), or download an archive from [Releases](https://github.com/alanmarcero/OpenAM-R2/releases/latest) and copy the plugin bundle to your system folder:

| Platform | Formats | Standard plugin location |
|---|---|---|
| Windows | VST3, CLAP, Standalone | `C:\Program Files\Common Files\VST3\` and `C:\Program Files\Common Files\CLAP\` |
| macOS | VST3, AU, CLAP, Standalone | `~/Library/Audio/Plug-Ins/VST3/`, `~/Library/Audio/Plug-Ins/Components/`, and `~/Library/Audio/Plug-Ins/CLAP/` |
| Linux | VST3, LV2, CLAP, Standalone | `~/.vst3/`, `~/.lv2/`, and `~/.clap/` |

User `.oamr2`, `.syx`, and `.mid` programs load from `Documents/OpenAM-R2/Programs`.

## Programs and SysEx

- The embedded factory bank holds Alan Marcero's 128 Prophet '08 programs (`presets/Alan-M_Prophet_08_Patches_rev4.syx`), numbered 2-001 through 2-128 to match Bank 2 on the hardware unit.
- MIDI program change `n` selects factory program `n`. Bank select (CC 0 and CC 32) indexes banks of 128, with user programs starting at bank 1.
- User programs load from `Documents/OpenAM-R2/Programs` (falling back to the user application data folder if Documents is not writable). Supported formats are `.oamr2` plugin presets plus Prophet '08 and Rev2 `.syx` and `.mid` dumps. IMPORT copies files into that folder; importing a `.zip` creates a bank subfolder named after the archive.
- Incoming MIDI SysEx dumps save automatically as `Received <time>.syx` (program dumps arriving within 2 seconds of each other group into a single bank file). Edit buffer dumps and the first dump of a batch load immediately.
- WRITE saves an `.oamr2` preset. For programs originating from a Prophet '08 dump, WRITE also updates a hardware-compatible '08 dump and its slot in `08 SysEx/08 bank.syx`, reporting any Rev2-only settings that cannot fit in the '08 format.
- [docs/SYSEX.md](docs/SYSEX.md) documents both SysEx formats. `tests/sysex_tests` checks byte-exact round-trip decode and encode for all 128 embedded programs.

## MIDI

- Implements the Prophet Rev2 CC chart and NRPN table, plus right-click MIDI CC mapping saved per DAW project.
- CC 7 scales MASTER VOLUME, CC 121 resets controllers, CC 74 opens the filter, and polyphonic aftertouch routes per voice.

## Measured, documented, and estimated

[docs/ENGINE.md](docs/ENGINE.md) catalogs every engine value alongside its source and confidence level:

- Measured: values confirmed from factory banks, firmware images, and hardware captures (Basic Program defaults, filter key tracking, diode-folder triangle and saw integrator waveshapers, Pin-6 capacitive hard-sync sub-harmonics, low-IMD PA397 OTA headroom, 4-pole PA397 ladder sub-oscillation `Q` taper and `1..6 kHz` OTA GBW `Q` / Hopf shift, `< 2.5 ms` self-oscillation startup and OTA harmonics, VCA fast-attack CV thump, 8-voice component tolerances, 35-second oscillator thermal drift, analog output-stage coupling corners, ATTACK times, pitch and cutoff modulation depths, 64 Trip clock divide, and '08 OSC SLOP scaling; LFO AMOUNT runs at half the measured depth by design).
- Documented: parameter ranges, modulation routes, key modes, sequencers, and MIDI charts cited by page from the Prophet Rev2 and Prophet '08 manuals.
- Estimated: intermediate curves marked `estimate` in source (DECAY, RELEASE, glide, LFO rates between documented points, effects parameters, SHAPE MOD behavior on saw/triangle, 4-pole resonance taper, unison detune table, velocity/pressure summing, and gain staging).

## Building from source

Requires CMake 3.22+ and a C11/C++17 compiler. Formats default to VST3, CLAP and Standalone, plus AU on macOS and LV2 on Linux. JUCE 8.0.9 is fetched from GitHub unless `-DOPENAMR2_JUCE_DIR=/path/to/JUCE` is set.

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

Standalone DSP, MIDI, and SysEx unit tests (no JUCE required):

```bash
cmake -S tests -B build-tests -DCMAKE_BUILD_TYPE=Release
cmake --build build-tests
./build-tests/sysex_tests presets/Alan-M_Prophet_08_Patches_rev4.syx
./build-tests/engine_tests
./build-tests/midi_tests
```

Each test binary optionally accepts the hardware '08 and Rev2 factory bank `.syx` files as additional arguments (not bundled in this repository) and skips those extra checks when omitted.

Headless UI snapshot tool (`-DOPENAMR2_SNAPSHOT=ON`):

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release -DOPENAMR2_SNAPSHOT=ON
cmake --build build --config Release --target OpenAMR2Shot
./build/OpenAMR2Shot_artefacts/Release/OpenAMR2Shot panel.png 1
```

## Documentation

- [docs/ENGINE.md](docs/ENGINE.md): engine architecture, '08 vs Rev2 differences, and measurement status
- [docs/SYSEX.md](docs/SYSEX.md): Prophet '08 and Rev2 SysEx layouts
- [docs/SCREENSHOTS.md](docs/SCREENSHOTS.md): panel views and `OpenAMR2Shot` usage
- [CHANGES.md](CHANGES.md): version history

## License

Distributed under the **GNU Affero General Public License v3.0 (AGPL-3.0)** — see [LICENSE](LICENSE) and [THIRD_PARTY.md](THIRD_PARTY.md). Bundled UI fonts under `fonts/` are licensed under the SIL Open Font License 1.1 (`fonts/OFL-*.txt`).
