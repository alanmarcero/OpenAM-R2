/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
#include "Rev2Midi.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace rv
{
namespace
{
struct Pair {
    int from, to;
};

// NRPN and parameter: the parameter that the NRPN's sysex byte loads (Rev2Syx.cpp). The LFOs, the mod slots and
// the gated sequencer follow below.
constexpr Pair LAYER_NRPN[] = {
    {0, L_O1_FREQ}, {1, L_O1_FINE}, {2, L_O1_SHAPE}, {3, L_O1_GLIDE}, {4, L_O1_KEY}, {5, L_O2_FREQ}, {6, L_O2_FINE},
    {7, L_O2_SHAPE}, {8, L_O2_GLIDE}, {9, L_O2_KEY}, {10, L_SYNC}, {11, L_GLIDE_MODE}, {12, L_SLOP},
    {13, L_OSC_MIX}, {14, L_NOISE}, {15, L_CUTOFF}, {16, L_RESO}, {17, L_KEYAMT}, {18, L_AUDIOMOD}, {19, L_POLE4},
    {20, L_FENV_AMT}, {21, L_FVEL}, {22, L_FDEL}, {23, L_FATT}, {24, L_FDEC}, {25, L_FSUS}, {26, L_FREL},
    {28, L_PAN_SPREAD}, {29, L_PGM_VOL}, {30, L_AENV_AMT}, {31, L_AVEL}, {32, L_ADEL}, {33, L_AATT}, {34, L_ADEC},
    {35, L_ASUS}, {36, L_AREL}, {57, L_E3_DEST}, {58, L_E3_AMT}, {59, L_E3_VEL}, {60, L_E3DEL}, {61, L_E3ATT},
    {62, L_E3DEC}, {63, L_E3SUS}, {64, L_E3REL}, {97, L_E3_REPEAT}, {98, L_VCA_LEVEL}, {99, L_O1_RESET},
    {102, L_O1_SHMOD}, {103, L_O2_SHMOD}, {104, L_O2_RESET}, {110, L_SUB}, {111, L_GLIDE}, {113, L_PB_RANGE},
    {114, L_PAN_MODE}, {116, L_MW_AMT}, {117, L_MW_DST}, {118, L_AT_AMT}, {119, L_AT_DST}, {120, L_BR_AMT},
    {121, L_BR_DST}, {122, L_VEL_AMT}, {123, L_VEL_DST}, {124, L_FT_AMT}, {125, L_FT_DST}, {153, L_FX_ON},
    {154, L_FX_TYPE}, {155, L_FX_MIX}, {156, L_FX_P1}, {157, L_FX_P2}, {158, L_FX_CLK}, {164, L_SEQ_ON},
    {167, L_UNI_DETUNE}, {168, L_UNISON}, {169, L_UNI_MODE}, {170, L_KEY_MODE}, {172, L_ARP_ON}, {173, L_ARP_MODE},
    {174, L_ARP_RANGE}, {175, L_DIVIDE}, {177, L_ARP_REPEAT}, {178, L_ARP_RELATCH}, {179, L_BPM},
    {182, L_SEQ_MODE}, {183, L_SEQ_TYPE}, {184, L_SEQ_D1}, {185, L_SEQ_D2}, {186, L_SEQ_D3}, {187, L_SEQ_D4}};

constexpr int GATED_NRPN = 192;
constexpr int NTARGET = GATED_NRPN + GSEQ_TRACKS * GSEQ_STEPS;

constexpr std::array<MidiTarget, NTARGET> TARGETS = [] {
    std::array<MidiTarget, NTARGET> a{};
    for (const auto &p : LAYER_NRPN)
        a[(size_t)p.from] = {MidiTarget::LAYER, p.to};
    const int lfo[5] = {LFO_FREQ, LFO_SHAPE, LFO_AMT, LFO_DEST, LFO_CLK};
    for (int k = 0; k < 4; k++) {
        for (int f = 0; f < 5; f++)
            a[(size_t)(37 + 5 * k + f)] = {MidiTarget::LAYER, L_LFO1 + k * LFO_N + lfo[f]};
        a[(size_t)(105 + k)] = {MidiTarget::LAYER, L_LFO1 + k * LFO_N + LFO_KEY};
    }
    const int mod[3] = {MOD_SRC, MOD_AMT, MOD_DST};
    for (int k = 0; k < 8; k++)
        for (int f = 0; f < 3; f++)
            a[(size_t)(65 + 3 * k + f)] = {MidiTarget::LAYER, L_MOD1 + k * MOD_N + mod[f]};
    a[163] = {MidiTarget::PROGRAM, G_LAYER_MODE};
    a[171] = {MidiTarget::PROGRAM, G_SPLIT_POINT};
    for (int i = 0; i < GSEQ_TRACKS * GSEQ_STEPS; i++)
        a[(size_t)(GATED_NRPN + i)] = {MidiTarget::GATED, i};
    return a;
}();

// The chart: CC and NRPN. CC 1 (mod wheel), 7 (master volume) and 64 (sustain) have no NRPN.
constexpr Pair CHART[] = {
    {3, 154}, {5, 11}, {8, 110}, {9, 12}, {10, 114}, {12, 156}, {13, 157}, {14, 179}, {15, 175}, {16, 153},
    {17, 155}, {18, 163}, {19, 183}, {20, 0}, {21, 1}, {22, 2}, {23, 3}, {24, 5}, {25, 6}, {26, 7}, {27, 8},
    {28, 13}, {29, 14}, {30, 102}, {31, 103}, {33, 172}, {34, 173}, {35, 174}, {36, 177}, {37, 29}, {39, 171},
    {65, 111}, {75, 35}, {76, 36}, {77, 63}, {78, 64}, {85, 57}, {86, 58}, {87, 59}, {88, 60}, {89, 61}, {90, 62},
    {102, 15}, {103, 16}, {104, 17}, {105, 18}, {106, 20}, {107, 21}, {108, 22}, {109, 23}, {110, 24}, {111, 25},
    {112, 26}, {113, 98}, {114, 28}, {115, 30}, {116, 31}, {117, 32}, {118, 33}, {119, 34}};

const ParamDef &def(const MidiTarget &t) { return t.kind == MidiTarget::PROGRAM ? PROGRAM[t.param] : LAYER[t.param]; }
} // namespace

MidiTarget nrpnTarget(int number) { return number >= 0 && number < NTARGET ? TARGETS[(size_t)number] : MidiTarget{}; }

int ccNrpn(int cc)
{
    for (const auto &p : CHART)
        if (p.from == cc)
            return p.to;
    return -1;
}

int clampValue(const MidiTarget &t, int v)
{
    if (t.kind == MidiTarget::GATED)
        return gatedValue(t.param / GSEQ_STEPS, v);
    return std::clamp(v, def(t).lo, def(t).hi);
}

int nrpnValue(const MidiTarget &t, int v)
{
    if (t.kind == MidiTarget::LAYER && t.param == L_UNI_MODE && v == 16)
        return UNI_CHORD;   // the Rev2 stores the chord as 16
    return clampValue(t, v);
}

// estimate: a choice, a switch, a note or a range under 99 steps takes the CC value; a wider range scales
// linearly (a user's chart of the CCs that a Rev2 sends)
int ccValue(const MidiTarget &t, int v)
{
    const ParamDef &d = def(t);
    if (d.kind == K_CHOICE || d.kind == K_ONOFF || d.kind == K_NOTE || d.hi - d.lo < 99)
        return clampValue(t, v);
    return d.lo + (int)std::lround(v * (d.hi - d.lo) / 127.0);
}
} // namespace rv
