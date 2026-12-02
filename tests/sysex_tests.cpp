/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
// The SysEx codecs' and the '08 converter's tests, without JUCE:
//   sysex_tests <Alan's '08 bank> [Sequential's '08 factory bank] [Sequential's Rev2 factory bank]
// Sequential's banks are not in the repo; a test that needs one is skipped when its path is missing.
#include "P08Program.h"
#include "P08Syx.h"
#include "Rev2Syx.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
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

static std::vector<uint8_t> readFile(const char *path)
{
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

static std::vector<uint8_t> writeAll(const std::vector<P08Dump> &dumps)
{
    std::vector<uint8_t> out;
    for (const auto &dump : dumps) {
        const auto bytes = p08WriteSyx(dump);
        out.insert(out.end(), bytes.begin(), bytes.end());
    }
    return out;
}

// Decode a bank and encode it again: the bytes must come out as they went in.
static void checkRoundTrip(const char *label, const std::vector<uint8_t> &file, const std::vector<P08Dump> &dumps)
{
    const auto again = writeAll(dumps);
    const auto diff = std::mismatch(file.begin(), file.end(), again.begin(), again.end());
    CHECK(again.size() == file.size() && diff.first == file.end(), "%s: the round trip differs at byte %ld (%zu of %zu bytes)",
          label, (long)(diff.first - file.begin()), again.size(), file.size());
}

// Every program converts and comes back byte for byte, with no losses.
static void checkConverterRoundTrip(const char *label, const std::vector<P08Dump> &dumps)
{
    int bad = 0;
    for (const auto &d : dumps) {
        Program p;
        p08ToProgram(d.raw.data(), p);
        uint8_t raw[P08_BYTES];
        std::vector<std::string> losses;
        programToP08(p, raw, losses);
        bad += std::memcmp(raw, d.raw.data(), P08_BYTES) != 0 || !losses.empty();
    }
    CHECK(bad == 0, "%s: %d programs do not convert back byte for byte", label, bad);
}

// Edits change only their own bytes, and values an '08 cannot hold come back as losses.
static void checkConverterEdits(const P08Dump &d)
{
    Program p;
    p08ToProgram(d.raw.data(), p);
    uint8_t raw[P08_BYTES];
    std::vector<std::string> losses;
    auto changedBytes = [&] {
        std::vector<int> at;
        for (int i = 0; i < P08_BYTES; i++)
            if (raw[i] != d.raw[i])
                at.push_back(i);
        return at;
    };
    p.layer[0][L_CUTOFF] = (int16_t)(p.layer[0][L_CUTOFF] ? p.layer[0][L_CUTOFF] - 1 : 1);
    programToP08(p, raw, losses);
    CHECK(changedBytes() == std::vector<int>{15} && losses.empty(), "converter: a cutoff edit changes %zu bytes",
          changedBytes().size());

    p.layer[1][L_O2_SHAPE] = SH_PULSE;
    p.layer[1][L_O2_SHMOD] = 30;
    programToP08(p, raw, losses);
    CHECK(raw[200 + 7] == 34 && losses.empty(), "converter: a pulse with width 30 writes %d", raw[200 + 7]);

    p.layer[1][L_O2_SHAPE] = SH_SAW;
    p.layer[1][L_SUB] = 50;
    p.layer[0][L_FX_ON] = 1;
    programToP08(p, raw, losses);
    CHECK(raw[200 + 7] == 1 && losses.size() == 3, "converter: %zu losses, not 3", losses.size());
    for (const auto &line : losses)
        std::printf("  loss: %s\n", line.c_str());
}

// The basic program written as an '08 program, and read back: the same, but for the glide switch an '08 lacks.
static void checkBasicProgram()
{
    Program basic, back;
    programInit(basic);
    uint8_t raw[P08_BYTES];
    std::vector<std::string> losses;
    programToP08(basic, raw, losses);
    CHECK(losses.size() == 2, "basic program: %zu losses, not the two glide switches", losses.size());
    p08ToProgram(raw, back);
    int diff = 0;
    for (int l = 0; l < 2; l++)
        for (int q = 0; q < NLAYER; q++)
            diff += q != L_GLIDE && basic.layer[l][q] != back.layer[l][q];
    CHECK(diff == 0 && std::string(back.name) == basic.name, "basic program: %d fields differ after the '08", diff);
}

// Sequential converted two '08 factory programs into Rev2 factory programs (docs/SYSEX.md). Filter Test's layer A
// also carries hand edits: an effect, and LFO 1 at amount 0.
static void checkTestVectors(const std::vector<P08Dump> &p08, const std::vector<Rev2Import> &rev2)
{
    const std::vector<int> handEdits = {L_LFO1 + LFO_FREQ, L_LFO1 + LFO_SHAPE, L_LFO1 + LFO_DEST, L_FX_ON,
                                        L_FX_TYPE,         L_FX_MIX,           L_FX_P1,            L_FX_P2};
    const struct {
        int p08, rev2;
        const char *name;
        std::vector<int> skipA;
    } V[] = {{1 * 128 + 126, 3 * 128 + 127, "A/D Test", {}}, {1 * 128 + 127, 3 * 128 + 125, "Filter Test", handEdits}};
    // Sequential stacks all 16 Rev2 voices; this converter stacks the '08's 8, or 4 a layer.
    auto same = [](const Program &a, const Program &b, int l, int q) {
        if (q == L_UNI_MODE && b.layer[l][q] == 15)
            return a.layer[l][q] == (a.prog[G_LAYER_MODE] == LM_SINGLE ? 7 : 3);
        return a.layer[l][q] == b.layer[l][q];
    };
    for (const auto &v : V) {
        Program a;
        p08ToProgram(p08[(size_t)v.p08].raw.data(), a);
        const Program &b = rev2[(size_t)v.rev2].program;
        int diff = 0;
        for (int l = 0; l < 2; l++)
            for (int q = 0; q < NLAYER; q++)
                if (!same(a, b, l, q) && !(l == 0 && std::count(v.skipA.begin(), v.skipA.end(), q))) {
                    std::printf("  %s %c %s: %d from the '08, %d on the Rev2\n", v.name, l ? 'B' : 'A', LAYER[q].name,
                                a.layer[l][q], b.layer[l][q]);
                    diff++;
                }
        diff += std::memcmp(a.prog, b.prog, sizeof a.prog) != 0;
        diff += std::memcmp(a.seq[0].gated, b.seq[0].gated, sizeof a.seq[0].gated) != 0;
        diff += std::memcmp(a.seq[1].gated, b.seq[1].gated, sizeof a.seq[1].gated) != 0;
        CHECK(std::string(a.name) == v.name && std::string(b.name) == v.name, "%s: named '%s' and '%s'", v.name, a.name,
              b.name);
        CHECK(diff == 0, "%s: %d fields differ from Sequential's conversion", v.name, diff);
    }
}

static void alansBank(const char *path)
{
    const auto file = readFile(path);
    const auto dumps = p08ReadSyx(file.data(), file.size());
    CHECK(file.size() == 57088, "Alan's bank: %zu bytes", file.size());
    CHECK(dumps.size() == 128, "Alan's bank: %zu programs", dumps.size());
    if (dumps.size() != 128)
        return;

    const bool allBankOne = std::all_of(dumps.begin(), dumps.end(), [](const P08Dump &d) { return d.bank == 1; });
    const bool inOrder = std::all_of(dumps.begin(), dumps.end(), [&](const P08Dump &d) { return d.number == &d - dumps.data(); });
    CHECK(allBankOne, "Alan's bank: a bank byte other than 1");
    CHECK(inOrder, "Alan's bank: the programs are not 0 to 127 in order");
    CHECK(std::memcmp(dumps[0].raw.data() + 184, "BA 12am Saviour ", 16) == 0, "Alan's bank: program 0's name");
    CHECK(std::memcmp(dumps[127].raw.data() + 184, "SY The Borg     ", 16) == 0, "Alan's bank: program 127's name");
    checkRoundTrip("Alan's bank", file, dumps);
    checkConverterRoundTrip("Alan's bank", dumps);
    checkConverterEdits(dumps[0]);

    P08Dump editBuffer = dumps[5];
    editBuffer.bank = editBuffer.number = -1;
    const auto bytes = p08WriteSyx(editBuffer);
    const auto back = p08ReadSyx(bytes.data(), bytes.size());
    CHECK(bytes.size() == 444 && bytes[3] == 0x03, "edit buffer: %zu bytes, type %d", bytes.size(), bytes.size() > 3 ? bytes[3] : -1);
    CHECK(back.size() == 1 && back[0].number == -1 && back[0].raw == dumps[5].raw, "edit buffer: does not read back");
}

static std::vector<P08Dump> p08FactoryBank(const char *path)
{
    const auto file = readFile(path);
    if (file.empty()) {
        std::printf("skipped: the '08 factory bank (%s)\n", path);
        return {};
    }
    const auto dumps = p08ReadSyx(file.data(), file.size());
    CHECK(dumps.size() == 256, "'08 factory bank: %zu programs", dumps.size());
    checkRoundTrip("'08 factory bank", file, dumps);
    checkConverterRoundTrip("'08 factory bank", dumps);
    return dumps;
}

static std::vector<Rev2Import> rev2FactoryBank(const char *path)
{
    const auto file = readFile(path);
    if (file.empty()) {
        std::printf("skipped: the Rev2 factory bank (%s)\n", path);
        return {};
    }
    const auto programs = rev2ReadSyx(file.data(), file.size());
    CHECK(programs.size() == 512, "Rev2 factory bank: %zu programs", programs.size());
    return programs;
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::printf("usage: sysex_tests <Alan's '08 bank> ['08 factory bank] [Rev2 factory bank]\n");
        return 2;
    }
    alansBank(argv[1]);
    checkBasicProgram();
    const auto p08 = p08FactoryBank(argc > 2 ? argv[2] : "");
    const auto rev2 = rev2FactoryBank(argc > 3 ? argv[3] : "");
    if (p08.size() == 256 && rev2.size() == 512)
        checkTestVectors(p08, rev2);
    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
