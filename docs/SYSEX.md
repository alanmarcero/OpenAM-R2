# The program formats

This is what OpenAM-R2 knows about the Prophet '08's and the Rev2's program dumps, and where each fact comes from.
The code is `dsp/DsiPack.h` (packing), `dsp/P08Syx.cpp` (the '08's dumps) and `dsp/Rev2Syx.cpp` (the Rev2's).
`tests/sysex_tests.cpp` checks them against Alan's bank and, when it gets their paths, the two factory banks.

## Sources

| Name | What it is |
|---|---|
| '08 manual | Prophet '08 Operation Manual 1.3: the program table (pp.45-49) and the SysEx pages (pp.51-54) |
| Rev2 guide | Prophet Rev2 User's Guide 1.2.4: the NRPN table (pp.91-94) and the SysEx pages (pp.95-98) |
| Tetra manual | DSI Tetra Operation Manual 1.3, the '08's sibling with the same 384-byte program |
| OS 2.3 | the '08 Keyboard and Module OS 2.3 ReadMe files |
| Edisyn | Edisyn's editors for both synths: `DSIProphet08.java`, `SequentialProphetRev2.java` |
| KnobKraft | KnobKraft Orm: `DSI_Prophet_08.py`, `Rev2Patch.cpp`, `Rev2.cpp` and its Rev2 init dump |
| shimpe | sc-prophet-rev2: `ScProphetRev2.sc`, `NrpnTable.sc` |
| Patch Base | Patch Base's Rev2 tables: `program.csv`, `fx-sync-times.csv` |
| forum 2056 | Sequential forum, "Analyzing the REV2 SysEx structure" (2017-2018) |
| forum 2712 | Sequential forum, "Differences when importing P'08 programs" |
| Alan's bank | `presets/Alan-M_Prophet_08_Patches_rev4.syx`: 128 '08 program dumps |
| '08 factory | Sequential's `Prophet_08_Programs_v1.0.syx`: 256 '08 program dumps |
| Rev2 factory | Sequential's `Rev2_Programs_v1.0.syx`: 512 Rev2 program dumps |

Sequential's two banks are not in the repo. The tests take their paths as arguments and skip what is missing.

An '08 field counts as known when the '08 manual's table and an editor written against a real '08 (Edisyn,
KnobKraft) agree on it, or when a test vector shows it. Sequential never published the Rev2's byte layout, so a
Rev2 field counts as known when two of the three editors agree on it.

The test vectors are two '08 factory programs that Sequential converted into Rev2 factory programs: A/D Test ('08
bank 1 program 126, Rev2 bank 3 program 127) and Filter Test ('08 1/127, Rev2 3/125). Filter Test's layer A also
carries hand edits that no rule makes: a mono delay (mix 50, parameters 85 and 0) and LFO 1 at frequency 41, square,
to Pan, with amount 0.
Bank and program numbers in this file are the dump bytes; the synths show each one plus one.

## Messages

| Message | Prophet '08 | Rev2 | Sources |
|---|---|---|---|
| program dump | `F0 01 23 02 <bank 0-1> <program 0-127> <439 packed> F7`, 446 bytes | `F0 01 2F 02 <bank 0-7> <program 0-127> <2339 packed> F7`, 2346 bytes | manual, guide, the three banks |
| edit buffer dump | `F0 01 23 03 <439 packed> F7`, 444 bytes | `F0 01 2F 03 <2339 packed> F7`, 2344 bytes | manual, guide, Edisyn, forum 2056 |
| program request | `F0 01 23 05 <bank> <program> F7` | `F0 01 2F 05 <bank> <program> F7` | manual, guide |
| edit buffer request | `F0 01 23 06 F7` | `F0 01 2F 06 F7` | manual, guide |
| global request | `F0 01 23 0E F7` | `F0 01 2F 0E F7` | manual, guide |
| global dump | `F0 01 23 0F <38 nibbles> F7`, sent only | `F0 01 2F 0F <data> F7`, encoding unsettled | manual, guide, Edisyn, shimpe |
| device inquiry | `F0 7E <channel> 06 01 F7` | the same | manual, guide |
| inquiry reply | `F0 7E <ch> 06 02 01 23 00 00 00 <version> <voice LS> <voice MS> F7` | `F0 7E <ch> 06 02 01 2F 01 00 00 <version> F7` | manual, guide |

- The Rev2 guide's dump table gives bank 0-9 and program 0-99 and prints the program byte twice. Its request page
  gives bank 0-7 and program 0-127, and every factory dump has one program byte. The data and the request page win.
- The guide's edit buffer table prints a stray byte before the data. Edisyn reads the data right after `03`, and a
  forum analyst measured 2344 bytes for the whole message.
- An '08 Special Edition answers the inquiry with 24 in place of 23.
- The Rev2 guide calls its global dump 50 nibbles for 25 globals. Edisyn reads plain bytes at 29 positions and shimpe
  at 28. OpenAM-R2 needs no global dump.

OpenAM-R2 reads program and edit buffer dumps from both synths and skips every other message.

## Packing

Both synths pack 7 data bytes into 8 MIDI bytes. The first MIDI byte of each group holds bit 7 of the data bytes,
bit k for data byte k; the other 7 hold the data bytes' low 7 bits.

| | Program bytes | Packed bytes | Last group |
|---|---|---|---|
| Prophet '08 | 384 | 439 | header and 6 bytes |
| Rev2 | 2046 | 2339 | header and 2 bytes |

The last group's header uses only the bits of the bytes it carries. KnobKraft's Rev2 init dump sets an unused bit
there, so the decoder ignores unused bits. All 896 dumps in the three banks unpack and pack again to the same bytes.

## Banks and program numbers

- The '08 has 2 banks of 128 programs. It shows Bank 1-2 and Program 1-128 for the bank bytes 0-1 and program bytes
  0-127. CC 32 values 0 and 1 select the banks. ('08 manual pp.5, 40, 44)
- The Rev2 has 8 banks of 128: user banks U1-U4 at bank bytes 0-3 and factory banks F1-F4 at 4-7. As shipped,
  U1-U4 equal F1-F4. (Rev2 guide pp.1, 96; Edisyn alone for the order of the bank bytes)
- Alan's bank holds 128 program dumps with bank byte 1 and program bytes 0-127 in order: the '08's Bank 2,
  Programs 1-128.

## The '08 program: 384 bytes

Layer A uses bytes 0-199 and layer B adds 200. Each byte's offset is its NRPN number. The '08 manual's table and
Edisyn agree on every field below, except the two that the manual swaps (95 and 96).

| Bytes | Field | Values |
|---|---|---|
| 0-4 | osc 1: frequency, fine, shape, glide, key track | 0-120 semitones; 0-100 is -50 to +50 cents; shape below; 0-127; 0-1 |
| 5-9 | osc 2: the same five | |
| 10 | sync | 0-1 |
| 11 | glide mode | 0 fixed rate, 1 fixed rate auto, 2 fixed time, 3 fixed time auto |
| 12 | osc slop | 0-5 |
| 13, 14 | osc mix, noise | 0-127 |
| 15-19 | cutoff, resonance, key amount, audio mod, poles | 0-164 in semitones; 0-127; 0-127; 0-127; 0 is 2-pole, 1 is 4-pole |
| 20-26 | filter envelope: amount, velocity, delay, attack, decay, sustain, release | amount 0-254 (127 is 0); the rest 0-127 |
| 27-29 | VCA initial level, output spread, voice volume | 0-127 |
| 30-36 | VCA envelope: amount, velocity, delay, attack, decay, sustain, release | 0-127 |
| 37-56 | LFO 1-4, five bytes each: frequency, shape, amount, destination, key sync | 0-166 (151-166 sync to the clock); shape below; 0-127; 0-43; 0-1 |
| 57-64 | envelope 3: destination, amount, velocity, delay, attack, decay, sustain, release | 0-43; amount 0-254; the rest 0-127 |
| 65-76 | mod slots 1-4, three bytes each: source, amount, destination | 0-20; 0-254; 0-43 |
| 77-80 | gated sequencer tracks 1-4: destination | 0-43; tracks 2 and 4 also take Seq Slew |
| 81-90 | mod wheel, pressure, breath, velocity, foot: amount, destination | 0-254; 0-43 |
| 91-94 | BPM, clock divide, pitch bend range, sequencer trigger | 30-250; 0-12; 0-12 semitones; 0-4 |
| 95 | unison mode | 0 one voice, 1 all voices, 2-4 all voices with detune 1-3 |
| 96 | key mode | 0 low, 1 low retrigger, 2 high, 3 high retrigger, 4 last, 5 last retrigger |
| 97 | arpeggiator mode | 0 up, 1 down, 2 up/down, 3 assign |
| 98-101 | envelope 3 repeat, unison, arpeggiator, gated sequencer | 0-1 each |
| 102-117 | unused | 0 in every program of both banks |
| 118 | split point, program level | 0-127, 60 is C3 |
| 119 | keyboard mode, program level | 0 normal, 1 stack, 2 split |
| 120-183 | gated sequence, 4 tracks of 16 steps | 0-125 a value, 126 reset, 127 rest (track 1 only) |
| 184-199 | name | 16 ASCII characters |
| 200-301, 320-383 | layer B: bytes 0-101 and 120-183 | |
| 302-317 | unused | 0 everywhere |
| 318, 319 | not in the manual | stale copies of 118 and 119; equal to them in 291 and 276 of the 384 programs |

Osc shape: 0 off, 1 sawtooth, 2 triangle, 3 sawtooth/triangle, 4-103 pulse with width 0-99 (54 is a square).
LFO shape: 0 triangle, 1 reverse sawtooth, 2 sawtooth, 3 square, 4 random.
LFO sync (151-166): 151 is one cycle per 32 steps and 166 is 16 cycles per step ('08 manual pp.17, 47).

In normal keyboard mode all 8 voices play one layer, and Edit Layer B picks which. Stack plays A on voices 1-4 and
B on 5-8. Split plays A below the split point on voices 1-4 and B above it on 5-8. ('08 manual pp.5, 23)

### Where the '08 manual is wrong or silent

- The table swaps 95 and 96. Byte 96 holds 5 in 306 of the 768 layers of both banks and byte 95 never exceeds 4.
  Edisyn notes "The Prophet documentation has these two backwards, as verified by Sequential". The test vectors
  agree: 96 = 4 arrives on the Rev2 as key mode last, and 95 = 2 as unison.
- LFO amount: the text says 0-100; the table, Edisyn and the data say 0-127.
- Arpeggiator mode: the table gives 0-3, but the text lists 15 modes and OS 2.3 changed the mode list. The Tetra
  numbers the same 15 modes 0-14. Neither bank uses a mode above 3. Best estimate: Tetra order.
- Seq Slew: the text adds it for tracks 2 and 4, but the table gives no number. Edisyn and the Tetra table put it
  at 48. Neither bank uses it.
- LFO sync 162: the table says one cycle per three steps, the text three cycles per step. Its neighbors (161 two
  per step, 163 four per step) fit the text.

## The Rev2 program: 2046 bytes

Layer A uses bytes 0-1023 and layer B adds 1024. KnobKraft, Edisyn and shimpe agree on every offset that two or more
of them name, and every named field holds an in-range value in all 512 factory programs. A Sequential staff member
wrote that OS updates put new parameters into unused bytes and never move old ones (forum 2056).

| Bytes | Field | Values |
|---|---|---|
| 0-13 | osc 1 and osc 2 in pairs (even byte osc 1): frequency, fine, shape, shape mod, glide, key track, note reset | 0-120; 0-100; shape below; 0-99; 0-127; 0-1; 0-1 |
| 14-21 | osc mix, sub osc, noise, sync, glide mode, glide on, pitch bend range, slop | 0-127; 0-127; 0-127; 0-1; 0-3 as the '08; 0-1; 0-12; 0-127 |
| 22-29 | cutoff, resonance, key amount, audio mod, poles, VCA level, program volume, pan spread | 0-164; then 0-127 except poles 0-1 |
| 30, 31 | envelope 3 destination, repeat | 0-52; 0-1 |
| 32-34 | envelope amounts: filter, VCA, envelope 3 | 0-254 (127 is 0); 0-127; 0-254 |
| 35-52 | velocity, delay, attack, decay, sustain, release, each as a filter, VCA, envelope 3 triple | 0-127 |
| 53-76 | LFO 1-4: frequency, shape, amount, destination, clock sync, key sync, each as a run of four | 0-150; shape below; 0-127; 0-52; 0-1; 0-1 |
| 77-100 | mod slots 1-8: source, amount, destination, each as a run of eight | 0-22; 0-254; 0-52 |
| 101-110 | mod wheel, pressure, breath, velocity, foot: amount, destination | 0-254; 0-52 |
| 111-114 | gated sequencer tracks 1-4: destination | 0-52; tracks 2 and 4 0-53 (53 is Seq Slew) |
| 115-121 | effect type, on, mix, parameter 1, parameter 2, clock sync, sync rate | 0-13; 0-1; 0-127; 0-255; 0-127; 0-1; 0-10, 0 is a 16th and 10 a whole note |
| 122-124 | key mode, unison on, unison mode | 0-5; 0-1; 0-15 is 1-16 voices, 16 is chord |
| 125-129 | not named by any source | chord memory, best estimate |
| 130-139 | BPM, clock divide, arp mode, arp range, arp repeats, arp relatch, arp on, sequencer start/stop, sequencer trigger, sequencer type | 30-250; 0-12; 0-4; 0-2; 0-3; 0-1; 0-1; 0-1; 0-4; 0 gated, 1 poly |
| 140-203 | gated sequence, 4 tracks of 16 steps | as the '08 |
| 208, 209 | unison detune, pan mode | 0-16; 0 alternate, 1 fixed |
| 231, 232 | A/B mode, split point, program level (layer A only) | 0 single, 1 stack, 2 split; 0-120 |
| 235-254 | layer name | 20 ASCII characters, padded with spaces |
| 256-1023 | poly sequence, 6 tracks of 64 steps | below |

Osc shape: 0 off, 1 sawtooth, 2 sawtooth+triangle, 3 triangle, 4 pulse. With pulse, shape mod is the width and 50
is a square (Rev2 guide p.21).
LFO shape: 0 triangle, 1 sawtooth, 2 reverse sawtooth, 3 square, 4 random (Rev2 guide p.32).
Key mode: 0 low, 1 high, 2 last, 3 low retrigger, 4 high retrigger, 5 last retrigger.
Effect type: 0 off, 1 mono delay, 2 stereo delay, 3 BBD delay, 4 chorus, 5 high phaser, 6 low phaser, 7 phaser
mst, 8 flanger 1, 9 flanger 2, 10 reverb, 11 ring mod, 12 distortion, 13 high-pass filter (Rev2 guide pp.36-37).
Arp mode: 0 up, 1 down, 2 up/down, 3 random, 4 assign; arp range 0-2 is 1-3 octaves.
Clock divide: the '08's 13 values, 0 half note to 12 sixty-fourth triplets.

Track t (1-6) of the poly sequence keeps its notes at 256 + 128(t-1) + s and its velocities at 320 + 128(t-1) + s,
for step s = 0-63 (Rev2 guide p.94; the three editors agree). A note byte holds the MIDI note, with bit 7 set for a
tie. A velocity byte holds 128 + velocity for a played note, 128 for a step that starts no note (a rest or a tie),
and below 128 for an unused slot. The sequence ends before the first step whose track 1 velocity byte is below 128:
that reading gives the factory bank's common lengths of 16, 24 and 32 steps (measured; one source for the meaning).

The dump stops at byte 2045, so layer B track 6's velocities for steps 63 and 64 never travel. Forum users and
Edisyn call it a firmware bug.

### Where the sources disagree

- A/B mode (231): KnobKraft and Edisyn's panel give 0 single, 1 stack, 2 split; the 2017 forum analysis and shimpe
  give 1 split, 2 stack. The factory bank settles it: all 8 programs with "Split" in the name hold 2, stacked and
  layered programs hold 1, and the '08's stack program Stretch and split program Banana Split arrive as 1 and 2.
- Unison detune is byte 208 in all three editors and in the test vectors, which write '08 unison mode 2 as
  208 = 1. Byte 121 is the effect's sync rate (shimpe and Patch Base; its 0-10 fits the guide's 11 synced delay times
  and the factory data). Only Patch Base gives the order, 0 a 16th up to 10 a whole note. Synced factory delays
  use 3 and 4 most, an 8th and a dotted 8th in that order.
- Sequencer type (139): the guide's NRPN table and shimpe call NRPN 183 "Gated Seq. on/off"; KnobKraft and Edisyn
  call it the gated or poly type. The type reading fits the data: 139 is 1 in 916 of the 1024 factory layers, most
  with no gated steps, and the test vectors write an '08 program whose gated sequencer is off as 139 = 1.
- Sequencer start/stop (137): KnobKraft alone. It is 1 in 15 factory layers, all with gated steps.
- LFO 1 frequency: KnobKraft says 0-127; the guide, Edisyn, shimpe and the factory data reach 150.
- Effect parameter 2: an Edisyn comment says 0-255; KnobKraft, shimpe, the guide and the data say 0-127.
- Mod destinations: both guide editions print 54 entries, with "Osc 1 Level" at 4. The NRPN range is 0-52, and
  KnobKraft, Edisyn and the test vectors ('08 10 arrives as 11, resonance) fit 53 entries without it.

### Bytes with no known meaning

OpenAM-R2 reads none of them. The values are the factory bank's.

| Bytes | Values | Notes |
|---|---|---|
| 125-129 | 125 is 0 or 1; 126 is 0 or 60; 127-129 mostly 127 or 60 | chord programs hold interval sets such as 0, 0, 4, 7, 11; best estimate: chord memory |
| 204-207, 210-230 | 0 in both layers of every program | |
| 233 | 2 in every program | a forum analyst reports a format version, 2 on the Rev2 and 3 after the 2018 LFO fix |
| 234 | 1-25 in layer A, 0 in most B layers | |
| 255 | 100 in 511 programs | |
| 1255, 1256 | stale copies of 231 and 232 | the editors read only layer A's |

### Defaults

KnobKraft's init dump ("Basic Program", both layers equal) is the closest copy of the Rev2's basic program. The
factory program at bank 2, program 10 has a layer B named "Basic Program B" equal to it in bytes 0-234 except
program volume. Its values:
frequencies 24, fine 50, osc 1 sawtooth, osc 2 off, glides 70, key track on, pitch bend 7, cutoff 164, 4-pole,
program volume 127, envelope amounts 127 (0), VCA amount 127, VCA sustain 127, VCA release 40, LFO frequencies
134, mod and controller amounts 127 (0), effect mix 64, parameters 100, sync rate 3, BPM 120, clock divide 6,
arp mode up/down, sequencer type poly, split point 60, byte 233 = 2, byte 255 = 100.
OpenAM-R2's basic program uses these values. The dump also holds a 7-step poly sequence, from KnobKraft alone;
OpenAM-R2's basic program starts with no sequence.

The '08 has no published init dump. Its factory program "Basic Program" (bank 0, program 127) is the closest.

## From an '08 program to Rev2 fields

How an '08 layer becomes Rev2 bytes, with the evidence. Alan's column counts layers or slots in his bank.

| '08 field | Rev2 field | Rule | Evidence | Alan's bank |
|---|---|---|---|---|
| the 64 fields with the same range on both | the same field | unchanged | test vectors, both layers of both programs | all |
| gated sequence 120-183 | 140-203 | unchanged | test vectors; same encoding in both formats | one layer has the sequencer on |
| LFO frequency 0-150 | frequency, clock sync 0 | unchanged | test vectors (1, 40, 68, 99, 149) | all |
| clock divide (92) | 131 | unchanged | test vectors (0, 6) | 2 in 235 layers |
| LFO frequency 151-166 | clock sync 1 and a frequency | unknown | none | unused |
| LFO shape | LFO shape | by name: 1 and 2 swap | both lists, Edisyn's converter | reverse sawtooth once, random twice |
| osc shape 0, 1 | shape, shape mod | 0 becomes 0/0, 1 becomes 1/0 | test vectors | 262 oscillators |
| osc shape 4-103 | shape, shape mod | 4 with shape mod = value - 4 | three edited factory programs, Edisyn's converter | 224 oscillators |
| osc shape 2, 3 | shape | by name: triangle 3, saw/tri 2 | both lists, Edisyn's converter; three edited factory layers keep 2 as 2 | 20 use 2, 6 use 3 |
| slop 0-5 | slop 0-127 | doubled | test vectors (5 becomes 10), Edisyn's converter, forum 2712 | 210 layers above 0 |
| unison mode (95) | unison mode (124), detune (208) | 0 becomes (0, 0); m becomes (7, m - 1), or (3, m - 1) in a stack or split: the '08's 8 voices, 4 a layer | test vectors (0, 2), one edited factory program (3); 1 and 4 estimated. Sequential's conversion writes 15, all 16 Rev2 voices | 44 layers have unison on |
| key mode (96) | key mode (122) | by name: 0, 1, 2, 3, 4, 5 become 0, 3, 1, 4, 2, 5 | both lists, test vectors (4), edited factory programs (5) | uses 0, 4, 5 |
| destinations 0-43 | destinations | 0-5 unchanged, 6-43 plus one | test vectors, both lists | highest is 39 |
| Seq Slew | 53 | by name | estimated | unused |
| sources 0-20 | sources | unchanged | both lists, edited factory programs | uses 0-20 |
| arp mode 0-3 | arp mode, range | 0, 1, 2, 3 become 0, 1, 2, 4; range 0 | both lists | all off, mode 0 |
| gated sequencer on (101) | 137, 139 | off: 137 = 0, 139 = 1; on: 137 = 1, 139 = 0 | off: test vectors; on: estimated | one layer on |
| keyboard mode (119) | A/B mode (231) | unchanged | test vectors, five same-name programs | normal 99, stack 29 |
| split point (118) | 232 | unchanged | test vectors | 60 in 116 programs |
| 318, 319 | 1256, 1255 | copied | test vectors | |
| name 184-199 | 235-254, 1259-1278 | padded to 20; layer B gets "B" as character 20 | test vectors | all |
| none | glide on (19) | 1 when either oscillator's glide is above 0 | test vectors | 27 A and 25 B layers glide |
| none | every other Rev2 byte | the basic program's value | test vectors | all |

The 64 same-range fields are the oscillators' frequency, fine, glide and key track; sync, glide mode, mix, noise,
cutoff, resonance, key amount, audio mod, poles, VCA level, spread, volume and pitch bend range; the three envelopes'
amounts, velocities and stages; envelope 3 repeat; the LFOs' amounts and key syncs; the mod slots' amounts; the
controllers' amounts; BPM, sequencer trigger, unison and arpeggiator on.

Edisyn's own converter gets three rules wrong against the test vectors: it sends key mode 4 to 3, writes the
gated sequencer switch straight into 139, and maps Seq Slew to 52 (effect parameter 2). A forum user who imported
two '08 banks into a Rev2 reports that every value copies over unchanged except slop, which doubles (forum 2712).

### Writing an '08 program back

An '08 program keeps the 384 bytes it came from. To write it back, each '08 field keeps its original byte while
that byte still means the program's value. A changed field takes the byte closest to the new value. These values
fit no '08 byte and are listed as losses: a Rev2-only setting away from the basic program's value, a source or
destination the '08 lacks, glide switched off while a glide rate is above 0, and a poly sequence. The bytes that no
field reads (102-117, 302-317, 318 and 319) stay as they were. Every program of Alan's bank and the '08 factory
bank comes back byte for byte.

## What differs between the two formats

- Size: 384 bytes and 2046. Layer B starts at 200 and 1024.
- Names: one 16-character name per program on the '08, one 20-character name per layer on the Rev2.
- Order: '08 offsets equal NRPN numbers; Rev2 offsets do not (NRPN 164 is byte 137, 167 is 208, 183 is 139).
  The Rev2 interleaves osc 1 and osc 2, the three envelopes' stages, and the four LFOs' settings.
- Program level: split point and keyboard mode move from 118 and 119 to 232 and 231.
- New on the Rev2: sub osc, note reset, glide on, shape mod as its own byte, 8 mod slots, the effect, pan mode,
  LFO clock sync bytes, arp range, repeats and relatch, sequencer start/stop and type, the poly sequence, 1-16
  unison voices with detune 0-16, chord memory.
- Changed lists: osc shape, LFO shape, key mode, destinations, sources (21 DC and 22 audio out added), arp mode,
  slop (0-5 and 0-127), split point (0-127 and 0-120), LFO frequency (0-166 and 0-150 with a sync byte).

## Alan's bank

- 128 program dumps, all with device 23 and bank byte 1.
- Keyboard mode: normal in 99 programs, stack in 29, split in none. In normal mode the '08 plays layer A.
- Osc shapes, layer A (256 oscillators): off 17, sawtooth 103, triangle 10, saw/tri 2, pulse 124. Layer B: off 36,
  sawtooth 106, triangle 10, saw/tri 4, pulse 100.
- Unison is on in 24 A layers and 20 B layers. Key modes are low, last and last retrigger only.
- The LFOs are triangles in 1021 of 1024 slots, and no LFO frequency is above 150.
- The arpeggiator is off everywhere. The gated sequencer is on in one B layer. Clock divide is 2 in 235 layers.
- Pulse width destinations appear in 62 mod slots, and noise is above 0 in 43 layers.

## Open questions

One import test on a Rev2 would settle most of these: send '08 programs with osc shapes 2 and 3, unison modes 1-4,
the gated sequencer on, synced LFOs, arp modes above 3 and Seq Slew, then dump them back.

- Osc shapes 2 and 3 after an import. Best estimate: by name. OpenAM-R2 plays '08 programs with the '08's meaning.
- Whether Rev2 slop 10 drifts like '08 slop 5.
- '08 unison modes 1 and 4. Best estimate: (15, 0) and (15, 3).
- The '08's Seq Slew number, its arp modes above 3, and its synced LFO frequencies on the Rev2.
- The gated sequencer switched on. Best estimate: 137 = 1, 139 = 0. One layer of Alan's bank needs it.
- Rev2 bytes 125-129, 233, 234 and 255. Sequential's staff say they send the offset list on request.
- The Rev2 global dump's encoding.
