/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* The look of a Prophet Rev2: a black panel with white legends and white section frames (the name set in the frame's
 * top line), black knurled knobs with a chrome ring, a dark cap and a white line (PROPHET 67's), white scale ticks
 * around them, small dark buttons with a fine grid that light red, small square red LEDs, a white-on-black OLED,
 * walnut end cheeks and the keyboard. The fonts are embedded (Saira's static cuts: SIL OFL, fonts/). */
#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <vector>

namespace rvui
{
namespace col
{
const juce::Colour panelTop{0xff19191b}, panelBottom{0xff111112}, frame{0xffe9e8e4}, legend{0xfff4f3ef},
    dim{0xff9a9a96}, accent{0xffd49a3c}, redLed{0xffff2d1c}, oledBg{0xff030406}, oled{0xffd8ecff}, oledDim{0xff5b6b7a};
}

/* Saira: Bold (the print), SemiCondensed Bold, SemiCondensed Medium (the OLED, menus), ExtraBold Expanded (the name) */
enum class Face { bold, condensed, oled, wordmark };

/* the fonts and the tag: they live while an editor is open (a SharedResourcePointer in each) */
struct UiResources
{
    UiResources() = default;
    ~UiResources();
};
juce::Font font(Face f, float height);
float textWidth(const juce::Font &, const juce::String &);

class Look : public juce::LookAndFeel_V4
{
public:
    Look();
    juce::Typeface::Ptr getTypefaceForFont(const juce::Font &) override;
    juce::Font getPopupMenuFont() override { return font(Face::oled, 16.0f); }
    juce::Font getAlertWindowTitleFont() override { return font(Face::bold, 18.0f); }
    juce::Font getAlertWindowMessageFont() override { return font(Face::oled, 16.0f); }
    juce::Font getAlertWindowFont() override { return font(Face::oled, 15.0f); }
    juce::Font getTextButtonFont(juce::TextButton &, int h) override { return font(Face::bold, juce::jmin(16.0f, (float)h * 0.6f)); }
    void drawPopupMenuBackground(juce::Graphics &, int w, int h) override;
};

/* a knob in r (square): pos 0..1; bipolar: '-' and '+' at the ends of its scale */
void drawKnob(juce::Graphics &, juce::Rectangle<float> r, float pos, bool bipolar, bool endless = false, bool pointer = true);
/* the scale printed round a knob */
void drawKnobScale(juce::Graphics &, juce::Rectangle<float> r, bool bipolar);
/* its white line alone (a knob's body is drawn once and kept: only the line moves) */
void drawKnobPointer(juce::Graphics &, juce::Rectangle<float> r, float pos, bool endless);
/* a Rev2 button: dark with a fine grid, lit red when on */
void drawButton(juce::Graphics &, juce::Rectangle<float> r, bool on, bool down, bool over);
/* over a rendered cap: lit red, pressed, under the mouse */
void drawButtonLight(juce::Graphics &, juce::Rectangle<float> r, bool on, bool down, bool over);
/* a small square LED */
void drawLed(juce::Graphics &, juce::Point<float> c, float size, float level);
void drawSection(juce::Graphics &, juce::Rectangle<float> r, const juce::String &title);
void drawLegend(juce::Graphics &, const juce::String &, juce::Rectangle<float>, float size = 12.0f,
                juce::Justification j = juce::Justification::centred);
/* the panel: black steel under a fine stippled powder coat (sc: the pixels a panel unit, for the coat's density) */
void drawPanelFace(juce::Graphics &, juce::Rectangle<float> r, float sc);
void drawPanelEdge(juce::Graphics &, juce::Rectangle<float> r);
/* a few years of use over the print (px: a screen pixel in panel units; played: the knobs worn round most) */
void drawWear(juce::Graphics &, juce::Rectangle<float> r, float px, const std::vector<juce::Point<float>> &played);
void drawScrew(juce::Graphics &, juce::Point<float> c, float r);
void drawWood(juce::Graphics &, juce::Rectangle<float> r, int seed);
/* an end cheek of dark anodised, brushed aluminium (right: the right one) */
void drawMetalCheek(juce::Graphics &, juce::Rectangle<float> r, bool right, int seed);
void drawTag(juce::Graphics &, juce::Rectangle<float> r);
} // namespace rvui
