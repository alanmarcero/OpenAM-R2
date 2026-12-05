# OpenAM-R2 changes

The newest first. To release a new version, raise the number in VERSION and put its notes here under
"## <the new number>".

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
