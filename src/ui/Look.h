/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* The look of the Rev2 desktop module's face: matte charcoal steel with one white ink for every legend and frame,
 * grey rubber buttons in black bezels that glow red, small red LEDs, a black OLED, oiled mahogany cheeks; the knobs
 * are rendered (Render.h). Every function draws in the face's millimetres (x 0 its left edge, y 0 its rear edge) and
 * takes the pixel density from the Graphics. The fonts are embedded (Saira's static cuts: SIL OFL, fonts/). */
#pragma once
#include <juce_audio_utils/juce_audio_utils.h>

namespace rvui
{
inline constexpr float MM = 3.58f;                   /* panel units a millimetre */
/* the panel's top left: the left cheek's outer edge, its rear end */
inline constexpr float X0 = -14.7f, Y0 = -2.5f;
inline constexpr float FACE_W = 491.3f, FACE_H = 193.6f;

namespace col
{
const juce::Colour face{0xff2f3032}, ink{0xfff2f3f3}, gap{0xff050505}, wood{0xff8a5a3e}, cap{0xff5c5b5d},
    bezel{0xff050505}, litBody{0xfff01a2c}, litCore{0xffffdfd6}, litMid{0xfff2483c},
    ledOff{0xff541b17}, ledBody{0xffff3824},
    ledCore{0xffffe6b8}, ledHalo{0xffe0201a}, glass{0xff050608}, oled{0xffe8fbff}, oledDim{0xff7e8e96},
    menu{0xff1d1e21}, menuHighlight{0xffb3241a}, field{0xff0b0b0c}, dialogButton{0xff2a2b2e}, litDimple{0xff7a0010},
    grainDark{0xff3a1e10}, grainLight{0xffc08a64}, pore{0xff26120a}, closeTop{0xff3a3c41}, closeBottom{0xff151618},
    knob{0xff141414}, knobTop{0xff1c1e20}, chrome{0xff5a5e60}, chromeShine{0xffe8eef0};
}

/* Saira: Bold (the print), SemiCondensed Bold, SemiCondensed Medium (the OLED, menus), ExtraBold Expanded (the name) */
enum class Face { bold, condensed, oled, wordmark };
/* the print's kinds, each its cut, cap height and tracking */
enum class Role { title, label, mixed, numeral, jack, led, small, wordmark };

/* the fonts: they live while an editor is open (a SharedResourcePointer in each) */
struct UiResources
{
    UiResources() = default;
    ~UiResources();
};
juce::Font font(Face f, float height);
/* a font whose capitals stand cap high */
juce::Font capFont(Face f, float cap);

class Look : public juce::LookAndFeel_V4
{
public:
    Look();
    juce::Typeface::Ptr getTypefaceForFont(const juce::Font &) override;
    juce::Font getPopupMenuFont() override { return font(Face::oled, 16.0f); }
    juce::Font getAlertWindowTitleFont() override { return font(Face::bold, 18.0f); }
    juce::Font getAlertWindowMessageFont() override { return font(Face::oled, 16.0f); }
    juce::Font getAlertWindowFont() override { return font(Face::oled, 15.0f); }
    juce::Font getTextButtonFont(juce::TextButton &, int h) override
    {
        return font(Face::bold, juce::jmin(16.0f, (float)h * 0.6f));
    }
    void drawPopupMenuBackground(juce::Graphics &, int w, int h) override;
    void drawPopupMenuSectionHeader(juce::Graphics &, const juce::Rectangle<int> &area,
                                    const juce::String &sectionName) override;
    void drawCornerResizer(juce::Graphics &, int w, int h, bool isMouseOver, bool isMouseDragging) override;
};

/* mm to panel pixels */
juce::Rectangle<float> toPanel(juce::Rectangle<float> mm);
/* r with its edges on whole pixels, at least one pixel each way */
juce::Rectangle<float> snapped(juce::Graphics &, juce::Rectangle<float> r);

/* one line of print in the ink: at.x its ink's left, centre or right (align -1, 0, 1), at.y its cap top */
void drawPrint(juce::Graphics &, const juce::String &, Role, juce::Point<float> at, int align = 0);
float roleCap(Role);
/* lines of print w wide, in whole pixels (at least one), their straight runs crisp: a level or upright rule from a to
 * b (returns where it went); a box (r: its lines' centres, corners rad), with a gap in its top line if any */
juce::Rectangle<float> drawRule(juce::Graphics &, juce::Point<float> a, juce::Point<float> b, float w);
void drawBox(juce::Graphics &, juce::Rectangle<float> r, float rad, float w, juce::Range<float> gap = {});
/* a section's frame (r: its lines' centres), its title in a gap in the top line */
void drawFrame(juce::Graphics &, juce::Rectangle<float> r, const juce::String &title);
/* the gap a frame's top line leaves for its title */
juce::Range<float> titleGap(juce::Rectangle<float> r, const juce::String &title);

/* a pot's printed scale: 11 ticks (or ticks, one a value); bipolar: 0, - and +; oscMix: 1 and 2 beside it; size: the
 * knob's (1 the panel's) */
enum class Scale { plain, bipolar, oscMix };
void drawScale(juce::Graphics &, juce::Point<float> c, Scale, float size = 1.0f, int ticks = 11);

/* a button at c: its black bezel and grey cap (with the panel); lit, held or under the mouse (live) */
void drawButton(juce::Graphics &, juce::Point<float> c, bool wide);
void drawButtonState(juce::Graphics &, juce::Point<float> c, bool wide, bool lit, bool down, bool over);
juce::Rectangle<float> buttonBezel(juce::Point<float> c, bool wide);
/* a small LED at c: level 0 unlit (with the panel), above 0 lit (live, with its glow) */
void drawLed(juce::Graphics &, juce::Point<float> c, float level);

/* the face, the gap round it, the cheeks, and the lower Prophet Rev2 keyboard/wheel bay */
void drawFace(juce::Graphics &);
void drawKeyboardDeck(juce::Graphics &, juce::Rectangle<float> pitchSlot, juce::Rectangle<float> modSlot,
                      juce::Rectangle<float> kbWell);
void drawRev2Wheel(juce::Graphics &, juce::Rectangle<float> slot, float value, bool isPitch, bool dragging);
} // namespace rvui
