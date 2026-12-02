/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
// The SysEx codecs' tests, without JUCE:
//   sysex_tests <Alan's '08 bank> [Sequential's '08 factory bank] [Sequential's Rev2 factory bank]
// Sequential's banks are not in the repo; a test that needs one is skipped when its path is missing.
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

    P08Dump editBuffer = dumps[5];
    editBuffer.bank = editBuffer.number = -1;
    const auto bytes = p08WriteSyx(editBuffer);
    const auto back = p08ReadSyx(bytes.data(), bytes.size());
    CHECK(bytes.size() == 444 && bytes[3] == 0x03, "edit buffer: %zu bytes, type %d", bytes.size(), bytes.size() > 3 ? bytes[3] : -1);
    CHECK(back.size() == 1 && back[0].number == -1 && back[0].raw == dumps[5].raw, "edit buffer: does not read back");
}

static void p08FactoryBank(const char *path)
{
    const auto file = readFile(path);
    if (file.empty()) {
        std::printf("skipped: the '08 factory bank (%s)\n", path);
        return;
    }
    const auto dumps = p08ReadSyx(file.data(), file.size());
    CHECK(dumps.size() == 256, "'08 factory bank: %zu programs", dumps.size());
    checkRoundTrip("'08 factory bank", file, dumps);
}

static void rev2FactoryBank(const char *path)
{
    const auto file = readFile(path);
    if (file.empty()) {
        std::printf("skipped: the Rev2 factory bank (%s)\n", path);
        return;
    }
    const auto programs = rev2ReadSyx(file.data(), file.size());
    CHECK(programs.size() == 512, "Rev2 factory bank: %zu programs", programs.size());
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        std::printf("usage: sysex_tests <Alan's '08 bank> ['08 factory bank] [Rev2 factory bank]\n");
        return 2;
    }
    alansBank(argv[1]);
    p08FactoryBank(argc > 2 ? argv[2] : "");
    rev2FactoryBank(argc > 3 ? argv[3] : "");
    std::printf(fails ? "%d failed\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
