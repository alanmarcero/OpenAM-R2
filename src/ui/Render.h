/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* The knobs, rendered at the screen's own pixel density: the Rev2's one knob (black fluted plastic flaring to a
 * skirt, a polished chrome bevel round a dark spun top), seen a little from in front, lit from the top left. */
#pragma once
#include <juce_graphics/juce_graphics.h>

namespace rvart {

/* a knob standing at c (face millimetres), its shadow on the face; seed: its flutes' turn, its top's sheen */
void knobBody(juce::Graphics &g, juce::Point<float> c, int seed);
/* a pot's pointer: the white line on its top, angle in radians (0 up, clockwise) */
void knobPointer(juce::Graphics &g, juce::Point<float> c, float angle);

} // namespace rvart
