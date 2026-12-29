# The engine

This is what the engine in `dsp/` does: each value, its source, how sure it is and where it lives.
Code references are `file:function` under `dsp/`, unless they start with `src/`. The program formats are in
`docs/SYSEX.md`. The code marks each estimate with an `estimate:` comment, and `tests/engine_tests.cpp` checks what a
test can check.

## Tiers

| Tier | Meaning |
|---|---|
| documented | two or more official sources state it: manuals, staff posts or support replies |
| documented (one source) | one official source states it |
| measured | read from a factory bank, a firmware image or a user's published measurement |
| estimate | no source fixes it; the row names what it rests on, such as REEVES's fits to users' unpublished recordings |
| design | a choice with no hardware to match, such as 24 voices |

Where a row gives two tiers, the second names the less certain part.

## Sources

| Name | What it is |
|---|---|
| UG | Prophet Rev2 User's Guide 1.2.4, cited by page |
| BH | the Rev2 Benutzerhandbuch, the guide's German edition |
| P08 | Prophet '08 Operation Manual 1.3 |
| OS log | Rev2 OS change list (forum topic 1531) and ReadMe files |
| staff | hardware staff on the user forum (andy_seq, Robot Heart, gus, and Paul Dither where andy_seq endorses him), and support replies users quote |
| topic N | a user forum topic; the user is named |
| SOS '08, SOS Rev2 | Sound On Sound's reviews: Prophet '08 (February 2008) and Rev2 (December 2017) |
| CEM3396, AS3397 | datasheets of the chip the Rev2's voice descends from and of its modern copy |
| REEVES | the synth this engine is based on, by swtdr34mz |
| Dafonk | a user whose Rev2 recordings REEVES measured, known only through REEVES |
| creativespiral | a user's Rev2 measurements in topic 3203 and on presetpatch.com |
| presetpatch | presetpatch.com's Rev2 appendix: modulation depth tables, method not stated |
| Edisyn, KnobKraft, Patch Base | editors that read and write Rev2 and '08 programs |
| firmware | the Rev2 OS 1.2.5 and '08 voice OS 1.5 images |
| Rev2 bank, '08 bank, Alan's bank | the factory banks (1,024 Rev2 layers, 512 '08 layers) and Alan's '08 bank, read as test vectors |
| research | this project's research notes: open questions, each with a best estimate |

## Voices and layers

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| Voices | 24 by default; the global POLYPHONY setting (`voices`) picks 8, 16 or 24. A Rev2 has 8 or 16, an '08 8 | UG p.7; P08 p.23 | design | `Engine.cpp:setVoices` |
| Control rate | the engine renders in chunks of 16 samples (0.36 ms at 44.1 kHz): slow controls ramp across each chunk, while envelopes (levels and stage transitions), audio-rate LFOs, Audio Out and Noise modulation update per sample, and filters plus AUDIO MOD run at 4x (HIGH) or 2x (ECO) | not published | design | `Engine.h:CH`; `Engine.cpp:voiceChunk` |
| SINGLE | the layer EDIT LAYER names takes the keys and every voice, so EDIT LAYER B plays layer B alone | UG p.6 | documented (one source) | `Engine.cpp:cap`, `layerActive`, `noteOn` |
| STACK | each key plays both layers, each on half the voices | UG p.7 | documented (one source) | `Engine.cpp:cap`, `noteOn` |
| SPLIT | keys below the split point play layer A, the rest layer B, each on half the voices; the split point runs 0 to 127 (the '08's range; a Rev2 stores 0 to 120), default 60 | UG p.9, p.66; P08 p.23 | documented | `Engine.cpp:noteOn`; `Params.cpp:PROGRAM` |
| Voice halves | in STACK and SPLIT, layer A plays on the first half of the voices, B on the second | P08 p.23 (the '08); topic 2586 (a user hears the Rev2 do the same) | estimate | `Engine.cpp:findVoice` |
| Allocation | the free voice that started longest ago, so repeated keys rotate | topics 2586, 3203 (users hear round robin) | estimate | `Engine.cpp:findVoice` |
| Stealing | the layer's oldest released voice, else its oldest; it fades out over 4.5 ms, then plays the new note | not published | estimate | `Engine.cpp:findVoice`, `startVoice` |
| Voice tolerance | deterministic PA397 analog spread across voices 1..23 (voice 0 centered): ±16.2 cents peak / 9.35 cents std cutoff, ±2.2 % resonance, ±3.8 % envelope time, ±0.22 dB VCA gain, plus ±3.2 cents independent per-card idle oscillator trim (all scaled by Vintage Drift) | 2-pass 16-note round-robin tomography on 8-voice V3340/V3320 hardware | measured; PA397 scaling an estimate | `Engine.cpp:Engine`, `envChunk`, `assignRoles`, `voiceChunk` |
| Per layer | an effect, a clock, an arp, a poly and a gated sequencer, and free LFOs | UG p.6; P08 p.23 | documented | `Engine.h:Layer` |
| Basic Program | the default of every parameter; its slots and routes are Off at amount 0 | the Rev2 bank's Basic Program B; KnobKraft; Edisyn | measured; the slots an estimate | `Params.cpp:LAYER`, `programInit` |
| Program change | held keys, HOLD and a latched arp carry over and play the new program | not published | estimate | `Engine.cpp:setProgram` |

## Gain staging

Tests check that 24 Basic Program voices (peak 0.686) and UNISON 24 (0.759) stay under the safety's knee, and that two
saws or a stack in phase (0.980) stay under 0 dBFS.

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| A voice | 0.9 x 0.13 x PROGRAM VOLUME / 100 | this project | design | `Engine.cpp:VOICE_GAIN`, `voiceChunk` |
| PROGRAM VOLUME | 0 to 127, linear, per voice after the VCA: 64 sits 6 dB under 127 | UG p.57; P08 p.19 (the range and use); the law: none | documented; the law an estimate | `Engine.cpp:voiceChunk` |
| UNISON level | each of N stacked voices plays at 1/√N, so a detuned stack keeps about one voice's power; the Analog models' Body moves the fundamental between the voices and keeps that total. The hardware has no such trim (UG p.57 warns unison is loud) | UG p.57 (the hardware); this project | design | `Engine.cpp:voiceChunk`, `AnalogUnison.h:Body` |
| Clipping | wide-headroom PA397 filter input (`satOta`, `L = 3.45` with `0.0085` quadratic pair asymmetry, `-46 dBc` dual-saw `IMD2`), four ZDF saturating OTA stages (`otaStageG4`, `poleRail = 4.6..5.94`), mild per-voice VCA soft-clipping (`vcaSat`), and per-channel analog summing op-amp glue (`busSat`: linear to 0.35, gentle compression into rails before `safe`) | P08 p.19; SOS '08; dual-oscillator IMD and overdrive captures | measured/estimate | `Dsp.h:satOta`, `otaStageG4`, `vcaSat`, `busSat` |
| DC blocker and warmth | an 8.8 Hz coupling high-pass and a 14.8 kHz analog output-stage one-pole rolloff on each layer (yielding -3.0 dB @ 13.6 kHz with BLEP/half-band), before its effect | deconvolved from V3340/V3320 analog output stage captures | measured; Rev2 output stage an estimate | `Engine.cpp:prepare`, `chunk` |
| MASTER VOLUME | 0 to 1, a gain of 2v²: -0.2 dB at the default 0.7, +6 dB at 1 | this project | design | `Engine.h:volumeGain` |
| The safety | after MASTER VOLUME: linear to 0.8 (-1.9 dB), then 0.8 + 0.18 x tanh((a - 0.8) / 0.18), so nothing passes 0.98 | REEVES; this project (the ceiling) | design | `Engine.cpp:chunk` |

## Oscillators

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| Oscillator type | DCOs: a clock sets the pitch, so nothing drifts at OSC SLOP 0 | UG p.22; SOS '08 | documented | `Dsp.h:Osc::tick` |
| Drawing | straight segments, each corner band-limited by PROPHET 67's step tables, aliasing about 80 dB down | PROPHET 67 | design | `Dsp.h:Wave` |
| SHAPE | Off, Sawtooth, Saw+Tri, Triangle, Pulse | UG p.21 | documented | `Params.h:OscShape` |
| Off | silent but running: an Off Osc 2 still syncs Osc 1, an Off Osc 1 still drives the sub | none | estimate | `Dsp.h:Osc::tick` |
| Sawtooth | rises with deconvolved PA397 integrator capacitor curvature (`0.012`) and mild differential waveshaper compression, then drops at the cycle's end | UG p.21; AS3397/PA397; V3340 captures | measured/estimate | `Dsp.h:Wave::at`, `Osc::tick` |
| Triangle | symmetric, its peak at half the cycle, shaped by PA397 diode-folder turnaround rounding (`H3 = -19.7 dBc`, `H5 = -28.7 dBc`, `H2 = -42.6 dBc`) | UG p.21; V3340 4-octave triangle captures | documented; folder harmonics measured | `Dsp.h:Wave::set`, `Osc::tick` |
| Saw+Tri | 0.45 of a saw plus 0.697 of a triangle peaking at 0.675 of the cycle | REEVES, from a user's recordings (600 notes, E0 to G6) | estimate | `Dsp.h:Wave::set` |
| SHAPE MOD | 0 to 99, on all four waves; 0 to 4 play the plain wave | UG p.21; staff (topic 1573) | documented | `Dsp.h:Wave::set` |
| SHAPE MOD on Saw, Saw+Tri, Triangle | adds a pulse of width w = 1.31 x SHAPE MOD / 99 - 0.06, up to 0.965: a second drop of 0.68 at 1 - w on the saw, a step of 1.2 (Saw+Tri) or 1.1 (Triangle) at w; within 10 to 20 % of the recordings | REEVES, from the same recordings; andy_seq (topic 1573: 50 is not neutral) | estimate | `Dsp.h:Wave::set` |
| Pulse width | SHAPE MOD in percent, 50 a square, at least 1 % | UG p.21; P08 p.14; staff (topic 1573) | documented; the floor an estimate | `Dsp.h:Wave::set` |
| Thin pulses | every width sounds on every key and voice; on a Rev2, widths near 0 and 99 drop out on some keys | Robot Heart (topic 1573) | design | `Dsp.h:Wave::set` |
| FREQ | 0 to 120, a semitone a step; 24 plays the key's pitch | UG p.21; 24: the Basic Program, 490 Rev2 and 290 '08 factory layers | documented; 24 an estimate | `Engine.cpp:voiceChunk` |
| KEY off | the oscillator plays as if note 24 were held: FREQ 24 is 32.7 Hz, 60 is 261.6 Hz; bend, modulation and slop still move it | UG p.64; research (the pitch) | documented; the pitch an estimate | `Engine.cpp:voiceChunk` |
| Pitch limits | MIDI note 0 to 120 (8.2 Hz to 8.4 kHz) after modulation, and under 0.45 of the sample rate | UG p.21 (16 Hz to 8 kHz); research | estimate | `Engine.cpp:voiceChunk` |
| SYNC | Osc 1 restarts when Osc 2 starts a cycle, over-discharging continuous ramp/folder phase to `-0.145` (Pin-6 capacitive sync pulse, exciting `-13.5..-19.5 dBc` master sub-harmonics at `4:1` and `8:1`) | UG p.22; P08 p.14; V3340 hard-sync captures | documented; Pin-6 over-discharge measured | `Dsp.h:Osc::tick` |
| OSC SLOP | 0 to 127: dominant per-note voice-card dispersion (62 %) plus slow thermal wander (50 %, new every 0.40 to 1.25 s, 0.65 s lag), up to ±14 cents in Rev2 mode and up to ±10 cents across '08 SLOP 0 to 5 | UG p.22; SOS '08; 35 s V3340 thermal drift measurements | documented; the numbers measured/estimate | `Engine.cpp:voiceChunk` |
| NOTE RESET | on, each new or retriggered note restarts the wave at phase 0 (the saw at its lowest, the pulse at its rising edge); Osc 1's also restarts the sub on its high half | UG p.64; research (the point) | documented (one source); the point an estimate | `Engine.cpp:startVoice` |
| Free running | with NOTE RESET off, a sounding voice keeps its phase, and a silent one starts at a random phase | UG p.64 | documented (one source); the random phase an estimate | `Engine.cpp:startVoice` |
| OSC 1 and OSC 2 GLIDE | 0 to 127 each; the panel's RATE/TIME knob sets both | UG p.59, p.65 | documented (one source) | `src/PluginEditor.cpp:Panel::build` |
| Glide time | 0.5 ms x 2^(v x 14.3 / 127): 0.12 s at 70, 10.1 s at 127 | P08 p.14 (low is fast); REEVES (the curve) | estimate | `Engine.cpp:glideSec` |
| Fixed Rate | an octave in the glide time, so wide intervals take longer | UG p.60 | documented (one source); the octave an estimate | `Engine.cpp:startVoice` |
| Fixed Time | any interval in the glide time; in UNISON a legato note glides from the pitch reached | UG p.60 | documented (one source) | `Engine.cpp:startVoice`, `unisonUpdate` |
| A modes | glide only while another key of the layer is held | UG p.60 | documented (one source); "held" an estimate | `Engine.cpp:startVoice` |
| Glide start | the layer's last note, whichever voice played it, even if that note's glide has not arrived | UG p.59 | documented (one source) | `Engine.cpp:startVoice` |

## Mixer and noise

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| OSC MIX | 0 is all Osc 1, 127 all Osc 2; the gains are 0.5 x (1 - mix) and 0.5 x mix, so each oscillator sits 6 dB down at 64 and unrelated waves dip about 3 dB, as owners hear | UG p.22; P08 p.14 (the ends, 50-50 at 64); AS3397 (a balance); topic 2098 (the dip) | documented; the law an estimate | `Engine.cpp:voiceChunk` |
| SUB OCTAVE | 0 to 127: a square an octave under Osc 1, flipping at each Osc 1 cycle, so it follows Osc 1's sync, glide and slop | UG p.22 | documented (one source); the flip an estimate | `Engine.cpp:voiceChunk` |
| Sub level | linear, 0.168 x SUB / 127: at 100 its fundamental sits 5.5 dB under an Osc 1 saw's | REEVES, from a user's recordings | estimate | `Engine.cpp:voiceChunk` |
| NOISE | 0 to 127: Gaussian-distributed (4-draw Irwin-Hall) white noise routed directly into the filter (`0.872x`, rolled off at the 14.8 kHz output stage, while `noiseLp` feeds `MS_NOISE`); like the sub, outside OSC MIX | UG p.22; P08 p.14; V3320 noise spectrum captures | documented; Gaussian/spectrum measured | `Engine.cpp:gaussNoise`, `prepareVoiceBatchSlot`, `voiceChunk` |
| Noise level | linear, 0.6 x NOISE / 127 at 44.1 kHz, the same level per hertz at any rate | none | estimate | `Engine.cpp:voiceChunk` |

## Filter

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| 4-pole | 24 dB an octave: four zero-delay-feedback (TPT) saturating OTA stages with feedback VCA compression, modelled on the PA397 | UG p.23; SOS '08; CEM3396 | documented; the model a design | `Engine.cpp:voiceChunk`; `Dsp.h:otaGain` |
| 2-pole | 12 dB an octave: stages 1 and 2 of the same PA397 ZDF OTA ladder with bandpass-type feedback for musical Q without self-oscillation | UG p.23; CEM3396/PA397 | documented; the tap an estimate | `Engine.cpp:voiceChunk` |
| Oversampling | QUALITY HIGH runs the filter and AUDIO MOD at 4x, ECO at 2x; halved above 80 kHz, 1x above 160 kHz; de Soras' half-band filters, 91 dB down from 24.7 kHz at 88.2 kHz | REEVES | design | `Dsp.h:HalfBand`; `Engine.cpp:voiceChunk` |
| CUTOFF | 0 to 164, a semitone a step; CUTOFF and RESONANCE ease over 2.5 ms (analog DAC/RC CV smoothing) | UG p.23; P08 p.14 | documented; the easing a design | `Params.cpp:LAYER`; `Engine.cpp:voiceChunk` |
| The filter's note | CUTOFF - 24 + key x KEY AMOUNT / 64 (exact bilinear ZDF prewarp). At KEY AMOUNT 64 and RESONANCE 127, CUTOFF 24 sings within 2 cents across notes 36 to 84 (0.1 cent spread) | Filter Test (Rev2 bank 3-125, '08 bank 1-127); Nuthin'ButFilter ('08 bank 1-107) | measured | `Engine.cpp:voiceChunk` |
| KEY AMOUNT 0 | self-oscillation sings 440 Hz at CUTOFF 93: 60 is 65.4 Hz, 126 is 2.96 kHz | the row above and the open top; creativespiral's table (topic 3203) reads an octave lower | estimate | `Engine.cpp:voiceChunk` |
| KEY AMOUNT | 0 to 127, linear: 64 tracks a semitone a key, 32 half; tracking pivots at MIDI note 0 and follows Osc 1's gliding pitch | UG p.24; P08 p.15; Pro 2 owners (topic 1382, the pivot); the Evolver manual (the glide) | documented; the law, pivot and glide an estimate | `Engine.cpp:voiceChunk` |
| Range | CUTOFF, envelope, modulation and AUDIO MOD together stop at CUTOFF 164 (25.9 kHz), where the filter is fully open, and at 7.07 Hz | UG p.24 (the top) | documented (one source); the bottom an estimate | `Engine.cpp:voiceChunk` |
| RESONANCE, 4-pole | 0 to 127. To 78 %, a Q on a log scale (0.5, 0.88, 1.42, 2.15 at 0, 20, 40, 50 %, toward 30.4) sets the feedback k = 1.04(a - 0.25) / (1 + a), a = 0.7071Q; above, k rises straight from 0.882 to 1.2, singing from RESONANCE 112 below 1 kHz, with 4-stage OTA GBW phase-lag loop boost above 950 Hz (`RESONANCE 106` crossing Hopf above 2.5 kHz, zero shift at 127) and per-substep `2x/4x` cutoff `g(t)` interpolation + slew feedback relief. At 0, k is 0.08 | 48-point V3320 white-noise & Hopf transfer measurements; '08 bank (BD at 114, Drop Da Bomb at 116) | measured; PA397 match an estimate | `Engine.cpp:reso4`, `runVoiceBatch4`, `voiceChunk` |
| Self-oscillation | the 4-pole seeds its steady limit-cycle eigenvector above the Hopf threshold (`< 2.5 ms` cold onset) and sings at full RESONANCE with warm OTA output-buffer harmonics (~-29 dBc H2, ~-31 dBc H3) and zero pitch pull | UG p.23; P08 p.14; V3320 self-oscillation and Hopf transient measurements | documented; onset and harmonic profile measured | `Engine.cpp:startVoice`, `runVoiceBatch4`, `voiceChunk` |
| RESONANCE, 2-pole | Q 0.707 to 1.50 in stages 1 and 2 of the PA397 OTA ladder: musical resonant peak without self-oscillation | BH p.23; P08 p.14 | documented (one source); the Q an estimate | `Engine.cpp:reso2` |
| Bass and resonance | the 4-pole's output rises by 1.042 + 0.42k, preserving mid-resonance body while thinning bass modestly | users hear the low end thin (topics 1765, 4128, 6760); SOS '08; V3320 passband measurements | estimate | `Engine.cpp:runVoiceBatch4`, `voiceChunk` |
| Hiss and bleed | 2e-5 of Gaussian noise enters each filter (starting self-oscillation from silence), plus ~-90 dB on-chip PA397 oscillator bleed | REEVES; CEM3396 datasheet | estimate | `Engine.cpp:voiceChunk` |
| Filter ENV AMOUNT | -127 to +127, stored 0 to 254; 0.96 semitone a unit at the envelope's peak, so +127 opens 121.9 semitones | UG p.23 (the range); REEVES, no source (the scale); '08 programs that open from CUTOFF 0 on +127 alone | documented; the scale an estimate | `Engine.cpp:voiceChunk` |
| AUDIO MOD | 0 to 127: Osc 1, before OSC MIX, modulates cutoff exponentially by 2^(AUDIO MOD / 127 x s) interpolated across every 2x/4x filter substep, s being Osc 1 rescaled to 0 to 1; an Off Osc 1 counts as 1 (+1 octave at 127, +0.5 octave at 64) | UG p.24; P08 p.15; CEM3396 (exponential V/oct, up to 2x); topics 3203, 7265 | documented; the law an estimate | `Engine.cpp:voiceChunk` |

## Amplifier and pan

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| VCA amount | amp ENV AMOUNT + modulation + VELOCITY x velocity, held to 0 to 127 | UG p.29 (velocity adds; nothing passes the top) | documented (one source); the sum an estimate | `Engine.cpp:voiceChunk` |
| Velocity alone | at amp ENV AMOUNT 0, velocity alone opens the VCA | 25 Rev2 factory layers; '08 bank (SilentMovie) | measured | `Engine.cpp:voiceChunk` |
| VCA LEVEL | 0 to 127, a base under the envelope: gain = (VCA LEVEL + its modulation) / 127 + VCA amount / 127 x envelope, held to 0 to 1. Above 0 a voice drones after its release, and a new note can take it | UG p.66; P08 p.15 | documented; the sum an estimate | `Engine.cpp:voiceChunk` |
| VCA law | linear: the envelope alone shapes the level, plus a `+0.0175` PA397 VCA control-voltage bias pedestal (`~-28 dB` vs saw peak) differentiated by the 8.8 Hz coupling high-pass into fast-attack thump with zero steady DC | creativespiral's attack recording; 8-card zero-input VCA CV feedthrough captures | measured/estimate | `Engine.cpp:runVoiceBatch4`, `voiceChunk` |
| PAN SPREAD | 0 to 127: at 0 every voice is centred; above, each voice sits at its own fixed place, every other voice on the other side | UG p.28, p.58; P08 p.15 | documented | `Engine.cpp:voiceChunk` |
| Pan places | at 127 the first voice sits hard left, the second hard right, the rest 0.4 to 0.95 of the way | SOS Rev2 (alternate sides) | estimate | `Engine.cpp:PAN_SLOT` |
| Pan law | constant-power: `cos((p + 1) * pi / 4) * sqrt(2)` and `sin(...) * sqrt(2)`, keeping unity center gain and equal stereo power across hard pan | analog pan circuit | estimate | `Engine.cpp:voiceChunk` |
| Pan Mod Mode | Alternate (the default): modulation adds to PAN SPREAD, held to 0 to 127. Fixed: each voice sits at its place x PAN SPREAD / 127, and modulation pans the whole layer, +127 hard right | UG p.65; Robot Heart (topic 1086) | documented; the sums an estimate | `Engine.cpp:voiceChunk` |

## Envelopes

The filter, amp and ENV 3 envelopes share one model.

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| ATTACK | the time to full level, 17 points on a log scale: 3 ms at 0, 75 ms at 23, 605 ms at 63, 3.06 s at 103, 24.66 s at 127 | creativespiral (topic 3203) | measured (one source) | `Engine.cpp:attSec` |
| Attack curve | one pole aimed about 9 % past full, so it rises fast, levels off and arrives at the ATTACK time; it ends at 0.9999 | creativespiral's recording (topic 3203); REEVES (Dafonk) | measured (one source); the end an estimate | `Engine.cpp:envChunk` |
| DECAY | the ATTACK table, as the time to fall 40 dB toward SUSTAIN | SOS Rev2 (about 25 s at the top); Tugdual (topic 3203: one profile for all stages) | estimate | `Engine.cpp:envChunk` |
| RELEASE | the time to -40 dB on a log scale: 4.8 ms at 0 (ATT 0 x 1.6), 95 ms at 23, 249 ms at 40, 758 ms at 64, 2.47 s at 96, 37 s at 127 | `env_lfo.md` (ATT x 1.6); REEVES (Dafonk) | estimate | `Engine.cpp:relSec` |
| Decay and release curves | exponential, 40 dB in the stage time | not published; a user's filter decay, via REEVES, looks straight in semitones | estimate | `Engine.cpp:envChunk` |
| DELAY | 0.24 s x (1.026^v - 1): 1 s at 64, 6 s at 127 | skrohmer (topic 2222); SOS Rev2 | estimate | `Engine.cpp:delaySec` |
| Strike level | a strike keeps the current level: DELAY holds it, then the attack rises from it | UG p.26 (zero from silence); topic 3558 (a user) | estimate | `Engine.cpp:envGate` |
| Stage modulation | adds to the stage's value, a step a unit, at the next chunk | UG p.73 (the destinations) | documented; the scale an estimate | `Engine.cpp:envChunk` |
| Filter and ENV 3 VELOCITY | amount + its sign x VELOCITY x velocity, held to ±127, so velocity deepens the envelope away from zero; at amount 0 it counts up | BH p.24 (the direction); topic 7074 (they sum) | documented (one source); the sum an estimate | `Engine.cpp:velAmt` |
| ENV 3 | a destination and an amount (-127 to +127); it adds amount x level in the destination's units, so +127 to pitch is 63.5 semitones | UG p.30; OakBloodThree (topic 3203: 2 units a semitone) | documented; the scale an estimate | `Engine.cpp:modulate` |
| REPEAT | ENV 3 only: when decay comes within 0.004 of SUSTAIN, DELAY and ATTACK restart from that level; gate off starts the release | UG p.66; P08 p.21 | documented; the loop point an estimate | `Engine.cpp:envChunk` |

## LFOs

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| Count | four in each voice, none global | P08 p.16; hardware support (topic 2149) | documented | `Engine.h:Voice` |
| Shapes | Triangle from 0 rising, -1 to 1; Sawtooth 0 rising to 1; Reverse Sawtooth 1 falling to 0; Square 1, then 0; Random, held for a cycle | UG pp.31-32 | documented (one source) | `Engine.cpp:lfoShape` |
| Random | uniform over -1 to 1, new at each cycle's start, each voice its own | UG p.31; hardware support (topic 2149) | documented; uniform an estimate | `Engine.cpp:voiceChunk` |
| FREQ | 0 to 150 on a log scale: 0.022 Hz at 0, 0.40 at 20, 1.50 at 40, 3.40 at 60, 5.79 at 80, 8.176 at 90, 14.51 at 100, 46.05 at 120, 102.1 at 134, 250.6 at 150, short of the guide's 500 Hz | UG p.32; P08 p.17 (90); REEVES (Dafonk); SOS Rev2 | documented at 0; estimate elsewhere | `Engine.cpp:lfoHz` |
| CLK SYNC | FREQ / 9 picks one of 16 cycle lengths, 32 Steps (0 to 8) to 1/16 Step (135 to 150), in CLOCK DIVIDE steps; the phase follows the clock, and a voice copies it at its start | P08 p.17 (the lengths); Edisyn (FREQ / 9); Fuseball (topic 2712, CLOCK DIVIDE); topic 3812 (the phase) | documented; the map and phase an estimate | `Engine.cpp:lfoCycle`, `chunk` |
| KEY SYNC | a new voice restarts at phase 0 with a new random value; in UNISON a legato key keeps the phase | P08 p.17; UG p.32 (held keys do not reset) | documented; the phase an estimate | `Engine.cpp:startVoice` |
| Free LFOs | each layer's set starts in phase and runs through program changes; a voice without KEY SYNC takes its phase | topics 175, 2027, 3795 | estimate | `Engine.cpp:chunk`, `startVoice` |
| AMOUNT | 0 to 127, one way: the shape sets the direction, and the amount sets the peak | UG p.91 | documented (one source); the peak an estimate | `Engine.cpp:modulate` |

## Modulation

Each destination adds its knob and every source routed to it, then clamps once to its range (presetpatch's worked
example; estimate; `Engine.cpp:modulate`, `voiceChunk`).

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| Slots | eight, each a source (22 and Off), an amount (-127 to +127, stored 0 to 254) and a destination (52 and Off) | UG p.33, pp.72-73 | documented | `Params.h:ModSrc`, `ModDst` |
| Fixed routes | Mod Wheel, Pressure, Breath, Velocity and Foot, each with an amount and a destination; Expression needs a slot | UG p.33 | documented (one source) | `Engine.cpp:modulate` |
| Envelope sources | the level, 0 to 1, without ENV AMOUNT | none | estimate | `Engine.cpp:voiceChunk` |
| Controller sources | value / 127, gliding over 5 ms; bend -1 to 1 | none | estimate | `Engine.cpp:chunk` |
| Note Number | note / 127 | presetpatch implies / 128 | estimate | `Engine.cpp:voiceChunk` |
| Noise, DC | Noise: the voice's NOISE signal, new each sample, about 0.5 RMS with peaks to ±2 at 44.1 kHz and the same level per hertz at any rate; DC 1 | none | estimate | `Engine.cpp:voiceChunk` |
| Audio Out | the voice's previous output sample, PROGRAM VOLUME included, updated per sample | UG p.72 (after the VCA) | documented (one source); the rest an estimate | `Engine.cpp:voiceChunk` |
| Gated tracks as sources | step / 125, 0 while the sequencer is off | topic 3449 (a user) | estimate | `Engine.cpp:voiceChunk` |
| Pitch | half a semitone a unit from slots, routes, ENV 3 and gated steps: 2 is a semitone, 24 an octave | presetpatch (slots); P08 p.28 (steps) | measured (one source); routes and ENV 3 an estimate | `Engine.cpp:modulate` |
| LFO AMOUNT on pitch | an eighth of a slot's unit: 16 is a semitone, 96 six semitones. This is half the measured depth (8 a semitone, 96 an octave), by design since 0.1.5 | creativespiral (topic 3203); presetpatch; Razmo (topic 2982, 4:1 by ear) | measured; halved by design | `Engine.cpp:modulate` |
| LFO AMOUNT elsewhere | half a unit, so a square at 127 to the VCA opens it from VCA LEVEL 0 to half of what VCA LEVEL 127 gives. The hardware opens it fully; the half depth is by design since 0.1.5 | UG p.29 (the gated VCA); factory programs that open only through an LFO | documented (one source) on the VCA; an estimate elsewhere; halved by design | `Engine.cpp:modulate` |
| Cutoff | a semitone a unit; Note Number at a total of 128 tracks 1.01 semitones a key | presetpatch; creativespiral (topic 3203) | measured (one source) | `Engine.cpp:voiceChunk` |
| Destinations stored 0 to 127 | a step a unit | presetpatch's formula | estimate | `Engine.cpp:modulate` |
| SHAPE MOD | a quarter step a unit from every source, LFOs included, held to 0 to 99; a full step sweeps many factory pulses past their silent ends | routes in the factory banks and Alan's bank | estimate | `Engine.cpp:voiceChunk` |
| LFO FREQ | a step a unit, held to 0 to 150; synced LFOs ignore it | Proton (topic 1790) | estimate | `Engine.cpp:lfoHz` |
| FX P1 | two steps a unit, held to 0 to 255 | none | estimate | `Engine.cpp:chunk` |

## Effects

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| Place | one effect a layer, in stereo, on the layer's summed voices | UG p.6, p.36; cbmd (Gearspace 1134163) | documented | `Engine.cpp:chunk` |
| Types | Off, Delay Mono, DDL Stereo, BBD Delay, Chorus, Phaser High, Phaser Low, Phaser Mst, Flanger 1, Flanger 2, Reverb, Ring Mod, Distortion, HP Filter; P1 0 to 255, P2 0 to 127 | UG pp.36-37, p.93 | documented | `Params.h:FxType` |
| Switch off | the layer passes unchanged and the settings stay; the lines empty, so switching on never replays an old tail | UG p.36; the Rev2 bank (124 layers keep settings while off) | documented; the emptying an estimate | `Fx.h:Fx::process` |
| Type Off, switch on | plays dry | one Rev2 layer ("High Score" B) | estimate | `Engine.cpp:chunk` |
| Mix | 0 to 127, linear: dry x (1 - mix / 127) + wet x mix / 127, the wet in time with the dry | UG pp.37-38 (the ends) | documented; the law an estimate | `Fx.h:Fx::process` |
| Changes | parameters glide over 20 ms; a new type crossfades over 12 ms and clears the old tail | none | design | `Fx.h:Fx::process` |
| Program change | the effect fades out, empties and fades back in | research | estimate | `Engine.cpp:setProgram`; `Fx.h:Fx::flush` |
| Modulation | FX Mix, P1 and P2 follow the layer's newest voice, held when none sounds, so even the wheel needs a sounding voice | cbmd ("the first played voice"); creativespiral (Gearspace 1134163: the last) | documented (one source); the newest an estimate | `Engine.cpp:chunk` |
| Delay times | straight lines over P1: Delay Mono 2.87 ms to 1.453 s, DDL Stereo 2.87 ms to 0.727 s, BBD Delay 187.6 ms to 1.488 s; the guide's longest is 1 s | REEVES (Dafonk); UG p.38 | estimate | `Fx.h:Fx::delaySeconds` |
| Echo tone | a low-pass in the loop, darkening each repeat: 7.5 kHz (Mono), 5.6 kHz (DDL), 5.9 kHz (BBD) | REEVES (Dafonk) | estimate | `Fx.h:Fx::run` |
| Feedback | Mono and DDL: P2 / 127 x 1.02, at most 0.98. BBD: P2 / 127 through a soft clip, so at 127 it repeats without end but never runs away | SOS Rev2; guyaguy (topic 2794) | estimate | `Fx.h:Fx::run` |
| Time changes | the time glides, about 190 ms on BBD and 65 ms on the others, bending the repeats | UG p.39; SOS Rev2 | documented; the lags an estimate | `Fx.h:Fx::run` |
| Delay stereo | Delay Mono and BBD sum to mono and repeat in the centre; DDL Stereo crosses its feedback, so a hard-left input repeats first on the right | LPF83, maxter (topic 5821); guyaguy, Razmo (topic 2794) | estimate | `Fx.h:Fx::run` |
| Clock sync | delays only: one of 11 note values (16th to whole, default 8th) at the layer's BPM, halved while over 1 s; P1 and CLOCK DIVIDE do nothing | UG p.38; Patch Base (the order) | documented; the rest an estimate | `Fx.h:Fx::delaySeconds` |
| Quarter triplet | 2/3 beat, where the guides print 1 1/3 | UG p.38 (8th triplet 1/3) | estimate | `Fx.h:Fx::DLY_BEATS` |
| Chorus | a line a side over an 8 ms base, no feedback; a triangle, the sides 180° apart, 8.8 ms peak to peak at P2 127; 0.045, 0.52, 1.84, 3.16 and 3.66 Hz at P1 0, 25, 50, 75 and 100 % | REEVES (Dafonk; the base unmeasured) | estimate | `Fx.h:Fx::run` |
| Phasers | six first-order allpasses, half wet, half dry; feedback 0.78 (High), 0.35 (Low), 0.6 (Mst); a sine at 0.03 + 7 x (P1 / 255)² Hz; the corner sweeps 180 Hz to 4.1 kHz at P2 127, 720 Hz at 0 | UG pp.36-37 (six stages, high and low feedback) | documented; the numbers an estimate | `Fx.h:Fx::run` |
| Flangers | through zero against a copy at mid-sweep; Flanger 1 feedback 0.86 over a 0.2 ms base, Flanger 2 none over 0.6 ms; sweep 0.2 + 6.5 x P2 / 127 ms; a sine at 0.02 + 6 x (P1 / 255)² Hz | UG p.37 | documented; the numbers an estimate | `Fx.h:Fx::run` |
| Width | the flangers and phasers run the right LFO 90° ahead | Razmo (topic 2794) | estimate | `Fx.h:Fx::run` |
| P1 steps | a new whole P1 value restarts the LFO of Phaser High, Phaser Low and Flanger 1 | guyaguy (topic 2794) | estimate | `Fx.h:Fx::set` |
| Reverb | a mono sum into four allpasses and eight lines with a Householder mix, each line moving 6 samples at 0.3 to 0.79 Hz; even lines left, odd right | UG p.37 (size and colour only) | design | `Fx.h:Fx::run` |
| Reverb time | -60 dB in 0.3 + 14 x (P1 / 255)^1.6 s, up to 14.3 s; the lines lengthen up to 40 % | not published | estimate | `Fx.h:Fx::run` |
| Reverb colour | P2 0 to 42 opens a low-pass in the lines from 1.5 to 18 kHz; above, an output high-pass rises from 5 Hz to 1.9 kHz | Razmo, jurfin (topic 2794: a tilt) | estimate | `Fx.h:Fx::run` |
| Ring Mod, tracking | from P2 1: OSC 1's pitch on the layer's lowest gated voice, x 2^((P1 - 128) / (P1 < 128 ? 21.33 : 32)), 1/64 at 0 to 15.6 at 255; with no key, the last pitch | UG p.39; Edisyn (the switch); maxter (topic 2794, OSC 1) | documented; the numbers an estimate | `Fx.h:Fx::run`; `Engine.cpp:chunk` |
| Ring Mod, fixed | a sine at 4 Hz x 2^(10.32 x P1 / 255), to 5.12 kHz, the right side 90° ahead; P1 0 is a tremolo | UG p.39; Razmo, jurfin (topic 2794) | documented; the numbers an estimate | `Fx.h:Fx::run` |
| Distortion | gain 1 + 60 x (P1 / 255)^10, up to 35.7 dB (x2 at 170), a soft clip, a one-pole low-pass at 800 x 2^(4.3 x P2 / 127) Hz, and a trim of 1.4 / (1 + 0.35√gain) | Montyrivers, jurfin (topic 2794: clean to about 75 %) | estimate | `Fx.h:Fx::run` |
| HP Filter | 2-pole state-variable, cutoff 30 + P1 x (2.5 + 0.139 P1) Hz (to 9.7 kHz), Q 0.5 + 9 x P2 / 127, the output soft-clipped | creativespiral (Gearspace 1134163); Montyrivers (topic 2794: P1 6 to 18 lifts 50 to 120 Hz) | estimate | `Fx.h:Fx::run` |

## Clock and arp

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| BPM | 30 to 250 a layer, default 120; it drives the layer's arp, both sequencers, synced LFOs and synced delays | UG p.44, p.53 | documented | `Engine.cpp:clockChunk` |
| CLOCK DIVIDE | steps a beat: Half 0.5, Quarter 1, 8th, 8 Half and 8 Swing 2, 8 Trip 3, 16th, 16 Half and 16 Swing 4, 16 Trip 6, 32nd 8, 32 Trip 12, 64 Trip 24 | UG p.44, p.53; firmware (64 Trip, where the guides print 16) | documented; 64 Trip measured | `Engine.cpp:DIV_SPB` |
| Swing | the first step of each pair takes 58.3 % in the Half divides, 66.7 % in the Swing divides | not published | estimate | `Engine.cpp:DIV_SWING` |
| HOST SYNC | on (the default), both layers take the host's tempo and, while it plays, its position, as a Rev2 follows MIDI clock; with no host tempo, each layer keeps its BPM | UG p.14, p.53 | design | `src/PluginProcessor.cpp:processBlock`; `Engine.cpp:host` |
| Clock start | the first arp note and the gated sequencer's start restart the clock, unless the host plays under HOST SYNC | staff (topic 1752: the arp keeps its first key's phase) | estimate | `Engine.cpp:layerKey` |
| TAP TEMPO | sets BPM after 2 taps, averaging up to 5, starting over after 2 s; the LED lights for the first half of each beat | UG p.44 (at least 4 taps) | design | `src/PluginEditor.cpp:Panel::build`; `Engine.cpp:clockBeat` |
| Arp modes | Up, Down, Up+Down, Random, Assign (the order the keys go down); Up+Down plays each end once, and Random can repeat a note | UG p.43; P08 p.31 | documented; the ends and repeats an estimate | `Engine.cpp:arpStep` |
| Range | 1 to 3 octaves, one pass an octave, so a chord wider than an octave leaves pitch order; Assign plays each key, then its octaves; notes above 127 drop by octaves | P08 p.31; UG p.44 | documented; the rest an estimate | `Engine.cpp:arpStep` |
| Repeats | stored n plays each note n + 1 times | UG p.44 (lists 1 to 3 for four values) | estimate | `Engine.cpp:arpStep` |
| Notes | each plays at its key's latest velocity for half a step; a latched key pressed again keeps its place | P08 p.31 (a key sounds once) | documented (one source); the rest an estimate | `Engine.cpp:arpRebuild`, `clockChunk` |
| Keys | the first key after all are up plays at once; added keys join at the next step | UG pp.40-41 | documented (one source) | `Engine.cpp:layerKey` |
| HOLD with the arp | let-go keys keep playing and new keys join; with Relatch a new chord replaces the old at the next step, while the walk and clock carry on | UG p.40, p.44 | documented (one source); the walk an estimate | `Engine.cpp:layerKey` |
| Sustain pedal | latches the arp while down, as the Rev2's Arp Hold Mom; a new chord after the keys are up ends the latch | UG p.42; andy_seq (topic 2988) | estimate | `Engine.cpp:layerKey` |
| Sequencers | poly PLAY silences the arp; with the arp on, keys never start the gated sequencer, but in Key Step each arp note steps it | UG p.40, p.45; OS log 1.1.5.9.7 | documented (one source); the gated part an estimate | `Engine.cpp:layerKey`, `arpStep` |
| Layers | in STACK both arps take every key; in SPLIT each its side | UG p.6 (an arp a layer) | estimate | `Engine.cpp:noteOn` |
| UNISON | each arp note plays a stack of UNISON MODE + 1 voices, or one voice with CHORD set | not published | estimate | `Engine.cpp:playNote` |

## Gated sequencer

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| Tracks | four of 16 steps a layer: 0 to 125 a value, 126 RESET, 127 REST on track 1 (127 on tracks 2 to 4 loads as 0) | UG pp.49-50; P08 pp.25-27 | documented; the load an estimate | `Params.h:gatedValue` |
| Lengths | each track loops at its RESET; the count wraps at 720720, which every length divides | P08 p.26; UG p.50 | documented | `Engine.cpp:gatedStep` |
| REST | its step strikes nothing and track 1 keeps its value; every track still advances | P08 pp.26-27 | documented (one source); the value an estimate | `Engine.cpp:gatedStep` |
| Destinations | the 52 destinations; tracks 2 and 4 add Slew. A track adds its value in the destination's units | UG p.94; topic 7864 (a user) | documented; the units an estimate | `Engine.cpp:modulate` |
| Slew | track 2 slews track 1, track 4 track 3, with a time constant of 2 ms x 2^(value / 12.5): 62 ms at 62, 2 s at 125 | UG pp.51-52 (higher is slower) | documented; the time an estimate | `Engine.cpp:chunk` |
| Normal, No Reset | each step strikes the envelopes and releases them halfway; a new note restarts Normal at step 1, while No Reset carries on (its clock still restarts) | UG pp.50-52; P08 p.25, p.29 | documented; the clock an estimate | `Engine.cpp:layerKey`, `clockChunk` |
| No Gate, No Gate/No Reset | the keys gate the envelopes; No Gate restarts at step 1 | UG p.53; P08 p.29 | documented | `Engine.cpp:layerKey` |
| Key Step | each key down advances one step and strikes the held keys' envelopes | UG p.53; P08 p.29 | documented; the strike an estimate | `Engine.cpp:gatedStep` |
| Running | while a key is held and Seq Play is on; a gated Rev2 program loads with Seq Play on | UG p.50 | documented (one source) | `Engine.cpp:layerKey`; `Rev2Syx.cpp:layerFrom` |
| Several keys | one count and one set of values a layer; users hear each voice keep its own | P08 p.29 (one playhead); UG p.52 (one per note); topics 3449, 3736 | estimate | `Engine.cpp:modulate` |

## Poly sequencer

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| Size | 64 steps of up to six notes a layer, each with a velocity | UG p.45 | documented (one source) | `Params.h:SeqData` |
| Playback | PLAY steps it on the layer's clock; notes play at their stored velocity for half a step; PLAY starts it only in `ST_POLY` | UG pp.45, 47-48, 50 | documented (one source); velocity and length an estimate | `Engine.cpp:polyStep`, `seqPlay`, `clockChunk` |
| Ties | a tie in slot 1 holds the step before; in slots 2 to 6 it plays as a rest | UG p.47 | documented (one source); slots 2 to 6 an estimate | `Engine.cpp:polyStep` |
| Length | on load, to the last step with a note, a tie or a slot-1 rest | the Rev2 bank | estimate | `Rev2Syx.cpp:layerFrom` |
| Recording | RECORD with the sequence stopped starts at step 1 and rewrites each step it reaches; the steps after stay, and the length grows to cover the steps recorded; a chord is a step, and notes added while a key stays down join it; the panel has REST, TIE and BACK; step 64 wraps to 1 | UG pp.47-48 | documented (one source); the rewrite, length and wrap an estimate | `Engine.cpp:seqRecord`, `layerKey` |
| RECORD while playing | held, a key transposes every playing sequence by its distance from middle C, from the next step; the key does not sound, notes past 0 to 127 drop, and the transpose lasts until PLAY stops (a program change keeps it). The panel's RECORD holds while it is down; NRPN 16383 on holds and off lets go | UG p.48 | documented (one source); the layers, the silent key, the range and how long it lasts an estimate | `src/PluginProcessor.cpp:handleMidi`, `nrpnIn`; `Engine.cpp:seqTranspose`, `polyStep` |
| Program change | PLAY plays on into the new program's poly sequences, in each layer the new program plays with one; a layer that starts takes the playing layer's step, clock and transpose | UG p.46 | documented (one source); the step, clock and layers an estimate | `Engine.cpp:setProgram` |
| EDIT LAYER in SINGLE | switching EDIT LAYER in SINGLE stops PLAY on the old layer | none | estimate | `Engine.cpp:setProgramParam` |
| Project state | saving a project with PLAY on restores with PLAY on; recalling a program keeps PLAY off unless already running | UG p.46 (recall); none (project) | documented (one source) on recall; project restore an estimate | `src/PluginProcessor.cpp:setStateInformation`, `setEngineProgram` |
| PLAY off | stops the sequence and turns its layer's Arp On off until a recall; Seq On, which the stop clears, is also the gated sequencer's switch | UG p.46 | documented (one source); its layer only an estimate | `Engine.cpp:seqPlay` |
| HOLD and the pedal | sustain the sequence's notes | none | estimate | `Engine.cpp:stopNote` |
| UNISON | one stack a step, on the note the key mode picks; Last takes the last slot's | UG p.54 | documented (one source); the pick an estimate | `Engine.cpp:polyStep` |

## Unison and key modes

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| UNISON | the layer plays one note at a time on a stack of voices | UG p.54 | documented (one source) | `Engine.cpp:unisonUpdate` |
| UNISON MODE | 0 to 23 stack 1 to 24 voices, 24 plays CHORD; a Rev2 stores 0 to 15 and chord 16, which loads as 24 | UG p.65 | documented; 17 to 24 voices a design | `Params.h:UNI_CHORD` |
| Voices | at most the layer's share (24 in SINGLE, 12 in STACK and SPLIT); a strike takes the share's first voices, which keep their pan places | research (the halving); UG p.28 | estimate | `Engine.cpp:unisonUpdate` |
| DETUNE | 0 to 16, 2.5 cents a step, the same on both oscillators. Classic spaces the voices evenly from -1 to +1, so 16 spans ±40 cents. Analog Full puts voice k (from 0) at ±k / (N - 1) with deterministic per-card interior dispersion (`±0.26 / (N - 1)`) so stacked voices avoid uniform comb nulls, and two voices at -0.32 and +0.68; Analog 60% (the default) uses 0.6 times that. A stack with NOTE RESET on both oscillators uses Classic | topic 3203; 8-voice unison dispersion captures | estimate | `Engine.cpp:uniNorm`, `voiceChunk`; `AnalogUnison.h:detune` |
| KEY MODE | Low, High, Last, Low R, High R, Last R, in UNISON only; Last is the latest key still held | UG p.56, p.66 | documented; Last an estimate | `Engine.cpp:unisonUpdate` |
| Strikes | the R modes strike on each key down, the plain modes on the first key only; a key let go never strikes, and the stack returns to a held key with its envelopes running | UG p.56; research (the plain modes) | documented; the rest an estimate | `Engine.cpp:layerKey`, `unisonUpdate` |
| CHORD | UNISON pressed with keys held stores up to 16 notes; single keys then play the chord, a voice a note, no detune; a Rev2 program holds 4 | UG p.55; the Rev2 bank | documented (one source); the size and voices an estimate | `Engine.cpp:unisonChord` |

## MIDI-driven controllers

| What | Value | Source | Tier | Code |
|---|---|---|---|---|
| Velocity | velocity / 127, with no curve; a Rev2 skips its curve for MIDI velocity too | support (topic 3203) | documented (one source) | `src/PluginProcessor.cpp:handleMidi` |
| Bend | (v - 8192) / 8192 x PITCH BEND RANGE (0 to 12 semitones both ways, default 7) | UG p.61, p.65 | documented; linear an estimate | `src/PluginProcessor.cpp:handleMidi` |
| CC 1, 2, 4, 11 | the Mod Wheel, Breath, Foot and Expression sources, linear | UG p.84 | documented; linear an estimate | `src/PluginProcessor.cpp:handleMidi` |
| Pressure | channel pressure reaches every voice; a key's poly pressure, after TRANSPOSE, only that key's voices and unison stack, not arp or sequencer notes; the Pressure source takes the larger | UG p.62, p.83 (poly pressure received; no effect given) | documented (one source); poly pressure an estimate | `Engine.cpp:pressure`, `polyPressure` |
| CC 7 | a MIDI volume that scales MASTER VOLUME before its square law; not saved, and it leaves the knob alone | UG p.84 (it combines with the other volumes) | documented; the law an estimate | `src/PluginProcessor.cpp:processBlock` |
| CC 74 | brightness: adds 0 to 127 CUTOFF steps, held to 164 | UG p.84; P08 pp.40-41 | documented; the depth an estimate | `Engine.cpp:voiceChunk` |
| CC 64 | at 64 or more, keys let go stay gated until it lifts | UG p.84; P08 p.41 | documented | `Engine.cpp:sustain` |
| HOLD | the panel button: notes let go sustain; not program data | UG p.59; KnobKraft and Edisyn store no byte for it | documented (one source); not stored an estimate | `Engine.cpp:hold` |
| CC 120, 123 | 120 silences every voice, empties the effects and stops the poly sequencers; 123 releases every note | UG p.84 | documented | `Engine.cpp:panic`, `allOff` |
| CC 121 | clears bend, wheel, both pressures, breath, foot, expression, brightness and sustain; MIDI volume to full | UG p.84 | documented | `src/PluginProcessor.cpp:handleMidi` |
| Program change | with bank select, picks program (MSB x 128 + LSB) x 128 + number; a change or recall sets EDIT LAYER to A | UG p.6 | documented (one source) | `src/PluginProcessor.cpp:programChange` |
| EDIT LAYER | one state, which the panel, the host's edit_b and the engine follow every block | UG p.6 | design | `src/PluginProcessor.cpp:syncEditLayer` |
| NRPN and CCs | the Rev2's NRPNs and CC chart, on the edit layer; layer B's NRPNs add 2048; 4190 sets the edit layer, 1088 and 4188 (a user's report) Seq Play, 16383 Seq Rec; an RPN ends an NRPN | UG pp.89-94 | documented; the RPN rule an estimate | `src/PluginProcessor.cpp:nrpnIn`; `Rev2Midi.cpp:CHART` |
| TRANSPOSE | -2 to +2 octaves on received notes; not program data | UG p.58 | documented (one source) | `src/PluginProcessor.cpp:handleMidi` |

The engine leaves out these Rev2 features:

| What | The Rev2 | The engine | Source |
|---|---|---|---|
| Master tune | Coarse ±12 semitones, Fine ±50 cents | A4 is 440 Hz | UG p.14 |
| Tunings | 17 tables | equal temperament | UG pp.74-77 |
| Velocity and pressure curves | 8 and 4 | linear | UG p.16 |
| MIDI clock, Beat Sync | clock modes; the arp can wait for the beat | HOST SYNC; the arp starts at the key | UG p.14, p.41 |
| MIDI out | the arp's and sequencers' notes | none | UG p.42 |
| Multi Mode | two channels, two programs' A layers | one program on every channel | UG pp.15-16 |
| Outputs | Global Mono; the B jacks carry layer B | one stereo pair | UG p.13, p.16 |
| Pedals | Sustain Arp, Foot Assign, Polarity, Seq Pedal Mode | CC 64 sustains; CC 4 is Foot only | UG pp.18-19 |
| Poly sequence NRPNs | 276 to 1043 (layer B 2324 to 3091) set each step's notes and velocities | not received; a dump or RECORD fills the sequence | UG p.94 |
| Global NRPNs | 4096 to 4121 and 4190 set the global settings | only 4190, the edit layer | UG p.89 |

## '08 mode

A program read from an '08 dump carries `fromP08`. `P08Program.cpp:p08ToProgram` starts from the Basic Program and
copies each field the two synths share; these rows are what differs.

| What | In '08 mode | Source | Tier | Code |
|---|---|---|---|---|
| Missing parts | the sub, NOTE RESET, effect, poly sequencer, chord, Repeats, Relatch and Pan Mod Mode keep the Basic Program's values | P08 pp.13-15, p.45; the Rev2 bank's A/D Test import | documented | `P08Program.cpp:p08ToProgram` |
| Shapes | 0 Off, 1 Saw, 2 Triangle, 3 Saw/Tri, 4 to 103 a pulse of width b - 4 | P08 p.14, p.45 | documented | `P08Program.cpp:makeFields` |
| SHAPE MOD | reaches only the pulse, and modulation moves it a quarter step a unit, as in Rev2 programs; a pulse below width 0.5 or from 98.5 is off, under modulation too, and AUDIO MOD counts it as off | andy_seq (topic 1573); P08 p.14 | documented; the quarter step and the modulated ends an estimate | `Engine.cpp:voiceChunk` |
| OSC SLOP | 0 to 5, doubled on load | factory conversion of A/D Test and Filter Test | measured | `P08Program.cpp:makeFields` |
| Noise | twice the gain | Fuseball (topic 2712: '08 18 matches Rev2 36) | estimate | `Engine.cpp:voiceChunk` |
| GLIDE | on when either glide is above 0 | P08 p.14 (no switch) | documented | `P08Program.cpp:decodeLayer` |
| Glide A modes | outside UNISON, they glide on every note | P08 p.19 (legato in UNISON only) | documented (one source); outside an estimate | `Engine.cpp:startVoice` |
| LFO rates | 0.033 Hz at 0, 8.176 Hz at 90, then a semitone a step to 261.63 Hz at 150; Dafonk's points from 20 to 80 | P08 p.17; REEVES (Dafonk) | documented; 1 to 89 an estimate | `Engine.cpp:lfoHz` |
| LFO fields | FREQ 151 to 166 load as CLK SYNC at FREQ 9 x (s - 151) + 4; Sawtooth and Reverse Sawtooth trade places | P08 p.17 | documented; the FREQ map an estimate | `P08Program.cpp:makeFields` |
| Destinations | 0 to 5 stay; 6 to 43 move up one, past the Rev2's Sub Osc, so pulse widths become shapes; 48 is Slew on tracks 2 and 4; others are Off | P08 pp.36-37, p.50; Edisyn (48, where the manual's list gives 44) | documented; Slew's number an estimate | `P08Program.cpp:destOf` |
| Slots | four, into slots 1 to 4 | P08 p.18 | documented (one source) | `P08Program.cpp:makeFields` |
| Unison | Unison Mode 0 is one voice; 1 to 4 stack all voices (8, or 4 a layer in STACK and SPLIT) at DETUNE 0 to 3 | P08 p.20, p.23 | documented; 4 a layer and the detune an estimate | `P08Program.cpp:makeFields` |
| Key Mode | the '08's order (Low, Low R, High, High R, Last, Last R) maps onto the Rev2's | P08 p.20; the '08 bank | documented | `P08Program.cpp:makeFields` |
| Arp | Arp Mode carries the range (5 to 9 two octaves, 10 to 14 three) and puts Assign before Random | P08 p.21, p.31 | documented | `P08Program.cpp:makeFields` |
| Gated sequencer | on sets Seq Play and the gated type | P08 p.27 | documented (one source); the type an estimate | `P08Program.cpp:makeFields` |
| Envelopes | the Rev2's times and curves | Razmo (topic 3356) | estimate | `Engine.cpp:attSec`, `relSec` |
| Writing back | a poly sequence, an effect or any field the '08 lacks shows as a loss | none | design | `P08Program.cpp:encodeLayer` |

## What a Rev2 owner could settle

| Estimate | The measurement that settles it |
|---|---|
| SHAPE MOD on Saw, Saw+Tri, Triangle | scope captures of each wave at SHAPE MOD 0, 25, 50, 75 and 99 |
| KEY off pitch | a tuner on an oscillator with KEY off, at FREQ 24 and 60 |
| OSC MIX law | the RMS of two identical saws at OSC MIX 0, 32, 64, 96 and 127 |
| OSC SLOP | a held note's pitch, logged for 60 s at OSC SLOP 10, 64 and 127 |
| Glide | one- and four-octave glide times at 16, 32, 64, 96 and 127, in Fixed Rate and Fixed Time |
| Cutoff at KEY AMOUNT 0 | a tuner on self-oscillation at CUTOFF 93 (440 or 220 Hz), then KEY AMOUNT 32 on note 60 |
| 4-pole resonance | noise through the filter at RESONANCE 0, 25, 51, 64, 96 and 115, reading the peak, and the lowest setting that sings |
| Filter ENV AMOUNT | the pitch of self-oscillation at CUTOFF 24, SUSTAIN 127, amount +32 |
| AUDIO MOD | a self-oscillating filter under an Osc 1 square at AUDIO MOD 64 and 127, and with Osc 1 Off |
| VCA and PROGRAM VOLUME | the output level at VCA LEVEL 32, 64, 96, 127 and PROGRAM VOLUME 127, 96, 64, 32 |
| PAN SPREAD | each voice's left and right level at 64 and 127 |
| DECAY and RELEASE | each stage's fall at 0, 16, 32 and on to 127, on the amp and a self-oscillating filter |
| Velocity | a filter envelope at ±64 and VELOCITY 64, played over MIDI at 1, 64 and 127 |
| LFO rates | the period at FREQ 0, 30, 60, 90, 120 and 150 |
| LFO AMOUNT off pitch | an LFO square at 127 to the cutoff, against a slot at 32 and at 127 |
| SHAPE MOD modulation | a scope on a pulse at SHAPE MOD 50 under DC at +100 in a slot (the engine plays 75) and under an LFO square at 127 |
| Gate lengths and swing | MIDI out of the arp and poly sequencer at 8 Swing and 16 Half |
| Unison detune | the beats of two- and four-voice stacks at OSC SLOP 0 and DETUNE 1, 8 and 16 |
| Stealing | 17 keys held in turn on a 16-voice Rev2: which voice the 17th takes |
| Reverb | impulse responses at P1 0, 128, 255 and P2 0, 42, 85, 127 |
| CC 74 and poly pressure | a CC 74 sweep on a self-oscillating filter; poly pressure on one of two notes, with Pressure to cutoff |
| '08 import | '08 programs with shapes 2 and 3, Unison Mode 1 to 4, synced LFOs, each arp mode and Slew at 44 and 48, sent to a Rev2 and dumped back |
