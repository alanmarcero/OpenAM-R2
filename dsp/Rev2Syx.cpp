/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
#include "Rev2Syx.h"
#include "DsiPack.h"
#include <algorithm>
#include <cstring>

namespace rv
{
namespace
{
constexpr int RAW = 2046;                /* a program's bytes: layer A at 0, layer B at 1024 */
constexpr int LAYER_B = 1024;

int clampTo(int p, int v) { return std::clamp(v, LAYER[p].lo, LAYER[p].hi); }

/* a layer: where the Rev2 keeps each parameter in its 1024 bytes (layer B has 1022: the dump ends there) */
void layerFrom(const uint8_t *b, int bytes, int16_t *L, SeqData &s, int8_t *chord)
{
    auto set = [&](int p, int v) { L[p] = (int16_t)clampTo(p, v); };
    set(L_O1_FREQ, b[0]);
    set(L_O2_FREQ, b[1]);
    set(L_O1_FINE, b[2]);
    set(L_O2_FINE, b[3]);
    set(L_O1_SHAPE, b[4]);
    set(L_O2_SHAPE, b[5]);
    set(L_O1_SHMOD, b[6]);
    set(L_O2_SHMOD, b[7]);
    set(L_O1_GLIDE, b[8]);
    set(L_O2_GLIDE, b[9]);
    set(L_O1_KEY, b[10]);
    set(L_O2_KEY, b[11]);
    set(L_O1_RESET, b[12]);
    set(L_O2_RESET, b[13]);
    set(L_OSC_MIX, b[14]);
    set(L_SUB, b[15]);
    set(L_NOISE, b[16]);
    set(L_SYNC, b[17]);
    set(L_GLIDE_MODE, b[18]);
    set(L_GLIDE, b[19]);
    set(L_PB_RANGE, b[20]);
    set(L_SLOP, b[21]);
    set(L_CUTOFF, b[22]);
    set(L_RESO, b[23]);
    set(L_KEYAMT, b[24]);
    set(L_AUDIOMOD, b[25]);
    set(L_POLE4, b[26]);
    set(L_VCA_LEVEL, b[27]);
    set(L_PGM_VOL, b[28]);
    set(L_PAN_SPREAD, b[29]);
    set(L_E3_DEST, b[30]);
    set(L_E3_REPEAT, b[31]);
    set(L_FENV_AMT, b[32]);
    set(L_AENV_AMT, b[33]);
    set(L_E3_AMT, b[34]);
    /* the three envelopes side by side: LPF, VCA, ENV 3 */
    const int env[3][6] = {{L_FVEL, L_FDEL, L_FATT, L_FDEC, L_FSUS, L_FREL},
                           {L_AVEL, L_ADEL, L_AATT, L_ADEC, L_ASUS, L_AREL},
                           {L_E3_VEL, L_E3DEL, L_E3ATT, L_E3DEC, L_E3SUS, L_E3REL}};
    for (int e = 0; e < 3; e++)
        for (int k = 0; k < 6; k++)
            set(env[e][k], b[35 + 3 * k + e]);
    /* the four LFOs side by side */
    for (int k = 0; k < 4; k++) {
        int q = L_LFO1 + k * LFO_N;
        set(q + LFO_FREQ, b[53 + k]);
        set(q + LFO_SHAPE, b[57 + k]);
        set(q + LFO_AMT, b[61 + k]);
        set(q + LFO_DEST, b[65 + k]);
        set(q + LFO_CLK, b[69 + k]);
        set(q + LFO_KEY, b[73 + k]);
    }
    for (int k = 0; k < 8; k++) {
        int q = L_MOD1 + k * MOD_N;
        set(q + MOD_SRC, b[77 + k]);
        set(q + MOD_AMT, b[85 + k]);
        set(q + MOD_DST, b[93 + k]);
    }
    const int ctl[5][2] = {{L_MW_AMT, L_MW_DST}, {L_AT_AMT, L_AT_DST}, {L_BR_AMT, L_BR_DST}, {L_VEL_AMT, L_VEL_DST},
                           {L_FT_AMT, L_FT_DST}};
    for (int k = 0; k < 5; k++) {
        set(ctl[k][0], b[101 + 2 * k]);
        set(ctl[k][1], b[102 + 2 * k]);
    }
    set(L_SEQ_D1, b[111]);
    set(L_SEQ_D2, b[112]);
    set(L_SEQ_D3, b[113]);
    set(L_SEQ_D4, b[114]);
    set(L_FX_TYPE, b[115]);
    set(L_FX_ON, b[116]);
    set(L_FX_MIX, b[117]);
    set(L_FX_P1, b[118]);
    set(L_FX_P2, b[119]);
    set(L_FX_CLK, b[120]);
    set(L_FX_SYNC, b[121]);
    set(L_KEY_MODE, b[122]);
    set(L_UNISON, b[123]);
    set(L_UNI_MODE, b[124] == 16 ? UNI_CHORD : b[124]);
    /* estimate: each byte is a note, taken from the first, so 60 60 60 60 is four voices on the key */
    for (int i = 0; i < 4; i++)                  /* the chord: up to 4 notes, above the first (127: none) */
        chord[i] = (int8_t)(b[126 + i] == 127 ? -1 : b[126 + i] - b[126]);
    set(L_BPM, b[130]);
    set(L_DIVIDE, b[131]);
    set(L_ARP_MODE, b[132]);
    set(L_ARP_RANGE, b[133]);
    set(L_ARP_REPEAT, b[134]);
    set(L_ARP_RELATCH, b[135]);
    set(L_ARP_ON, b[136]);
    set(L_SEQ_ON, b[139] == ST_GATED);   /* (a gated sequence runs while a key is held; a poly one waits for PLAY) */
    set(L_SEQ_MODE, b[138]);
    set(L_SEQ_TYPE, b[139]);
    set(L_UNI_DETUNE, b[208]);
    set(L_PAN_MODE, b[209]);

    /* the gated sequence: four tracks of 16 */
    for (int t = 0; t < GSEQ_TRACKS; t++)
        for (int i = 0; i < GSEQ_STEPS; i++)
            s.gated[t][i] = gatedValue(t, b[140 + 16 * t + i]);
    /* the poly sequence: six note rows of 64 steps, each followed by its velocities (128 + velocity: a note; 128:
     * a tie when the note has bit 7 set, else nothing; below 128: nothing) */
    int last = -1;
    for (int i = 0; i < PSEQ_STEPS; i++)
        for (int k = 0; k < PSEQ_NOTES; k++) {
            const int at = 320 + 128 * k + i;   /* (layer B's last two velocities fall past the dump) */
            int n = b[256 + 128 * k + i], v = at < bytes ? b[at] : 0;
            if (v > 128 && n < 128) {
                s.note[i][k] = (uint8_t)(n + 2);
                s.vel[i][k] = (uint8_t)(v - 128);
                last = std::max(last, i);
            } else if (v == 128 && n >= 128) {
                s.note[i][k] = PN_TIE;
                s.vel[i][k] = 0;
                last = std::max(last, i);
            } else {
                s.note[i][k] = PN_REST;
                s.vel[i][k] = 0;
                if (v == 128 && k == 0)
                    last = std::max(last, i);  /* (a rest step still counts in the sequence's length) */
            }
        }
    s.length = (uint8_t)(last + 1);   /* estimate: to the last step with a note, a tie or a slot-1 rest */
}
} // namespace

void rev2ToProgram(const uint8_t *raw, Program &p)
{
    programInit(p);
    for (int l = 0; l < 2; l++)
        layerFrom(raw + (l ? LAYER_B : 0), l ? RAW - LAYER_B : LAYER_B, p.layer[l], p.seq[l], p.chord[l]);
    p.prog[G_LAYER_MODE] = (int16_t)std::clamp((int)raw[231], PROGRAM[G_LAYER_MODE].lo, PROGRAM[G_LAYER_MODE].hi);
    p.prog[G_SPLIT_POINT] = (int16_t)std::clamp((int)raw[232], PROGRAM[G_SPLIT_POINT].lo, PROGRAM[G_SPLIT_POINT].hi);
    char name[NAME_LEN] = {};
    int n = 0;
    for (int i = 0; i < NAME_LEN - 1; i++) {
        uint8_t c = raw[235 + i];
        name[n++] = (char)(c >= 32 && c < 127 ? c : ' ');
    }
    while (n > 0 && name[n - 1] == ' ')
        name[--n] = 0;
    std::memcpy(p.name, n ? name : "Rev2 Program", NAME_LEN);
    p.name[NAME_LEN - 1] = 0;
}

std::vector<Rev2Import> rev2ReadSyx(const uint8_t *d, size_t size)
{
    std::vector<Rev2Import> out;
    size_t i = 0;
    while (i < size) {
        if (d[i] != 0xF0) {
            i++;
            continue;
        }
        size_t e = i + 1;
        while (e < size && d[e] != 0xF7)
            e++;
        if (e >= size)
            break;
        /* F0 01 2F 02 bank prog <packed> F7, or F0 01 2F 03 <packed> F7 */
        const uint8_t *m = d + i;
        size_t len = e - i + 1;
        if (len > 6 && m[1] == 0x01 && m[2] == 0x2F && (m[3] == 0x02 || m[3] == 0x03)) {
            bool dump = m[3] == 0x02;
            size_t at = dump ? 6 : 4;
            if (len > at + 1) {
                auto raw = dsiUnpack(m + at, len - at - 1);
                if (raw.size() >= (size_t)RAW) {
                    Rev2Import r;
                    rev2ToProgram(raw.data(), r.program);
                    if (dump) {
                        r.bank = m[4];
                        r.number = m[5];
                    }
                    out.push_back(r);
                }
            }
        }
        i = e + 1;
    }
    return out;
}
} // namespace rv
