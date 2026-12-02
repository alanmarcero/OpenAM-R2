/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
// An '08 program as an OpenAM-R2 program, and back, by the rules in docs/SYSEX.md ("From an '08 program to Rev2
// fields"). Values stay in Rev2 units.
#pragma once
#include "Params.h"
#include <string>
#include <vector>

namespace rv
{
// The program for 384 '08 bytes. The program keeps the bytes in Program::p08.
void p08ToProgram(const uint8_t *raw, Program &p);

// The 384 '08 bytes for a program. A field keeps its original byte while that byte still means the program's value,
// so an unchanged '08 program comes back byte for byte. Each value that an '08 cannot hold adds a line to losses.
void programToP08(const Program &p, uint8_t *raw, std::vector<std::string> &losses);
} // namespace rv
