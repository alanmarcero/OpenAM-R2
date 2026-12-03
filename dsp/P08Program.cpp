/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
#include "P08Program.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

namespace rv
{
namespace
{
constexpr int LAYER_B = 200, SPLIT = 118, KEYBOARD = 119, GATED = 120, NAME = 184, NAME_08 = 16;
constexpr int STALE_SPLIT = 318, STALE_KEYBOARD = 319;

// One '08 byte: the layer parameters it sets, and a key for what it means. Two layers that give a field the same key
// sound the same on an '08.
struct Field {
    int at, hi;                                      // the byte in layer A, its highest value
    std::vector<int> params;
    std::function<void(int, int16_t *)> decode;
    std::function<int(const int16_t *)> key;
};

// '08 destinations 6-43 are one higher on the Rev2, which adds Sub Osc at 6. Seq Slew (48) exists on tracks 2 and 4.
int destOf(int b, bool slew) { return b < 6 ? b : b < 44 ? b + 1 : slew && b == 48 ? MD_SLEW : MD_OFF; }

std::vector<Field> makeFields(int all)
{
    std::vector<Field> f;
    auto one = [&f](int at, int hi, int p, std::function<int(int)> conv) {
        f.push_back({at, hi, {p}, [p, conv](int b, int16_t *L) { L[p] = (int16_t)conv(b); },
                     [p](const int16_t *L) { return (int)L[p]; }});
    };
    auto same = [](int b) { return b; };
    auto dest = [](int b) { return destOf(b, false); };
    // the 64 fields with the same range on both, and the clock divide
    const int SAME[][2] = {
        {0, L_O1_FREQ},   {1, L_O1_FINE},     {3, L_O1_GLIDE},  {4, L_O1_KEY},     {5, L_O2_FREQ},  {6, L_O2_FINE},
        {8, L_O2_GLIDE},  {9, L_O2_KEY},      {10, L_SYNC},     {11, L_GLIDE_MODE}, {13, L_OSC_MIX}, {14, L_NOISE},
        {15, L_CUTOFF},   {16, L_RESO},       {17, L_KEYAMT},   {18, L_AUDIOMOD},  {19, L_POLE4},   {20, L_FENV_AMT},
        {21, L_FVEL},     {22, L_FDEL},       {23, L_FATT},     {24, L_FDEC},      {25, L_FSUS},    {26, L_FREL},
        {27, L_VCA_LEVEL}, {28, L_PAN_SPREAD}, {29, L_PGM_VOL}, {30, L_AENV_AMT},  {31, L_AVEL},    {32, L_ADEL},
        {33, L_AATT},     {34, L_ADEC},       {35, L_ASUS},     {36, L_AREL},      {58, L_E3_AMT},  {59, L_E3_VEL},
        {60, L_E3DEL},    {61, L_E3ATT},      {62, L_E3DEC},    {63, L_E3SUS},     {64, L_E3REL},   {91, L_BPM},
        {92, L_DIVIDE},   {93, L_PB_RANGE},   {94, L_SEQ_MODE}, {98, L_E3_REPEAT}, {99, L_UNISON},  {100, L_ARP_ON}};
    for (const auto &s : SAME)
        one(s[0], LAYER[s[1]].hi, s[1], same);
    for (int o = 0; o < 2; o++) {
        // shape: 0 off, 1 sawtooth, 2 triangle, 3 saw/tri, 4-103 pulse with its width
        int sh = o ? L_O2_SHAPE : L_O1_SHAPE, sm = o ? L_O2_SHMOD : L_O1_SHMOD;
        f.push_back({o ? 7 : 2, 103, {sh, sm},
                     [sh, sm](int b, int16_t *L) {
                         L[sh] = (int16_t)(b >= 4 ? SH_PULSE : b == 2 ? SH_TRI : b == 3 ? SH_SAWTRI : b);
                         L[sm] = (int16_t)(b >= 4 ? b - 4 : 0);
                     },
                     [sh, sm](const int16_t *L) { return L[sh] * 1000 + L[sm]; }});
    }
    // estimate: '08 slop 5 sounds as Rev2 slop 10 (Sequential's conversion doubles the value)
    one(12, 5, L_SLOP, [](int b) { return 2 * b; });
    one(57, 43, L_E3_DEST, dest);
    for (int k = 0; k < 4; k++) {
        // frequency 151-166 follows the clock
        // estimate: the Rev2's division is frequency / 9 (Edisyn's reading), so step s is 9 (s - 151) + 4
        int at = 37 + 5 * k, q = L_LFO1 + k * LFO_N;
        f.push_back({at, 166, {q + LFO_FREQ, q + LFO_CLK},
                     [q](int b, int16_t *L) {
                         L[q + LFO_FREQ] = (int16_t)(b <= 150 ? b : 9 * (b - 151) + 4);
                         L[q + LFO_CLK] = (int16_t)(b > 150);
                     },
                     [q](const int16_t *L) { return L[q + LFO_CLK] ? 1000 + L[q + LFO_FREQ] / 9 : (int)L[q + LFO_FREQ]; }});
        // shape: triangle, reverse sawtooth, sawtooth, square, random
        one(at + 1, 4, q + LFO_SHAPE, [](int b) {
            static const int S[5] = {LS_TRI, LS_REVSAW, LS_SAW, LS_SQUARE, LS_RANDOM};
            return S[std::min(b, 4)];
        });
        one(at + 2, 127, q + LFO_AMT, same);
        one(at + 3, 43, q + LFO_DEST, dest);
        one(at + 4, 1, q + LFO_KEY, same);
    }
    // estimate: the '08's four slots load into slots 1-4, and slots 5-8 stay Off
    for (int k = 0; k < 4; k++) {
        int q = L_MOD1 + k * MOD_N;
        one(65 + 3 * k, 20, q + MOD_SRC, same);
        one(66 + 3 * k, 254, q + MOD_AMT, same);
        one(67 + 3 * k, 43, q + MOD_DST, dest);
    }
    for (int t = 0; t < 4; t++) {
        bool slew = t == 1 || t == 3;   // estimate: Seq Slew is 48, not 44
        one(77 + t, slew ? 48 : 43, L_SEQ_D1 + t, [slew](int b) { return destOf(b, slew); });
    }
    const int ctl[5][2] = {{L_MW_AMT, L_MW_DST}, {L_AT_AMT, L_AT_DST}, {L_BR_AMT, L_BR_DST}, {L_VEL_AMT, L_VEL_DST},
                           {L_FT_AMT, L_FT_DST}};
    for (int k = 0; k < 5; k++) {
        one(81 + 2 * k, 254, ctl[k][0], same);
        one(82 + 2 * k, 43, ctl[k][1], dest);
    }
    // unison: 0 one voice; 1-4 all the '08's voices with detune 0-3 (estimate: Detune 1-3 are DETUNE 1-3)
    f.push_back({95, 4, {L_UNI_MODE, L_UNI_DETUNE},
                 [all](int b, int16_t *L) {
                     L[L_UNI_MODE] = (int16_t)(b ? all - 1 : 0);
                     L[L_UNI_DETUNE] = (int16_t)(b ? b - 1 : 0);
                 },
                 [](const int16_t *L) { return L[L_UNI_MODE] * 100 + L[L_UNI_DETUNE]; }});
    // key mode: low, low retrigger, high, high retrigger, last, last retrigger (estimate: they act as the Rev2's)
    one(96, 5, L_KEY_MODE, [](int b) {
        static const int K[6] = {KM_LOW, KM_LOW_R, KM_HIGH, KM_HIGH_R, KM_LAST, KM_LAST_R};
        return K[b > 5 ? 0 : b];
    });
    // arp mode: Up, Down, Up Down, Assign, Random; 5-9 over 2 octaves, 10-14 over 3
    f.push_back({97, 14, {L_ARP_MODE, L_ARP_RANGE},
                 [](int b, int16_t *L) {
                     static const int M[5] = {AM_UP, AM_DOWN, AM_UPDOWN, AM_ASSIGN, AM_RANDOM};
                     L[L_ARP_MODE] = (int16_t)M[b % 5];
                     L[L_ARP_RANGE] = (int16_t)(b / 5);
                 },
                 [](const int16_t *L) { return L[L_ARP_MODE] * 10 + L[L_ARP_RANGE]; }});
    // the gated sequencer on or off (estimate: on is Seq Play 1 and the gated type)
    f.push_back({101, 1, {L_SEQ_ON, L_SEQ_TYPE},
                 [](int b, int16_t *L) {
                     L[L_SEQ_ON] = (int16_t)(b != 0);
                     L[L_SEQ_TYPE] = (int16_t)(b ? ST_GATED : ST_POLY);
                 },
                 [](const int16_t *L) { return (int)(L[L_SEQ_ON] && L[L_SEQ_TYPE] == ST_GATED); }});
    return f;
}

// The '08 has 8 voices, 4 a layer in STACK and SPLIT (estimate: so All Voices is 4 there).
const std::vector<Field> &fields(int layerMode)
{
    static const std::vector<Field> single = makeFields(8), halves = makeFields(4);
    return layerMode == LM_SINGLE ? single : halves;
}

void clampLayer(int16_t *L)
{
    for (int i = 0; i < NLAYER; i++)
        L[i] = (int16_t)std::clamp((int)L[i], LAYER[i].lo, LAYER[i].hi);
}

bool glides(const int16_t *L) { return L[L_O1_GLIDE] > 0 || L[L_O2_GLIDE] > 0; }

int16_t progValue(int q, int b) { return (int16_t)std::clamp(b, PROGRAM[q].lo, PROGRAM[q].hi); }

// a layer from its 200 bytes, over the basic program's values
void decodeLayer(const uint8_t *b, int16_t *L, int layerMode)
{
    for (const auto &f : fields(layerMode))
        f.decode(b[f.at], L);
    L[L_GLIDE] = glides(L);
    clampLayer(L);
}

void addLoss(std::vector<std::string> &losses, int l, int p, int here, int there)
{
    char a[32], b[32], line[128];
    paramText(p, here, a, sizeof a);
    paramText(p, there, b, sizeof b);
    std::snprintf(line, sizeof line, "%c %s: %s here, %s on the '08", l ? 'B' : 'A', LAYER[p].name, a, b);
    losses.push_back(line);
}

void encodeLayer(const Program &p, int l, const uint8_t *orig, uint8_t *raw, std::vector<std::string> &losses)
{
    const int16_t *L = p.layer[l];
    bool covered[NLAYER] = {};
    covered[L_GLIDE] = true;
    for (const auto &f : fields(p.prog[G_LAYER_MODE])) {
        for (int q : f.params)
            covered[q] = true;
        int16_t tmp[NLAYER];                         // the layer as one '08 byte plays it
        std::copy(L, L + NLAYER, tmp);
        auto keyOf = [&](int b) {
            f.decode(b, tmp);
            for (int q : f.params)
                tmp[q] = (int16_t)std::clamp((int)tmp[q], LAYER[q].lo, LAYER[q].hi);
            return f.key(tmp);
        };
        const int want = f.key(L);
        if (orig && keyOf(orig[f.at]) == want) {
            raw[f.at] = orig[f.at];
            continue;
        }
        int best = 0, bestDist = std::abs(keyOf(0) - want);
        for (int b = 1; b <= f.hi && bestDist > 0; b++) {
            const int d = std::abs(keyOf(b) - want);
            if (d < bestDist) {
                best = b;
                bestDist = d;
            }
        }
        raw[f.at] = (uint8_t)best;
        if (bestDist > 0) {
            keyOf(best);
            for (int q : f.params)
                if (tmp[q] != L[q])
                    addLoss(losses, l, q, L[q], tmp[q]);
        }
    }
    if (L[L_GLIDE] != (int16_t)glides(L))
        addLoss(losses, l, L_GLIDE, L[L_GLIDE], glides(L));
    for (int q = 0; q < NLAYER; q++)
        if (!covered[q] && L[q] != LAYER[q].def)
            addLoss(losses, l, q, L[q], LAYER[q].def);
    for (int i = 0; i < GSEQ_TRACKS * GSEQ_STEPS; i++) {
        int v = p.seq[l].gated[i / GSEQ_STEPS][i % GSEQ_STEPS];
        raw[GATED + i] = (uint8_t)(orig && gatedValue(i / GSEQ_STEPS, orig[GATED + i]) == v ? orig[GATED + i] : v);
    }
    if (p.seq[l].length > 0)
        losses.push_back(std::string(l ? "B" : "A") + " Poly sequence: the '08 has none");
}

void nameOf(const uint8_t *raw, char *name)
{
    int n = 0;
    for (int i = 0; i < NAME_08; i++) {
        uint8_t c = raw[NAME + i];
        name[n++] = (char)(c >= 32 && c < 127 ? c : ' ');
    }
    while (n > 0 && name[n - 1] == ' ')
        n--;
    name[n] = 0;
}
} // namespace

void p08ToProgram(const uint8_t *raw, Program &p)
{
    programInit(p);
    p.prog[G_LAYER_MODE] = progValue(G_LAYER_MODE, raw[KEYBOARD]);
    for (int l = 0; l < 2; l++) {
        const uint8_t *b = raw + l * LAYER_B;
        decodeLayer(b, p.layer[l], p.prog[G_LAYER_MODE]);
        for (int i = 0; i < GSEQ_TRACKS * GSEQ_STEPS; i++)
            p.seq[l].gated[i / GSEQ_STEPS][i % GSEQ_STEPS] = gatedValue(i / GSEQ_STEPS, b[GATED + i]);
    }
    p.prog[G_SPLIT_POINT] = progValue(G_SPLIT_POINT, raw[SPLIT]);
    nameOf(raw, p.name);
    std::memcpy(p.p08, raw, P08_BYTES);
    p.fromP08 = true;
}

void programToP08(const Program &p, uint8_t *raw, std::vector<std::string> &losses)
{
    const uint8_t *orig = p.fromP08 ? p.p08 : nullptr;
    if (orig)
        std::memcpy(raw, orig, P08_BYTES);            // (the bytes no field reads stay as they were)
    else
        std::memset(raw, 0, P08_BYTES);
    for (int l = 0; l < 2; l++)
        encodeLayer(p, l, orig ? orig + l * LAYER_B : nullptr, raw + l * LAYER_B, losses);
    if (!orig || progValue(G_LAYER_MODE, orig[KEYBOARD]) != p.prog[G_LAYER_MODE])
        raw[KEYBOARD] = (uint8_t)p.prog[G_LAYER_MODE];
    if (!orig || progValue(G_SPLIT_POINT, orig[SPLIT]) != p.prog[G_SPLIT_POINT])
        raw[SPLIT] = (uint8_t)p.prog[G_SPLIT_POINT];
    if (!orig) {
        raw[STALE_KEYBOARD] = raw[KEYBOARD];
        raw[STALE_SPLIT] = raw[SPLIT];
    }
    char was[NAME_LEN] = {};
    if (orig)
        nameOf(orig, was);
    if (!orig || std::strcmp(was, p.name) != 0) {
        const size_t n = std::strlen(p.name);
        for (size_t i = 0; i < (size_t)NAME_08; i++)
            raw[NAME + i] = (uint8_t)(i < n ? p.name[i] : ' ');
        if (n > (size_t)NAME_08)
            losses.push_back("Name: cut to 16 characters");
    }
}
} // namespace rv
