/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
// 7-to-8-byte packed SysEx data, as the Prophet '08 and the Rev2 send programs: each 8 bytes on the wire carry 7 bytes,
// and the first of the 8 holds the top bits of the 7 after it (bit k for the k-th byte).
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace rv
{
inline std::vector<uint8_t> dsiUnpack(const uint8_t *packed, size_t n)
{
    std::vector<uint8_t> raw;
    raw.reserve(n * 7 / 8 + 7);
    for (size_t at = 0; at < n; at += 8)
        for (size_t k = 1; k < 8 && at + k < n; k++)
            raw.push_back((uint8_t)(packed[at + k] | ((packed[at] >> (k - 1)) & 1) << 7));
    return raw;
}

inline std::vector<uint8_t> dsiPack(const uint8_t *raw, size_t n)
{
    std::vector<uint8_t> packed;
    packed.reserve(n / 7 * 8 + 8);
    for (size_t at = 0; at < n; at += 7) {
        const size_t head = packed.size();
        packed.push_back(0);
        for (size_t k = 0; k < 7 && at + k < n; k++) {
            packed[head] = (uint8_t)(packed[head] | (raw[at + k] >> 7) << k);
            packed.push_back(raw[at + k] & 0x7F);
        }
    }
    return packed;
}
} // namespace rv
