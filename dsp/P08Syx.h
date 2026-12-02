/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
// The Prophet '08's program dumps: F0 01 23 02 <bank> <program> <439 packed bytes> F7, and the edit buffer's:
// F0 01 23 03 <439 packed bytes> F7. A program unpacks to 384 bytes (docs/SYSEX.md).
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rv
{
constexpr int P08_BYTES = 384;

struct P08Dump {
    int bank = -1, number = -1;                  // -1: the edit buffer
    std::array<uint8_t, P08_BYTES> raw{};
};

// Every '08 program in the bytes. Other messages, and anything between messages, are skipped.
std::vector<P08Dump> p08ReadSyx(const uint8_t *data, size_t size);

// The dump the '08 sends for this program: a program dump, or the edit buffer's when number is -1.
std::vector<uint8_t> p08WriteSyx(const P08Dump &dump);
} // namespace rv
