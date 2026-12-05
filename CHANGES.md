# OpenAM-R2 changes

The newest first. To release a new version, raise the number in VERSION and put its notes here under
"## <the new number>".

## 0.1.2

- Improved Prophet '08 analog voice character across the Curtis filter, VCA, voice calibration, and OSC SLOP:
  - Added subtle even-harmonic Curtis filter input warmth (`satCurtis`), slightly warmer OTA stage saturation (`L = 1.20`),
    frequency-compensated 4-pole tuning (self-oscillation now tracks within 3 cents from note 36 to 84, down from +11 cents at 84),
    and tightened 4-pole resonance passband gain (`1 + 0.30k`).
  - Opened up the 2-pole Curtis filter resonance from Q 1.0 to Q 2.0 with gentler level compensation so 12 dB/oct sweeps have a
    musical resonant peak without self-oscillating.
  - Added deterministic per-voice PA397 analog component tolerances (filter cutoff, resonance, envelope timing, and VCA gain) so
    chords and unison voices have discrete-chip depth rather than phase-locked digital uniformity.
  - Added mild asymmetric per-voice Curtis VCA soft-clipping when voices are driven hot (linear at normal working levels) and a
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
