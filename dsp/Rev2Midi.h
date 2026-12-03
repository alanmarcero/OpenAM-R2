/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 Alan Marcero (OpenAM-R2) */
// The Rev2's MIDI parameters: the CC chart (Rev2 User's Guide 1.2.4 p.86) and the NRPN list (pp.90-94).
#pragma once
#include "Params.h"

namespace rv
{
// What an NRPN reaches: a layer's parameter, a program parameter (A/B Mode, Split Point) or a gated sequencer step.
struct MidiTarget {
    enum Kind { NONE, LAYER, PROGRAM, GATED } kind = NONE;
    int param = 0;   // GATED: 16 x track + step
};

// An NRPN in layer A's numbers. Layer B's numbers are 2048 higher.
MidiTarget nrpnTarget(int number);

// The NRPN (layer A's) that a CC drives in the chart, or -1.
int ccNrpn(int cc);

int clampValue(const MidiTarget &t, int v);

// A parameter's value from an NRPN value: the Rev2's stored value.
int nrpnValue(const MidiTarget &t, int v);

// A parameter's value from a CC value (0-127).
int ccValue(const MidiTarget &t, int v);
} // namespace rv
