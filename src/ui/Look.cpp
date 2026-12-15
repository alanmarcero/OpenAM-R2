/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
#include "Look.h"
#include "BinaryData.h"

namespace rvui
{
/* the fonts: plain pointers, made when first drawn and freed when the last editor closes. Never function
 * statics: those are freed while the host unloads the DLL, under Windows' loader lock (PROPHET 67's lesson) */
struct Store
{
    juce::Typeface::Ptr t[4];
    float capRatio[4] = {};              /* a capital's height over the font's height, measured */
    juce::Image grain;                   /* the face's grain: one noise value a screen pixel */
};
static Store *store = nullptr;
static Store &get()
{
    if (store == nullptr)
    {
        store = new Store();
        store->t[0] = juce::Typeface::createSystemTypefaceFor(BinaryData::SairaBold_ttf, BinaryData::SairaBold_ttfSize);
        store->t[1] = juce::Typeface::createSystemTypefaceFor(BinaryData::SairaSemiCondensedBold_ttf,
                                                              BinaryData::SairaSemiCondensedBold_ttfSize);
        store->t[2] = juce::Typeface::createSystemTypefaceFor(BinaryData::SairaSemiCondensedMedium_ttf,
                                                              BinaryData::SairaSemiCondensedMedium_ttfSize);
        store->t[3] = juce::Typeface::createSystemTypefaceFor(BinaryData::SairaExpandedExtraBold_ttf,
                                                              BinaryData::SairaExpandedExtraBold_ttfSize);
        for (int i = 0; i < 4; i++) {
            juce::GlyphArrangement ga;
            ga.addLineOfText(juce::Font(juce::FontOptions(store->t[i]).withHeight(100.0f)), "H", 0.0f, 0.0f);
            juce::Path h;
            ga.createPath(h);
            store->capRatio[i] = h.getBounds().getHeight() / 100.0f;
        }
    }
    return *store;
}
UiResources::~UiResources()
{
    /* (the last editor closed: the fonts and the grain let go here, on the message thread, never when the
     * host unloads the plugin: on Windows that runs under the loader's lock, and freeing fonts there hung FL Studio) */
    delete store;
    store = nullptr;
    juce::Typeface::clearTypefaceCache();
    juce::ImageCache::releaseUnusedImages();
}

juce::Font font(Face f, float height) { return juce::Font(juce::FontOptions(get().t[(int)f]).withHeight(height)); }
juce::Font capFont(Face f, float cap) { return font(f, cap / get().capRatio[(int)f]); }

Look::Look()
{
    using namespace juce;
    setColour(ResizableWindow::backgroundColourId, col::gap);
    setColour(PopupMenu::backgroundColourId, col::menu);
    setColour(PopupMenu::textColourId, col::ink);
    setColour(PopupMenu::highlightedBackgroundColourId, col::menuHighlight);
    setColour(PopupMenu::highlightedTextColourId, Colours::white);
    setColour(PopupMenu::headerTextColourId, col::oledDim);
    setColour(AlertWindow::backgroundColourId, col::menu);
    setColour(AlertWindow::textColourId, col::ink);
    setColour(AlertWindow::outlineColourId, col::ink.withAlpha(0.28f));
    setColour(TextEditor::backgroundColourId, col::field);
    setColour(TextEditor::textColourId, col::ink);
    setColour(TextEditor::outlineColourId, col::ink.withAlpha(0.22f));
    setColour(TextEditor::focusedOutlineColourId, col::litBody.withAlpha(0.75f));
    setColour(TextEditor::highlightColourId, col::menuHighlight.withAlpha(0.65f));
    setColour(TextEditor::highlightedTextColourId, Colours::white);
    setColour(ComboBox::backgroundColourId, col::field);
    setColour(ComboBox::textColourId, col::ink);
    setColour(ComboBox::outlineColourId, col::ink.withAlpha(0.25f));
    setColour(ComboBox::arrowColourId, col::oledDim);
    setColour(TextButton::buttonColourId, col::dialogButton);
    setColour(TextButton::buttonOnColourId, col::menuHighlight);
    setColour(TextButton::textColourOffId, col::ink);
    setColour(TextButton::textColourOnId, Colours::white);
    setColour(Label::textColourId, col::ink);
    setColour(ScrollBar::thumbColourId, col::cap);
}

juce::Typeface::Ptr Look::getTypefaceForFont(const juce::Font &f) { return get().t[f.isBold() ? 0 : 2]; }

void Look::drawPopupMenuBackground(juce::Graphics &g, int w, int h)
{
    g.fillAll(findColour(juce::PopupMenu::backgroundColourId));
    g.setColour(col::gap);
    g.drawRect(0, 0, w, h, 1);
    g.setColour(col::ink.withAlpha(0.24f));
    g.drawRect(1, 1, w - 2, h - 2, 1);
}

void Look::drawPopupMenuSectionHeader(juce::Graphics &g, const juce::Rectangle<int> &area,
                                      const juce::String &sectionName)
{
    g.setFont(font(Face::bold, 13.5f));
    g.setColour(col::oledDim);
    auto r = area.reduced(10, 0);
    g.drawFittedText(sectionName.toUpperCase(), r.withTrimmedBottom(3), juce::Justification::centredLeft, 1);
    g.setColour(col::ink.withAlpha(0.14f));
    g.fillRect(r.getX(), area.getBottom() - 2, r.getWidth(), 1);
}

/* the window's resize corner: only shown under the mouse, keeping the wood clean at rest */
void Look::drawCornerResizer(juce::Graphics &g, int w, int h, bool isMouseOver, bool isMouseDragging)
{
    if (!isMouseOver && !isMouseDragging)
        return;
    const float r = juce::jmax(1.2f, (float)juce::jmin(w, h) * 0.06f);
    const float step = r * 2.8f;
    g.setColour(col::ink.withAlpha(isMouseDragging ? 0.8f : 0.55f));
    for (int row = 0; row < 3; row++)
        for (int col = 0; col <= row; col++) {
            const float x = (float)w - 2.0f * r - (float)col * step;
            const float y = (float)h - 2.0f * r - (float)(row - col) * step;
            g.fillEllipse(x - r, y - r, 2.0f * r, 2.0f * r);
        }
}

/* --------------------------------------------------------------------------------- the units --- */
juce::Rectangle<float> toPanel(juce::Rectangle<float> mm)
{
    return {(mm.getX() - X0) * MM, (mm.getY() - Y0) * MM, mm.getWidth() * MM, mm.getHeight() * MM};
}

juce::Rectangle<float> snapped(juce::Graphics &g, juce::Rectangle<float> r)
{
    const float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
    const float x0 = std::round((r.getX() - X0) * sc), x1 = juce::jmax(x0 + 1.0f, std::round((r.getRight() - X0) * sc));
    const float y0 = std::round((r.getY() - Y0) * sc);
    const float y1 = juce::jmax(y0 + 1.0f, std::round((r.getBottom() - Y0) * sc));
    return {x0 / sc + X0, y0 / sc + Y0, (x1 - x0) / sc, (y1 - y0) / sc};
}

/* --------------------------------------------------------------------------------- the print --- */
namespace
{
struct Style
{
    Face face;
    float cap, track;                    /* (cap height in mm; tracking: JUCE's extra kerning, of the height) */
};
/* title, label, mixed, numeral, jack, led, small, wordmark: Face::bold across panel print in clear tiers */
const Style STYLE[] = {{Face::bold, 3.0f, -0.035f},    {Face::bold, 2.50f, -0.025f},
                       {Face::bold, 2.50f, -0.019f},   {Face::bold, 2.50f, 0.0f},
                       {Face::bold, 2.25f, -0.032f},   {Face::bold, 2.10f, -0.025f},
                       {Face::bold, 2.10f, -0.025f},   {Face::wordmark, 11.5f, 0.0f}};
} // namespace

float roleCap(Role r) { return STYLE[(int)r].cap; }

void drawPrint(juce::Graphics &g, const juce::String &t, Role r, juce::Point<float> at, int align)
{
    const float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
    const auto &s = STYLE[(int)r];
    juce::GlyphArrangement ga;
    ga.addLineOfText(capFont(s.face, s.cap).withExtraKerningFactor(s.track), t, 0.0f, 0.0f);
    juce::Path p;
    ga.createPath(p);
    const auto b = p.getBounds();
    const float x = at.x - b.getX() - b.getWidth() * 0.5f * (float)(align + 1), y = at.y + s.cap;
    /* (the line's start and its baseline on whole pixels: the stems and the caps' tops stay crisp) */
    const float ox = std::round((x - X0) * sc) / sc + X0, oy = std::round((y - Y0) * sc) / sc + Y0;
    g.setColour(col::ink);
    g.fillPath(p, juce::AffineTransform::translation(ox, oy));
}

juce::Rectangle<float> drawRule(juce::Graphics &g, juce::Point<float> a, juce::Point<float> b, float w)
{
    /* a line of print w wide on the screen: whole pixels, at least one; its centre goes where its edges are crisp */
    const float sc = g.getInternalContext().getPhysicalPixelScaleFactor(), k = juce::jmax(1.0f, std::round(w * sc));
    const juce::Rectangle<float> run(a, b);
    const float h = k / sc * 0.5f;
    const float cx = (std::round((run.getCentreX() - X0) * sc - k * 0.5f) + k * 0.5f) / sc + X0;
    const float cy = (std::round((run.getCentreY() - Y0) * sc - k * 0.5f) + k * 0.5f) / sc + Y0;
    /* (across the run: the pen's width, with sharp edges) */
    const auto px = snapped(g, juce::Rectangle<float>::leftTopRightBottom(juce::jmin(run.getX(), cx - h),
                                                                          juce::jmin(run.getY(), cy - h),
                                                                          juce::jmax(run.getRight(), cx + h),
                                                                          juce::jmax(run.getBottom(), cy + h)));
    g.setColour(col::ink);
    g.fillRect(px);
    return px;
}

void drawBox(juce::Graphics &g, juce::Rectangle<float> r, float rad, float w, juce::Range<float> gap)
{
    /* a line of print w wide on the screen: whole pixels, at least one; its centre goes where its edges are crisp */
    const float sc = g.getInternalContext().getPhysicalPixelScaleFactor(), k = juce::jmax(1.0f, std::round(w * sc));
    const float x0 = (std::round((r.getX() - X0) * sc - k * 0.5f) + k * 0.5f) / sc + X0;
    const float x1 = (std::round((r.getRight() - X0) * sc - k * 0.5f) + k * 0.5f) / sc + X0;
    const float y0 = (std::round((r.getY() - Y0) * sc - k * 0.5f) + k * 0.5f) / sc + Y0;
    const float y1 = (std::round((r.getBottom() - Y0) * sc - k * 0.5f) + k * 0.5f) / sc + Y0;
    /* (with no gap, the line starts and ends at mid) */
    const float pi = juce::MathConstants<float>::pi, mid = r.getCentreX();
    const juce::Range<float> none(mid, mid);
    const auto ends = gap.isEmpty() ? none : gap;
    juce::Path p;
    p.startNewSubPath(ends.getEnd(), y0);
    p.addCentredArc(x1 - rad, y0 + rad, rad, rad, 0.0f, 0.0f, 0.5f * pi);
    p.addCentredArc(x1 - rad, y1 - rad, rad, rad, 0.0f, 0.5f * pi, pi);
    p.addCentredArc(x0 + rad, y1 - rad, rad, rad, 0.0f, pi, 1.5f * pi);
    p.addCentredArc(x0 + rad, y0 + rad, rad, rad, 0.0f, 1.5f * pi, 2.0f * pi);
    p.lineTo(ends.getStart(), y0);
    g.setColour(col::ink);
    g.strokePath(p, juce::PathStrokeType(k / sc));
}

juce::Range<float> titleGap(juce::Rectangle<float> r, const juce::String &title)
{
    const auto &s = STYLE[(int)Role::title];
    juce::GlyphArrangement ga;
    ga.addLineOfText(capFont(s.face, s.cap).withExtraKerningFactor(s.track), title, 0.0f, 0.0f);
    juce::Path p;
    ga.createPath(p);
    /* (1 mm of face each side) */
    const float half = p.getBounds().getWidth() * 0.5f + 1.0f;
    return {r.getCentreX() - half, r.getCentreX() + half};
}

void drawFrame(juce::Graphics &g, juce::Rectangle<float> r, const juce::String &title)
{
    drawBox(g, r, 3.2f, 0.9f, titleGap(r, title));
    /* the title's capitals centred on the line */
    drawPrint(g, title, Role::title, {r.getCentreX(), r.getY() - STYLE[(int)Role::title].cap * 0.5f});
}

void drawScale(juce::Graphics &g, juce::Point<float> c, Scale s, float size, int ticks)
{
    const float step = 300.0f / (float)(ticks - 1);
    const float rOut = 8.55f * size;
    g.setColour(col::ink);
    for (int i = 0; i < ticks; i++) {
        const float rad = juce::degreesToRadians(-150.0f + step * (float)i);
        if (s != Scale::bipolar || size < 0.8f || 2 * i != ticks - 1)
            g.drawLine({c.getPointOnCircumference(5.45f * size, rad), c.getPointOnCircumference(rOut, rad)},
                       0.68f * size);
    }
    const float half = STYLE[(int)Role::numeral].cap * 0.5f;
    if (s == Scale::oscMix) {
        /* 1 and 2 set cleanly outboard of the scale's lower ticks and clear of the label */
        const float deg = size < 1.0f ? 105.0f : 125.0f;
        const float r = size < 1.0f ? 12.6f : 11.2f;
        const auto mixRole = size < 1.0f ? Role::small : Role::numeral;
        const float mixHalf = STYLE[(int)mixRole].cap * 0.5f;
        drawPrint(g, "1", mixRole,
                  c.getPointOnCircumference(r * size, juce::degreesToRadians(-deg)).translated(0.0f, -mixHalf));
        drawPrint(g, "2", mixRole,
                  c.getPointOnCircumference(r * size, juce::degreesToRadians(deg)).translated(0.0f, -mixHalf));
    }
    if (s != Scale::bipolar)
        return;
    /* on EDIT's smaller knobs the 12-o'clock tick stands in for "0"; on FRONT raise "0" clear of the rim and ticks */
    if (size >= 0.8f) {
        const float zero = 6.75f * size + half;
        drawPrint(g, "0", Role::numeral, c.translated(0.0f, -zero - half));
    }
    g.setColour(col::ink);
    const float signDeg = size < 0.8f ? 139.0f : 128.0f;
    const float signR = size < 0.8f ? 10.45f * size : 10.6f * size;
    const auto minus = c.getPointOnCircumference(signR, juce::degreesToRadians(-signDeg));
    const auto plus = c.getPointOnCircumference(signR, juce::degreesToRadians(signDeg));
    const float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
    const float arm = juce::jmax(1.0f, std::round(0.58f * size * sc)) / sc;
    const float len = juce::jmax(2.0f * arm, std::round(1.85f * size * sc) / sc);
    auto snapArm = [&](juce::Point<float> p, float w, float h) {
        return juce::Rectangle<float>(std::round((p.x - w * 0.5f - X0) * sc) / sc + X0,
                                      std::round((p.y - h * 0.5f - Y0) * sc) / sc + Y0, w, h);
    };
    g.fillRect(snapArm(minus, len, arm));
    g.fillRect(snapArm(plus, len, arm));
    g.fillRect(snapArm(plus, arm, len));
}

/* ------------------------------------------------------------------------------ the buttons --- */
static const juce::Rectangle<float> BEZEL_WIDE(12.4f, 7.4f), BEZEL_SQUARE(8.2f, 8.5f);
static const juce::Rectangle<float> CAP_WIDE(10.7f, 4.2f), CAP_SQUARE(6.3f, 5.4f);

juce::Rectangle<float> buttonBezel(juce::Point<float> c, bool wide)
{
    return (wide ? BEZEL_WIDE : BEZEL_SQUARE).withCentre(c);
}

void drawButton(juce::Graphics &g, juce::Point<float> c, bool wide)
{
    using namespace juce;
    const auto bezel = snapped(g, buttonBezel(c, wide)), cap = snapped(g, (wide ? CAP_WIDE : CAP_SQUARE).withCentre(c));
    /* the bezel stands a little proud of the face: a soft shadow down and right, its top left edge catching the
     * light */
    for (int i = 3; i >= 1; i--) {
        g.setColour(Colours::black.withAlpha(0.14f));
        g.fillRoundedRectangle(bezel.translated(0.25f, 0.35f).expanded(0.15f * (float)i), 1.5f + 0.15f * (float)i);
    }
    g.setColour(col::bezel);
    g.fillRoundedRectangle(bezel, 1.5f);
    Path edge;
    edge.addRoundedRectangle(bezel.reduced(0.15f), 1.35f);
    g.setGradientFill(ColourGradient(Colours::white.withAlpha(0.22f), bezel.getX(), bezel.getY(),
                                     Colours::white.withAlpha(0.0f), bezel.getCentreX(), bezel.getBottom(), false));
    g.strokePath(edge, PathStrokeType(0.3f));
    /* the grey rubber cap, a little lighter at the top */
    g.setGradientFill(ColourGradient(col::cap.brighter(0.12f), 0.0f, cap.getY(), col::cap.darker(0.25f), 0.0f,
                                     cap.getBottom(), false));
    g.fillRoundedRectangle(cap, 0.8f);
    /* the cap's moulded grid of dimples, each a small hollow: its top left edge in shade, its bottom right catching
     * the light */
    const float pitch = 1.05f, d = 0.56f;
    const int nx = (int)((cap.getWidth() - 0.8f) / pitch), ny = (int)((cap.getHeight() - 0.6f) / pitch);
    const float x0 = cap.getCentreX() - pitch * (float)(nx - 1) * 0.5f;
    const float y0 = cap.getCentreY() - pitch * (float)(ny - 1) * 0.5f;
    for (int j = 0; j < ny; j++)
        for (int i = 0; i < nx; i++) {
            const auto p = juce::Point<float>(x0 + pitch * (float)i, y0 + pitch * (float)j);
            g.setColour(Colours::black.withAlpha(0.22f));
            g.fillEllipse(juce::Rectangle<float>(d, d).withCentre(p.translated(-0.06f, -0.06f)));
            g.setColour(juce::Colours::white.withAlpha(0.06f));
            g.fillEllipse(juce::Rectangle<float>(d * 0.7f, d * 0.7f).withCentre(p.translated(0.12f, 0.12f)));
        }
    g.setColour(Colours::white.withAlpha(0.14f));
    g.fillRect(cap.getX() + 0.6f, cap.getY(), cap.getWidth() - 1.2f, 0.18f);
}

void drawButtonState(juce::Graphics &g, juce::Point<float> c, bool wide, bool lit, bool down, bool over)
{
    using namespace juce;
    const auto bezel = snapped(g, buttonBezel(c, wide)), cap = snapped(g, (wide ? CAP_WIDE : CAP_SQUARE).withCentre(c));
    if (lit) {
        /* lit from behind: smooth glow around the bezel, larger warm core across the rubber cap */
        const auto halo = bezel.expanded(2.2f);
        ColourGradient spill(col::litBody.withAlpha(0.40f), cap.getCentreX(), cap.getCentreY(),
                             col::litBody.withAlpha(0.0f), halo.getRight(), cap.getCentreY(), true);
        spill.addColour(0.35, col::litBody.withAlpha(0.22f));
        spill.addColour(0.70, col::litBody.withAlpha(0.06f));
        g.setGradientFill(spill);
        g.fillRoundedRectangle(halo, 3.0f);
        ColourGradient glow(col::litCore, cap.getCentreX(), cap.getCentreY(), col::litBody,
                            cap.getRight() + 0.8f, cap.getCentreY(), true);
        glow.addColour(0.32, col::litMid);
        glow.addColour(0.68, col::litBody.brighter(0.18f));
        g.setGradientFill(glow);
        g.fillRoundedRectangle(cap, 0.8f);
        /* the dimples again: lit, they show as deeper red */
        const float pitch = 1.05f, d = 0.56f;
        const int nx = (int)((cap.getWidth() - 0.8f) / pitch), ny = (int)((cap.getHeight() - 0.6f) / pitch);
        const float x0 = cap.getCentreX() - pitch * (float)(nx - 1) * 0.5f;
        const float y0 = cap.getCentreY() - pitch * (float)(ny - 1) * 0.5f;
        for (int j = 0; j < ny; j++)
            for (int i = 0; i < nx; i++) {
                const auto p = juce::Point<float>(x0 + pitch * (float)i, y0 + pitch * (float)j);
                g.setColour(col::litDimple.withAlpha(0.22f));
                g.fillEllipse(juce::Rectangle<float>(d, d).withCentre(p.translated(-0.06f, -0.06f)));
                g.setColour(juce::Colours::white.withAlpha(0.06f));
                g.fillEllipse(juce::Rectangle<float>(d * 0.7f, d * 0.7f).withCentre(p.translated(0.12f, 0.12f)));
            }
    }
    if (!down && !over)
        return;
    if (down) {
        g.setColour(Colours::black.withAlpha(0.34f));
        g.fillRoundedRectangle(cap, 0.8f);
        g.setColour(Colours::black.withAlpha(0.50f));
        g.fillRect(cap.getX() + 0.3f, cap.getY(), cap.getWidth() - 0.6f, 0.38f);
        g.fillRect(cap.getX(), cap.getY() + 0.3f, 0.32f, cap.getHeight() - 0.6f);
        return;
    }
    g.setColour(Colours::white.withAlpha(lit ? 0.12f : 0.09f));
    g.fillRoundedRectangle(cap, 0.8f);
    g.setColour(Colours::white.withAlpha(0.24f));
    g.drawRoundedRectangle(bezel.reduced(0.15f), 1.35f, 0.28f);
}

/* --------------------------------------------------------------------------------- the LEDs --- */
void drawLed(juce::Graphics &g, juce::Point<float> c, float level)
{
    using namespace juce;
    const auto lens = snapped(g, Rectangle<float>(3.0f, 2.0f).withCentre(c));
    if (level <= 0.0f) {
        /* flush, in a thin black rim: a dark red lens, a hair lighter at its top edge */
        g.setColour(col::gap);
        g.fillRoundedRectangle(lens.expanded(0.3f), 0.35f);
        g.setGradientFill(ColourGradient(col::ledOff.brighter(0.15f), 0.0f, lens.getY(), col::ledOff.darker(0.35f),
                                         0.0f, lens.getBottom(), false));
        g.fillRoundedRectangle(lens, 0.2f);
        return;
    }
    level = jmin(1.0f, level);
    g.setGradientFill(ColourGradient(col::ledHalo.withAlpha(0.55f * level), c.x, c.y, col::ledHalo.withAlpha(0.0f),
                                     c.x + 3.2f, c.y, true));
    g.fillEllipse(Rectangle<float>(6.4f, 5.6f).withCentre(c));
    ColourGradient body(col::ledCore, c.x, c.y, col::ledBody, lens.getRight(), c.y, true);
    body.addColour(0.35, col::ledBody.brighter(0.3f));
    g.setGradientFill(body);
    g.setOpacity(level);
    g.fillRoundedRectangle(lens, 0.2f);
    g.setOpacity(1.0f);
}

/* ---------------------------------------------------------------------------------- the face --- */
void drawFace(juce::Graphics &g)
{
    using namespace juce;
    const float right = 506.0f, bottom = 271.2f;
    g.setColour(col::gap);
    g.fillRect(Rectangle<float>(X0, Y0, right - X0, bottom - Y0));
    /* the end cheeks, oiled mahogany: both lit from the top left with broad ribbon grain and open pores */
    struct Cheek { Rectangle<float> r; bool left; int seed; };
    for (const auto &[r, left, seed] : {Cheek{{X0, Y0, -2.9f - X0, bottom - Y0}, true, 3},
                                        Cheek{{494.2f, Y0, right - 494.2f, bottom - Y0}, false, 4}}) {
        Graphics::ScopedSaveState ss(g);
        Path shape;
        shape.addRoundedRectangle(r, 2.5f);
        g.reduceClipRegion(shape);
        ColourGradient base(col::wood.brighter(0.05f), r.getX(), 0.0f, col::wood.darker(0.07f), r.getRight(), 0.0f,
                            false);
        base.addColour(0.45, col::wood);
        g.setGradientFill(base);
        g.fillRect(r);
        Random rnd(seed);
        for (int i = 0; i < 28; i++) {
            const float x0 = r.getX() + rnd.nextFloat() * r.getWidth(), amp = 0.12f + rnd.nextFloat() * 0.45f;
            const float f = 0.004f + rnd.nextFloat() * 0.009f, ph = rnd.nextFloat() * 6.28f;
            Path p;
            p.startNewSubPath(x0, r.getY());
            for (float y = r.getY(); y <= r.getBottom(); y += 4.0f)
                p.lineTo(x0 + amp * std::sin(y * f + ph) + 0.1f * std::sin(y * f * 2.1f + ph * 1.4f), y);
            const bool dark = rnd.nextFloat() < 0.6f;
            const float a = (dark ? 0.045f : 0.03f) + 0.06f * rnd.nextFloat();
            g.setColour((dark ? col::grainDark : col::grainLight).withAlpha(a));
            g.strokePath(p, PathStrokeType(0.25f + rnd.nextFloat() * 0.55f));
        }
        for (int i = 0; i < 520; i++) {
            g.setColour(col::pore.withAlpha(0.16f + 0.24f * rnd.nextFloat()));
            const float x = r.getX() + rnd.nextFloat() * r.getWidth(), y = r.getY() + rnd.nextFloat() * r.getHeight();
            g.fillRect(x, y, 0.07f, 0.35f + rnd.nextFloat() * 1.1f);
        }
        g.setGradientFill(ColourGradient(Colours::white.withAlpha(0.09f), r.getX(), r.getY(),
                                         Colours::white.withAlpha(0.0f), r.getRight(), r.getY() + r.getHeight() * 0.65f,
                                         false));
        g.fillRect(r);
        /* bevel profile along the full rounded edge */
        g.setGradientFill(ColourGradient(Colours::white.withAlpha(0.22f), r.getX(), r.getY(),
                                         Colours::black.withAlpha(0.26f), r.getRight(), r.getBottom(), false));
        g.strokePath(shape, PathStrokeType(0.95f));
    }
    const Rectangle<float> face(0.0f, 0.0f, FACE_W, FACE_H);
    g.setColour(col::face);
    g.fillRoundedRectangle(face, 1.0f);
    /* the grain: the same noise on every paint, one value a screen pixel (about 3 % of the face's brightness) */
    auto &s = get();
    if (s.grain.isNull()) {
        s.grain = Image(Image::ARGB, 256, 256, true);
        Image::BitmapData bd(s.grain, Image::BitmapData::writeOnly);
        Random rnd(2026);
        for (int y = 0; y < 256; y++)
            for (int x = 0; x < 256; x++) {
                const float v = rnd.nextFloat() * 2.0f - 1.0f;
                const auto tone = v > 0.0f ? Colours::white : Colours::black;
                bd.setPixelColour(x, y, tone.withAlpha(v > 0.0f ? 0.014f * v : -0.05f * v));
            }
    }
    const float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
    {
        Graphics::ScopedSaveState ss(g);
        g.setFillType(FillType(s.grain, AffineTransform::scale(1.0f / sc).translated(X0, Y0)));
        g.fillRoundedRectangle(face, 1.0f);
    }
    /* the sheet's bent edge: lit along the rear and the left, darker along the front and the right */
    g.setColour(Colours::white.withAlpha(0.07f));
    g.fillRect(snapped(g, {0.6f, 0.0f, FACE_W - 1.2f, 0.3f}));
    g.fillRect(snapped(g, {0.0f, 0.6f, 0.3f, FACE_H - 1.2f}));
    g.setColour(Colours::black.withAlpha(0.3f));
    g.fillRect(snapped(g, {0.6f, FACE_H - 0.3f, FACE_W - 1.2f, 0.3f}));
    g.fillRect(snapped(g, {FACE_W - 0.3f, 0.6f, 0.3f, FACE_H - 1.2f}));
}

void drawKeyboardDeck(juce::Graphics &g, juce::Rectangle<float> pitchSlot, juce::Rectangle<float> modSlot,
                      juce::Rectangle<float> kbWell)
{
    using namespace juce;
    const float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
    const Rectangle<float> deck(0.0f, FACE_H + 1.0f, FACE_W, 73.2f);
    g.setGradientFill(ColourGradient(col::face.darker(0.14f), 0.0f, deck.getY(), col::face.darker(0.35f), 0.0f, deck.getBottom(), false));
    g.fillRoundedRectangle(deck, 1.0f);
    if (!get().grain.isNull()) {
        Graphics::ScopedSaveState ss(g);
        g.setFillType(FillType(get().grain, AffineTransform::scale(1.0f / sc).translated(X0, Y0)));
        g.fillRoundedRectangle(deck, 1.0f);
    }
    g.setColour(Colours::white.withAlpha(0.06f));
    g.fillRect(snapped(g, {0.6f, deck.getY(), FACE_W - 1.2f, 0.3f}));
    g.fillRect(snapped(g, {0.0f, deck.getY() + 0.6f, 0.3f, deck.getHeight() - 1.2f}));
    g.setColour(Colours::black.withAlpha(0.38f));
    g.fillRect(snapped(g, {0.6f, deck.getBottom() - 0.35f, FACE_W - 1.2f, 0.35f}));
    g.fillRect(snapped(g, {FACE_W - 0.3f, deck.getY() + 0.6f, 0.3f, deck.getHeight() - 1.2f}));

    // Subtle Sequential left-hand wheel bay plate & clean white silkscreened center/range ticks
    const auto bay = snapped(g, {5.2f, deck.getY() + 3.2f, 57.6f, deck.getHeight() - 6.8f});
    g.setColour(Colours::black.withAlpha(0.22f));
    g.fillRoundedRectangle(bay, 1.4f);
    g.setColour(Colours::white.withAlpha(0.07f));
    g.drawRoundedRectangle(bay.reduced(0.15f), 1.3f, 0.28f);

    // Center detent ticks flanking PITCH wheel, min/max reference ticks beside MOD wheel
    g.setColour(col::ink.withAlpha(0.75f));
    const float pCy = pitchSlot.getCentreY();
    g.fillRect(snapped(g, {pitchSlot.getX() - 3.0f, pCy - 0.25f, 2.0f, 0.5f}));
    g.fillRect(snapped(g, {pitchSlot.getRight() + 1.0f, pCy - 0.25f, 2.0f, 0.5f}));
    for (const float fy : {0.14f, 0.5f, 0.86f}) {
        const float y = modSlot.getY() + modSlot.getHeight() * fy;
        g.fillRect(snapped(g, {modSlot.getRight() + 1.1f, y - 0.22f, fy == 0.5f ? 1.4f : 2.0f, 0.44f}));
    }

    // Authentic Sequential Saira Bold wheel legends directly beneath each slot
    const float labelY = pitchSlot.getBottom() + 4.4f;
    drawPrint(g, "PITCH", Role::label, {pitchSlot.getCentreX(), labelY});
    drawPrint(g, "MOD", Role::label, {modSlot.getCentreX(), labelY});

    // Recessed Fatar keybed opening
    const auto kbFrame = snapped(g, kbWell.expanded(0.95f));
    g.setColour(col::gap);
    g.fillRoundedRectangle(kbFrame, 1.0f);
    g.setColour(Colours::white.withAlpha(0.11f));
    g.fillRect(snapped(g, {kbFrame.getX() + 0.6f, kbFrame.getBottom() - 0.22f, kbFrame.getWidth() - 1.2f, 0.22f}));
}

void drawRev2Wheel(juce::Graphics &g, juce::Rectangle<float> slot, float value, bool isPitch, bool dragging)
{
    using namespace juce;
    const auto well = snapped(g, slot);
    const float v = jlimit(0.0f, 1.0f, value);

    // Beveled Sequential matte-black steel cutout
    const auto outer = well.expanded(0.95f);
    g.setColour(Colour(0xff0b0b0d));
    g.fillRoundedRectangle(outer, 1.4f);
    g.setGradientFill(ColourGradient(Colours::black.withAlpha(0.85f), outer.getX(), outer.getY(),
                                     Colours::white.withAlpha(0.14f), outer.getRight(), outer.getBottom(), false));
    g.drawRoundedRectangle(outer.reduced(0.15f), 1.3f, 0.3f);

    g.setColour(Colour(0xff040405));
    g.fillRoundedRectangle(well, 0.95f);

    // Authentic Prophet Rev2 non-backlit matte charcoal-black knurled cylindrical wheel
    {
        Graphics::ScopedSaveState ss(g);
        Path clip;
        clip.addRoundedRectangle(well.reduced(0.25f), 0.85f);
        g.reduceClipRegion(clip);

        const auto drum = well.reduced(1.1f, 0.8f);
        ColourGradient vert(Colour(0xff101113), drum.getX(), drum.getY(), Colour(0xff0d0e10), drum.getX(), drum.getBottom(), false);
        vert.addColour(0.22, Colour(0xff2c2d31));
        vert.addColour(0.46, Colour(0xff42444a));
        vert.addColour(0.72, Colour(0xff212226));
        g.setGradientFill(vert);
        g.fillRoundedRectangle(drum, 0.8f);

        // Subtle cylindrical side contour (top-left light source)
        ColourGradient horiz(Colours::white.withAlpha(0.12f), drum.getX(), drum.getCentreY(),
                             Colours::black.withAlpha(0.42f), drum.getRight(), drum.getCentreY(), false);
        horiz.addColour(0.22, Colours::white.withAlpha(0.03f));
        horiz.addColour(0.75, Colours::black.withAlpha(0.16f));
        g.setGradientFill(horiz);
        g.fillRoundedRectangle(drum, 0.8f);

        // Fine Sequential horizontal knurled traction ribs moving with wheel angle
        const float travelAngle = (v - 0.5f) * 1.18f;
        for (int i = -14; i <= 14; i++) {
            const float a = (float)i * 0.105f - travelAngle;
            if (std::abs(a) > 1.42f)
                continue;
            const float ry = drum.getCentreY() + std::sin(a) * drum.getHeight() * 0.48f;
            const float cosA = std::cos(a);
            g.setColour(Colours::black.withAlpha(0.46f * cosA));
            g.fillRect(drum.getX() + 0.45f, ry, drum.getWidth() - 0.9f, 0.34f);
            g.setColour(Colours::white.withAlpha(0.09f * cosA));
            g.fillRect(drum.getX() + 0.45f, ry + 0.34f, drum.getWidth() - 0.9f, 0.24f);
        }

        // Sculpted Sequential concave center finger recess with crisp silver-white position index bar
        const float notchY = drum.getBottom() - drum.getHeight() * (0.16f + 0.68f * v);
        const auto notch = Rectangle<float>(drum.getWidth() - 0.5f, 4.4f).withCentre({drum.getCentreX(), notchY});
        ColourGradient nGrad(Colour(0xff08080a), notch.getX(), notch.getY(), Colour(0xff4a4c52), notch.getX(), notch.getBottom(), false);
        nGrad.addColour(0.45, Colour(0xff141518));
        g.setGradientFill(nGrad);
        g.fillRoundedRectangle(notch, 0.9f);
        g.setColour(dragging ? col::litMid : (isPitch ? col::ink.withAlpha(0.86f) : col::ink.withAlpha(0.68f)));
        g.fillRect(notch.getX() + 0.9f, notchY - 0.32f, notch.getWidth() - 1.8f, 0.64f);
        g.setColour(Colours::black.withAlpha(0.62f));
        g.drawRoundedRectangle(notch, 0.9f, 0.22f);

        // Deep cylindrical shadow gradient at top & bottom of recessed trough
        g.setGradientFill(ColourGradient(Colours::black.withAlpha(0.82f), 0.0f, well.getY(), Colours::transparentBlack, 0.0f, well.getY() + 7.5f, false));
        g.fillRect(well.withHeight(7.5f));
        g.setGradientFill(ColourGradient(Colours::transparentBlack, 0.0f, well.getBottom() - 7.5f, Colours::black.withAlpha(0.86f), 0.0f, well.getBottom(), false));
        g.fillRect(well.withTop(well.getBottom() - 7.5f));
    }
}
} // namespace rvui
