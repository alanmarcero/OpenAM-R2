/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* The knobs, rendered at the screen's own pixel density: the Rev2's one knob (black fluted plastic flaring to a
 * skirt, a polished chrome bevel round a dark spun top), seen a little from in front, lit from the top left. */
#pragma once
#include <juce_graphics/juce_graphics.h>

namespace rvart {

/* a knob standing at c (face millimetres), its shadow on the face, its flutes' turn and its top's sheen from c; size: 1
 * the panel's knob (EDIT's are smaller) */
void knobBody(juce::Graphics &g, juce::Point<float> c, float size = 1.0f);
/* a pot's pointer: the white line on its top, angle in radians (0 up, clockwise) */
void knobPointer(juce::Graphics &g, juce::Point<float> c, float angle, float size = 1.0f, bool active = false);
/* subtle hover/drag chrome rim glow, plus a rotating dot on endless encoders while hovered or turned */
void knobFeedback(juce::Graphics &g, juce::Point<float> c, float size, bool dragging, bool encoder, float encAngle);

} // namespace rvart
