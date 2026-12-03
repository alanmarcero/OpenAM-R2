# The engine

This is what the engine in `dsp/` does, block by block, and where each value comes from. The engine began as REEVES's.
`tests/engine_tests.cpp` checks each fact here that a test can check, and the code marks each estimate.

## Tiers

| Tier | Meaning |
|---|---|
| measured | taken from a real Rev2's recordings, firmware or factory bank, or from this engine where a row says so |
| documented | a Sequential manual states it |
| one report | one user's report, with no second source |
| estimate | no source fixes the value; it fits what the sources say |
| design | a choice with nothing on the hardware to match |

## Sources

| Name | What it is |
|---|---|
| Rev2 guide | Prophet Rev2 User's Guide 1.2.4, and its German edition |
| '08 manual | Prophet '08 Operation Manual 1.3 |
| REEVES | the synth this one began from, by swtdr34mz. Its measured values come from users' recordings of a Rev2: Dafonk's for the envelopes, LFOs and effects |
| creativespiral | a forum user's measurements of the Rev2's amplifier attack, also on presetpatch.com |
| presetpatch | presetpatch.com's Rev2 appendix: tables of modulation depth (method not stated) |
| Edisyn | Edisyn's Rev2 and '08 editors |
| firmware | the Rev2 OS 1.2.5 and '08 voice OS 1.5 images |

## Voices and layers

| What | Value | Source | Tier |
|---|---|---|---|
| Voices | 24; VOICES picks 8, 16 or 24 | an extension: the Rev2 has 16 | design |
| Layers | SINGLE gives every voice to layer A; STACK and SPLIT give half to each | Rev2 guide | documented |
| Stealing | a taken voice fades out over 4.5 ms, then plays the new note | REEVES | design |

## Gain staging

The levels come first, so that 24 voices fit under 0 dBFS at the default volume.

| What | Value | Source | Tier |
|---|---|---|---|
| A voice | 0.13: 24 voices of the basic program peak at 0.69, UNISON 24 at 0.76 | this project | design |
| MASTER VOLUME | a gain of 2v²: 0.7 (the default) is -0.2 dB, 1 is +6 dB | this project | design |
| The safety | a soft limit after MASTER VOLUME, from 0.8 (-1.9 dB) to 0.98 (-0.2 dB): no setting reaches 0 dBFS | REEVES; the ceiling from this project | design |
| DC | an 8 Hz high-pass on each layer, before its effect | REEVES | design |
| UNISON | each voice keeps its level, with no 1/√N | no source finds such a correction on the hardware | estimate |

Tests hold 24 voices and UNISON 24 under the safety, and two saws or a stack in phase under 0 dBFS.

## Oscillators

| What | Value | Source | Tier |
|---|---|---|---|
| Shapes | off, saw, saw/tri, triangle, pulse | Rev2 guide | documented |
| Band limit | each edge from PROPHET 67's band-limited step tables | REEVES | design |
| SHAPE MOD | changes every shape; 0 is the plain wave | REEVES | measured |
| FREQ | 24 plays the key's pitch, a semitone a step | the Rev2 basic program and both factory banks | estimate |
| KEY off | the oscillator plays the MIDI note equal to FREQ | the Rev2 guide gives no pitch | estimate |
| Sub | a square an octave under oscillator 1; at 100, 5.5 dB under the saw's fundamental | REEVES | measured |
| Noise | white noise | REEVES | design |
| OSC SLOP | a slow random drift, separate for each oscillator | Dave Smith, in Sound On Sound's '08 review | documented |
| OSC SLOP depth | up to ±14 cents at 127 | REEVES | estimate |
| Glide time | 0.5 ms at 0 to 10 s at 127, exponential | REEVES | estimate |
| Phase | a silent voice starts its oscillators at a random phase, as free-running ones do | this project | design |

## Filter

| What | Value | Source | Tier |
|---|---|---|---|
| 4-pole | four saturating OTA stages, after the Curtis low-pass the Rev2 uses | Rev2 guide (Curtis); REEVES (the model) | documented; design |
| 2-pole | a state-variable low-pass, its band saturating | REEVES | design |
| CUTOFF | 0 to 164, a semitone a step | '08 manual | documented |
| The filter's note | CUTOFF - 24 + key x KEY AMOUNT / 64, less 0.43 | Sequential's Filter Test program | estimate |
| The 0.43 | this model sings 0.43 semitone sharp of its cutoff | this engine | measured |
| KEY AMOUNT | 64 tracks the keyboard a semitone a key | Rev2 guide, '08 manual | documented |
| RESONANCE, 4-pole | Q 0.6 at 20 %, 1.4 at 40 %, 2.75 at 50 %, up to 25; it sings on its own only near the top | REEVES | measured |
| RESONANCE, 2-pole | Q 0.707 to 1.0 | REEVES | measured |
| ENV AMOUNT | 0.96 semitone a step: 127 opens the filter 121.9 semitones | REEVES | measured |
| Hiss | a little noise in each voice starts self-oscillation | REEVES | design |
| Oversampling | QUALITY HIGH 4x, ECO 2x; each halved from 88.2 kHz up | REEVES | design |
| Knobs | eased over about 20 ms | REEVES | design |

Filter Test (cutoff 24, key amount 64, resonance 127) is in both factory banks. With the filter's note as above, it
sings within 2 cents of the key from note 36 to 72, and within 11 cents at 84. REEVES read CUTOFF as a note at key
amount 0 and tracked keys around middle C, with no source.

## Amplifier and pan

| What | Value | Source | Tier |
|---|---|---|---|
| VCA amount | AMP ENV AMOUNT + modulation + VELOCITY x velocity, from 0 to 127 | Rev2 guide (velocity adds; the total stops at the top) | documented; the sum an estimate |
| VCA amount 0 | velocity alone opens the amplifier | 25 Rev2 factory layers sound only this way | measured |
| PAN SPREAD | the voices alternate sides, each at its own distance | REEVES | design |

## Envelopes

The filter, amplifier and ENV 3 envelopes share one model.

| What | Value | Source | Tier |
|---|---|---|---|
| ATTACK | the time to full level: 3 ms at 0, 605 ms at 63, 24.7 s at 127 (17 points) | creativespiral | measured |
| Attack curve | a capacitor's charge, aimed past full so it arrives on time | REEVES (Dafonk) | measured |
| DECAY | the ATTACK table, as the time to -40 dB | this project | estimate |
| RELEASE | the time to -40 dB: 40 ms at 0, 758 ms at 64, 37 s at 127 | REEVES (Dafonk); this project could not see the recordings | measured |
| DELAY | 0.24 s x (1.026^v - 1): 1 s at 64, 6 s at 127 | one report puts 64 near 1 s | estimate |
| VELOCITY | adds to the envelope's amount in the direction of its sign, up to 127 | the German Rev2 guide (the direction) | documented; the sum an estimate |
| ENV 3 REPEAT | loops the delay, attack and decay | REEVES | design |

## LFOs

| What | Value | Source | Tier |
|---|---|---|---|
| FREQ | 0 to 150, log-interpolated between measured points; above 100 about a semitone a step | REEVES (Dafonk) | measured |
| Synced FREQ | FREQ / 9 picks the division | Edisyn | estimate |
| A synced step | follows CLOCK DIVIDE | a forum report | one report |
| AMOUNT | a quarter of a matrix amount: 8 is a semitone of pitch | presetpatch | measured on pitch; an estimate elsewhere |
| KEY SYNC | restarts on the first key; otherwise runs in step with the layer's free LFO | REEVES | design |

## Modulation

Each destination sums its sources, then clamps to its range (REEVES, design).

| What | Value | Source | Tier |
|---|---|---|---|
| Pitch from the matrix | half a semitone a unit at full source | presetpatch | measured (one source) |
| Pitch from the sequencer | half a semitone a step | '08 manual | documented |
| Pitch from ENV 3 and the controllers | half a semitone a unit | no source | estimate |
| Cutoff | a semitone a unit | presetpatch | measured (one source) |
| SHAPE MOD | a step a unit | no source | estimate |

## UNISON

| What | Value | Source | Tier |
|---|---|---|---|
| Voices | 2 to 24 on one layer, up to 12 a layer in STACK and SPLIT | an extension: the Rev2 stacks up to 16 | design |
| DETUNE | 3 cents a step, spread over the voices by a fixed table | REEVES | estimate |
| CHORD | stacks the stored chord's notes | Rev2 guide | documented |

## Sequencers and arpeggiator

| What | Value | Source | Tier |
|---|---|---|---|
| Gated sequencer | four tracks of 16 steps; 126 ends a track | Rev2 guide, '08 manual | documented |
| SLEW | track 2 slews track 1, track 4 slews track 3 | Rev2 guide | documented |
| Rest | 127 on track 1 skips its step's envelope gate; every track keeps advancing | '08 manual | documented |
| A rest's value | track 1 holds its value | no source | estimate |
| Step gate | the envelopes open for the first half of each step | REEVES | design |
| Poly sequencer and arpeggiator | REEVES's | REEVES | design |

## Effects

| What | Value | Source | Tier |
|---|---|---|---|
| Types | 13, each with MIX and two parameters | Rev2 guide | documented |
| Delay times | straight lines over TIME: Delay Mono 3 ms to 1.45 s, DDL Stereo 3 ms to 0.73 s, BBD 188 ms to 1.49 s | REEVES (Dafonk) | measured |
| Echo tone | a low-pass near 7.5 kHz (Mono), 5.6 kHz (DDL), 5.9 kHz (BBD) | REEVES (Dafonk) | measured |
| Synced delay | a note value at the layer's BPM, halved until it is 1 s or less | Rev2 guide | documented |
| Chorus rates | 0.045, 0.52, 1.84, 3.16 and 3.66 Hz at 0, 25, 50, 75 and 100 % | REEVES (Dafonk) | measured |
| The other types | REEVES's designs | REEVES | design |

The Rev2 guide gives 1 s as the longest delay; the measured lines take its place for a free delay. A synced DDL Stereo
can reach 1 s, past its free 0.73 s; no source says what the Rev2 does there.

## Clock

| What | Value | Source | Tier |
|---|---|---|---|
| BPM and CLOCK DIVIDE | each layer's own | Rev2 guide | documented |
| 64 Trip | 24 steps a beat; the Rev2 guide prints 16 | the firmware's tick table | measured |
| HOST SYNC | follows the host's tempo and position instead of BPM | this project | design |

## QUALITY and CPU

QUALITY sets the filter's oversampling (above). A test renders 24 voices with UNISON 24 at 48 kHz in each setting and
reports the real-time factor: 0.13 in ECO and 0.24 in HIGH on the machine that built it.

## '08 mode

A program converted from an '08 dump plays by the '08's rules where they differ.

| What | Value | Source | Tier |
|---|---|---|---|
| SHAPE MOD | reaches only the pulse; a pulse at width 0 or 99 is silent | '08 manual; Sequential staff | documented |
| Noise | twice as loud | a forum report | one report |
| Glide's A modes | legato only in UNISON; otherwise they act as plain Fixed Rate and Fixed Time | '08 manual | documented (one source); the second half an estimate |
| A synced LFO step | a quarter note, not a CLOCK DIVIDE step | a forum report | one report |
| UNISON | stacks the '08's voices: 8, or 4 a layer in STACK and SPLIT | '08 manual | documented; 4 a layer an estimate |
| UNISON's detune | the '08's Detune 1 to 3 play as DETUNE 1 to 3 | the '08 levels are not documented | estimate |

Sequential's own '08 import stacks all 16 Rev2 voices instead. The '08 has no effects, so a converted program plays
with its effect off.
