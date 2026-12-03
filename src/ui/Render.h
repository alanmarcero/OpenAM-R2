/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* The things on the panel, rendered (SUPER GEMEIN's way, on the Rev2's black steel): the knobs and buttons as solid
 * black plastic, each with its traced shadow, under one fixed lamp. */
#pragma once
#include <juce_graphics/juce_graphics.h>

namespace rvart {

enum Tone { WHITE, CYAN, DARK, BLACK };

void releaseRendered();                   /* (the rendered parts, freed with the last window) */

/* a knob (ribbed skirt, rounded edge, dished top; seen a little from in front, lit by the lamp), its shadow traced on
 * the panel: r its square (the knob 84 % of it); the pointer: the printed line (pos 0..1 over +-sweep pi) */
void knobBody(juce::Graphics &g, juce::Rectangle<float> r, int seed, Tone tone);
void knobPointer(juce::Graphics &g, juce::Rectangle<float> r, float pos, float sweep, Tone tone, int seed = 0);
/* a square button: its plastic cap (style 0 light, 1 dark, 2 the Rev2's frosted blue-grey), pressed or not, its use;
 * r the cap */
void buttonBody(juce::Graphics &g, juce::Rectangle<float> r, int style, bool down, int seed);

} // namespace rvart
