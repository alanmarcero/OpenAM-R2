/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
// The Rev2's MIDI tables' tests, without JUCE: the NRPN list against the sysex decoder, and the CC chart.
#include "Rev2Midi.h"
#include "Rev2Syx.h"
#include <cstdio>
#include <set>
#include <vector>

using namespace rv;
static int fails = 0;
#define CHECK(c, ...)                                                                                                   \
    do {                                                                                                                \
        if (!(c)) {                                                                                                     \
            std::printf("FAIL: " __VA_ARGS__);                                                                          \
            std::printf("\n");                                                                                          \
            fails++;                                                                                                    \
        }                                                                                                               \
    } while (0)

static int valueIn(const Program &p, const MidiTarget &t, int layer)
{
    if (t.kind == MidiTarget::PROGRAM)
        return p.prog[t.param];
    if (t.kind == MidiTarget::GATED)
        return p.seq[layer].gated[t.param / GSEQ_STEPS][t.param % GSEQ_STEPS];
    return p.layer[layer][t.param];
}

// Each program NRPN reaches the parameter that its sysex byte loads, on both layers. The NRPN numbers are the
// Rev2 User's Guide's (pp.90-94); their bytes are KnobKraft's and Edisyn's maps (docs/SYSEX.md).
static void nrpnBytes()
{
    const int pairs[][2] = {
        {0, 0}, {1, 2}, {2, 4}, {3, 8}, {4, 10}, {5, 1}, {6, 3}, {7, 5}, {8, 9}, {9, 11}, {10, 17}, {11, 18},
        {12, 21}, {13, 14}, {14, 16}, {15, 22}, {16, 23}, {17, 24}, {18, 25}, {19, 26}, {20, 32}, {21, 35},
        {22, 38}, {23, 41}, {24, 44}, {25, 47}, {26, 50}, {28, 29}, {29, 28}, {30, 33}, {31, 36}, {32, 39},
        {33, 42}, {34, 45}, {35, 48}, {36, 51}, {37, 53}, {38, 57}, {39, 61}, {40, 65}, {41, 69}, {42, 54},
        {43, 58}, {44, 62}, {45, 66}, {46, 70}, {47, 55}, {48, 59}, {49, 63}, {50, 67}, {51, 71}, {52, 56},
        {53, 60}, {54, 64}, {55, 68}, {56, 72}, {57, 30}, {58, 34}, {59, 37}, {60, 40}, {61, 43}, {62, 46},
        {63, 49}, {64, 52}, {65, 77}, {66, 85}, {67, 93}, {68, 78}, {69, 86}, {70, 94}, {71, 79}, {72, 87},
        {73, 95}, {74, 80}, {75, 88}, {76, 96}, {77, 81}, {78, 89}, {79, 97}, {80, 82}, {81, 90}, {82, 98},
        {83, 83}, {84, 91}, {85, 99}, {86, 84}, {87, 92}, {88, 100}, {97, 31}, {98, 27}, {99, 12}, {102, 6},
        {103, 7}, {104, 13}, {105, 73}, {106, 74}, {107, 75}, {108, 76}, {110, 15}, {111, 19}, {113, 20},
        {114, 209}, {116, 101}, {117, 102}, {118, 103}, {119, 104}, {120, 105}, {121, 106}, {122, 107},
        {123, 108}, {124, 109}, {125, 110}, {153, 116}, {154, 115}, {155, 117}, {156, 118}, {157, 119},
        {158, 120}, {163, 231}, {164, 137}, {167, 208}, {168, 123}, {169, 124}, {170, 122}, {171, 232},
        {172, 136}, {173, 132}, {174, 133}, {175, 131}, {177, 134}, {178, 135}, {179, 130}, {182, 138},
        {183, 139}, {184, 111}, {185, 112}, {186, 113}, {187, 114}};
    std::vector<int> numbers;
    for (const auto &pr : pairs)
        numbers.push_back(pr[0]);
    for (int i = 0; i < GSEQ_TRACKS * GSEQ_STEPS; i++)
        numbers.push_back(192 + i);
    const std::vector<uint8_t> zeros(2046, 0);
    Program zero;
    rev2ToProgram(zeros.data(), zero);
    for (int n : numbers) {
        const MidiTarget t = nrpnTarget(n);
        int byte = 140 + n - 192;
        for (const auto &pr : pairs)
            if (pr[0] == n)
                byte = pr[1];
        for (int layer = 0; layer < (t.kind == MidiTarget::PROGRAM ? 1 : 2); layer++) {
            const int v = t.kind == MidiTarget::GATED ? 100 : t.kind == MidiTarget::PROGRAM ? PROGRAM[t.param].hi
                                                                                           : LAYER[t.param].hi;
            std::vector<uint8_t> raw = zeros;
            raw[(size_t)(byte + 1024 * layer)] = (uint8_t)v;
            Program p;
            rev2ToProgram(raw.data(), p);
            CHECK(t.kind != MidiTarget::NONE && valueIn(p, t, layer) == nrpnValue(t, v)
                      && valueIn(p, t, layer) != valueIn(zero, t, layer),
                  "NRPN %d (layer %c): byte %d loads %d, the NRPN's parameter holds %d", n + 2048 * layer, 'A' + layer,
                  byte, v, t.kind == MidiTarget::NONE ? -1 : valueIn(p, t, layer));
        }
    }
    CHECK(nrpnTarget(27).kind == MidiTarget::NONE && nrpnTarget(256).kind == MidiTarget::NONE,
          "NRPN 27 (not in the list) or 256 (a name character) reaches a parameter");
    CHECK(nrpnValue(nrpnTarget(169), 16) == UNI_CHORD, "NRPN 169 (UNISON MODE) 16 is not the chord");
    CHECK(nrpnValue(nrpnTarget(192), 127) == GSEQ_REST && nrpnValue(nrpnTarget(208), 127) != GSEQ_REST,
          "a gated step's 127 is not a rest on track 1 only");
}

// The chart (Rev2 User's Guide p.86): 63 CCs, 60 of them with an NRPN (1, 7 and 64 have none).
static void chart()
{
    std::set<int> params;
    int ccs = 0;
    for (int cc = 0; cc < 128; cc++)
        if (ccNrpn(cc) >= 0) {
            ccs++;
            params.insert(ccNrpn(cc));
        }
    CHECK(ccs == 60 && params.size() == 60, "the chart: %d CCs reach %zu NRPNs, not 60", ccs, params.size());
    const MidiTarget cutoff = nrpnTarget(ccNrpn(102)), shape = nrpnTarget(ccNrpn(22)), bpm = nrpnTarget(ccNrpn(14));
    CHECK(cutoff.param == L_CUTOFF && ccValue(cutoff, 0) == 0 && ccValue(cutoff, 127) == 164,
          "CC 102: cutoff %d-%d, not 0-164", ccValue(cutoff, 0), ccValue(cutoff, 127));
    CHECK(shape.param == L_O1_SHAPE && ccValue(shape, 3) == 3 && ccValue(shape, 127) == 4,
          "CC 22: shape %d for 3 and %d for 127, not 3 and 4", ccValue(shape, 3), ccValue(shape, 127));
    CHECK(bpm.param == L_BPM && ccValue(bpm, 0) == 30 && ccValue(bpm, 127) == 250, "CC 14: BPM %d-%d, not 30-250",
          ccValue(bpm, 0), ccValue(bpm, 127));
    CHECK(nrpnTarget(ccNrpn(18)).kind == MidiTarget::PROGRAM && nrpnTarget(ccNrpn(39)).param == G_SPLIT_POINT,
          "CC 18 (A/B Mode) or CC 39 (Split Point) is not the program's");
}

int main()
{
    nrpnBytes();
    chart();
    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
