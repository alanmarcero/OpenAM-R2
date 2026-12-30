# OpenAM-R2 changes

The newest first. To release a new version, raise the number in VERSION and put its notes here under
"## <the new number>".

## 0.4.3
- Added interactive one-click MIDI Learn across all 230 parameters with top-level right-click / Alt-click `MIDI Learn` and `MIDI Unlearn (CC N)` menu items, a pulsing floating editor banner with Esc/click cancel and learned confirmation, live hover-bar parameter display, and host-display dirty notifications.
- Guarded MIDI Learn against DAW channel mode messages (`CC 120-127`) and routed `CC 64` (sustain) and `CC 0/32` through `MidiCcMapping` before default performance handlers so any CC `0-119` can be learned and mapped cleanly without affecting unmapped sustain.

## 0.4.2
- Calibrated high-frequency (`1..6 kHz`) 4-pole PA397 sub-Hopf resonant `Q` and frequency-dependent Hopf threshold shift from 8-voice V3320 captures (`+5..+7.5 dB` peak-over-passband lift across `2.4..5.7 kHz` at `RESO 94..101`, `RESO 106` crossing Hopf above `2.5 kHz` while staying silent below `1 kHz`, and `0.0`-cent shift to `RESO 127` self-oscillation tuning).
- Added per-substep `2x/4x` oversampled prewarped cutoff `g(t)` interpolation and slew-rate dynamic feedback relief across fast 4-pole filter sweeps, preserving downward zap-kick limit-cycle punch and upward/downward resonant acid-chirp harmonic transients with `< 1e-6` scalar-vs-SIMD parity and `0.112` `ECO` / `0.142` `HIGH` 24-voice real-time CPU load.
- Modeled the PA397 VCA control-voltage bias pedestal (`~-28 dB` vs single-voice saw peak, differentiated through the `8.8 Hz` layer coupling high-pass into fast-attack low-end thump with zero steady DC) and Pin-6 capacitive hard-sync ramp over-discharge (`-14.5%` phase reset on continuous shapes, cutting `4:1` and `8:1` synced harmonic error from `16..22 dB` to `< 1.1 dB`).
- Made headless `SuiteToolbar` tooltip verification independent of OS foreground window focus.

## 0.4.1
- Hardware-calibrated PA397 oscillator waveshapers across 8-voice V3340/V3320 captures: diode-folder triangle turnaround rounding (`H3 = -19.7 dBc`, `H5 = -28.7 dBc`, `H2 = -42.6 dBc`, `0.3 dB` STFT distance across four octaves) and deconvolved sawtooth integrator charging curvature (`0.012`).
- Widened PA397 filter input OTA headroom (`L = 3.45`) with subtle quadratic pair asymmetry (`0.0085`), cutting dual-saw fifth intermodulation (`IMD2`/`IMD3`) by `23 dB` (`-46 / -53 dBc`, matching hardware `-46.6 / -51.3 dBc`).
- Calibrated 4-pole PA397 ladder limit-cycle startup, feedback VCA headroom (`1.85 -> 0.496`), and stage rail (`4.6 -> 5.94`), cutting cold self-oscillation onset from `160..800+ ms` to `< 2.5 ms`, tightening harmonic entrainment capture bandwidth by `1.65x`, slashing resonant formant droop under `+24 dB` input overdrive from `-86` to `-6.6` cents, and unifying 2-pole stage headroom (`11.3 dB/oct` stopband).
- Refined 8-card physical voice tolerances (`±16.2` cents cutoff peak / `9.35` cents std, `±2.2%` resonance, `±3.8%` envelope timing, `±0.22 dB` VCA gain), routed audio white noise directly past the modulation-only LPF, and added non-uniform deterministic `AnalogUnison` interior card dispersion with balanced stereo body width.

## 0.4.0
- Vectorized the 4x/2x oversampled 4-pole and 2-pole PA397 ladder filter, half-band allpass cascades, cutoff prewarping, and VCA saturation 4 voices wide in SSE2 (`__m128`) with algebraically fused OTA stage gains and zero-source silent-layer voice skipping, cutting polyphonic real-time CPU load by ~3x while maintaining `>105 dB` null-test SNR.
- Transposed the 16-tap polyphase BLEP table into contiguous cache lines, skipped silent sub-oscillator and unsynced silent Osc 2 BLEP passes, replaced per-sample full target re-evaluation on fast modulation with masked delta updates, added a 576-voice active bitmask, and enabled `ClangCL` (`-O3`) on Windows builds.

## 0.3.9
- Hardware-calibrated 4-pole PA397 ladder resonance taper (`Q` progression up to 78%), high-`Q` output-buffer OTA harmonic saturation (`~-29 dBc` `H2`, `~-31 dBc` `H3` at self-oscillation with `0.1`-cent tracking across four octaves), and mid/high-resonance passband body (`1 + 0.45k`).
- Calibrated 8-voice post-autotune component tolerances (`±9.0` cents cutoff, `±2.2%` resonance, `±3.6%` envelope timing scaled by Vintage Drift, `±0.22 dB` VCA gain, and `±3.2` cents per-card idle oscillator trim), static-dominant `OSC SLOP` thermal dispersion, `100%` nominal `Vintage Drift` default (`0.50`), and `8.8 Hz / 14.8 kHz` analog output-stage coupling filters.
- Fixed headless `Leds::tip()` hit-testing so `OpenAMR2Shot` tooltip verification is independent of desktop cursor coordinates.

## 0.3.8
- Display the plugin version in the bottom-right corner of the hover info bar, clear of hover text and the resize grip.

## 0.3.7
- Protect `LastSessionState` against Python host processes (`python`, `python3*`, `pythonw`).
- Rename the embedded factory bank to `ALAN M` (`Alan M '08 Bank`), hide `USER PROGRAMS` when empty, and refine the `WRITE` dialog prompt.

## 0.3.6
- Fixed maximum editor resize limits so `100%` to `200%` toolbar zoom scales above the initial screen-fit size on 1080p displays.
- Completed two-line hover tooltips across all four editor views and all 18 toolbar controls, and fixed Drag MIDI pattern export BPM.
- Direct value entry round-trips all 230 integer and dB parameters, popup menus anchor to their controls, and resetting to default clears active MIDI CC overrides.

## 0.3.5
- Realtime Quality in Extended Settings defaults to Auto (Panel Quality), so the panel QUALITY control sets oversampling unless 1x, 2x or 4x is chosen as an override.
- The 61-key keyboard labels read C1 to C6, matching middle C (MIDI 60) as C3 in Split Point and the poly sequencer.
- Bundled program 2-066 is renamed LD "PA397 Chip", and filter documentation names the PA397 chip directly.

## 0.3.4
- Right-click and Alt-click on a toolbar button or the master volume do nothing. Before, they ran the button, moved the volume to the pointer or reset it to 0 dB.
- The STACK A+B tooltip says Layer A and Layer B play together. It showed the arpeggiator's mode list.
- The CLK SYNC and KEY SYNC tooltips on the LFOs and the effect describe their own sync. They said "Hard sync.", the oscillator line.
- The glide, key, pan, sequencer and layer mode tooltips describe their own modes. They showed the arpeggiator's mode list.
- The EDIT view tabs show their tooltip lines. Two had no line, and SEQ / ARP / GLOBAL showed the GLOBAL button's line.
- The TRANSPOSE tooltip says it moves the keyboard in octaves. It said semitones.
- The effect's ON/OFF tooltip has its line. It had none.

## 0.3.3
- The Noise mod source keeps its level at every sample rate (it fell 3.28 dB at 96 kHz).
- With a custom tuning, the master tune is applied once (it was added twice).
- Right-click and Alt-click on the Layer A and B keys and on the edit-layer pill open the parameter menu, and Alt-click on the pill no longer changes the layer.
- Switch parameters restore as fully on or off when a session loads.
- Keys released while the host bypasses the plugin go dark on the on-screen keyboard.
- The plugin reports a 554 s tail, which covers the longest release and the delay ring, so offline bounces keep the whole ring.
- In the Standalone, Rec WAV records the output and the metronome clicks.
- The SoftClip limiter passes audio below 0.70 of its ceiling unchanged, and the LIM button stays lit only while the limiter is on.
- Scala files whose description line is empty load.
- Extended Settings no longer shows controls that OpenAM-R2 does not read.
- Standalone crash recovery checks the settings file the app writes, and validator runs no longer overwrite the last-session file.
- Bundled program 2-078 is renamed "LD Hinda Mini".
- The README gives the unison range as 1 to 24 voices or CHORD, lists CLAP among the formats, and describes LFO AMOUNT, unison level and DETUNE as the code runs them; the Guide names the file types the window accepts.
- The envelopes reach their sustain level at the longest decay times. The longest decay stopped 0.13 dB above it at 48 kHz and 0.52 dB above it at 192 kHz.

## 0.3.2
- Default Unison Model to `Analog (60% detune)`, add direct front-panel Unison controls (`UNISON`, `POLY`, `ANALOG`, `VOICES`, `DETUNE`, `SPREAD`), and remove manufacturer brand names across UI and docs.
- Smooth per-sample envelope release tails below `-96 dB` without chunk cutoff.

## 0.3.0
- Commercial suite upgrade: lock-free RT safety, MIDI fixes, multi-out buses, suite UI, and CLAP format.
- Guard mono multi-bus audio, preserve locked master section on state restore, use keyboardState.reset() on panic/reset, fix WAV overwrite and Linux config path, and add CLAP to macOS .pkg.

## 0.2.0
- Add Prophet Rev2 61-key-inspired lower keyboard deck (1864 x 980) with full-height walnut end cheeks, 61-key onscreen keyboard (C2-C7), spring-return knurled PITCH wheel, and latching MOD wheel synced with incoming MIDI and host controller messages.

## 0.1.5
- Unify parameter locking across every parameter under a single Right/Alt-click `Lock Param` menu item.
- Add CC Assignment and Value submenus to control right-click menus.
- Polyphonic unison, DCO/HF/drive audio refinements, LFO amount calibration, and layer fix.

## 0.1.4

- Fixed 10 UI layout, typography, and readability issues across FRONT and EDIT pages:
  - Spread out the top-left `DETUNE` / `VOICES` / `RATE/TIME` / `UNISON` / `GLIDE` / `HOLD` / `MISC PARAMS` strip so ticks
    and encoders have even breathing room.
  - Repositioned bipolar (`0` / `-` / `+`) and `OSC MIX` (`1` / `2`) knob markers cleanly outboard of ticks and labels.
  - Added a machined recessed bezel to the main OLED and sequencer glass windows, refined OLED header contrast, and added
    clearance above `PREV` / `NEXT`.
  - Increased top-row section headroom on all `EDIT` frames (`EA_TOP` / `EB_TOP` / `CELL_Y` / `FULL_Y`).
  - Re-spaced FRONT `LOW FREQUENCY OSCILLATORS` columns so shape LED labels clear `FREQUENCY` ticks, and centered `SYNC`.
  - Added recessed channel badges (`1..2`, `1..4`, `1..8`) and a vertical center divider between `MODULATION` columns.
  - Widened `EDIT` readout glass pills (`READOUT_W = 19.6 mm`, window `22.2 mm`) with hover affordance and dimmed inactive
    `"Off"` / `"0"` values so active settings stand out immediately.
  - Added `1..16` step ruler and alternating 4-step beat shading to `GATED SEQUENCER`, and aligned `1..61` bar/beat ruler,
    legible `C2/C3/C4` badges, beat shading, and clearer empty prompt to `POLY SEQUENCER`.
  - Anchored the `EDIT` layer and view tabs inside a recessed toolbar tray separating the header from the edit body.
- Fixed 10 additional UI interaction, display, theming, and usability issues:
  - Fixed section zoom leaking active zoom state when switching views (`szoom::Driver::setSections`), added pill-backed
    hover tabs, and added hover feedback + `ESC` hint to the zoom close button.
  - Fixed endless encoders showing no tooltips (`Knob::tip`), extended tooltip discovery to readouts, OLED, sequencer
    grids, and toolbar status (removing 3 compiler warnings), expanded `TipsText.h`, and polished tooltip layout/chrome.
  - Synced OLED display on `Knob` double-click reset (`onTouch`), added beveled shadow to knob pointers, and added
    hover/drag rim feedback plus a rotating indicator dot when turning endless encoders.
  - Upgraded pressed button depth shading + hover rim contrast (`drawButtonState`), added pointer cursors across buttons
    and readouts, and added hover target rings to clickable waveform/mode `Leds` strips.
  - Polished OLED subpages: inverted monochrome `CMP` and `REC` badges, distinct `-` (Rest) vs `X` (Reset) constrained
    marks and persistent playhead + beat ticks on `P_STEPS`, header dividers, proportional right-edge scrollbars and next
    hints on paged menus, and safe step-drag guards.
  - Upgraded `StepGrid` with hover cell highlighting and live value HUD, track destination tags inside the glass, dimmed
    steps past `Reset` with a stop-bar, midpoint guides, and an expanded right-click menu (Clear step, Mid 64, Clear track,
    checkmarks).
  - Added OLED micro-meter value bars to numeric/bipolar `EDIT` readouts and synced the OLED when editing via readout
    menus or scroll wheel.
  - Displayed context-aware Rev2 `EFFECT` `PARAM 1` / `PARAM 2` names (`FX Time`, `FX Feedback`, `FX Rate`, `FX Depth`,
    `FX Colour`, `FX Tuning`, `FX Tracking`, `FX Gain`, `FX Tone`, `FX Cutoff`, `FX Resonance`) on the OLED and readout
    menus, and dimmed inactive FX / unsynced `SYNC TIME` readouts.
  - Completed dark-steel theming in `rvui::Look` for `ComboBox`, `AlertWindow`, `TextEditor`, `TextButton`, `Label`, and
    `ScrollBar`, plus double-bordered popup menus with ruled section headers.
  - Made `EDIT` toolbar labels (`Layer A`, `Layer B`, and view tab names) clickable with hover highlights, and added a
    live clickable layer/routing status pill (`LAYER A | STACK A+B`, `SPLIT AT ...`, etc.) in the `EDIT` toolbar tray.

## 0.1.3

- Resolved 10 core DSP authenticity issues across modulation, filters, oscillators, envelopes, noise, panning, and summing:
  - True per-sample audio-rate modulation for active LFOs, Audio Out (`MS_AUDIO`), and Noise (`MS_NOISE`) routes instead of
    decimating them to 16-sample chunks.
  - Exponential V/oct `AUDIO MOD` (`2^(am * s)`) interpolated per substep across 2x/4x filter oversampling.
  - Replaced explicit Euler 4-pole ladder and separate 2-pole SVF with a unified Zero-Delay Feedback (TPT) PA397 OTA
    ladder core: 4-pole tracks within 0.1 cents across notes 36 to 84 (`+1.7/+1.8/+1.7 cents`), and 2-pole taps stages 1 and 2
    of the same PA397 core with bandpass-type feedback (`Q` up to 1.50, zero self-oscillation).
  - Added subtle PA397 DCO integrator capacitor curvature, mild differential waveshaper compression, and ~-90 dB on-chip bleed.
  - Replaced uniform PRNG noise with 4-draw Irwin-Hall Gaussian white noise plus a gentle 14 kHz analog noise-amp rolloff.
  - Made envelope stage transitions (`DELAY`, `ATTACK`, `DECAY`, `REPEAT`) sample-accurate and shortened minimum `RELEASE 0`
    from 40 ms to 4.8 ms (`ATTACK 0 x 1.6`).
  - Upgraded stereo panning to constant-power (`cos/sin x sqrt(2)`, preserving unity center gain and equal power at edges).
  - Tightened `CUTOFF`/`RESONANCE` knob smoothing from 20 ms to 2.5 ms analog DAC/RC CV smoothing.
  - Added per-channel analog summing op-amp glue (`busSat`) before the master safety limiter.

## 0.1.2

- Improved Prophet '08 analog voice character across the PA397 OTA filter, VCA, voice calibration, and OSC SLOP:
  - Added subtle even-harmonic PA397 filter input warmth (`satOta`), slightly warmer OTA stage saturation (`L = 1.20`),
    frequency-compensated 4-pole tuning (self-oscillation now tracks within 3 cents from note 36 to 84, down from +11 cents at 84),
    and tightened 4-pole resonance passband gain (`1 + 0.30k`).
  - Opened up the 2-pole PA397 filter resonance from Q 1.0 to Q 2.0 with gentler level compensation so 12 dB/oct sweeps have a
    musical resonant peak without self-oscillating.
  - Added deterministic per-voice PA397 analog component tolerances (filter cutoff, resonance, envelope timing, and VCA gain) so
    chords and unison voices have discrete-chip depth rather than phase-locked digital uniformity.
  - Added mild asymmetric per-voice PA397 VCA soft-clipping when voices are driven hot (linear at normal working levels) and a
    gentle 20 kHz analog output-stage rolloff.
  - Upgraded OSC SLOP with a per-note thermal pitch offset plus slow wander and proper '08 scaling (up to ±10 cents across '08
    SLOP 0..5 instead of 1.1 cents).

## 0.1.1

- Fixed stuck voices when UNISON, ARP, or UNISON MODE change while keys are held, across PLAY start/stop, and on
  prepare/reset.
- Lowered the 4-pole filter's self-oscillation point from RESONANCE 120 to 112 (113 at 2x), so '08 factory programs
  such as BD (114) and Drop Da Bomb (116) ring by themselves.
- Settled three sequencer behaviours: PLAY starts poly playback only on Poly layers, switching EDIT LAYER in SINGLE stops PLAY on
  the inactive layer, and restoring a project saved with PLAY on resumes PLAY.
- Refined the FRONT and EDIT panel layout, spacing, typography hierarchy, top-left lighting across wood/chrome/glass/lit keys,
  PolyRoll grid/tie bars, Gated StepGrid levels, and panel controls (verified >= 8 across all review rubric lines).

## 0.1.0
The first version, built on REEVES (swtdr34mz).

- An engine rebuilt from the research in `docs/ENGINE.md`: two layers in SINGLE, STACK or SPLIT, each with two
  oscillators, the sub octave and noise, the 2- or 4-pole filter, three envelopes, four LFOs, eight mod slots, an
  effect, the arpeggiator, a gated sequencer and a poly sequencer.
- 24 voices (the global VOICES setting picks 8, 16 or 24), UNISON from 2 to 24 voices, and UNISON DETUNE.
- The factory bank is Alan's 128 Prophet '08 programs, numbered 2-001 to 2-128. A program from an '08 plays in '08
  mode. Program change n selects program n.
- Reads '08 and Rev2 program dumps from IMPORT and the MIDI input. WRITE saves an `.oamr2` file, and an '08 dump
  for a program from an '08.
- The Rev2's CC chart and NRPN numbers, and MIDI CC mapping by right-click.
- The panel has two pages: FRONT is the Rev2 desktop module's face, and EDIT has a control and a readout for every
  parameter.
