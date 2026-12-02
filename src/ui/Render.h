/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* The panel's light and the things on it, rendered (SUPER GEMEIN's way, on the Rev2's black steel): the lamp's
 * fall-off and its broken reflection, a few years of gentle use, the knobs and buttons as solid black plastic, each
 * its own, with its traced shadow. GRAPHICS HQ / SQ and the LIGHT's scenes. */
#pragma once
#include <juce_graphics/juce_graphics.h>
#include <vector>

namespace rvart {

enum Tone { WHITE, CYAN, DARK, BLACK };

void releaseRendered();                   /* (the rendered parts, freed with the last window) */
void lampFalloff(juce::Graphics &g, juce::Rectangle<float> r);
void lampReflection(juce::Graphics &g, juce::Rectangle<float> r, float px);
void panelEdge(juce::Graphics &g, juce::Rectangle<float> r);
/* px: a screen pixel in panel units; played: the knobs worn round most; keepOut: the controls (nothing on them) */
void wear(juce::Graphics &g, juce::Rectangle<float> r, float px, const std::vector<juce::Point<float>> &played,
          const std::vector<juce::Rectangle<float>> &keepOut);

/* HQ: every knob and button its own, four samples a pixel, the lamp a soft box; SQ: a few of each shared, lighter */
void setHQ(bool hq);
bool isHQ();
/* the light: the lamp's place (u, v: -1..1 across the panel), its colour (warm > 0), hardness, the room's brightness,
 * the corners' shade. Scenes: STUDIO, DAYLIGHT, EVENING, STAGE, NIGHT. */
struct Light { float u = -0.36f, v = -0.45f, warm = 0.08f, hard = 0.55f, room = 1.0f, vignette = 0.0f; int scene = 0; bool custom = false; };
void setLight(const Light &l);
const Light &light();
void lightVector(float &x, float &y, float &z);
Light scene(int i);
const char *sceneName(int i);
constexpr int NSCENES = 5;

/* a knob (ribbed skirt, rounded edge, dished top; seen a little from in front, lit by the lamp), its shadow traced on
 * the panel: r its square (the knob 84 % of it); the pointer: the printed line (pos 0..1 over +-sweep pi) */
void knobBody(juce::Graphics &g, juce::Rectangle<float> r, int seed, Tone tone);
void knobPointer(juce::Graphics &g, juce::Rectangle<float> r, float pos, float sweep, Tone tone, int seed = 0);
/* a square button: its plastic cap (style 0 light, 1 dark, 2 the Rev2's frosted blue-grey), pressed or not, its use;
 * r the cap */
void buttonBody(juce::Graphics &g, juce::Rectangle<float> r, int style, bool down, int seed);

} // namespace rvart
