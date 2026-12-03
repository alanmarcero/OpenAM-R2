# To do

Work paused on 2026-12-03 with these items open. None of them blocks the 0.1.0 release.

## The panel

Two independent reviewers scored the panel at the end of round 6, against a bar of 8 on every line:

| Line | Review A | Review B |
|---|---|---|
| Recognition | 8 | 8 |
| Materials and light | 6 | 6 |
| Composition | 5 | 6 |
| Typography | 5 | 6 |
| State | 7 | 7 |
| Craft | 6 | 6 |
| Cohesion | 6 | 7 |

Round 7 started on their findings and fixed the code ones: the polls compare values before they format text, a
resize drag stretches the last picture and redraws once, the knob textures take their seed from the knob's place on
the face, and every colour comes from one palette.
It also fixed the display's text: a long line fits by size steps and short forms instead of a squeeze, the snapshot
fails on any line it has to cut, and the text column is centred on the glass.

Still open, worst first:

1. EDIT's spacing. Frame titles sit 0.4 to 1.3 mm from the print under them (about 3 mm reads well), labels sit
   under 1 mm from the ticks above and the readout below, and frames with two rows of controls space them unevenly.
   Pick one rule for the bipolar "0": drop it on EDIT, or scale it with the knob.
2. FRONT's DETUNE and VOICES read as part of MODULATION. Make them 0.8-size encoders grouped with UNISON, and give
   DETUNE the same control type on FRONT and EDIT.
3. The type hierarchy. LED, small and jack print stand as tall as the control labels and run 15 to 30% wider than
   the face's, which crowds neighbours (Random sits 2.1 mm from FREQUENCY; the face has 4.9). Restore two tiers and
   keep every legend legible in the 0.75 window.
4. EDIT's grid: one column pitch per view, no empty band inside a frame, AMP and AUX in FRONT's order.
5. The poly roll: a step grid, a line per octave, a tie drawn as one bar with its note. The gated grid shows its
   levels as bars.
6. One light from the top left: the left cheek lit like the right one, the chrome ring bright on its lower right, a
   larger and warmer core in lit keys with a smooth glow, and a lip and sheen on the display and readout glass.
7. PREV and NEXT: their labels on the VALUE and BANK line.
8. Smaller items: the idle display shows "OpenAM-R2" as a parameter (show the last parameter, as the Rev2 does); the
   Split A|B bar touches its letters; view 3 has two VOICES (name the global one POLYPHONY); LFO SHAPE and SYNC
   labels sit 1.3 mm low; the page tabs sit off centre under the wordmark; the resize grip draws over the wood.

Then a new review by reviewers who see the code and the renders but not the builder's notes, until every line
scores 8 or more.

## Sequencer behaviours to settle

- PLAY on a layer with the gated sequencer also marks the poly sequencer as playing.
- A switch of EDIT LAYER in SINGLE while PLAY runs leaves PLAY on the old layer.
- A project saved with PLAY on restores with PLAY off.

## The filter's resonance

The 4-pole sings by itself only from RESONANCE 120, an estimate from REEVES with no source (`Engine.cpp:reso4`).
The '08 factory bank shows that the hardware sings lower. Drop Da Bomb (both oscillators off, RESONANCE 116) is
silent, and BD (a filter kick at 114) is barely audible. 23 '08 factory and 7 Rev2 factory programs set the 4-pole
from 100 to 119, so they ring less than on the hardware. Alan's bank has none. Move the singing point to 114 or
lower, and measure it on a Rev2 when one is available.

## Measurements

The last table of `docs/ENGINE.md` names the measurement on a Rev2 that would settle each main estimate.

## Release

Push main to github.com/alanmarcero/OpenAM-R2, then push the tag v0.1.0. The tag's build makes the release.
