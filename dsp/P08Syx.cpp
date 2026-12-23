/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
#include "P08Syx.h"
#include "DsiPack.h"
#include <algorithm>

namespace rv
{
namespace
{
constexpr uint8_t MFG_ID = 0x01, PROPHET08 = 0x23, PROGRAM_DUMP = 0x02, EDIT_BUFFER_DUMP = 0x03;
constexpr size_t PACKED = 439;
} // namespace

std::vector<P08Dump> p08ReadSyx(const uint8_t *data, size_t size)
{
    std::vector<P08Dump> dumps;
    const uint8_t *end = data + size;
    for (const uint8_t *at = std::find(data, end, 0xF0); at != end; at = std::find(at, end, 0xF0)) {
        const uint8_t *stop = std::find(at + 1, end, 0xF7);
        if (stop == end)
            break;
        const size_t length = (size_t)(stop - at) + 1;
        const bool isProgram = length == PACKED + 7 && at[3] == PROGRAM_DUMP;
        const bool isEditBuffer = length == PACKED + 5 && at[3] == EDIT_BUFFER_DUMP;
        if (at[1] == MFG_ID && at[2] == PROPHET08 && (isProgram || isEditBuffer)) {
            const uint8_t *packed = at + (isProgram ? 6 : 4);
            const auto raw = dsiUnpack(packed, PACKED);
            P08Dump dump;
            if (isProgram) {
                dump.bank = at[4];
                dump.number = at[5];
            }
            std::copy(raw.begin(), raw.end(), dump.raw.begin());
            dumps.push_back(dump);
        }
        at = stop + 1;
    }
    return dumps;
}

std::vector<uint8_t> p08WriteSyx(const P08Dump &dump)
{
    const bool isEditBuffer = dump.number < 0;
    std::vector<uint8_t> out{0xF0, MFG_ID, PROPHET08, isEditBuffer ? EDIT_BUFFER_DUMP : PROGRAM_DUMP};
    if (!isEditBuffer) {
        out.push_back((uint8_t)(dump.bank & 0x7F));
        out.push_back((uint8_t)(dump.number & 0x7F));
    }
    const auto packed = dsiPack(dump.raw.data(), dump.raw.size());
    out.insert(out.end(), packed.begin(), packed.end());
    out.push_back(0xF7);
    return out;
}
} // namespace rv
