/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
#include "PluginEditor.h"
#include "PanelDialog.h"
#include "PatchFolderIO.h"
#include "WindowSize.h"
#include "ui/Render.h"
#include <climits>
#include <optional>

using namespace rvui;
using namespace rv;
using Panel = ReevesPanel;

namespace
{
const juce::Rectangle<float> GLASS(230.3f, 23.0f, 30.9f, 27.0f);   /* the display's screen (face mm) */
const juce::Rectangle<float> PITCH_SLOT(13.8f, 202.2f, 12.2f, 44.5f), MOD_SLOT(42.0f, 202.2f, 12.2f, 44.5f);
const juce::Rectangle<float> KB_WELL(66.5f, 198.2f, 418.2f, 64.2f);

inline bool isMenuTrigger(const juce::MouseEvent &e) { return e.mods.isPopupMenu() || e.mods.isAltDown(); }
inline bool isSecondaryReleaseWhileLeftHeld(const juce::MouseEvent &e) noexcept
{
    return e.mods.isRightButtonDown() && !e.mods.isLeftButtonDown();
}
inline bool isParamLockedIn(juce::Component &c, const juce::RangedAudioParameter *p) noexcept
{
    if (p == nullptr)
        return false;
    auto *pnl = c.findParentComponentOfClass<Panel>();
    return pnl != nullptr && pnl->proc.midiCc.isLocked(p->paramID);
}

/* a right-click (or alt-click, or ctrl-click on the Mac) on a control: unified Lock Param, CC Assignment
 * (including Wiggle MIDI Learn), Value submenu, Reset, Enter Value, Copy/Paste Value. */
static bool ccMenu(juce::Component &c, const juce::MouseEvent &e,
                   const std::function<juce::RangedAudioParameter *()> &param)
{
    if (!isMenuTrigger(e))
        return false;
    if (!param)
        return true;
    auto *p = param();
    auto *panel = c.findParentComponentOfClass<Panel>();
    if (!p || !panel)
        return true;
    panel->proc.midiCc.showMenu(p->paramID, c);
    return true;
}

/* a line of display text (the OLED's, EDIT's readouts'): its ink's left, centre or right at at.x (align -1, 0, 1), its
 * cap top at at.y, at most w wide (Panel::fit: a smaller cap keeps the middle); a faint glow round it */
static void line(juce::Graphics &g, const juce::String &t, Face f, float cap, juce::Point<float> at, int align,
                 juce::Colour c = col::oled, float w = Panel::TEXT_W)
{
    const auto fit = Panel::fit(t, f, cap, w);
    juce::GlyphArrangement ga;
    ga.addLineOfText(capFont(fit.face, fit.cap), fit.text, 0.0f, 0.0f);
    juce::Path p;
    ga.createPath(p);
    const auto b = p.getBounds();
    /* (the line's start and its baseline on whole pixels, as the panel's print) */
    const float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
    const float x = at.x - b.getWidth() * 0.5f * (float)(align + 1), y = at.y + 0.5f * (cap + fit.cap);
    const float ox = std::round((x - X0) * sc) / sc + X0, oy = std::round((y - Y0) * sc) / sc + Y0;
    p.applyTransform(juce::AffineTransform::translation(-b.getX() + ox, oy));
    g.setColour(c.withMultipliedAlpha(0.11f));
    g.strokePath(p, juce::PathStrokeType(0.28f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour(c);
    g.fillPath(p);
}

/* the Rev2's musical names for EFFECT PARAM 1 and PARAM 2 (dsp/Fx.h) */
static const char *fxParamName(int fxType, bool param2)
{
    if (fxType >= FX_DELAY_MONO && fxType <= FX_BBD)
        return param2 ? "FX Feedback" : "FX Time";
    if (fxType >= FX_CHORUS && fxType <= FX_FLANGER2)
        return param2 ? "FX Depth" : "FX Rate";
    if (fxType == FX_REVERB)
        return param2 ? "FX Colour" : "FX Time";
    if (fxType == FX_RINGMOD)
        return param2 ? "FX Tracking" : "FX Tuning";
    if (fxType == FX_DISTORTION)
        return param2 ? "FX Tone" : "FX Gain";
    if (fxType == FX_HPF)
        return param2 ? "FX Resonance" : "FX Cutoff";
    return param2 ? "FX Param 2" : "FX Param 1";
}

static juce::String midiNoteName(int note)
{
    static const char *const NOTE[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    const int n = juce::jlimit(0, 127, note);
    return juce::String(NOTE[n % 12]) + juce::String(n / 12 - 2);
}

/* a sequence as one number (FNV-1a over its bytes): what shows it repaints when it changes */
static juce::int64 seqHash(const rv::SeqData &sd)
{
    uint64_t h = 1469598103934665603ull;
    for (size_t i = 0; i < sizeof sd; i++)
        h = (h ^ reinterpret_cast<const uint8_t *>(&sd)[i]) * 1099511628211ull;
    return (juce::int64)h;
}

/* the views a part shows in: bit v for view v (FRONT 0, EDIT 1 to 3; all four 15) */
constexpr int ON_FRONT = 1, ON_EDIT = 14;

/* ------------------------------------------------------------------------------- a part --- */
/* a part of the panel that draws itself over the panel's picture: placed, drawn and hit in the face's millimetres */
class Part : public juce::Component
{
public:
    void paint(juce::Graphics &g) override
    {
        g.addTransform(juce::AffineTransform::translation(-X0, -Y0).scaled(MM).translated(-getPosition().toFloat()));
        paintMm(g);
    }
    bool hitTest(int x, int y) override { return hit.contains((float)x, (float)y); }

protected:
    virtual void paintMm(juce::Graphics &) = 0;
    juce::Rectangle<float> hit;                  /* (what takes the mouse, in its own pixels) */
};

/* ------------------------------------------------------------------------------- a knob --- */
/* a parameter's knob (target: which, now: the LFO or the layer chosen), or an endless encoder (onTurn). A pot has a
 * printed scale and a pointer, an encoder neither; the body and the scale are drawn with the panel, the pointer here */
class Knob : public Part, public Panel::Live
{
public:
    using Target = std::function<juce::RangedAudioParameter *()>;
    Knob(juce::Point<float> at, Target t, std::function<void(juce::RangedAudioParameter *)> touched, float sz = 1.0f)
        : c(at), size(sz), target(std::move(t)), onTouch(std::move(touched))
    {
        setRepaintsOnMouseActivity(true);
        const auto area =
            toPanel(juce::Rectangle<float>(12.4f * size, 13.4f * size).withCentre(c.translated(0.0f, -0.5f * size)));
        setBounds(area.getSmallestIntegerContainer());
        hit = area - getPosition().toFloat();
        setComponentID("knob");                 /* (the snapshot tool's checks find the controls by these) */
    }
    Knob(juce::Point<float> at, std::function<void(int)> turn) : Knob(at, Target(), {})
    {
        onTurn = std::move(turn);
        endless = true;
        setComponentID("encoder");
    }
    ~Knob() override { endActiveDragGesture(); }
    const juce::Point<float> c;
    const float size;                            /* (1 the panel's knob; EDIT's are smaller) */
    std::optional<Scale> scale;
    int ticks = 11;                              /* (its scale's) */
    juce::String label;
    float labelDrop = 8.9f;                      /* (its label's cap top under its centre) */
    std::function<void(int)> afterSet;           /* (RATE/TIME: both oscillators' glide) */

    void paintMm(juce::Graphics &g) override
    {
        const bool active = dragging || isMouseOver();
        if (active)
            rvart::knobFeedback(g, c, size, dragging, !scale.has_value(), encAngle);
        if (scale)
            rvart::knobPointer(g, c, juce::degreesToRadians(-150.0f + 300.0f * shownPos), size, active);
    }
    void poll() override
    {
        if (!scale)
            return;
        auto *p = target();
        float pos = 0.0f;
        if (p != nullptr) {
            pos = p->getValue();
            if (auto *pnl = findParentComponentOfClass<Panel>())
                pos = p->convertTo0to1(pnl->proc.midiCc.valueFor(p->paramID));
        }
        if (std::abs(pos - shownPos) > 1.0e-6f) {
            shownPos = pos;
            repaint();
        }
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        menuClick = isMenuTrigger(e);
        if (menuClick) {
            ccMenu(*this, e, target);
            return;
        }
        endActiveDragGesture();
        auto *p = endless ? nullptr : target();
        if (!endless && (p == nullptr || isParamLockedIn(*this, p)))
            return;
        dragging = true;
        dragChanged = false;
        repaint();
        startY = e.position.y;
        acc = 0.0f;
        if (endless)
            return;
        dragParam = p;
        const auto *pnl = findParentComponentOfClass<Panel>();
        const float eff = (pnl != nullptr) ? pnl->proc.midiCc.valueFor(p->paramID) : p->convertFrom0to1(p->getValue());
        if (auto *ip = dynamic_cast<juce::AudioParameterInt *>(p)) {
            startV = juce::jlimit(ip->getRange().getStart(), ip->getRange().getEnd(), (int)std::lround(eff));
            dragParam->beginChangeGesture();
            set(p, startV);
        }
        if (dynamic_cast<juce::AudioParameterInt *>(p) == nullptr) {
            const float effNorm = p->convertTo0to1(eff);
            startV = (int)std::lround(effNorm * 1000.0f);
            dragParam->beginChangeGesture();
            p->setValueNotifyingHost(effNorm);
        }
        if (onTouch)
            onTouch(dragParam);
    }
    void mouseDrag(const juce::MouseEvent &e) override
    {
        if (!dragging || menuClick || isMenuTrigger(e))
            return;                      /* (a right-drag changes nothing) */
        float dy = startY - e.position.y;
        bool fine = e.mods.isShiftDown();
        if (endless) {
            float steps = (dy - acc) / (fine ? 14.0f : 7.0f);
            int n = (int)steps;
            if (n != 0) {
                acc += (float)n * (fine ? 14.0f : 7.0f);
                encAngle += (float)n * 0.35f;
                onTurn(n);
                repaint();
            }
            return;
        }
        auto *p = dragParam;
        if (!p)
            return;
        if (auto *ip = dynamic_cast<juce::AudioParameterInt *>(p)) {
            int lo = ip->getRange().getStart(), hi = ip->getRange().getEnd(), range = hi - lo;
            float px = juce::jlimit(1.5f, 18.0f, 240.0f / (float)juce::jmax(1, range)) * (fine ? 4.0f : 1.0f);
            const int nextVal = juce::jlimit(lo, hi, startV + (int)std::lround(dy / px));
            if (nextVal != ip->get()) {
                dragChanged = true;
                if (!scale) {
                    encAngle += (float)(nextVal - ip->get()) * 0.35f;
                    repaint();
                }
            }
            set(p, nextVal);
            return;
        }
        float v = juce::jlimit(0.0f, 1.0f, (float)startV / 1000.0f + dy / (fine ? 900.0f : 220.0f));
        if (std::abs(v - p->getValue()) > 1.0e-5f)
            dragChanged = true;
        p->setValueNotifyingHost(v);
    }
    void mouseUp(const juce::MouseEvent &e) override
    {
        if (isSecondaryReleaseWhileLeftHeld(e))
            return;
        if (menuClick) {
            menuClick = false;
            return;
        }
        if (dragging) {
            dragging = false;
            repaint();
        }
        const bool didChange = dragChanged;
        dragChanged = false;
        endActiveDragGesture();
        if (didChange) {
            if (auto *pnl = findParentComponentOfClass<Panel>())
                pnl->proc.commitUiParameterEdit();
        }
    }
    void mouseWheelMove(const juce::MouseEvent &, const juce::MouseWheelDetails &w) override
    {
        if (dragging)
            return;
        auto *pnl = findParentComponentOfClass<Panel>();
        if (pnl != nullptr && !pnl->proc.extendedSettings.scrollWheelEnabled)
            return;
        int d = w.deltaY > 0 ? 1 : w.deltaY < 0 ? -1 : 0;
        if (d == 0)
            return;
        if (endless) {
            encAngle += (float)d * 0.35f;
            onTurn(d);
            repaint();
            return;
        }
        if (auto *p = target()) {
            if (isParamLockedIn(*this, p))
                return;
            if (onTouch)
                onTouch(p);
            if (!scale) {
                encAngle += (float)d * 0.35f;
                repaint();
            }
            const float eff = (pnl != nullptr) ? pnl->proc.midiCc.valueFor(p->paramID) : p->convertFrom0to1(p->getValue());
            if (auto *ip = dynamic_cast<juce::AudioParameterInt *>(p)) {
                p->beginChangeGesture();
                set(p, juce::jlimit(ip->getRange().getStart(), ip->getRange().getEnd(), (int)std::lround(eff) + d));
                p->endChangeGesture();
            }
            if (dynamic_cast<juce::AudioParameterInt *>(p) == nullptr) {
                p->beginChangeGesture();
                p->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, p->convertTo0to1(eff) + 0.01f * (float)d));
                p->endChangeGesture();
            }
            if (pnl != nullptr)
                pnl->proc.commitUiParameterEdit();
        }
    }
    void mouseDoubleClick(const juce::MouseEvent &e) override
    {
        if (endless || isMenuTrigger(e))
            return;
        auto *p = target();
        if (p == nullptr || isParamLockedIn(*this, p)) {
            endActiveDragGesture();
            dragging = false;
            dragChanged = false;
            repaint();
            return;
        }
        dragging = false;
        dragChanged = false;
        if (dragParam != p)
            endActiveDragGesture();
        if (dragParam == nullptr)
            p->beginChangeGesture();
        p->setValueNotifyingHost(p->getDefaultValue());
        if (dragParam == p)
            endActiveDragGesture();
        if (dragParam == nullptr && p != nullptr)
            p->endChangeGesture();
        if (afterSet)
            if (auto *ip = dynamic_cast<juce::AudioParameterInt *>(p))
                afterSet(ip->get());
        if (onTouch)
            onTouch(p);
        if (auto *pnl = findParentComponentOfClass<Panel>())
            pnl->proc.commitUiParameterEdit();
        repaint();
    }

private:
    void endActiveDragGesture()
    {
        if (dragParam != nullptr) {
            auto *p = dragParam;
            dragParam = nullptr;
            p->endChangeGesture();
        }
    }
    void set(juce::RangedAudioParameter *p, int v)
    {
        p->setValueNotifyingHost(p->convertTo0to1((float)v));
        if (afterSet)
            afterSet(v);
    }
    Target target;
    juce::RangedAudioParameter *dragParam = nullptr;
    std::function<void(juce::RangedAudioParameter *)> onTouch;
    std::function<void(int)> onTurn;
    bool endless = false, menuClick = false, dragging = false, dragChanged = false;
    float shownPos = -1.0f, startY = 0.0f, acc = 0.0f, encAngle = 0.0f;
    int startV = 0;
public:
    /* the tooltip's parameter and printed label (SwtdHelp.h): covers both pots and endless encoders */
    swtd::Found tip()
    {
        swtd::Found f;
        f.param = endless ? nullptr : target();
        f.label = tipLabel.isNotEmpty() ? tipLabel : label;
        return f;
    }
    juce::String tipLabel;
};

/* ------------------------------------------------------------------------------ a button --- */
class Btn : public Part, public Panel::Live, private juce::Timer
{
public:
    Btn(juce::Point<float> at, bool isWide, std::function<void()> press, std::function<bool()> on)
        : c(at), wide(isWide), onPress(std::move(press)), isOn(std::move(on))
    {
        setRepaintsOnMouseActivity(true);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        /* (lit, its glow spills 2.2 mm) */
        setBounds(toPanel(buttonBezel(c, wide).expanded(2.4f)).getSmallestIntegerContainer());
        hit = toPanel(buttonBezel(c, wide)) - getPosition().toFloat();
    }
    ~Btn() override { stopTimer(); }
    const juce::Point<float> c;
    const bool wide;
    /* its label: its cap top from the button's centre, aligned left, centred or right (-1, 0, 1) */
    juce::Point<float> labelAt{0.0f, 8.9f};
    int labelAlign = 0;
    bool repeats = false;                        /* (held, it presses again: PREV and NEXT) */
    /* include an adjacent horizontal tab label in the button's hit area and hover highlight */
    void extendHit(float rightMm)
    {
        const auto bez = buttonBezel(c, wide);
        const auto full = bez.withRight(juce::jmax(bez.getRight(), rightMm));
        labelPill = juce::Rectangle<float>(bez.getRight() + 0.6f, bez.getY() + 0.6f,
                                           juce::jmax(0.0f, rightMm - bez.getRight() - 0.6f), bez.getHeight() - 1.2f);
        setBounds(toPanel(full.expanded(2.4f)).getSmallestIntegerContainer());
        hit = toPanel(full) - getPosition().toFloat();
    }
    void paintMm(juce::Graphics &g) override
    {
        drawButtonState(g, c, wide, lit, down, isMouseOver());
        if (isMouseOver() && labelPill.getWidth() > 0.0f) {
            g.setColour(juce::Colours::white.withAlpha(down ? 0.14f : 0.07f));
            g.fillRoundedRectangle(labelPill, 1.0f);
        }
    }
    void poll() override
    {
        bool l = isOn ? isOn() : false;
        if (l != lit) {
            lit = l;
            repaint();
        }
    }
    std::function<juce::RangedAudioParameter *()> param;   /* (its parameter, for the host's menu) */
    std::function<void(juce::Component &)> onContextMenu;
    void mouseDown(const juce::MouseEvent &e) override
    {
        if (onContextMenu && isMenuTrigger(e)) {
            onContextMenu(*this);
            return;
        }
        if (ccMenu(*this, e, param))
            return;
        if (param && isParamLockedIn(*this, param()))
            return;
        down = true;
        repaint();
        if (onPress)
            onPress();
        if (repeats)
            startTimer(350);                     /* estimate: the first repeat, as a held key's */
        poll();
    }
    void mouseUp(const juce::MouseEvent &e) override
    {
        if (isSecondaryReleaseWhileLeftHeld(e))
            return;
        stopTimer();
        if (down && onRelease)                   /* (not after the CC menu) */
            onRelease();
        down = false;
        repaint();
    }
    std::function<void()> onRelease;             /* (RECORD: the hold ends) */

private:
    void timerCallback() override
    {
        startTimer(110);                         /* estimate: then about nine a second */
        onPress();
    }
    std::function<void()> onPress;
    std::function<bool()> isOn;
    bool lit = false, down = false;
    juce::Rectangle<float> labelPill;
public:
    /* the tooltip's parameter (SwtdHelp.h): as the host's right-click menu has it, or its printed name */
    swtd::Found tip()
    {
        swtd::Found f;
        f.param = param ? param() : nullptr;
        f.label = tipLabel.isNotEmpty() ? tipLabel : label;
        return f;
    }
    juce::String label, tipLabel;
};

/* ----------------------------------------------------------------------------- LEDs --- */
/* a column of LEDs, each its name to its right (if any); unlit they are drawn with the panel, lit here */
class Leds : public Part, public Panel::Live
{
public:
    Leds(std::vector<juce::Point<float>> centres, std::function<float(int)> lv, std::function<void(int)> pk)
        : at(std::move(centres)), level(std::move(lv)), pick(std::move(pk)), shown(at.size(), -1.0f)
    {
        if (pick) {
            setRepaintsOnMouseActivity(true);
            setMouseCursor(juce::MouseCursor::PointingHandCursor);
        }
        juce::Rectangle<float> area;
        for (auto p : at)
            area = area.getUnion(juce::Rectangle<float>(6.8f, 6.0f).withCentre(p));   /* (a lit one's glow) */
        setBounds(toPanel(area).getSmallestIntegerContainer());
        hit = toPanel(area) - getPosition().toFloat();
    }
    const std::vector<juce::Point<float>> at;
    std::vector<juce::String> names;
    void paintMm(juce::Graphics &g) override
    {
        for (size_t i = 0; i < at.size(); i++)
            if (shown[i] > 0.0f)
                drawLed(g, at[i], shown[i]);
        if (pick && hoverIdx >= 0 && hoverIdx < (int)at.size()) {
            const auto lens = snapped(g, juce::Rectangle<float>(3.0f, 2.0f).withCentre(at[(size_t)hoverIdx]));
            g.setColour(col::ink.withAlpha(0.45f));
            g.drawRoundedRectangle(lens.expanded(0.45f), 0.45f, 0.25f);
        }
    }
    void poll() override
    {
        bool ch = false;
        for (int i = 0; i < (int)at.size(); i++) {
            float v = juce::jlimit(0.0f, 1.0f, level(i));
            v = std::round(v * 16.0f) / 16.0f;
            if (std::abs(v - shown[(size_t)i]) > 0.01f) {
                shown[(size_t)i] = v;
                ch = true;
            }
        }
        if (ch)
            repaint();
    }
    std::function<juce::RangedAudioParameter *()> param;   /* (its parameter, for the host's menu) */
    void mouseMove(const juce::MouseEvent &e) override
    {
        if (!pick || at.empty())
            return;
        const int best = nearestLed(e.position);
        if (best == hoverIdx)
            return;
        hoverIdx = best;
        repaint();
    }
    void mouseExit(const juce::MouseEvent &) override
    {
        if (hoverIdx < 0)
            return;
        hoverIdx = -1;
        repaint();
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        if (ccMenu(*this, e, param))
            return;
        if (param && isParamLockedIn(*this, param()))
            return;
        if (!pick || at.empty())
            return;
        pick(nearestLed(e.position));
    }

private:
    int nearestLed(juce::Point<float> pos) const
    {
        const auto p = (pos + getPosition().toFloat()) / MM + juce::Point<float>(X0, Y0);
        size_t best = 0;
        for (size_t i = 1; i < at.size(); i++)
            if (at[i].getDistanceFrom(p) < at[best].getDistanceFrom(p))
                best = i;
        return (int)best;
    }
    std::function<float(int)> level;
    std::function<void(int)> pick;
    std::vector<float> shown;
    int hoverIdx = -1;
public:
    /* the tooltip's parameter (SwtdHelp.h): as the host's right-click menu has it */
    swtd::Found tip(juce::Point<int> pt = {})
    {
        swtd::Found f;
        f.param = param ? param() : nullptr;
        if (!tipNames.empty() && !at.empty()) {
            const int idx = juce::jlimit(0, (int)tipNames.size() - 1, nearestLed(pt.toFloat()));
            f.label = tipNames[(size_t)idx];
            return f;
        }
        f.label = tipLabel;
        return f;
    }
    std::vector<juce::String> tipNames;
    juce::String tipLabel;
};

/* ---------------------------------------------------------------------------- a readout --- */
/* an EDIT cell's value in words, on black glass under its control: a click lists the values, the wheel steps them */
class Readout : public Part, public Panel::Live
{
public:
    Readout(Panel &p, juce::Point<float> cell, std::function<Panel::Entry()> e, int i, bool meter = false,
            bool bip = false)
        : window(cell.x - 11.1f, cell.y + 11.5f, 22.2f, 4.0f), hasMeter(meter), bipolar(bip), panel(p),
          entry(std::move(e)), index(i)
    {
        setRepaintsOnMouseActivity(true);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        setBounds(toPanel(window).getSmallestIntegerContainer());
        hit = toPanel(window) - getPosition().toFloat();
    }
    const juce::Rectangle<float> window;
    const bool hasMeter, bipolar;
    std::function<juce::RangedAudioParameter *()> param;   /* (its parameter, for the CC menu) */
    std::function<void()> onTouch;                         /* (syncs the OLED when changed from the readout) */
    void paintMm(juce::Graphics &g) override
    {
        const bool inactive = text == "Off" || text == "0" || contextDim;
        auto tone = inactive ? col::oledDim.brighter(text == "0" && !contextDim ? 0.28f : 0.08f) : col::oled;
        if (isMouseOver()) {
            g.setColour(juce::Colours::white.withAlpha(0.06f));
            g.fillRect(window.reduced(0.25f));
            tone = col::oled;
        }
        const float textY = hasMeter ? window.getY() + 0.56f : window.getY() + 0.68f;
        line(g, text, Face::oled, 2.55f, {window.getCentreX(), textY}, 0, tone, Panel::READOUT_W);
        if (!hasMeter || rawHi <= rawLo)
            return;
        const float pad = 1.0f, barW = window.getWidth() - 2.0f * pad;
        const float barY = window.getBottom() - 0.44f, barH = 0.24f;
        const float frac = juce::jlimit(0.0f, 1.0f, (float)(raw - rawLo) / (float)(rawHi - rawLo));
        g.setColour(col::oled.withAlpha(0.10f));
        g.fillRect(window.getX() + pad, barY, barW, barH);
        const float alpha = contextDim ? 0.24f : (isMouseOver() ? 0.85f : 0.60f);
        if (bipolar) {
            const float mid = window.getX() + pad + 0.5f * barW;
            const float x1 = window.getX() + pad + frac * barW;
            g.setColour(col::oled.withAlpha(0.24f));
            g.fillRect(mid - 0.12f, barY - 0.08f, 0.24f, barH + 0.16f);
            if (std::abs(x1 - mid) > 0.15f) {
                g.setColour(col::oled.withAlpha(alpha));
                g.fillRect(juce::jmin(mid, x1), barY, std::abs(x1 - mid), barH);
            }
            return;
        }
        if (frac > 0.001f) {
            g.setColour(col::oled.withAlpha(alpha));
            g.fillRect(window.getX() + pad, barY, frac * barW, barH);
        }
    }
    void poll() override
    {
        /* (the text reads the value, LFO CLK SYNC, and contextual FX active/sync state) */
        const auto e = entry();
        const int v = e.get();
        const int l = panel.layer();
        const bool synced = index >= L_LFO1 && index < L_LFO_END && (index - L_LFO1) % LFO_N == LFO_FREQ
                            && panel.proc.value(l, index - LFO_FREQ + LFO_CLK) != 0;
        const bool dimNow = isContextDim(l);
        if (v == raw && synced == rawSynced && dimNow == contextDim && e.lo == rawLo && e.hi == rawHi)
            return;
        raw = v;
        rawLo = e.lo;
        rawHi = e.hi;
        rawSynced = synced;
        contextDim = dimNow;
        text = e.text(v);
        repaint();
    }
    void mouseDown(const juce::MouseEvent &click) override
    {
        if (ccMenu(*this, click, param))
            return;
        if (param && isParamLockedIn(*this, param()))
            return;
        const auto e = entry();
        juce::PopupMenu m;
        juce::String header = e.label;
        if (index == L_FX_P1 || index == L_FX_P2)
            header = fxParamName(panel.proc.value(panel.layer(), L_FX_TYPE), index == L_FX_P2);
        m.addSectionHeader(header);
        const int cur = e.get();
        juce::Component::SafePointer<Panel> self(&panel);
        const auto touched = onTouch;
        const auto options = juce::PopupMenu::Options().withTargetScreenArea(getScreenBounds()).withMinimumWidth(180);
        const auto pick = [self, e, touched](int r) {
            if (!self || r <= 0)
                return;
            e.set(e.lo + r - 1);
            if (touched)
                touched();
        };
        if (e.hi - e.lo <= 64) {
            for (int v = e.lo; v <= e.hi; v++)
                m.addItem(v - e.lo + 1, e.text(v), true, v == cur);
            m.showMenuAsync(options, pick);
            return;
        }
        for (int g0 = e.lo; g0 <= e.hi; g0 += 32) {   /* a long range: in groups of 32 */
            juce::PopupMenu sub;
            const int g1 = juce::jmin(e.hi, g0 + 31);
            for (int v = g0; v <= g1; v++)
                sub.addItem(v - e.lo + 1, e.text(v), true, v == cur);
            m.addSubMenu(e.text(g0) + "  ..  " + e.text(g1), sub, true, nullptr, cur >= g0 && cur <= g1);
        }
        m.showMenuAsync(options, pick);
    }
    void mouseWheelMove(const juce::MouseEvent &, const juce::MouseWheelDetails &w) override
    {
        if (!panel.proc.extendedSettings.scrollWheelEnabled)
            return;
        if (param && isParamLockedIn(*this, param()))
            return;
        const int d = (w.deltaY > 0.0f) - (w.deltaY < 0.0f);
        if (d == 0)
            return;
        const auto e = entry();
        e.set(juce::jlimit(e.lo, e.hi, e.get() + d));
        if (onTouch)
            onTouch();
    }
    swtd::Found tip()
    {
        swtd::Found f;
        f.param = param ? param() : nullptr;
        f.label = entry().label;
        return f;
    }

private:
    bool isContextDim(int l) const
    {
        if (index == L_FX_SYNC) {
            const int ft = panel.proc.value(l, L_FX_TYPE);
            return panel.proc.value(l, L_FX_ON) == 0 || panel.proc.value(l, L_FX_CLK) == 0 || ft < FX_DELAY_MONO
                   || ft > FX_BBD;
        }
        if (index == L_FX_MIX || index == L_FX_P1 || index == L_FX_P2)
            return panel.proc.value(l, L_FX_ON) == 0 || panel.proc.value(l, L_FX_TYPE) == FX_OFF;
        return false;
    }
    Panel &panel;
    std::function<Panel::Entry()> entry;
    const int index;                             /* (NLAYER and up: GLOBAL_IDS[index - NLAYER]) */
    int raw = INT_MIN, rawLo = 0, rawHi = 0;
    bool rawSynced = false, contextDim = false;
    juce::String text;
};

/* --------------------------------------------------------------------------- the step grid --- */
/* EDIT's gated sequencer: the shown layer's four tracks of 16 steps as bars on black glass, drawn with the mouse
 * (0 to 125) along the track first clicked; a right-click on a step lists RESET (the track ends there) and, on
 * track 1, REST */
class StepGrid : public Part, public Panel::Live
{
public:
    StepGrid(Panel &p, juce::Rectangle<float> g)
        : glass(g), stepW(g.getWidth() / (float)GSEQ_STEPS), trackH(g.getHeight() / (float)GSEQ_TRACKS), panel(p)
    {
        setRepaintsOnMouseActivity(true);
        setBounds(toPanel(glass).getSmallestIntegerContainer());
        hit = toPanel(glass) - getPosition().toFloat();
        setComponentID("steps");
    }
    const juce::Rectangle<float> glass;
    const float stepW, trackH;                   /* (a step's width, a track's height) */
    void poll() override
    {
        const int l = panel.layer();
        juce::String now;
        now << seqHash(panel.proc.seqCopy(l)) << "|" << l << "|" << panel.proc.seqStepNow[l].load();
        for (int t = 0; t < GSEQ_TRACKS; t++)
            now << "|" << panel.proc.value(l, L_SEQ_D1 + t);
        if (now == shown)
            return;
        shown = now;
        repaint();
    }
    void paintMm(juce::Graphics &g) override
    {
        const int l = panel.layer(), rawPlay = panel.proc.seqStepNow[l].load();
        const int playing = rawPlay >= 0 ? rawPlay % GSEQ_STEPS : -1;
        const auto s = panel.proc.seqCopy(l);
        const bool showHover = hoverT >= 0 && hoverI >= 0 && (dragging || isMouseOver());
        for (int t = 0; t < GSEQ_TRACKS; t++) {
            const float ty = glass.getY() + trackH * (float)t;
            g.setColour(col::oled.withAlpha(0.05f));
            g.fillRect(snapped(g, {glass.getX(), ty + 0.5f * trackH - 0.06f, glass.getWidth(), 0.12f}));
            int resetAt = GSEQ_STEPS;
            for (int i = 0; i < GSEQ_STEPS; i++)
                if (s.gated[t][i] == GSEQ_RESET) {
                    resetAt = i;
                    break;
                }
            if (resetAt < GSEQ_STEPS) {
                g.setColour(col::litBody.withAlpha(0.65f));
                g.fillRect(snapped(g, {glass.getX() + stepW * (float)resetAt - 0.18f, ty + 0.4f, 0.36f, trackH - 0.8f}));
            }
            for (int i = 0; i < GSEQ_STEPS; i++) {
                const float x = glass.getX() + stepW * (float)i;
                const auto cell = juce::Rectangle<float>(x, ty, stepW, trackH);
                const auto r = cell.reduced(0.8f, 0.9f);
                const float dim = i > resetAt ? 0.28f : 1.0f;
                if (showHover && i == hoverI && t == hoverT) {
                    g.setColour(col::oled.withAlpha(0.10f));
                    g.fillRect(cell.reduced(0.25f));
                    g.setColour(col::oled.withAlpha(0.45f));
                    g.drawRect(cell.reduced(0.25f), 0.24f);
                }
                const int v = s.gated[t][i];
                if (v >= GSEQ_RESET) {
                    const char *word = v == GSEQ_REST ? "Rest" : "Reset";
                    line(g, word, Face::oled, 2.25f, {r.getCentreX(), r.getBottom() - 2.35f}, 0,
                         col::oledDim.withMultipliedAlpha(dim), r.getWidth());
                    continue;
                }
                if (v == 0) {
                    g.setColour(col::oled.withAlpha((i == playing ? 0.55f : 0.22f) * dim));
                    g.fillRect(r.withTop(r.getBottom() - 0.35f));
                    continue;
                }
                const float hgt = juce::jmax(0.75f, r.getHeight() * (float)v / 125.0f);
                const auto bar = r.withTop(r.getBottom() - hgt);
                g.setColour(col::oled.withAlpha((i == playing ? 0.95f : 0.62f) * dim));
                g.fillRect(bar);
                g.setColour(col::oled.withAlpha(dim));
                g.fillRect(bar.withHeight(juce::jmin(0.45f, bar.getHeight())));
            }
            const int dst = panel.proc.value(l, L_SEQ_D1 + t);
            if (dst > 0 && dst < NMODDST)
                line(g, MODDST_NAME[dst], Face::oled, 2.0f, {glass.getX() + 1.1f, ty + 0.65f}, -1,
                     col::oled.withAlpha(0.44f), 28.0f);
        }
        if (!showHover)
            return;
        const int hv = s.gated[hoverT][hoverI];
        const juce::String vStr = hv == GSEQ_REST ? "Rest" : (hv == GSEQ_RESET ? "Reset" : juce::String(hv));
        const juce::String hud = "T" + juce::String(hoverT + 1) + " S" + juce::String(hoverI + 1) + ": " + vStr;
        const float chipW = 24.5f, chipH = 3.6f;
        const float chipX = hoverI >= 12 ? glass.getX() + 1.2f : glass.getRight() - chipW - 1.2f;
        const auto chip = juce::Rectangle<float>(chipX, glass.getY() + 0.9f, chipW, chipH);
        g.setColour(col::glass.withAlpha(0.92f));
        g.fillRoundedRectangle(chip, 0.7f);
        g.setColour(col::oled.withAlpha(0.35f));
        g.drawRoundedRectangle(chip, 0.7f, 0.2f);
        line(g, hud, Face::oled, 2.15f, {chip.getCentreX(), chip.getY() + 0.68f}, 0, col::oled, chipW - 1.6f);
    }
    void mouseMove(const juce::MouseEvent &e) override { updateHover(e.position); }
    void mouseExit(const juce::MouseEvent &) override
    {
        if (hoverT < 0 && hoverI < 0)
            return;
        hoverT = hoverI = -1;
        repaint();
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        const auto p = (e.position + getPosition().toFloat()) / MM + juce::Point<float>(X0, Y0);
        held = juce::jlimit(0, GSEQ_TRACKS - 1, (int)((p.y - glass.getY()) / trackH));
        const int i = juce::jlimit(0, GSEQ_STEPS - 1, (int)((p.x - glass.getX()) / stepW));
        hoverT = held;
        hoverI = i;
        if (!isMenuTrigger(e)) {
            dragging = true;
            mouseDrag(e);   /* (a click sets the step as a drag does) */
            return;
        }
        const int l = panel.layer(), t = held;
        const int cur = panel.proc.seqCopy(l).gated[t][i];
        static constexpr int ID_LOCK = 999, ID_CLEAR = 1000, ID_MID = 1001, ID_CLEAR_TRACK = 2000;
        juce::PopupMenu m;
        m.addSectionHeader("Track " + juce::String(t + 1) + ", step " + juce::String(i + 1));
        m.addItem(ID_LOCK, "Lock Param", true, panel.proc.isGatedStepLocked(l, t, i));
        m.addItem(ID_CLEAR, "Clear step (0)", true, cur == 0);
        m.addItem(ID_MID, "Mid value (64)", true, cur == 64);
        m.addItem(GSEQ_RESET, "Reset (track ends here)", true, cur == GSEQ_RESET);
        if (t == 0)
            m.addItem(GSEQ_REST, "Rest", true, cur == GSEQ_REST);
        m.addSeparator();
        m.addItem(ID_CLEAR_TRACK, "Clear Track " + juce::String(t + 1));
        juce::Component::SafePointer<StepGrid> self(this);
        const auto stepRect = toPanel(juce::Rectangle<float>(glass.getX() + stepW * (float)i,
                                                             glass.getY() + trackH * (float)t,
                                                             stepW, trackH))
                                  .getSmallestIntegerContainer() - getPosition();
        m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(localAreaToGlobal(stepRect)), [self, l, t, i](int r) {
            if (self == nullptr || r <= 0)
                return;
            if (r == ID_LOCK) {
                self->panel.proc.setGatedStepLocked(l, t, i, !self->panel.proc.isGatedStepLocked(l, t, i));
                return;
            }
            if (r == ID_CLEAR_TRACK) {
                for (int sIdx = 0; sIdx < GSEQ_STEPS; sIdx++)
                    self->panel.proc.command(ReevesProcessor::C_GSTEP, l, t, sIdx, 0);
                return;
            }
            const int val = r == ID_CLEAR ? 0 : (r == ID_MID ? 64 : r);
            self->panel.proc.command(ReevesProcessor::C_GSTEP, l, t, i, val);
        });
    }
    /* the held track's step under the mouse: set from the mouse's height in it */
    void mouseDrag(const juce::MouseEvent &e) override
    {
        if (isMenuTrigger(e))
            return;
        const auto p = (e.position + getPosition().toFloat()) / MM + juce::Point<float>(X0, Y0);
        const int i = juce::jlimit(0, GSEQ_STEPS - 1, (int)((p.x - glass.getX()) / stepW));
        hoverT = held;
        hoverI = i;
        if (panel.proc.isGatedStepLocked(panel.layer(), held, i))
            return;
        const float x = glass.getX() + stepW * (float)i, y = glass.getY() + trackH * (float)held;
        const auto r = juce::Rectangle<float>(x, y, stepW, trackH).reduced(0.8f, 0.9f);
        const int v = juce::jlimit(0, 125, (int)std::lround((r.getBottom() - p.y) / r.getHeight() * 125.0f));
        panel.proc.command(ReevesProcessor::C_GSTEP, panel.layer(), held, i, v);
        repaint();
    }
    void mouseUp(const juce::MouseEvent &e) override
    {
        if (isSecondaryReleaseWhileLeftHeld(e))
            return;
        dragging = false;
        if (!isMouseOver())
            hoverT = hoverI = -1;
        repaint();
    }
    swtd::Found tip() { return {nullptr, "GATED SEQUENCER"}; }

private:
    void updateHover(juce::Point<float> pos)
    {
        const auto p = (pos + getPosition().toFloat()) / MM + juce::Point<float>(X0, Y0);
        const int t = juce::jlimit(0, GSEQ_TRACKS - 1, (int)((p.y - glass.getY()) / trackH));
        const int i = juce::jlimit(0, GSEQ_STEPS - 1, (int)((p.x - glass.getX()) / stepW));
        if (t == hoverT && i == hoverI)
            return;
        hoverT = t;
        hoverI = i;
        repaint();
    }
    Panel &panel;
    juce::String shown;
    int held = 0, hoverT = -1, hoverI = -1;
    bool dragging = false;
};

/* --------------------------------------------------------------------------- the poly roll --- */
/* EDIT's poly sequence, read only: the shown layer's 64 steps of up to six notes on black glass, low notes down, a
 * note as bright as its velocity, a tied step holding the step before; past the sequence's length a faint veil and
 * dim steps */
class PolyRoll : public Part, public Panel::Live
{
public:
    PolyRoll(Panel &p, juce::Rectangle<float> g) : glass(g), panel(p)
    {
        setBounds(toPanel(glass).getSmallestIntegerContainer());
        hit = toPanel(glass) - getPosition().toFloat();
    }
    const juce::Rectangle<float> glass;
    void poll() override
    {
        const int l = panel.layer();
        auto &proc = panel.proc;
        const auto now = juce::String(seqHash(proc.seqCopy(l))) + "|" + juce::String(l) + "|"
                         + juce::String(proc.seqStepNow[l].load()) + "|" + juce::String(proc.recStepNow[l].load())
                         + "|" + juce::String((int)proc.recording[l].load());
        if (now == shown)
            return;
        shown = now;
        repaint();
    }
    void paintMm(juce::Graphics &g) override
    {
        auto &proc = panel.proc;
        const int l = panel.layer();
        const auto s = proc.seqCopy(l);
        /* the notes' span (two octaves at least, round its middle, a spare row above and below) */
        int lo = 127, hi = 0;
        for (const auto &st : s.note)
            for (const int n : st)
                if (n >= 2) {
                    lo = juce::jmin(lo, n - 2);
                    hi = juce::jmax(hi, n - 2);
                }
        const int span = juce::jmax(hi - lo + 3, 25), bottom = lo > hi ? 48 : (lo + hi - span + 1) / 2;
        const float w = glass.getWidth() / (float)PSEQ_STEPS, h = glass.getHeight() / (float)span;
        const float bar = juce::jmax(h - 0.3f, 0.8f);   /* (a note at least 0.8 mm tall, however wide the span) */
        /* step, bar and octave grid across the roll, with alternating 4-step beat shading */
        for (int i = 0; i < PSEQ_STEPS; i += 4)
            if ((i / 4) % 2 == 1) {
                g.setColour(col::oled.withAlpha(0.025f));
                g.fillRect(juce::Rectangle<float>(glass.getX() + w * (float)i, glass.getY(), w * 4.0f, glass.getHeight()));
            }
        for (int i = 1; i < PSEQ_STEPS; i++) {
            const float x = glass.getX() + w * (float)i;
            const float a = i % 8 == 0 ? 0.18f : (i % 4 == 0 ? 0.11f : 0.045f);
            g.setColour(col::oled.withAlpha(a));
            g.fillRect(snapped(g, {x - 0.08f, glass.getY(), 0.16f, glass.getHeight()}));
        }
        for (int n = bottom; n < bottom + span; n++) {
            if (n % 12 != 0)
                continue;
            const float y = glass.getBottom() - h * (float)(n - bottom);
            g.setColour(col::oled.withAlpha(0.14f));
            g.fillRect(snapped(g, {glass.getX(), y - 0.08f, glass.getWidth(), 0.16f}));
            const float ly = juce::jmax(glass.getY() + 0.4f, y - 2.5f);
            g.setColour(col::glass.withAlpha(0.75f));
            g.fillRoundedRectangle(glass.getX() + 0.35f, ly - 0.15f, 5.2f, 2.5f, 0.35f);
            line(g, "C" + juce::String(n / 12 - 2), Face::oled, 2.15f, {glass.getX() + 0.75f, ly}, -1,
                 col::oled.withAlpha(0.82f), 8.0f);
        }
        const bool rec = proc.recording[l].load();
        const auto &steps = rec ? proc.recStepNow : proc.seqStepNow;
        const int now = steps[l].load();
        if (now >= 0) {
            g.setColour(col::oled.withAlpha(0.16f));
            g.fillRect(juce::Rectangle<float>(glass.getX() + w * (float)(now % PSEQ_STEPS), glass.getY(), w,
                                              glass.getHeight()));
        }
        if (s.length > 0 && s.length < PSEQ_STEPS) {
            g.setColour(col::oled.withAlpha(0.05f));
            g.fillRect(glass.withTrimmedLeft(w * (float)s.length));
        }
        for (int i = 0; i < PSEQ_STEPS; i++) {
            if (i > 0 && i < s.length && s.note[i][0] == PN_TIE)
                continue;   /* drawn in the bar of its starting step */
            int len = 1;
            while (i + len < s.length && s.note[i + len][0] == PN_TIE)
                len++;
            const float dim = i < s.length ? 1.0f : 0.3f;
            const float x0 = glass.getX() + w * (float)i + 0.25f;
            const float bw = juce::jmax(0.8f, w * (float)len - 0.5f);
            for (int k = 0; k < PSEQ_NOTES; k++) {
                const int n = s.note[i][k];
                if (n < 2)
                    continue;
                const float y = glass.getBottom() - h * ((float)(n - 2 - bottom) + 0.5f);
                const auto nb = juce::Rectangle<float>(x0, y - 0.5f * bar, bw, bar);
                g.setColour(col::oled.withAlpha(dim * (0.35f + 0.65f * (float)s.vel[i][k] / 127.0f)));
                g.fillRoundedRectangle(nb, 0.25f);
                for (int t = 1; t < len; t++) {
                    g.setColour(col::glass.withAlpha(0.45f));
                    g.fillRect(glass.getX() + w * (float)(i + t) - 0.1f, nb.getY(), 0.2f, nb.getHeight());
                }
            }
        }
        if (s.length == 0)
            line(g, "No poly sequence: press RECORD, then play", Face::oled, 2.62f,
                 {glass.getCentreX(), glass.getCentreY() - 1.31f}, 0, col::oled.withAlpha(0.72f), glass.getWidth());
    }
    swtd::Found tip() { return {nullptr, "POLY SEQUENCER"}; }

private:
    Panel &panel;
    juce::String shown;
};

/* live layer & routing status pill inside EDIT's recessed toolbar tray; clicking switches Layer A/B */
class EditStatus : public Part, public Panel::Live
{
public:
    explicit EditStatus(Panel &p) : pill(70.5f, 65.5f, 74.0f, 5.6f), panel(p)
    {
        setRepaintsOnMouseActivity(true);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        setBounds(toPanel(pill).getSmallestIntegerContainer());
        hit = toPanel(pill) - getPosition().toFloat();
    }
    void poll() override
    {
        const int l = panel.layer(), mode = panel.proc.progValue(G_LAYER_MODE);
        const int split = panel.proc.progValue(G_SPLIT_POINT), cmp = panel.proc.compare ? 1 : 0;
        const int key = (((l * 4 + mode) * 128 + split) * 2) + cmp;
        if (key == shownKey)
            return;
        shownKey = key;
        repaint();
    }
    void paintMm(juce::Graphics &g) override
    {
        const int l = panel.layer(), mode = panel.proc.progValue(G_LAYER_MODE);
        g.setColour(col::glass.withAlpha(isMouseOver() ? 0.92f : 0.72f));
        g.fillRoundedRectangle(pill, 1.1f);
        g.setColour(col::ink.withAlpha(isMouseOver() ? 0.24f : 0.12f));
        g.drawRoundedRectangle(pill.reduced(0.12f), 1.0f, 0.24f);
        const auto dot = juce::Rectangle<float>(1.6f, 1.6f).withCentre({pill.getX() + 3.4f, pill.getCentreY()});
        g.setColour(l == 0 ? col::oled : col::litBody);
        g.fillEllipse(dot);
        const juce::String layerTag = l == 0 ? "LAYER A" : "LAYER B";
        juce::String routeTag = mode == LM_STACK ? "STACK A+B"
                                                 : (mode == LM_SPLIT ? "SPLIT AT " + midiNoteName(panel.proc.progValue(G_SPLIT_POINT))
                                                                     : (l == 1 ? "SINGLE (AUDITION B)" : "SINGLE"));
        if (panel.proc.compare)
            routeTag += "  [COMPARE]";
        line(g, layerTag, Face::bold, 2.25f, {pill.getX() + 6.4f, pill.getY() + 1.68f}, -1, col::oled, 22.0f);
        g.setColour(col::ink.withAlpha(0.18f));
        g.fillRect(snapped(g, {pill.getX() + 28.0f, pill.getY() + 1.1f, 0.22f, pill.getHeight() - 2.2f}));
        line(g, routeTag, Face::oled, 2.25f, {pill.getX() + 31.0f, pill.getY() + 1.68f}, -1,
             panel.proc.compare ? col::oled : col::oled.withAlpha(0.78f), pill.getWidth() - 33.0f);
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        if (ccMenu(*this, e, [this] { return panel.proc.pp(G_EDIT_B); }))
            return;
        if (panel.proc.midiCc.isLocked(panel.proc.pp(G_EDIT_B)->paramID))
            return;
        const int next = 1 - panel.layer();
        panel.proc.editLayer = next;
        panel.proc.setProgValue(G_EDIT_B, next);
    }
    swtd::Found tip() { return {nullptr, "A B MODE"}; }

private:
    const juce::Rectangle<float> pill;
    Panel &panel;
    int shownKey = -1;
};

/* Prophet Rev2 matte-black knurled pitch-bend (spring-return) and modulation wheels. */
class Rev2Wheel : public juce::Component, public Panel::Live
{
public:
    Rev2Wheel(Panel &pn, juce::Rectangle<float> slotMm, bool pitchWheel)
        : panel(pn), slot(slotMm), isPitch(pitchWheel), value(pitchWheel ? 0.5f : 0.0f)
    {
        setBounds(toPanel(slotMm.expanded(1.4f)).getSmallestIntegerContainer());
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    }
    ~Rev2Wheel() override { cancelDrag(); }
    void cancelDrag()
    {
        if (!dragging)
            return;
        dragging = false;
        if (isPitch) {
            setWheel(0.5f);
            return;
        }
        repaint();
    }
    void visibilityChanged() override
    {
        if (!isVisible())
            cancelDrag();
    }
    swtd::Found tip() const { return {nullptr, isPitch ? "PITCH" : "MOD"}; }
    void paint(juce::Graphics &g) override
    {
        g.addTransform(juce::AffineTransform::translation(-X0, -Y0).scaled(MM).translated(-getPosition().toFloat()));
        drawRev2Wheel(g, slot, value, isPitch, dragging);
    }
    void poll() override
    {
        if (dragging)
            return;
        const float liveVal = isPitch ? juce::jlimit(0.0f, 1.0f, 0.5f + 0.5f * panel.proc.pitchBendNow.load(std::memory_order_relaxed))
                                      : juce::jlimit(0.0f, 1.0f, panel.proc.modWheelNow.load(std::memory_order_relaxed));
        if (std::abs(liveVal - value) < 1e-4f)
            return;
        value = liveVal;
        repaint();
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        if (isMenuTrigger(e))
            return;
        dragging = true;
        startY = e.position.y;
        startV = value;
        repaint();
    }
    void mouseDrag(const juce::MouseEvent &e) override
    {
        if (!dragging)
            return;
        const float travel = slot.getHeight() * MM * (e.mods.isShiftDown() ? 2.6f : 0.85f);
        setWheel(juce::jlimit(0.0f, 1.0f, startV + (startY - e.position.y) / juce::jmax(1.0f, travel)));
    }
    void mouseUp(const juce::MouseEvent &e) override
    {
        if (!dragging || isSecondaryReleaseWhileLeftHeld(e))
            return;
        cancelDrag();
    }
    void mouseWheelMove(const juce::MouseEvent &e, const juce::MouseWheelDetails &w) override
    {
        if (!panel.proc.extendedSettings.scrollWheelEnabled)
            return;
        if (isPitch || std::abs(w.deltaY) < 1e-6f)
            return;
        const float step = e.mods.isShiftDown() ? 0.01f : 0.05f;
        setWheel(juce::jlimit(0.0f, 1.0f, value + (w.deltaY > 0.0f ? step : -step)));
    }
    void mouseDoubleClick(const juce::MouseEvent &e) override
    {
        if (isMenuTrigger(e))
            return;
        setWheel(isPitch ? 0.5f : 0.0f);
    }

private:
    void setWheel(float next)
    {
        value = next;
        const double ts = juce::Time::getMillisecondCounterHiRes() * 0.001;
        if (isPitch) {
            const int raw = juce::jlimit(0, 16383, (int)std::lround(value * 16383.0f));
            panel.proc.pitchBendNow.store((float)(raw - 8192) / 8192.0f, std::memory_order_relaxed);
            panel.proc.uiMidi.addMessageToQueue(juce::MidiMessage::pitchWheel(1, raw).withTimeStamp(ts));
            repaint();
            return;
        }
        const int ccVal = juce::jlimit(0, 127, (int)std::lround(value * 127.0f));
        panel.proc.modWheelNow.store((float)ccVal / 127.0f, std::memory_order_relaxed);
        panel.proc.uiMidi.addMessageToQueue(juce::MidiMessage::controllerEvent(1, 1, ccVal).withTimeStamp(ts));
        repaint();
    }

    Panel &panel;
    juce::Rectangle<float> slot;
    bool isPitch = false, dragging = false;
    float value = 0.0f, startY = 0.0f, startV = 0.0f;
};

/* 61-key Prophet Rev2 semi-weighted Fatar keyboard (C1..C6, MIDI 36..96: 36 white, 25 black). */
class Rev2Keyboard : public juce::Component, private juce::MidiKeyboardStateListener, private juce::AsyncUpdater
{
public:
    static constexpr int LOW_NOTE = 36, HIGH_NOTE = 96, NUM_WHITE = 36;

    Rev2Keyboard(juce::MidiKeyboardState &ks, juce::Rectangle<float> wellMm) : state(ks)
    {
        setBounds(toPanel(wellMm).getSmallestIntegerContainer());
        state.addListener(this);
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        setOpaque(true);
    }
    ~Rev2Keyboard() override
    {
        cancelPendingUpdate();
        cancelDrag();
        state.removeListener(this);
    }
    void cancelDrag()
    {
        leftDragging = false;
        if (mouseNote >= 0) {
            state.noteOff(1, mouseNote, 0.0f);
            mouseNote = -1;
            repaint();
        }
    }
    void visibilityChanged() override
    {
        if (!isVisible())
            cancelDrag();
    }
    swtd::Found tip() const { return {nullptr, "KEYBOARD"}; }
    void paint(juce::Graphics &g) override
    {
        using namespace juce;
        const float w = (float)getWidth(), h = (float)getHeight();
        g.fillAll(Colour(0xff060607));

        std::array<bool, 128> down{};
        for (int n = LOW_NOTE; n <= HIGH_NOTE; n++)
            down[(size_t)n] = state.isNoteOnForChannels(0xffff, n);

        // Pass 1: 61-key Fatar semi-weighted white keys
        for (int n = LOW_NOTE; n <= HIGH_NOTE; n++) {
            if (isBlack(n))
                continue;
            const auto r = keyRect(n);
            const bool pressed = down[(size_t)n], hover = hoverNote == n && !pressed;
            const auto k = r.withTrimmedLeft(0.65f).withTrimmedRight(0.65f).withTrimmedBottom(pressed ? 1.2f : 4.5f);
            const float lipH = pressed ? 5.5f : 10.5f;
            const auto face = k.withTrimmedBottom(lipH), lip = k.withTop(face.getBottom());

            ColourGradient grad(Colour(pressed ? 0xfff8d4d6 : (hover ? 0xfffbfbfc : 0xfff5f5f3)), face.getX(), face.getY(),
                                Colour(pressed ? 0xfff1b0b6 : (hover ? 0xffefeff2 : 0xffe8e8e4)), face.getX(), face.getBottom(), false);
            grad.addColour(0.16, Colour(pressed ? 0xfff7c5ca : 0xfffbfbfa));
            g.setGradientFill(grad);
            g.fillRoundedRectangle(k, 2.4f);

            ColourGradient lipGrad(Colour(pressed ? 0xffd92836 : 0xffcbcbc6), lip.getX(), lip.getY(),
                                   Colour(pressed ? 0xff820e18 : 0xff979792), lip.getX(), lip.getBottom(), false);
            g.setGradientFill(lipGrad);
            g.fillRoundedRectangle(lip.expanded(0.0f, 0.5f), 2.0f);

            g.setColour(pressed ? col::litMid.withAlpha(0.85f) : Colours::white.withAlpha(0.9f));
            g.drawHorizontalLine((int)face.getBottom(), face.getX() + 1.0f, face.getRight() - 1.0f);
            g.setColour(Colours::white.withAlpha(pressed ? 0.25f : 0.65f));
            g.drawVerticalLine((int)(k.getX() + 0.6f), k.getY() + 2.5f, face.getBottom() - 1.0f);

            if (pressed) {
                g.setGradientFill(ColourGradient(Colours::black.withAlpha(0.28f), k.getX(), k.getCentreY(),
                                                 Colours::transparentBlack, k.getX() + 5.5f, k.getCentreY(), false));
                g.fillRect(k.withWidth(5.5f));
                g.setGradientFill(ColourGradient(Colours::transparentBlack, k.getRight() - 5.5f, k.getCentreY(),
                                                 Colours::black.withAlpha(0.22f), k.getRight(), k.getCentreY(), false));
                g.fillRect(k.withLeft(k.getRight() - 5.5f));
                g.setColour(col::litBody);
                g.fillRoundedRectangle(face.getCentreX() - face.getWidth() * 0.26f, face.getBottom() - 6.5f, face.getWidth() * 0.52f, 2.8f, 1.3f);
            }
            if (n % 12 == 0) {
                g.setColour(pressed ? Colour(0xff7e0c16) : Colour(0xff7d7e82));
                g.setFont(Font(FontOptions(10.5f, Font::bold)));
                g.drawText("C" + String(n / 12 - 2), (int)face.getX(), (int)(face.getBottom() - 24.0f), (int)face.getWidth(), 13,
                           Justification::centred);
            }
        }

        // Crimson keybed felt strip & top overhang shadow
        g.setColour(Colour(0xff6b0d14));
        g.fillRect(0.0f, 0.0f, w, 5.0f);
        g.setGradientFill(ColourGradient(Colours::black.withAlpha(0.68f), 0.0f, 3.0f, Colours::transparentBlack, 0.0f, 18.0f, false));
        g.fillRect(0.0f, 3.0f, w, 15.0f);

        // Pass 2: Sculpted glossy Fatar black sharps
        for (int n = LOW_NOTE; n <= HIGH_NOTE; n++) {
            if (!isBlack(n))
                continue;
            const auto r = keyRect(n);
            const bool pressed = down[(size_t)n], hover = hoverNote == n && !pressed;
            const float shX = pressed ? 1.5f : 3.5f, shY = pressed ? 2.2f : 5.2f;
            g.setColour(Colours::black.withAlpha(pressed ? 0.28f : 0.36f));
            g.fillRoundedRectangle(r.translated(shX, shY), 2.8f);

            const auto bk = pressed ? r.translated(0.0f, 2.0f) : r;
            g.setGradientFill(ColourGradient(Colour(0xff232428), bk.getX(), bk.getY(), Colour(0xff08090b), bk.getX(), bk.getBottom(), false));
            g.fillRoundedRectangle(bk, 2.6f);

            const float rampH = pressed ? 9.0f : 13.5f;
            const auto ramp = bk.reduced(1.5f, 1.0f).removeFromBottom(rampH);
            g.setGradientFill(ColourGradient(Colour(pressed ? 0xffb81d2c : 0xff45474e), ramp.getX(), ramp.getY(),
                                             Colour(pressed ? 0xff4f0810 : 0xff101114), ramp.getX(), ramp.getBottom(), false));
            g.fillRoundedRectangle(ramp, 1.8f);

            const auto topCap = bk.reduced(2.4f, 0.0f).withTrimmedTop(1.2f).withTrimmedBottom(rampH + 0.6f);
            g.setGradientFill(ColourGradient(Colour(pressed ? 0xff4a161c : (hover ? 0xff3b3d44 : 0xff2f3137)), topCap.getX(), topCap.getY(),
                                             Colour(pressed ? 0xff22090d : 0xff141519), topCap.getX(), topCap.getBottom(), false));
            g.fillRoundedRectangle(topCap, 1.6f);

            g.setColour(Colours::white.withAlpha(pressed ? 0.22f : 0.16f));
            g.drawVerticalLine((int)(topCap.getX() + 0.6f), topCap.getY() + 2.0f, topCap.getBottom() - 2.0f);
            g.setColour(pressed ? col::litMid.withAlpha(0.92f) : Colours::white.withAlpha(0.28f));
            g.drawHorizontalLine((int)topCap.getBottom(), topCap.getX() + 1.2f, topCap.getRight() - 1.2f);
            if (pressed) {
                g.setColour(col::litBody);
                g.fillRoundedRectangle(topCap.getCentreX() - topCap.getWidth() * 0.28f, topCap.getBottom() - 6.5f, topCap.getWidth() * 0.56f, 2.4f, 1.0f);
            }
            g.setColour(Colours::black.withAlpha(0.8f));
            g.drawRoundedRectangle(bk, 2.6f, 0.9f);
        }
        g.setColour(Colours::black.withAlpha(0.62f));
        g.drawHorizontalLine((int)(h - 1.0f), 0.0f, w);
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        if (isMenuTrigger(e))
            return;
        leftDragging = true;
        const int n = hitNote(e.position);
        if (n < 0)
            return;
        mouseNote = n;
        state.noteOn(1, n, velocityAt(e.position.y, isBlack(n)));
        repaint();
    }
    void mouseDrag(const juce::MouseEvent &e) override
    {
        if (!leftDragging)
            return;
        const int n = hitNote(e.position);
        if (n == mouseNote)
            return;
        if (mouseNote >= 0)
            state.noteOff(1, mouseNote, 0.0f);
        mouseNote = n;
        if (mouseNote >= 0)
            state.noteOn(1, mouseNote, velocityAt(e.position.y, isBlack(mouseNote)));
        repaint();
    }
    void mouseUp(const juce::MouseEvent &e) override
    {
        if (!leftDragging || isSecondaryReleaseWhileLeftHeld(e))
            return;
        cancelDrag();
    }
    void mouseMove(const juce::MouseEvent &e) override
    {
        const int n = hitNote(e.position);
        if (n == hoverNote)
            return;
        hoverNote = n;
        repaint();
    }
    void mouseExit(const juce::MouseEvent &) override
    {
        if (hoverNote < 0)
            return;
        hoverNote = -1;
        repaint();
    }

private:
    static bool isBlack(int note)
    {
        const int pc = ((note % 12) + 12) % 12;
        return pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
    }
    juce::Rectangle<float> keyRect(int note) const
    {
        const float whiteW = (float)getWidth() / (float)NUM_WHITE, h = (float)getHeight();
        const int rel = note - LOW_NOTE, oct = rel / 12, pc = rel % 12;
        static constexpr int WHITE_IN_OCT[12] = {0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6};
        const int wi = oct * 7 + WHITE_IN_OCT[pc];
        if (!isBlack(note))
            return {(float)wi * whiteW, 0.0f, whiteW, h};
        static constexpr float SHIFT[12] = {0.0f, -0.09f, 0.0f, 0.09f, 0.0f, 0.0f, -0.10f, 0.0f, 0.0f, 0.0f, 0.10f, 0.0f};
        const float bw = whiteW * 0.62f, bh = h * 0.61f, cx = ((float)wi + 1.0f + SHIFT[pc]) * whiteW;
        return {cx - bw * 0.5f, 0.0f, bw, bh};
    }
    int hitNote(juce::Point<float> p) const
    {
        if (!getLocalBounds().toFloat().contains(p))
            return -1;
        for (int n = LOW_NOTE; n <= HIGH_NOTE; n++)
            if (isBlack(n) && keyRect(n).contains(p))
                return n;
        for (int n = LOW_NOTE; n <= HIGH_NOTE; n++)
            if (!isBlack(n) && keyRect(n).contains(p))
                return n;
        return -1;
    }
    float velocityAt(float y, bool black) const
    {
        const float maxH = black ? (float)getHeight() * 0.61f : (float)getHeight();
        return juce::jlimit(0.45f, 0.98f, 0.45f + 0.52f * juce::jlimit(0.0f, 1.0f, y / juce::jmax(1.0f, maxH)));
    }
    void handleNoteOn(juce::MidiKeyboardState *, int, int, float) override { triggerAsyncUpdate(); }
    void handleNoteOff(juce::MidiKeyboardState *, int, int, float) override { triggerAsyncUpdate(); }
    void handleAsyncUpdate() override { repaint(); }

    juce::MidiKeyboardState &state;
    int mouseNote = -1, hoverNote = -1;
    bool leftDragging = false;
};

} // namespace

/* ---------------------------------------------------------------------------------- OLED --- */
class Oled : public Part, public Panel::Live
{
public:
    explicit Oled(Panel &p) : panel(p)
    {
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        setBounds(toPanel(GLASS).getSmallestIntegerContainer());
        hit = toPanel(GLASS) - getPosition().toFloat();
    }
    void poll() override
    {
        /* (entries() reads only the page, the layer and the mod slot) */
        const int key = (int)panel.page * 16 + panel.layer() * 8 + panel.modSlot;
        if (key != listKey) {
            listKey = key;
            list = panel.entries();
        }
        juce::String s = signature();
        if (s != last) {
            last = s;
            repaint();
        }
    }
    void paintMm(juce::Graphics &g) override
    {
        using namespace juce;
        auto &proc = panel.proc;
        int l = panel.layer();
        /* the text column centred on GLASS; the sizes from reference.md section 5 */
        const float mid = GLASS.getCentreX(), left = mid - 0.5f * Panel::TEXT_W, right = mid + 0.5f * Panel::TEXT_W;
        const float small = 2.62f, large = 3.4f;
        auto page = panel.page;
        if (page == Panel::P_HOME) {
            /* the program and the layer, the tempo (inverted CMP badge while comparing); the name, a rule;
             * the parameter in hand and its value */
            const String number = proc.programNumber(proc.getCurrentProgram()) + (l ? " B" : " A");
            line(g, number, Face::condensed, 3.3f, {left, 24.5f}, -1, col::oled, 18.0f);
            if (proc.compare)
                drawBadge(g, {right - 8.4f, 24.3f, 8.4f, 3.6f}, "CMP");
            if (!proc.compare)
                line(g, String((int)std::lround(proc.bpmNow.load())), Face::bold, small, {right, 25.18f}, 1);
            line(g, proc.programName(), Face::oled, small, {left, 29.3f}, -1);
            g.setColour(col::oled.withAlpha(0.50f));
            g.fillRect(snapped(g, {left, 33.4f, right - left, 0.24f}));
            String name, val;
            what(name, val);
            line(g, name, Face::oled, small, {mid, 36.4f}, 0, col::oled.withAlpha(0.84f));
            line(g, val, Face::condensed, large, {mid, 42.3f}, 0);
            return;
        }
        if (page == Panel::P_STEPS) {
            auto s = proc.seqCopy(l);
            int t = panel.track;
            int dd = proc.value(l, L_SEQ_D1 + t);
            line(g, "Track " + String(t + 1) + "  " + MODDST_NAME[dd], Face::oled, small, {left, 24.3f}, -1);
            g.setColour(col::oled.withAlpha(0.35f));
            g.fillRect(snapped(g, {left, 27.4f, right - left, 0.2f}));
            const Rectangle<float> bars(left, 28.2f, right - left, 13.6f);
            stepsArea = toPanel(bars) - getPosition().toFloat();
            float bw = bars.getWidth() / 16.0f;
            int playing = proc.seqStepNow[l].load();
            int resetAt = 16;
            for (int i = 0; i < 16; i++)
                if (s.gated[t][i] == GSEQ_RESET) {
                    resetAt = i;
                    break;
                }
            for (int i = 0; i < 16; i++) {
                int v = s.gated[t][i];
                const float dim = i > resetAt ? 0.35f : 1.0f;
                auto b =
                    Rectangle<float>(bars.getX() + bw * (float)i + 0.14f, bars.getY(), bw - 0.28f, bars.getHeight());
                if (i % 4 == 0) {
                    g.setColour(col::oled.withAlpha(0.28f));
                    g.fillRect(b.getX(), bars.getBottom() + 0.35f, 0.32f, 0.55f);
                }
                if (v >= GSEQ_RESET) {
                    const char *mark = v == GSEQ_REST ? "-" : "X";
                    line(g, mark, Face::bold, 2.1f, {b.getCentreX(), b.getBottom() - 2.3f}, 0,
                         (i == panel.step ? col::oled : col::oledDim).withMultipliedAlpha(dim), b.getWidth());
                }
                if (v < GSEQ_RESET) {
                    float hgt = b.getHeight() * (float)v / 125.0f;
                    g.setColour(col::oled.withAlpha((i == panel.step ? 1.0f : 0.55f) * dim));
                    g.fillRect(b.withTop(b.getBottom() - juce::jmax(0.3f, hgt)));
                }
                if (playing >= 0 && (playing % 16) == i) {
                    g.setColour(col::oled);
                    g.fillRect(b.withHeight(0.55f).withY(bars.getBottom() + 1.05f));
                }
            }
            int v = s.gated[t][panel.step];
            String vStr = v == GSEQ_REST ? String("Rest") : v == GSEQ_RESET ? String("Reset") : String(v);
            line(g, "Step " + String(panel.step + 1) + ":  " + vStr, Face::oled, small, {left, 45.3f}, -1);
            return;
        }
        if (page == Panel::P_POLYREC) {
            auto s = proc.seqCopy(l);
            bool rec = proc.recording[l].load();
            int st = rec ? proc.recStepNow[l].load() : juce::jmax(0, proc.seqStepNow[l].load());
            const String steps = "Step " + String(st + 1) + "/" + String(juce::jmax<int>(s.length, 1));
            if (rec)
                drawBadge(g, {left, 24.1f, 8.2f, 3.4f}, "REC");
            if (!rec)
                line(g, "POLY SEQ", Face::bold, small, {left, 24.5f}, -1, col::oled, 13.0f);
            line(g, steps, Face::oled, small, {right, 24.5f}, 1, col::oledDim, 14.0f);
            g.setColour(col::oled.withAlpha(0.38f));
            g.fillRect(snapped(g, {left, 28.3f, right - left, 0.22f}));
            if (s.length == 0 && !rec) {
                line(g, "Empty", Face::condensed, large, {mid, 34.0f}, 0, col::oledDim);
                line(g, "Press RECORD", Face::oled, small, {mid, 40.6f}, 0, col::oledDim);
                return;
            }
            StringArray notes;
            int show = rec && st > 0 ? st - 1 : st;
            for (int k = 0; k < PSEQ_NOTES; k++) {
                int n = s.note[show % PSEQ_STEPS][k];
                if (n == PN_TIE && k == 0)
                    notes.add("tie");
                if (n >= 2)
                    notes.add(midiNoteName(n - 2));
            }
            if (notes.isEmpty())
                notes.add("rest");
            line(g, rec ? "last:" : "now:", Face::oled, small, {left, 29.6f}, -1, col::oledDim);
            /* (three notes a line) */
            line(g, notes.joinIntoString(" ", 0, 3), Face::condensed, large, {mid, 34.8f}, 0);
            line(g, notes.joinIntoString(" ", 3), Face::condensed, large, {mid, 40.8f}, 0);
            return;
        }
        /* a page of lines: header + divider, active parameter & value, scrollbar on the right, next hint below */
        auto es = panel.entries();
        if (es.empty())
            return;
        int it = juce::jlimit(0, (int)es.size() - 1, panel.item);
        static const char *const TITLE[] = {"", "MISC PARAMS", "MOD SLOT", "ARP", "SEQ", "", "GLOBAL", ""};
        const String title = String(TITLE[page]) + "  " + String(it + 1) + "/" + String((int)es.size());
        line(g, title, Face::oled, small, {left, 24.3f}, -1, col::oledDim);
        g.setColour(col::oled.withAlpha(0.38f));
        g.fillRect(snapped(g, {left, 27.6f, right - left, 0.22f}));
        const float bodyW = Panel::TEXT_W - 1.6f;
        const float bodyMid = left + 0.5f * bodyW;
        line(g, es[(size_t)it].label, Face::oled, small, {left, 28.9f}, -1, col::oled, bodyW);
        auto &e = es[(size_t)it];
        int v = e.get();
        String shown(v);
        if (e.text)
            shown = e.text(v);
        line(g, shown, Face::condensed, 4.0f, {bodyMid, 34.6f}, 0, col::oled, bodyW);
        if (es.size() > 1) {
            const float trackX = right - 0.6f, trackY = 28.8f, trackH = 18.6f;
            const float thumbH = juce::jmax(2.2f, trackH / (float)es.size());
            const float thumbY = trackY + (trackH - thumbH) * (float)it / (float)(es.size() - 1);
            g.setColour(col::oled.withAlpha(0.16f));
            g.fillRect(trackX, trackY, 0.5f, trackH);
            g.setColour(col::oled.withAlpha(0.85f));
            g.fillRect(trackX, thumbY, 0.5f, thumbH);
        }
        const String nextLabel = it + 1 < (int)es.size() ? "> " + es[(size_t)it + 1].label : String("(end)");
        line(g, nextLabel, Face::oled, 2.35f, {left, 45.2f}, -1, col::oledDim, bodyW);
    }
    void mouseWheelMove(const juce::MouseEvent &, const juce::MouseWheelDetails &w) override
    {
        if (!panel.proc.extendedSettings.scrollWheelEnabled)
            return;
        int d = w.deltaY > 0 ? 1 : w.deltaY < 0 ? -1 : 0;
        if (!d)
            return;
        if (panel.page == Panel::P_HOME) {
            panel.stepProgram(d);   /* (the program page's wheel: the programs) */
            return;
        }
        panel.valueTurn(d);
    }
    void mouseDown(const juce::MouseEvent &e) override
    {
        draggingSteps = false;
        if (isMenuTrigger(e))
            return;
        if (panel.page == Panel::P_STEPS) {
            if (stepsArea.contains(e.position)) {
                draggingSteps = true;
                drawStep(e.position);
            }
            return;
        }
        if (panel.page == Panel::P_HOME) {
            panel.programMenu(getScreenBounds());
            return;
        }
        if (panel.page != Panel::P_POLYREC)
            panel.entryMenu(getScreenBounds());
    }
    void mouseDrag(const juce::MouseEvent &e) override
    {
        if (panel.page == Panel::P_STEPS && draggingSteps && !isMenuTrigger(e))
            drawStep(e.position);
    }
    void mouseUp(const juce::MouseEvent &e) override
    {
        if (!isSecondaryReleaseWhileLeftHeld(e))
            draggingSteps = false;
    }
    swtd::Found tip() { return {nullptr, "DISPLAY"}; }

private:
    static void drawBadge(juce::Graphics &g, juce::Rectangle<float> r, const char *text)
    {
        g.setColour(col::oled);
        g.fillRoundedRectangle(r, 0.6f);
        line(g, text, Face::bold, 2.25f, {r.getCentreX(), r.getY() + 0.5f * (r.getHeight() - 2.25f)}, 0, col::glass,
             r.getWidth() - 0.6f);
    }
    void drawStep(juce::Point<float> p)
    {
        auto b = stepsArea;
        int i = juce::jlimit(0, 15, (int)((p.x - b.getX()) / (b.getWidth() / 16.0f)));
        int v = juce::jlimit(0, 125, (int)std::lround((b.getBottom() - p.y) / b.getHeight() * 125.0f));
        panel.step = i;
        if (panel.proc.isGatedStepLocked(panel.layer(), panel.track, i))
            return;
        panel.proc.command(ReevesProcessor::C_GSTEP, panel.layer(), panel.track, i, v);
        repaint();
    }
    void what(juce::String &name, juce::String &val) const
    {
        if (panel.statusTitle.isNotEmpty()) {
            name = panel.statusTitle;
            val = panel.statusValue;
            return;
        }
        if (panel.shownGlobal) {
            name = panel.shownGlobal->getName(30);
            val = panel.shownGlobal->getCurrentValueAsText();
            return;
        }
        if (panel.shownParam < 0) {
            const int l = panel.layer();
            name = LAYER[L_PGM_VOL].name;
            val = panel.valueText(l, L_PGM_VOL, panel.proc.value(l, L_PGM_VOL));
            return;
        }
        int l = panel.shownLayer, p = panel.shownParam;
        name = (p == L_FX_P1 || p == L_FX_P2) ? fxParamName(panel.proc.value(l, L_FX_TYPE), p == L_FX_P2) : LAYER[p].name;
        val = panel.valueText(l, p, panel.proc.value(l, p));
    }
    juce::String signature() const
    {
        auto &proc = panel.proc;
        int l = panel.layer();
        juce::String s;
        s << (int)panel.page << "|" << panel.item << "|" << panel.modSlot << "|" << l << "|" << proc.getCurrentProgram()
          << "|" << (int)std::lround(proc.bpmNow.load()) << "|" << (int)proc.compare << "|" << panel.shownParam << "|"
          << panel.shownLayer << "|" << (int)(panel.shownGlobal != nullptr) << "|" << panel.statusTitle << "|"
          << panel.statusValue;
        juce::String n, v;
        if (panel.page == Panel::P_HOME) {
            what(n, v);
            s << n << v << proc.programName() << "|" << proc.value(panel.shownLayer, L_FX_TYPE);
        } else if (panel.page == Panel::P_STEPS || panel.page == Panel::P_POLYREC) {
            s << seqHash(proc.seqCopy(l)) << "|" << panel.track << "|" << panel.step << "|"
              << proc.seqStepNow[l].load() << "|" << proc.recStepNow[l].load() << "|" << (int)proc.recording[l].load()
              << proc.value(l, L_SEQ_D1 + panel.track);
        } else {
            const auto &es = list;
            if (!es.empty()) {
                auto &e = es[(size_t)juce::jlimit(0, (int)es.size() - 1, panel.item)];
                s << e.label << e.get();
            }
        }
        return s;
    }
    Panel &panel;
    juce::String last;
    std::vector<Panel::Entry> list;
    int listKey = -1;
    juce::Rectangle<float> stepsArea;
    bool draggingSteps = false;
};

/* ============================================================================ the panel === */
template <class T, class... A> T *Panel::add(A &&...a)
{
    auto c = std::make_unique<T>(std::forward<A>(a)...);
    T *raw = c.get();
    addAndMakeVisible(*raw);
    partViews.push_back(building);
    if (auto *lv = dynamic_cast<Live *>(raw))
        live.push_back(lv);
    parts.push_back(std::move(c));
    return raw;
}

Panel::ReevesPanel(ReevesProcessor &p) : proc(p)
{
    setLookAndFeel(&look);
    setSize(W, H);
    build();
    /* (the snapshot tool finds a button by its parameter's "key", else by its printed name) */
    for (auto &c : parts)
        if (auto *b = dynamic_cast<Btn *>(c.get()))
            b->setComponentID(b->param && b->param() != proc.pp(G_EDIT_B) ? "key" : b->label);
    showView(0);
    startTimerHz(30);
}
Panel::~ReevesPanel()
{
    stopTimer();
    if (dialog != nullptr)                       /* (an open WRITE dialog goes with the editor: it uses its look) */
        delete dialog.getComponent();
    setLookAndFeel(nullptr);
}

/* the short forms fit() takes */
const std::pair<const char *, const char *> SHORT_WORDS[] = {{"Destination", "Dest"}, {"Amount", "Amt"}, {"Track", "Trk"},
                                                       {"Reset", "Rst"}};
constexpr float FIT_FLOOR = 2.2f;

Panel::Fit Panel::fit(const juce::String &t, Face f, float cap, float w)
{
    const auto inkWidth = [](const juce::String &s, Face face, float c) {
        juce::GlyphArrangement ga;
        ga.addLineOfText(capFont(face, c), s, 0.0f, 0.0f);
        juce::Path p;
        ga.createPath(p);
        return p.getBounds().getWidth();
    };
    if (inkWidth(t, f, cap) <= w)
        return {t, f, cap, false};
    juce::String brief = t;
    for (const auto &[word, shortWord] : SHORT_WORDS)
        brief = brief.replace(word, shortWord);
    const Face cut = f == Face::bold ? Face::condensed : f;
    for (const auto &s : {t, brief})
        for (const float c : {cap, 4.2f, 3.4f, 2.62f, FIT_FLOOR})
            if (c <= cap && inkWidth(s, cut, c) <= w)
                return {s, cut, c, false};
    const auto dots = juce::String::fromUTF8("\xe2\x80\xa6");
    while (brief.isNotEmpty() && inkWidth(brief.trimEnd() + dots, cut, FIT_FLOOR) > w)
        brief = brief.dropLastCharacters(1);
    return {brief.trimEnd() + dots, cut, FIT_FLOOR, true};
}

juce::String Panel::valueText(int l, int p, int v) const
{
    char t[40];
    bool synced = false;
    if (p >= L_LFO1 && p < L_LFO_END && (p - L_LFO1) % LFO_N == LFO_FREQ)
        synced = proc.value(l, p - LFO_FREQ + LFO_CLK) != 0;
    paramText(p, v, t, sizeof t, synced);
    return juce::String(t);
}

void Panel::touch(int l, int p)
{
    statusTitle.clear();
    statusValue.clear();
    shownLayer = l;
    shownParam = p;
    shownGlobal = nullptr;
    if (page != P_STEPS && page != P_POLYREC)
        page = P_HOME;
}
void Panel::touchGlobal(juce::RangedAudioParameter *p)
{
    statusTitle.clear();
    statusValue.clear();
    shownGlobal = p;
    if (page != P_STEPS && page != P_POLYREC)
        page = P_HOME;
}
void Panel::showStatus(const juce::String &title, const juce::String &val)
{
    statusTitle = title;
    statusValue = val;
    if (page != P_STEPS && page != P_POLYREC)
        page = P_HOME;
}

/* its values from 0: a stepped one's steps, the volume's in 101 */
Panel::Entry Panel::globalEntry(const char *id, const char *label) const
{
    auto *q = proc.apvts.getParameter(id);
    const int steps = q->getNumSteps();
    const int n = steps < juce::AudioProcessor::getDefaultNumParameterSteps() ? steps : 101;
    Entry e;
    e.label = label;
    e.hi = n - 1;
    e.get = [q, n] { return (int)std::lround(q->getValue() * (float)(n - 1)); };
    auto *self = const_cast<Panel *>(this);
    e.set = [self, q, n](int v) {
        q->beginChangeGesture();
        q->setValueNotifyingHost((float)v / (float)(n - 1));
        q->endChangeGesture();
        self->proc.commitUiParameterEdit();
    };
    e.text = [q, n](int v) { return q->getText((float)v / (float)(n - 1), 20); };
    return e;
}

/* the pages' lines */
std::vector<Panel::Entry> Panel::entries() const
{
    std::vector<Entry> es;
    int l = layer();
    auto *self = const_cast<Panel *>(this);
    auto pe = [&](int p, const char *label = nullptr) {
        Entry e;
        e.label = label ? label : LAYER[p].name;
        e.lo = LAYER[p].lo;
        e.hi = LAYER[p].hi;
        e.get = [self, l, p] { return self->proc.value(l, p); };
        e.set = [self, l, p](int v) { self->proc.setValue(l, p, v); };
        e.text = [self, l, p](int v) { return self->valueText(l, p, v); };
        es.push_back(e);
    };
    switch (page) {
    case P_MISC:
        for (int p : {L_PGM_VOL, L_UNI_MODE, L_UNI_DETUNE, L_UNI_POLY, L_UNI_WIDTH, L_KEY_MODE, L_PB_RANGE, L_GLIDE_MODE,
                      L_O1_GLIDE, L_O2_GLIDE, L_O1_KEY, L_O2_KEY, L_O1_RESET, L_O2_RESET, L_PAN_MODE, L_E3_REPEAT,
                      L_VCA_LEVEL})
            pe(p);
        {
            Entry e;
            e.label = "Split Point";
            e.lo = 0;
            e.hi = 127;
            e.get = [self] { return self->proc.progValue(G_SPLIT_POINT); };
            e.set = [self](int v) { self->proc.setProgValue(G_SPLIT_POINT, v); };
            e.text = [](int v) {
                static const char *const N[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
                return juce::String(N[v % 12]) + juce::String(v / 12 - 2);
            };
            es.push_back(e);
        }
        for (int p : {L_MW_AMT, L_MW_DST, L_AT_AMT, L_AT_DST, L_BR_AMT, L_BR_DST, L_VEL_AMT, L_VEL_DST, L_FT_AMT, L_FT_DST})
            pe(p);
        break;
    case P_MOD: {
        Entry e;
        e.label = "Mod Slot";
        e.lo = 0;
        e.hi = 7;
        e.get = [self] { return self->modSlot; };
        e.set = [self](int v) { self->modSlot = juce::jlimit(0, 7, v); };
        e.text = [](int v) { return juce::String(v + 1); };
        es.push_back(e);
        int b = L_MOD1 + modSlot * MOD_N;
        pe(b + MOD_SRC, "Source");
        pe(b + MOD_DST, "Destination");
        pe(b + MOD_AMT, "Amount");
        break;
    }
    case P_ARP:
        for (int p : {L_ARP_MODE, L_ARP_RANGE, L_ARP_REPEAT, L_ARP_RELATCH, L_DIVIDE})
            pe(p);
        break;
    case P_GSEQ: {
        pe(L_SEQ_MODE);
        for (int t = 0; t < 4; t++)
            pe(L_SEQ_D1 + t);
        break;
    }
    case P_GLOBAL: {
        es.push_back(globalEntry("voices", "Voices"));
        es.push_back(globalEntry("quality", "Quality (CPU)"));
        es.push_back(globalEntry("host_sync", "Host Sync"));
        es.push_back(globalEntry("transpose", "Transpose"));
        {
            Entry e;
            e.label = "Window Size";
            e.lo = 4;
            e.hi = 16;
            e.get = [self] { return (int)std::lround(self->proc.uiScale.load() * 10.0f); };
            e.set = [self](int v) {
                if (auto *ed = self->findParentComponentOfClass<ReevesEditor>())
                    ed->applyZoomScale((float)v * 0.1f);
            };
            e.text = [](int v) { return juce::String(v * 10) + " %"; };
            es.push_back(e);
        }
        {
            Entry e;
            e.label = "Tooltips";
            e.lo = 0;
            e.hi = 1;
            e.get = [self] { return (self->proc.extendedSettings.tooltipsEnabled && swtd::HelpSettings::tips()) ? 1 : 0; };
            e.set = [self](int v) {
                const bool on = (v != 0);
                swtd::HelpSettings::setTips(on);
                self->proc.extendedSettings.tooltipsEnabled = on;
                if (auto *ed = self->findParentComponentOfClass<ReevesEditor>())
                    ed->syncTooltipsEnabled();
            };
            e.text = [](int v) { return juce::String(v ? "On" : "Off"); };
            es.push_back(e);
        }
        {
            Entry e;
            e.label = "Panic (all notes off)";
            e.lo = 0;
            e.hi = 1;
            e.get = [] { return 0; };
            e.set = [self](int) { self->proc.command(ReevesProcessor::C_PANIC); };
            e.text = [](int) { return juce::String("turn VALUE"); };
            es.push_back(e);
        }
        {
            Entry e;
            e.label = "Basic Program";
            e.lo = 0;
            e.hi = 1;
            e.get = [] { return 0; };
            e.set = [self](int) { self->proc.loadBasicProgram(); };
            e.text = [](int) { return juce::String("turn VALUE"); };
            es.push_back(e);
        }
        break;
    }
    default: break;
    }
    return es;
}

void Panel::openPage(Page p, int at)
{
    page = p;
    item = at;
}

void Panel::parameterTurn(int d)
{
    if (page == P_STEPS) {
        step = juce::jlimit(0, 15, step + d);
        return;
    }
    if (page == P_POLYREC) {
        if (d < 0)
            proc.command(ReevesProcessor::C_BACK, layer());
        return;
    }
    if (page == P_HOME) {
        openPage(P_MISC);
        return;
    }
    auto es = entries();
    item = juce::jlimit(0, juce::jmax(0, (int)es.size() - 1), item + d);
}

void Panel::valueTurn(int d)
{
    if (page == P_STEPS) {
        auto s = proc.seqCopy(layer());
        int v = juce::jlimit(0, GSEQ_RESET, (int)s.gated[track][step] + d);
        proc.command(ReevesProcessor::C_GSTEP, layer(), track, step, v);
        return;
    }
    if (page == P_HOME) {
        if (shownGlobal) {
            if (auto *ip = dynamic_cast<juce::AudioParameterInt *>(shownGlobal)) {
                shownGlobal->beginChangeGesture();
                shownGlobal->setValueNotifyingHost(shownGlobal->convertTo0to1((float)(ip->get() + d)));
                shownGlobal->endChangeGesture();
            } else {
                shownGlobal->beginChangeGesture();
                shownGlobal->setValueNotifyingHost(juce::jlimit(0.0f, 1.0f, shownGlobal->getValue() + 0.01f * (float)d));
                shownGlobal->endChangeGesture();
            }
        } else if (shownParam >= 0)
            proc.setValue(shownLayer, shownParam, proc.value(shownLayer, shownParam) + d);
        return;
    }
    auto es = entries();
    if (es.empty())
        return;
    auto &e = es[(size_t)juce::jlimit(0, (int)es.size() - 1, item)];
    e.set(juce::jlimit(e.lo, e.hi, e.get() + d));
}

void Panel::entryMenu(juce::Rectangle<int> screen)
{
    auto es = entries();
    if (es.empty())
        return;
    int it = juce::jlimit(0, (int)es.size() - 1, item);
    auto e = es[(size_t)it];
    juce::PopupMenu m;
    m.addSectionHeader(e.label);
    if (e.hi - e.lo > 60 && !e.text) {
        return;
    }
    int cur = e.get();
    if (e.hi - e.lo > 64) {                     /* a long range: in groups of 32 */
        for (int g0 = e.lo; g0 <= e.hi; g0 += 32) {
            juce::PopupMenu sub;
            int g1 = juce::jmin(e.hi, g0 + 31);
            for (int v = g0; v <= g1; v++)
                sub.addItem(v - e.lo + 1, e.text ? e.text(v) : juce::String(v), true, v == cur);
            m.addSubMenu((e.text ? e.text(g0) : juce::String(g0)) + "  ..  " + (e.text ? e.text(g1) : juce::String(g1)), sub, true,
                         nullptr, cur >= g0 && cur <= g1);
        }
    } else {
        for (int v = e.lo; v <= e.hi; v++)
            m.addItem(v - e.lo + 1, e.text ? e.text(v) : juce::String(v), true, v == cur);
    }
    juce::Component::SafePointer<Panel> self(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(screen).withMinimumWidth(180), [self, e](int r) {
        if (self && r > 0)
            e.set(e.lo + r - 1);
    });
}

void Panel::programMenu(juce::Rectangle<int> screen)
{
    static constexpr int IMPORT = 100000;
    juce::PopupMenu m;
    m.addSectionHeader("FACTORY");
    for (int i = 0; i < NFACTORY; i++)
        m.addItem(i + 1, proc.getProgramName(i), true, i == proc.getCurrentProgram());
    m.addSectionHeader("YOUR PROGRAMS");
    /* the user's own, then each imported bank as a menu of its own (in 128s) */
    int own = 0;
    juce::String group;
    juce::PopupMenu sub;
    int inSub = 0, part = 0;
    auto flush = [&] {
        if (inSub > 0)
            m.addSubMenu(group + (part > 0 || inSub == 128 ? "  " + juce::String(part * 128 + 1) + "-" + juce::String(part * 128 + inSub) : ""), sub);
        sub = juce::PopupMenu();
        inSub = 0;
    };
    for (int i = NFACTORY; i < proc.programCount(); i++) {
        size_t u = (size_t)(i - NFACTORY);
        const juce::String &g = proc.userPrograms[u].group;
        bool cur = i == proc.getCurrentProgram();
        if (g.isEmpty()) {
            m.addItem(i + 1, "U" + juce::String(++own).paddedLeft('0', 2) + "   " + proc.getProgramName(i), true, cur);
            continue;
        }
        if (g != group) {
            flush();
            group = g;
            part = 0;
        } else if (inSub == 128) {
            flush();
            part++;
        }
        sub.addItem(i + 1, juce::String(part * 128 + inSub + 1).paddedLeft('0', 3) + "   " + proc.getProgramName(i), true, cur);
        inSub++;
    }
    flush();
    if (proc.userPrograms.empty())
        m.addItem(-1, "(WRITE keeps the sound as a program of your own)", false, false);
    m.addSeparator();
    static constexpr int COPY_A_TO_B = 100001, COPY_B_TO_A = 100002, SWAP_AB = 100003;
    m.addItem(COPY_A_TO_B, "Copy Layer A -> Layer B");
    m.addItem(COPY_B_TO_A, "Copy Layer B -> Layer A");
    m.addItem(SWAP_AB, "Swap Layer A <-> Layer B");
    m.addSeparator();
    m.addItem(IMPORT, "Import programs (.syx, .mid, .zip)...");
    juce::Component::SafePointer<Panel> self(this);
    m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(screen).withMinimumWidth(260), [self](int r) {
        if (!self)
            return;
        if (r == IMPORT) {
            self->folderButton(pfio::IMPORT);
        } else if (r == COPY_A_TO_B) {
            self->proc.copyLayer(0, 1);
        } else if (r == COPY_B_TO_A) {
            self->proc.copyLayer(1, 0);
        } else if (r == SWAP_AB) {
            self->proc.swapLayers();
        } else if (r > 0) {
            self->proc.setCurrentProgram(r - 1);
            self->page = P_HOME;
        }
    });
}

bool Panel::folderButton(int result)
{
    juce::Component::SafePointer<Panel> self(this);
    auto reload = [self] {
        if (self) {
            self->proc.rescanUser();
            self->repaint();
        }
    };
    return pfio::handle(result, *this, ReevesProcessor::programFolder(), ReevesProcessor::IMPORT_EXT, "program file", reload,
                        true);
}

void Panel::stepProgram(int d)
{
    const int n = proc.programCount();
    proc.setCurrentProgram(((proc.getCurrentProgram() + d) % n + n) % n);
    page = P_HOME;
}

void Panel::writeDialog()
{
    auto *w = new juce::AlertWindow("WRITE", "Keep the sound as a program of your own:", juce::MessageBoxIconType::NoIcon, this);
    w->setLookAndFeel(&look);
    w->addTextEditor("name", proc.programName(), "Name");
    if (proc.currentProgram().fromP08) {
        juce::StringArray slots;
        for (int i = 0; i < NFACTORY; i++)
            slots.add(proc.programNumber(i));
        w->addComboBox("slot", slots, "'08 bank slot");
        const int at = proc.getCurrentProgram();
        w->getComboBoxComponent("slot")->setSelectedItemIndex(at < NFACTORY ? at : 0);
    }
    w->addButton("Write", 1, juce::KeyPress(juce::KeyPress::returnKey));
    w->addButton("Cancel", 0, juce::KeyPress(juce::KeyPress::escapeKey));
    pfio::addButtons(*w);   /* Folder, Import... */
    juce::Component::SafePointer<Panel> self(this);
    dialog = w;
    pdlg::showInside(*this, w);
    w->enterModalState(true, juce::ModalCallbackFunction::create([self, safeW = juce::Component::SafePointer<juce::AlertWindow>(w)](int r) {
                           if (self && self->folderButton(r))
                               return;
                           if (self && safeW != nullptr && r == 1) {
                               auto *box = safeW->getComboBoxComponent("slot");
                               const int slot = box != nullptr ? box->getSelectedItemIndex() : 0;
                               const auto done = self->proc.writeProgram(safeW->getTextEditorContents("name"), slot);
                               if (pdlg::checked(done.program, *self) >= 0)
                                   self->writtenMessage(done, slot);
                           }
                       }),
                       true);
}

/* the files, and the '08 dump's losses */
void Panel::writtenMessage(const ReevesProcessor::Written &w, int slot)
{
    juce::String text = "Saved " + w.file.getFullPathName() + ".";
    if (w.p08File == juce::File())
        text << "\nNo '08 dump: the program did not come from an '08.";
    else
        text << "\nIts '08 dump: " << w.p08File.getFullPathName() << ", also in slot " << proc.programNumber(slot)
             << " of " << w.bankFile.getFullPathName() << ".";
    juce::StringArray lost;
    for (const auto &l : w.losses)
        lost.add(l);
    if (!lost.isEmpty())
        text << "\nThe '08 dump cannot hold these:";
    pdlg::message(*this, "WRITE", text, lost.joinIntoString("\n"));
}

/* ---------------------------------------------------------------------------------- EDIT --- */
namespace
{
/* EDIT's two frame rows (their lines' centres) and its four rows of cells (the knobs' centres), face mm */
constexpr float EA_TOP = 76.2f, EA_BOTTOM = 132.0f, EB_TOP = 135.8f, EB_BOTTOM = 191.2f;
const float CELL_Y[4] = {89.2f, 114.2f, 148.2f, 173.2f};
const float FULL_Y[4] = {89.2f, 117.2f, 145.2f, 173.2f};   /* even 4-row pitch across LFO and MODULATION */
/* a cell's knob (0.72 the panel's) and its label's cap top under the knob's centre; its readout hangs under that */
constexpr float CELL_KNOB = 0.72f, CELL_LABEL = 7.0f;

/* a frame of EDIT's: in the upper frame row, the lower (rows 0, 1) or both (2); its cell columns at pitch */
struct EditFrame
{
    int view;
    float x, w;
    int rows;
    const char *title;
    int cols;
    float pitch;
};
enum { F_OSC, F_GLIDE, F_MISC, F_LPF, F_AMP, F_AUX, F_LFO, F_MOD, F_CTRL, F_FX, F_GATED, F_SEQ, F_CLOCK, F_ARP,
       F_POLY, F_LAYERS, F_GLOBAL };
constexpr float V1_PITCH = 29.28125f, V2_PITCH = 27.56f, V3_PITCH = 27.5f;
const EditFrame EDIT_FRAMES[] = {
    {1, 6.6f, 278.0f, 0, "OSCILLATORS", 9, V1_PITCH},
    {1, 289.6f, 68.5f, 0, "GLIDE", 2, V1_PITCH},
    {1, 363.1f, 122.0f, 0, "MISC PARAMS", 5, 23.6f},
    {1, 6.6f, 175.69f, 1, "LOW-PASS FILTER", 6, V1_PITCH},
    {1, 187.29f, 146.41f, 1, "AMPLIFIER", 5, V1_PITCH},
    {1, 338.69f, 146.41f, 1, "AUXILIARY ENVELOPE", 5, V1_PITCH},
    {2, 6.6f, 165.35f, 2, "LOW FREQUENCY OSCILLATORS", 6, V2_PITCH},
    {2, 176.95f, 165.35f, 2, "MODULATION", 6, V2_PITCH},
    {2, 347.3f, 137.8f, 0, "CONTROLLERS", 5, V2_PITCH},
    {2, 347.3f, 137.8f, 1, "EFFECT", 5, V2_PITCH},
    {3, 6.6f, 243.5f, 0, "GATED SEQUENCER", 1, V3_PITCH},
    {3, 255.1f, 110.0f, 0, "SEQUENCER", 4, V3_PITCH},
    {3, 370.1f, 27.5f, 0, "CLOCK", 1, V3_PITCH},
    {3, 402.6f, 82.5f, 0, "ARP", 3, V3_PITCH},
    {3, 6.6f, 358.5f, 1, "POLY SEQUENCER", 2, V3_PITCH},
    {3, 370.1f, 27.5f, 1, "LAYERS", 1, V3_PITCH},
    {3, 402.6f, 82.5f, 1, "GLOBAL", 3, V3_PITCH}};
const juce::Rectangle<float> GATED_GLASS(17.0f, 84.8f, 228.6f, 43.4f), POLY_GLASS(62.0f, 144.6f, 298.6f, 42.6f);

static float frameColX(const EditFrame &f, int col)
{
    const float margin = f.cols == 9 ? 11.0f : 0.5f * (f.w - (float)f.cols * f.pitch);
    return f.x + margin + ((float)col + 0.5f) * f.pitch;
}

/* the parameters past the layers': a cell's p from NLAYER on */
const char *const GLOBAL_IDS[] = {"layer_mode", "split_point", "volume", "voices", "transpose", "host_sync", "quality"};
/* a cell: its parameter (a layer's, or one of GLOBAL_IDS), its frame, column and row (0 to 3), its label */
struct Cell
{
    int p, frame, col, row;
    const char *label;
};
const Cell CELLS[] = {
    /* Osc / Filter / Amp */
    {L_O1_FREQ, F_OSC, 0, 0, "FREQUENCY"},    {L_O1_FINE, F_OSC, 1, 0, "FINE TUNE"},
    {L_O1_SHAPE, F_OSC, 2, 0, "SHAPE"},       {L_O1_SHMOD, F_OSC, 3, 0, "SHAPE MOD"},
    {L_SUB, F_OSC, 4, 0, "SUB OCTAVE"},       {L_NOISE, F_OSC, 5, 0, "NOISE"},
    {L_O1_KEY, F_OSC, 6, 0, "KEY TRACK"},     {L_O1_RESET, F_OSC, 7, 0, "NOTE RESET"},
    {L_SYNC, F_OSC, 8, 0, "SYNC"},            {L_O2_FREQ, F_OSC, 0, 1, "FREQUENCY"},
    {L_O2_FINE, F_OSC, 1, 1, "FINE TUNE"},    {L_O2_SHAPE, F_OSC, 2, 1, "SHAPE"},
    {L_O2_SHMOD, F_OSC, 3, 1, "SHAPE MOD"},   {L_OSC_MIX, F_OSC, 4, 1, "OSC MIX"},
    {L_SLOP, F_OSC, 5, 1, "OSC SLOP"},        {L_O2_KEY, F_OSC, 6, 1, "KEY TRACK"},
    {L_O2_RESET, F_OSC, 7, 1, "NOTE RESET"},  {L_GLIDE, F_GLIDE, 0, 0, "ON/OFF"},
    {L_GLIDE_MODE, F_GLIDE, 1, 0, "MODE"},    {L_O1_GLIDE, F_GLIDE, 0, 1, "OSC 1"},
    {L_O2_GLIDE, F_GLIDE, 1, 1, "OSC 2"},     {L_UNISON, F_MISC, 0, 0, "UNISON"},
    {L_UNI_MODE, F_MISC, 1, 0, "VOICES"},     {L_UNI_DETUNE, F_MISC, 2, 0, "DETUNE"},
    {L_UNI_POLY, F_MISC, 3, 0, "UNI POLY"},   {L_KEY_MODE, F_MISC, 4, 0, "KEY MODE"},
    {L_PGM_VOL, F_MISC, 0, 1, "PGM VOLUME"},
    {L_PB_RANGE, F_MISC, 1, 1, "BEND RANGE"}, {L_PAN_MODE, F_MISC, 2, 1, "PAN MODE"},
    {L_UNI_WIDTH, F_MISC, 3, 1, "UNI WIDTH"},
    {L_CUTOFF, F_LPF, 0, 2, "CUTOFF"},        {L_RESO, F_LPF, 1, 2, "RESONANCE"},
    {L_FENV_AMT, F_LPF, 2, 2, "ENV AMOUNT"},  {L_FVEL, F_LPF, 3, 2, "VELOCITY"},
    {L_KEYAMT, F_LPF, 4, 2, "KEY AMOUNT"},    {L_AUDIOMOD, F_LPF, 5, 2, "AUDIO MOD"},
    {L_POLE4, F_LPF, 0, 3, "4 POLE"},         {L_FDEL, F_LPF, 1, 3, "DELAY"},
    {L_FATT, F_LPF, 2, 3, "ATTACK"},          {L_FDEC, F_LPF, 3, 3, "DECAY"},
    {L_FSUS, F_LPF, 4, 3, "SUSTAIN"},         {L_FREL, F_LPF, 5, 3, "RELEASE"},
    {L_PAN_SPREAD, F_AMP, 0, 2, "PAN SPREAD"}, {L_AENV_AMT, F_AMP, 1, 2, "ENV AMOUNT"},
    {L_AVEL, F_AMP, 2, 2, "VELOCITY"},        {L_ADEL, F_AMP, 3, 2, "DELAY"},
    {L_VCA_LEVEL, F_AMP, 4, 2, "VCA LEVEL"},  {L_AATT, F_AMP, 0, 3, "ATTACK"},
    {L_ADEC, F_AMP, 1, 3, "DECAY"},           {L_ASUS, F_AMP, 2, 3, "SUSTAIN"},
    {L_AREL, F_AMP, 3, 3, "RELEASE"},         {L_E3_DEST, F_AUX, 0, 2, "DESTINATION"},
    {L_E3_AMT, F_AUX, 1, 2, "ENV AMOUNT"},    {L_E3_VEL, F_AUX, 2, 2, "VELOCITY"},
    {L_E3DEL, F_AUX, 3, 2, "DELAY"},          {L_E3_REPEAT, F_AUX, 4, 2, "REPEAT"},
    {L_E3ATT, F_AUX, 0, 3, "ATTACK"},         {L_E3DEC, F_AUX, 1, 3, "DECAY"},
    {L_E3SUS, F_AUX, 2, 3, "SUSTAIN"},        {L_E3REL, F_AUX, 3, 3, "RELEASE"},
    /* LFO / Mod / FX (the LFOs, the mod slots and the controllers come from build's loops) */
    {L_FX_ON, F_FX, 0, 2, "ON/OFF"},          {L_FX_TYPE, F_FX, 1, 2, "SELECT"},
    {L_FX_MIX, F_FX, 2, 2, "MIX"},            {L_FX_CLK, F_FX, 3, 2, "CLK SYNC"},
    {L_FX_P1, F_FX, 0, 3, "PARAM 1"},         {L_FX_P2, F_FX, 1, 3, "PARAM 2"},
    {L_FX_SYNC, F_FX, 2, 3, "SYNC TIME"},
    /* Seq / Arp / Global */
    {L_SEQ_ON, F_SEQ, 0, 0, "PLAY"},          {L_SEQ_TYPE, F_SEQ, 1, 0, "TYPE"},
    {L_SEQ_MODE, F_SEQ, 2, 0, "MODE"},        {L_SEQ_D1, F_SEQ, 0, 1, "TRACK 1"},
    {L_SEQ_D2, F_SEQ, 1, 1, "TRACK 2"},       {L_SEQ_D3, F_SEQ, 2, 1, "TRACK 3"},
    {L_SEQ_D4, F_SEQ, 3, 1, "TRACK 4"},       {L_BPM, F_CLOCK, 0, 0, "BPM"},
    {L_DIVIDE, F_CLOCK, 0, 1, "DIVIDE"},      {L_ARP_ON, F_ARP, 0, 0, "ON/OFF"},
    {L_ARP_MODE, F_ARP, 1, 0, "MODE"},        {L_ARP_RANGE, F_ARP, 2, 0, "RANGE"},
    {L_ARP_REPEAT, F_ARP, 0, 1, "REPEATS"},   {L_ARP_RELATCH, F_ARP, 1, 1, "RELATCH"},
    {NLAYER, F_LAYERS, 0, 2, "A/B MODE"},     {NLAYER + 1, F_LAYERS, 0, 3, "SPLIT POINT"},
    {NLAYER + 2, F_GLOBAL, 0, 2, "VOLUME"},   {NLAYER + 3, F_GLOBAL, 1, 2, "POLYPHONY"},
    {NLAYER + 4, F_GLOBAL, 2, 2, "TRANSPOSE"}, {NLAYER + 5, F_GLOBAL, 0, 3, "HOST SYNC"},
    {NLAYER + 6, F_GLOBAL, 1, 3, "QUALITY"}};
} // namespace

/* ------------------------------------------------------------------------------- the build --- */
/* every control where the face map puts it (reference.md section 3.4, face millimetres): a frame row's on its two
 * control lines, a column's on one x; each with its printed label */
void Panel::build()
{
    using Pt = juce::Point<float>;
    auto P = [this](int p) { return [this, p]() -> juce::RangedAudioParameter * { return proc.lp(layer(), p); }; };
    auto touchP = [this](int p) { return [this, p](juce::RangedAudioParameter *) { touch(layer(), p); }; };
    /* a layer parameter's knob: a pot with its scale, or (no scale) an encoder */
    auto knob = [&](float x, float y, int p, std::optional<Scale> s, const char *label) {
        auto *k = add<Knob>(Pt(x, y), P(p), touchP(p));
        k->scale = s;
        k->label = label;
        return k;
    };
    auto button = [&](float x, float y, bool wide, const char *label, std::function<void()> press,
                      std::function<bool()> on) {
        auto *b = add<Btn>(Pt(x, y), wide, std::move(press), std::move(on));
        b->label = label;
        return b;
    };
    /* n LEDs down from (x, y0), pitch apart */
    auto leds = [&](float x, float y0, float pitch, int n, std::function<float(int)> lv,
                    std::function<void(int)> pick = {}) {
        std::vector<Pt> at;
        for (int i = 0; i < n; i++)
            at.push_back({x, y0 + pitch * (float)i});
        return add<Leds>(std::move(at), std::move(lv), std::move(pick));
    };
    auto toggle = [this](int p) {
        return [this, p] {
            proc.setValue(layer(), p, proc.value(layer(), p) ? 0 : 1);
            touch(layer(), p);
        };
    };
    auto isOn = [this](int p) { return [this, p] { return proc.value(layer(), p) != 0; }; };
    auto glob = [this](const char *id) { return proc.apvts.getParameter(id); };

    /* the top strip: MASTER VOLUME; MODULATION; UNISON (VOICES, DETUNE, SPREAD / UNISON, POLY, ANALOG);
     * RATE/TIME and GLIDE; MISC PARAMS and HOLD */
    {
        auto *k = add<Knob>(Pt(18.7f, 33.5f), [glob] { return glob("volume"); },
                            [this](juce::RangedAudioParameter *q) { touchGlobal(q); });
        k->scale = Scale::plain;
        k->label = "MASTER VOLUME";
        auto modPick = [this](int off) {
            return [this, off] {
                openPage(P_MOD, off == MOD_SRC ? 1 : 2);
                if (oledView)
                    entryMenu(oledView->getScreenBounds());
            };
        };
        button(44.0f, 24.8f, false, "ASSIGN SRC", modPick(MOD_SRC), [this] { return page == P_MOD && item == 1; })
            ->param = [this]() -> juce::RangedAudioParameter * { return proc.lp(layer(), L_MOD1 + modSlot * MOD_N + MOD_SRC); };
        button(44.0f, 50.2f, false, "ASSIGN DEST", modPick(MOD_DST), [this] { return page == P_MOD && item == 2; })
            ->param = [this]() -> juce::RangedAudioParameter * { return proc.lp(layer(), L_MOD1 + modSlot * MOD_N + MOD_DST); };
        add<Knob>(Pt(67.5f, 24.8f), [this](int d) {
            modSlot = juce::jlimit(0, 7, modSlot + d);
            openPage(P_MOD, 0);
        })->label = "SELECT";
        add<Knob>(
            Pt(67.5f, 50.2f),
            [this]() -> juce::RangedAudioParameter * { return proc.lp(layer(), L_MOD1 + modSlot * MOD_N + MOD_AMT); },
            [this](juce::RangedAudioParameter *) { openPage(P_MOD, 3); })
            ->label = "AMOUNT";

        knob(89.5f, 24.8f, L_UNI_MODE, std::nullopt, "VOICES");
        knob(109.5f, 24.8f, L_UNI_DETUNE, std::nullopt, "DETUNE");
        knob(129.5f, 24.8f, L_UNI_WIDTH, std::nullopt, "SPREAD");
        button(89.5f, 50.2f, true, "UNISON",
               [this] {
                   int l = layer();
                   bool on = proc.value(l, L_UNISON) != 0;
                   proc.setValue(l, L_UNISON, on ? 0 : 1);
                   if (!on && proc.value(l, L_UNI_MODE) == UNI_CHORD)
                       proc.command(ReevesProcessor::C_CHORD, l);
                   touch(l, L_UNISON);
               },
               isOn(L_UNISON))
            ->param = P(L_UNISON);
        button(109.5f, 50.2f, true, "POLY", toggle(L_UNI_POLY), isOn(L_UNI_POLY))->param = P(L_UNI_POLY);
        auto unisonModelText = [](int m) -> const char * {
            if (m == 1)
                return "Analog 60%";
            if (m == 2)
                return "Analog Full";
            return "Classic";
        };
        auto *analogBtn = button(
            129.5f, 50.2f, true, "ANALOG",
            [this, unisonModelText] {
                auto es = proc.extendedSettings;
                const int cur = es.rt.unisonModel;
                es.rt.unisonModel = cur == 1 ? 2 : (cur == 2 ? 0 : 1);
                proc.applyExtendedSettings(es);
                showStatus("Unison Model", unisonModelText(es.rt.unisonModel));
            },
            [this] { return proc.extendedSettings.rt.unisonModel != 0; });
        analogBtn->onContextMenu = [this, unisonModelText](juce::Component &anchor) {
            const auto &rt = proc.extendedSettings.rt;
            juce::PopupMenu m;
            m.addSectionHeader("UNISON MODEL");
            m.addItem(1, "Analog 60%", true, rt.unisonModel == 1);
            m.addItem(2, "Analog Full", true, rt.unisonModel == 2);
            m.addItem(3, "Classic", true, rt.unisonModel == 0);
            m.addSeparator();
            static constexpr int kSteps[5] = {0, 25, 50, 75, 100};
            juce::PopupMenu bodySub, vintSub;
            const int bodyPct = (int)std::lround(rt.unisonBody * 100.0f);
            const int vintPct = (int)std::lround(rt.unisonVintage * 100.0f);
            for (int i = 0; i < 5; ++i) {
                bodySub.addItem(100 + i, juce::String(kSteps[i]) + "%", true, std::abs(bodyPct - kSteps[i]) <= 12);
                vintSub.addItem(200 + i, juce::String(kSteps[i]) + "%", true, std::abs(vintPct - kSteps[i]) <= 12);
            }
            m.addSubMenu("Body (" + juce::String(bodyPct) + "%)", bodySub);
            m.addSubMenu("Vintage (" + juce::String(vintPct) + "%)", vintSub);
            juce::Component::SafePointer<Panel> self(this);
            m.showMenuAsync(juce::PopupMenu::Options().withTargetScreenArea(anchor.getScreenBounds()).withMinimumWidth(180),
                            [self, unisonModelText](int r) {
                                if (!self || r <= 0)
                                    return;
                                static constexpr int kPct[5] = {0, 25, 50, 75, 100};
                                auto es = self->proc.extendedSettings;
                                if (r >= 1 && r <= 3) {
                                    es.rt.unisonModel = r == 1 ? 1 : (r == 2 ? 2 : 0);
                                    self->proc.applyExtendedSettings(es);
                                    self->showStatus("Unison Model", unisonModelText(es.rt.unisonModel));
                                } else if (r >= 100 && r < 105) {
                                    es.rt.unisonBody = (float)kPct[r - 100] * 0.01f;
                                    self->proc.applyExtendedSettings(es);
                                    self->showStatus("Unison Body", juce::String(kPct[r - 100]) + "%");
                                } else if (r >= 200 && r < 205) {
                                    es.rt.unisonVintage = (float)kPct[r - 200] * 0.01f;
                                    self->proc.applyExtendedSettings(es);
                                    self->showStatus("Unison Vintage", juce::String(kPct[r - 200]) + "%");
                                }
                            });
        };

        auto *rt = knob(154.5f, 22.2f, L_O1_GLIDE, Scale::plain, "RATE/TIME");
        rt->labelDrop = 9.3f;
        rt->afterSet = [this](int v) {
            if (auto *q = proc.lp(layer(), L_O2_GLIDE); q != nullptr && !proc.midiCc.isLocked(q->paramID))
                q->setValueNotifyingHost(q->convertTo0to1((float)juce::jlimit(LAYER[L_O2_GLIDE].lo, LAYER[L_O2_GLIDE].hi, v)));
        };
        button(154.5f, 50.2f, true, "GLIDE", toggle(L_GLIDE), isOn(L_GLIDE))->param = P(L_GLIDE);
        button(
            183.5f, 50.2f, true, "HOLD",
            [this] { proc.command(ReevesProcessor::C_HOLD, 0, 0, 0, proc.holdNow.load() ? 0 : 1); },
            [this] { return proc.holdNow.load(); });
    }
    /* the display: MISC PARAMS, PARAMETER and VALUE, the OLED, PROGRAM and BANK */
    {
        button(183.5f, 22.5f, true, "MISC PARAMS", [this] { openPage(page == P_MISC ? P_HOME : P_MISC); },
               [this] { return page == P_MISC; });
        add<Knob>(Pt(212.35f, 22.5f), [this](int d) { parameterTurn(d); })->label = "PARAMETER";
        add<Knob>(Pt(212.35f, 50.2f), [this](int d) { valueTurn(d); })->label = "VALUE";
        oledView = add<Oled>(*this);
        /* PREV and NEXT under the display, their names beside them (capitals centred on the buttons) */
        for (int d : {-1, 1}) {
            auto *b = button(245.75f + 5.45f * (float)d, 58.2f, false, d < 0 ? "PREV" : "NEXT",
                             [this, d] { stepProgram(d); }, [] { return false; });
            b->labelAt = {5.4f * (float)d, 1.5f};
            b->labelAlign = -d;
            b->repeats = true;
        }
        add<Knob>(Pt(279.55f, 22.5f), [this](int d) { stepProgram(d); })->label = "PROGRAM";
        add<Knob>(Pt(279.55f, 50.2f), [this](int d) {
            int cur = proc.getCurrentProgram(), n = proc.programCount();
            if (d > 0 && cur < NFACTORY && n > NFACTORY)
                proc.setCurrentProgram(NFACTORY);
            else if (d < 0 && cur >= NFACTORY)
                proc.setCurrentProgram(0);
            page = P_HOME;
        })->label = "BANK";
    }
    /* Write, Compare, Global; Split A|B, Stack A+B, Edit Layer B; the pages, Front and Edit (their labels closer under
     * them) */
    {
        struct Program
        {
            float x, y;
            const char *label;
            std::function<void()> press;
            std::function<bool()> on;
        };
        const Program programs[] = {
            {307.25f, 25.2f, "Write", [this] { writeDialog(); }, [] { return false; }},
            {332.55f, 25.2f, "Compare", [this] { proc.setCompare(!proc.compare); }, [this] { return proc.compare; }},
            {358.05f, 25.2f, "Global", [this] { openPage(page == P_GLOBAL ? P_HOME : P_GLOBAL); },
             [this] { return page == P_GLOBAL; }},
            {307.25f, 47.9f, "Split A | B",
             [this] {
                 proc.setProgValue(G_LAYER_MODE, proc.progValue(G_LAYER_MODE) == LM_SPLIT ? LM_SINGLE : LM_SPLIT);
             },
             [this] { return proc.progValue(G_LAYER_MODE) == LM_SPLIT; }},
            {332.55f, 47.9f, "Stack A+B",
             [this] {
                 proc.setProgValue(G_LAYER_MODE, proc.progValue(G_LAYER_MODE) == LM_STACK ? LM_SINGLE : LM_STACK);
             },
             [this] { return proc.progValue(G_LAYER_MODE) == LM_STACK; }},
            {358.05f, 47.9f, "Edit Layer B",
             [this] {
                 const int l = 1 - layer();
                 proc.editLayer = l;
                 proc.setProgValue(G_EDIT_B, l);
             },
             [this] { return proc.editLayer.load() != 0; }},
            {414.85f, 47.9f, "Front", [this] { showView(0); }, [this] { return view == 0; }},
            {440.15f, 47.9f, "Edit", [this] { showView(editView); }, [this] { return view > 0; }}};
        for (const auto &b : programs) {
            auto *btn = button(b.x, b.y, true, b.label, b.press, b.on);
            btn->labelAt.y = 6.2f;
            if (std::string(b.label) == "Split A | B" || std::string(b.label) == "Stack A+B")
                btn->param = [this] { return proc.pp(G_LAYER_MODE); };
            else if (std::string(b.label) == "Edit Layer B")
                btn->param = [this] { return proc.pp(G_EDIT_B); };
        }
    }
    add<Rev2Wheel>(*this, PITCH_SLOT, true)->setComponentID("wheel:pitch");
    add<Rev2Wheel>(*this, MOD_SLOT, false)->setComponentID("wheel:mod");
    add<Rev2Keyboard>(proc.keyboardState, KB_WELL)->setComponentID("keyboard:rev2");
    building = ON_FRONT;   /* (from here FRONT's own, under the top strip) */
    /* LOW FREQUENCY OSCILLATORS */
    {
        auto lp = [this](int off) {
            return [this, off]() -> juce::RangedAudioParameter * {
                return proc.lp(layer(), L_LFO1 + lfoSel * LFO_N + off);
            };
        };
        auto lknob = [&](float x, float y, int off, std::optional<Scale> s, const char *label) {
            auto *k = add<Knob>(Pt(x, y), lp(off), [this, off](juce::RangedAudioParameter *) {
                touch(layer(), L_LFO1 + lfoSel * LFO_N + off);
            });
            k->scale = s;
            k->label = label;
        };
        for (int k = 0; k < 4; k++)
            button(17.8f, 75.7f + 14.0f * (float)k, false, "", [this, k] { lfoSel = k; },
                   [this, k] { return lfoSel == k; })
                ->tipLabel = "LFO " + juce::String(k + 1);
        leds(25.8f, 75.7f, 14.0f, 4, [this](int k) {
            int l = layer();
            if (proc.value(l, L_LFO1 + k * LFO_N + LFO_AMT) == 0)
                return 0.0f;
            return std::fabs(proc.lfoNow[l][k].load());
        })->tipNames = {"LFO 1 LED", "LFO 2 LED", "LFO 3 LED", "LFO 4 LED"};
        auto *sb = button(35.0f, 82.9f, false, "SHAPE",
                          [this] {
                              int l = layer(), p = L_LFO1 + lfoSel * LFO_N + LFO_SHAPE;
                              proc.setValue(l, p, (proc.value(l, p) + 1) % NLFOSHAPE);
                              touch(l, p);
                          },
                          [] { return false; });
        sb->param = lp(LFO_SHAPE);
        sb->labelAt.y = 7.6f;
        auto *ll = leds(
            44.5f, 72.8f, 5.05f, NLFOSHAPE,
            [this](int i) { return proc.value(layer(), L_LFO1 + lfoSel * LFO_N + LFO_SHAPE) == i ? 1.0f : 0.0f; },
            [this](int i) { proc.setValue(layer(), L_LFO1 + lfoSel * LFO_N + LFO_SHAPE, i); });
        ll->param = lp(LFO_SHAPE);
        ll->names = {"Triangle", "Sawtooth", "Rev Saw", "Square", "Random"};
        lknob(77.5f, 82.9f, LFO_FREQ, Scale::plain, "FREQUENCY");
        lknob(44.5f, 110.5f, LFO_DEST, std::nullopt, "DESTINATION");
        lknob(77.5f, 110.5f, LFO_AMT, Scale::plain, "AMOUNT");
        auto lt = [this](int off) {
            return [this, off] {
                int l = layer(), p = L_LFO1 + lfoSel * LFO_N + off;
                proc.setValue(l, p, proc.value(l, p) ? 0 : 1);
                touch(l, p);
            };
        };
        auto lo = [this](int off) { return [this, off] { return proc.value(layer(), L_LFO1 + lfoSel * LFO_N + off) != 0; }; };
        button(97.8f, 82.9f, false, "CLK SYNC", lt(LFO_CLK), lo(LFO_CLK))->param = lp(LFO_CLK);
        button(97.8f, 110.5f, false, "KEY SYNC", lt(LFO_KEY), lo(LFO_KEY))->param = lp(LFO_KEY);
    }
    /* CLOCK */
    knob(124.0f, 82.9f, L_BPM, std::nullopt, "BPM");
    knob(153.4f, 82.9f, L_DIVIDE, std::nullopt, "DIVIDE");
    button(138.7f, 110.5f, true, "TAP TEMPO",
           [this] {
               double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
               if (!taps.empty() && now - taps.back() > 2.0)
                   taps.clear();
               taps.push_back(now);
               if (taps.size() > 5)
                   taps.erase(taps.begin());
               if (taps.size() >= 2) {
                   double avg = (taps.back() - taps.front()) / (double)(taps.size() - 1);
                   proc.setValue(layer(), L_BPM, (int)std::lround(60.0 / avg));
                   touch(layer(), L_BPM);
               }
           },
           [this] { return proc.beatLed[layer()].load(); });
    /* ARP */
    button(183.45f, 82.9f, true, "MODE", [this] { openPage(page == P_ARP ? P_HOME : P_ARP); },
           [this] { return page == P_ARP; })
        ->tipLabel = "ARP MODE";
    button(183.45f, 110.5f, true, "ON/OFF", toggle(L_ARP_ON), isOn(L_ARP_ON))->param = P(L_ARP_ON);
    /* SEQUENCER (REEVES 0.1's, as the Rev2's: manual-facts.md J) */
    {
        button(210.9f, 82.9f, false, "TYPE",
               [this] {
                   int l = layer();
                   if (proc.value(l, L_SEQ_ON) && proc.value(layer(), L_SEQ_TYPE) != ST_GATED)
                       proc.setValue(l, L_SEQ_ON, 0);
                   proc.setValue(l, L_SEQ_TYPE, proc.value(layer(), L_SEQ_TYPE) == ST_GATED ? ST_POLY : ST_GATED);
                   touch(l, L_SEQ_TYPE);
               },
               [] { return false; })
            ->param = P(L_SEQ_TYPE);
        auto *tl = add<Leds>(
            std::vector<Pt>{{220.3f, 80.2f}, {220.3f, 85.2f}},
            [this](int i) { return (proc.value(layer(), L_SEQ_TYPE) == ST_POLY) == (i == 1) ? 1.0f : 0.0f; },
            [this](int i) { proc.setValue(layer(), L_SEQ_TYPE, i ? ST_POLY : ST_GATED); });
        tl->param = P(L_SEQ_TYPE);
        tl->names = {"Gated", "Poly"};
        button(223.9f, 110.5f, true, "PLAY",
               [this] {
                   int l = layer();
                   proc.setValue(l, L_SEQ_ON, proc.value(l, L_SEQ_ON) ? 0 : 1);
                   if (proc.value(l, L_SEQ_TYPE) == ST_POLY)
                       openPage(P_POLYREC);
               },
               isOn(L_SEQ_ON))
            ->param = P(L_SEQ_ON);
        button(246.1f, 82.9f, false, "MODE",
               [this] {
                   if (proc.value(layer(), L_SEQ_TYPE) == ST_GATED) {
                       openPage(page == P_GSEQ ? P_HOME : P_GSEQ, 0);
                       return;
                   }
                   if (proc.recording[layer()].load())
                       proc.command(ReevesProcessor::C_REST, layer());
               },
               [this] { return page == P_GSEQ && item == 0; })
            ->tipLabel = "SEQ MODE";
        add<Knob>(Pt(268.25f, 82.9f), [this](int d) {
            track = juce::jlimit(0, 3, track + d);
            if (page != P_STEPS)
                openPage(P_GSEQ, 1 + track);
        })->label = "TRACK";
        button(246.1f, 110.5f, false, "DESTINATION",
               [this] {
                   if (proc.value(layer(), L_SEQ_TYPE) == ST_GATED) {
                       openPage(P_GSEQ, 1 + track);
                       return;
                   }
                   if (proc.recording[layer()].load())
                       proc.command(ReevesProcessor::C_TIE, layer());
               },
               [this] { return page == P_GSEQ && item > 0; })
            ->tipLabel = "SEQ DESTINATION";
        button(268.25f, 110.5f, true, "RECORD",
               [this] {
                   if (proc.value(layer(), L_SEQ_TYPE) == ST_GATED) {
                       openPage(page == P_STEPS ? P_HOME : P_STEPS);
                       return;
                   }
                   proc.command(ReevesProcessor::C_RECORD, layer(), 0, 0, proc.recording[layer()].load() ? 0 : 1);
                   openPage(P_POLYREC);
               },
               [this] { return page == P_STEPS || proc.recording[layer()].load() || proc.recHold.load(); })
            ->onRelease = [this] { proc.command(ReevesProcessor::C_RECORD_UP); };
    }
    /* EFFECT */
    button(295.6f, 82.9f, false, "ON/OFF", toggle(L_FX_ON), isOn(L_FX_ON))->param = P(L_FX_ON);
    {
        auto *fxClk = button(295.6f, 110.5f, false, "CLK SYNC", toggle(L_FX_CLK), isOn(L_FX_CLK));
        fxClk->param = P(L_FX_CLK);
        fxClk->tipLabel = "EFFECT CLK SYNC";
    }
    knob(323.8f, 82.9f, L_FX_TYPE, std::nullopt, "SELECT");
    knob(351.6f, 82.9f, L_FX_MIX, Scale::plain, "MIX");
    {
        /* with CLOCK SYNC on, a delay's PARAM 1 sets its synced time (FX SYNC TIME), as on the Rev2 */
        auto fxP1 = [this] {
            int l = layer(), t = proc.value(l, L_FX_TYPE);
            return proc.value(l, L_FX_CLK) && t >= FX_DELAY_MONO && t <= FX_BBD ? L_FX_SYNC : L_FX_P1;
        };
        auto *k = add<Knob>(
            Pt(323.8f, 110.5f), [this, fxP1]() -> juce::RangedAudioParameter * { return proc.lp(layer(), fxP1()); },
            [this, fxP1](juce::RangedAudioParameter *) { touch(layer(), fxP1()); });
        k->scale = Scale::plain;
        k->label = "PARAM 1";
    }
    knob(351.6f, 110.5f, L_FX_P2, Scale::plain, "PARAM 2");
    /* AUXILIARY ENVELOPE and AMPLIFIER: one frame's width, the same four columns */
    const float envX[4] = {382.05f, 412.4f, 442.55f, 472.6f};
    knob(envX[0], 82.9f, L_E3_DEST, std::nullopt, "DESTINATION");
    knob(envX[1], 82.9f, L_E3_AMT, Scale::bipolar, "ENV AMOUNT");
    knob(envX[2], 82.9f, L_E3_VEL, Scale::plain, "VELOCITY");
    knob(envX[3], 82.9f, L_E3DEL, Scale::plain, "DELAY");
    {
        const int aux[4] = {L_E3ATT, L_E3DEC, L_E3SUS, L_E3REL},
                  amp[8] = {L_PAN_SPREAD, L_AENV_AMT, L_AVEL, L_ADEL, L_AATT, L_ADEC, L_ASUS, L_AREL};
        const char *adsr[4] = {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"},
                   *ampTop[4] = {"PAN SPREAD", "ENV AMOUNT", "VELOCITY", "DELAY"};
        for (int i = 0; i < 4; i++) {
            knob(envX[i], 110.5f, aux[i], Scale::plain, adsr[i]);
            knob(envX[i], 145.7f, amp[i], Scale::plain, ampTop[i]);
            knob(envX[i], 173.3f, amp[i + 4], Scale::plain, adsr[i]);
        }
    }
    /* OSCILLATORS */
    {
        auto shapeBtn = [&](float y, int p) {
            button(69.7f, y, false, "SHAPE",
                   [this, p] {
                       int l = layer();
                       proc.setValue(l, p, (proc.value(l, p) + 1) % NSHAPE);
                       touch(l, p);
                   },
                   [] { return false; })
                ->param = P(p);
            auto *ol = leds(
                80.0f, y - 7.65f, 5.1f, 4, [this, p](int i) { return proc.value(layer(), p) == i + 1 ? 1.0f : 0.0f; },
                [this, p](int i) {
                    int l = layer();
                    proc.setValue(l, p, proc.value(l, p) == i + 1 ? 0 : i + 1);
                    touch(l, p);
                });
            ol->param = P(p);
            ol->names = {"Sawtooth", "Saw+Tri", "Triangle", "Pulse"};
        };
        knob(19.6f, 145.7f, L_O1_FREQ, Scale::plain, "OSC 1 FREQ");
        knob(49.8f, 145.7f, L_O1_FINE, Scale::bipolar, "FINE TUNE");
        shapeBtn(145.7f, L_O1_SHAPE);
        knob(110.2f, 145.7f, L_O1_SHMOD, Scale::plain, "SHAPE MOD");
        knob(140.5f, 145.7f, L_SUB, Scale::plain, "SUB OCTAVE");
        knob(170.7f, 145.7f, L_NOISE, Scale::plain, "NOISE");
        auto *sy = button(34.7f, 159.5f, false, "SYNC", toggle(L_SYNC), isOn(L_SYNC));
        sy->param = P(L_SYNC);
        sy->labelAt.y = 6.7f;
        knob(19.6f, 173.3f, L_O2_FREQ, Scale::plain, "OSC 2 FREQ");
        knob(49.8f, 173.3f, L_O2_FINE, Scale::bipolar, "FINE TUNE");
        shapeBtn(173.3f, L_O2_SHAPE);
        knob(110.2f, 173.3f, L_O2_SHMOD, Scale::plain, "SHAPE MOD");
        knob(140.5f, 173.3f, L_OSC_MIX, Scale::oscMix, "OSC MIX");
        knob(170.7f, 173.3f, L_SLOP, Scale::plain, "OSC SLOP");
    }
    /* LOW-PASS FILTER */
    {
        const float xs[6] = {200.8f, 230.8f, 260.7f, 291.2f, 321.35f, 351.6f};
        const int top[6] = {L_CUTOFF, L_RESO, L_FENV_AMT, L_FVEL, L_KEYAMT, L_AUDIOMOD},
                  bot[5] = {L_FDEL, L_FATT, L_FDEC, L_FSUS, L_FREL};
        const char *topLabel[6] = {"CUTOFF", "RESONANCE", "ENV AMOUNT", "VELOCITY", "KEY AMOUNT", "AUDIO MOD"},
                   *botLabel[5] = {"DELAY", "ATTACK", "DECAY", "SUSTAIN", "RELEASE"};
        for (int i = 0; i < 6; i++)
            knob(xs[i], 145.7f, top[i], i == 2 ? Scale::bipolar : Scale::plain, topLabel[i]);
        button(xs[0], 173.3f, false, "4 POLE", toggle(L_POLE4), isOn(L_POLE4))->param = P(L_POLE4);
        for (int i = 0; i < 5; i++)
            knob(xs[i + 1], 173.3f, bot[i], Scale::plain, botLabel[i]);
    }
    /* EDIT's header (on every view): recessed toolbar strip with layer selectors, live status pill, and view tabs */
    building = ON_EDIT;
    auto key = [this](float x, float hitRight, const char *name, std::function<void()> press,
                      std::function<bool()> on) {
        auto *b = add<Btn>(Pt(x, 68.3f), false, std::move(press), std::move(on));
        b->label = name;
        b->labelAt = {5.0f, -1.25f};
        b->labelAlign = -1;
        b->extendHit(hitRight);
        return b;
    };
    key(13.0f, 33.5f, "Layer A",
        [this] {
            proc.editLayer = 0;
            proc.setProgValue(G_EDIT_B, 0);
        },
        [this] { return layer() == 0; })->param = [this] { return proc.pp(G_EDIT_B); };
    key(43.5f, 63.5f, "Layer B",
        [this] {
            proc.editLayer = 1;
            proc.setProgValue(G_EDIT_B, 1);
        },
        [this] { return layer() == 1; })->param = [this] { return proc.pp(G_EDIT_B); };
    add<EditStatus>(*this)->setComponentID("EditStatus");
    const float viewX[3] = {357.5f, 404.0f, 446.5f};
    const float viewRight[3] = {397.0f, 439.5f, 484.0f};
    const char *const viewName[3] = {"Osc / Filter / Amp", "LFO / Mod / FX", "Seq / Arp / Global"};
    for (int v = 1; v <= 3; v++)
        key(viewX[v - 1], viewRight[v - 1], viewName[v - 1], [this, v] { showView(v); },
            [this, v] { return view == v; });

    /* a cell: on/off (or one of two) a button, a long list an encoder, else a pot with a tick a value (11 at most);
     * its value in words under it */
    auto cell = [this](int p, int frame, int col, int row, const char *label) {
        const auto &f = EDIT_FRAMES[frame];
        building = 1 << f.view;
        const float cy = f.rows == 2 ? FULL_Y[row] : CELL_Y[row];
        const Pt c(frameColX(f, col), cy);
        /* its parameter: a layer's, or (p from NLAYER) one of GLOBAL_IDS */
        struct Param
        {
            std::function<juce::RangedAudioParameter *()> target;
            std::function<Entry()> entry;
            std::function<void()> touched;
            int n;
            bool bipolar, list;
        };
        const Param pm = [this, p]() -> Param {
            if (p >= NLAYER) {
                const char *id = GLOBAL_IDS[p - NLAYER];
                auto *q = proc.apvts.getParameter(id);
                return {[q] { return q; }, [this, id] { return globalEntry(id, ""); }, [this, q] { touchGlobal(q); },
                        globalEntry(id, "").hi + 1, q->getNormalisableRange().start < 0.0f, false};
            }
            const int n = LAYER[p].hi - LAYER[p].lo + 1;
            return {[this, p] { return proc.lp(layer(), p); },
                    [this, p] {
                        const int l = layer();
                        return Entry{LAYER[p].name, [this, l, p] { return proc.value(l, p); },
                                     [this, l, p](int v) { proc.setValue(l, p, v); }, LAYER[p].lo, LAYER[p].hi,
                                     [this, l, p](int v) { return valueText(l, p, v); }};
                    },
                    [this, p] { touch(layer(), p); }, n, LAYER[p].kind == K_SIGNED,
                    (LAYER[p].kind == K_CHOICE && n > 8) || p == L_UNI_MODE || p == L_UNI_DETUNE || p == L_BPM};
        }();
        if (pm.n == 2) {
            auto *b = add<Btn>(
                c, false,
                [entry = pm.entry, touched = pm.touched] {
                    const auto e = entry();
                    e.set(e.get() == e.lo ? e.hi : e.lo);
                    touched();
                },
                [entry = pm.entry] {
                    const auto e = entry();
                    return e.get() != e.lo;
                });
            b->label = label;
            if (p == L_FX_CLK)
                b->tipLabel = "EFFECT CLK SYNC";
            b->labelAt.y = CELL_LABEL;
            b->param = pm.target;
            auto *ro = add<Readout>(*this, c, pm.entry, p);
            ro->param = pm.target;
            ro->onTouch = pm.touched;
            return;
        }
        auto *k = add<Knob>(c, pm.target, [touched = pm.touched](juce::RangedAudioParameter *) { touched(); },
                            CELL_KNOB);
        k->label = label;
        k->labelDrop = CELL_LABEL;
        if (!pm.list)
            k->scale = pm.bipolar ? Scale::bipolar : Scale::plain;
        if (p == L_OSC_MIX)
            k->scale = Scale::oscMix;
        k->ticks = juce::jmin(pm.n, 11);
        const bool isNumeric = !pm.list && (p >= NLAYER ? pm.n > 8 : LAYER[p].kind != K_CHOICE);
        auto *ro = add<Readout>(*this, c, pm.entry, p, isNumeric, pm.bipolar);
        ro->param = pm.target;
        ro->onTouch = pm.touched;
    };
    for (const auto &c : CELLS)
        cell(c.p, c.frame, c.col, c.row, c.label);
    const char *const lfoLabel[LFO_N] = {"FREQUENCY", "SHAPE", "AMOUNT", "DESTINATION", "CLK SYNC", "KEY SYNC"};
    for (int k = 0; k < 4 * LFO_N; k++)   /* (an LFO a row) */
        cell(L_LFO1 + k, F_LFO, k % LFO_N, k / LFO_N, lfoLabel[k % LFO_N]);
    const char *const modLabel[MOD_N] = {"SOURCE", "DESTINATION", "AMOUNT"};
    for (int k = 0; k < 8 * MOD_N; k++)   /* (two slots a row) */
        cell(L_MOD1 + k, F_MOD, k % (2 * MOD_N), k / (2 * MOD_N), modLabel[k % MOD_N]);
    const char *const source[5] = {"MOD WHEEL", "PRESSURE", "BREATH", "VELOCITY", "FOOT"};
    for (int k = 0; k < 10; k++)   /* (an amount over a destination each) */
        cell(L_MW_AMT + k, F_CTRL, k / 2, k % 2, k % 2 ? "DESTINATION" : source[k / 2]);

    /* the sequencers: the gated grid, the poly sequence with the Rev2's record keys (they act while RECORD is on) */
    building = 1 << 3;
    add<StepGrid>(*this, GATED_GLASS);
    add<PolyRoll>(*this, POLY_GLASS);
    const auto &pf = EDIT_FRAMES[F_POLY];
    auto rec = [&](int col, int row, const char *name, std::function<void()> press, std::function<bool()> on) {
        const Pt c(pf.x + ((float)col + 0.5f) * pf.pitch, CELL_Y[row]);
        auto *b = add<Btn>(c, false, std::move(press), std::move(on));
        b->label = name;
        b->labelAt.y = CELL_LABEL;
        return b;
    };
    rec(0, 2, "RECORD",
        [this] {
            proc.command(ReevesProcessor::C_RECORD, layer(), 0, 0, proc.recording[layer()].load() ? 0 : 1);
            openPage(P_POLYREC);
        },
        [this] { return proc.recording[layer()].load() || proc.recHold.load(); })
        ->onRelease = [this] { proc.command(ReevesProcessor::C_RECORD_UP); };
    rec(1, 2, "BACK", [this] { proc.command(ReevesProcessor::C_BACK, layer()); }, [] { return false; });
    rec(0, 3, "REST", [this] { proc.command(ReevesProcessor::C_REST, layer()); }, [] { return false; });
    rec(1, 3, "TIE", [this] { proc.command(ReevesProcessor::C_TIE, layer()); }, [] { return false; });
}

/* ------------------------------------------------------------------------------ painting --- */
namespace
{
struct Frame
{
    juce::Rectangle<float> r;   /* (its lines' centres) */
    const char *title;
};
const Frame FRAMES[] = {{{6.6f, 67.8f, 99.7f, 57.7f}, "LOW FREQUENCY OSCILLATORS"},
                        {{111.4f, 67.8f, 54.5f, 57.7f}, "CLOCK"},
                        {{170.9f, 67.8f, 25.1f, 57.7f}, "ARP"},
                        {{201.1f, 67.8f, 79.6f, 57.7f}, "SEQUENCER"},
                        {{285.6f, 67.8f, 78.2f, 57.7f}, "EFFECT"},
                        {{369.4f, 67.8f, 115.7f, 57.7f}, "AUXILIARY ENVELOPE"},
                        {{6.6f, 130.7f, 176.7f, 57.8f}, "OSCILLATORS"},
                        {{188.3f, 130.7f, 175.5f, 57.8f}, "LOW-PASS FILTER"},
                        {{369.4f, 130.7f, 115.7f, 57.8f}, "AMPLIFIER"}};

/* the print that is no control's label: the jacks' names along the rear edge (two lines at the left), the LFOs'
 * numbers, the small marks over MISC PARAMS and the sequencer's MODE and DESTINATION, "Poly Seq Only" by PLAY */
struct Print
{
    const char *text;
    Role role;
    float x, top;
};
const Print PRINT[] = {
    {"Phones", Role::jack, 35.8f, 2.0f},         {"Left", Role::jack, 53.5f, 2.0f},
    {"Right", Role::jack, 71.2f, 2.0f},          {"MAIN/A OUTPUT", Role::jack, 62.4f, 6.06f},
    {"Left", Role::jack, 88.9f, 2.0f},           {"Right", Role::jack, 106.7f, 2.0f},
    {"B OUTPUT", Role::jack, 97.8f, 6.06f},      {"Pedal/CV", Role::jack, 230.5f, 2.55f},
    {"Sustain", Role::jack, 247.9f, 2.55f},      {"Sequencer", Role::jack, 265.6f, 2.55f},
    {"MIDI Thru", Role::jack, 285.6f, 2.55f},    {"MIDI Out", Role::jack, 305.9f, 2.55f},
    {"MIDI In", Role::jack, 326.0f, 2.55f},      {"USB", Role::jack, 345.2f, 2.55f},
    {"AC In", Role::jack, 436.8f, 2.55f},        {"On/Off", Role::jack, 468.2f, 2.55f},
    {"1", Role::numeral, 10.8f, 74.38f},         {"2", Role::numeral, 10.8f, 88.38f},
    {"3", Role::numeral, 10.8f, 102.38f},        {"4", Role::numeral, 10.8f, 116.38f},
    {"show", Role::small, 183.5f, 14.4f},        {"rest", Role::small, 246.1f, 75.03f},
    {"tie", Role::small, 246.1f, 102.63f},       {"Poly Seq", Role::small, 209.6f, 107.16f},
    {"Only", Role::small, 209.6f, 111.22f}};
constexpr float TOP_STRIP = 62.0f;   /* (the pages differ under it) */

/* a window of black glass recessed in a panel cutout: chamfered metal lip on large displays, pocket shadow, sheen */
void drawGlass(juce::Graphics &g, juce::Rectangle<float> r)
{
    using namespace juce;
    const bool large = r.getHeight() > 12.0f;
    const auto outer = snapped(g, r.expanded(large ? 0.85f : 0.35f));
    const auto glass = snapped(g, r);
    if (large) {
        g.setColour(Colours::black.withAlpha(0.35f));
        g.fillRoundedRectangle(outer.translated(0.25f, 0.35f).expanded(0.3f), 1.2f);
        g.setColour(col::gap.brighter(0.06f));
        g.fillRoundedRectangle(outer, 0.9f);
        g.setColour(Colours::white.withAlpha(0.14f));
        g.fillRect(outer.withTop(outer.getBottom() - 0.22f).reduced(0.5f, 0.0f));
        g.fillRect(outer.withLeft(outer.getRight() - 0.22f).reduced(0.0f, 0.5f));
        g.setColour(col::gap);
        g.fillRect(glass.expanded(0.25f));
    } else {
        g.setColour(col::gap);
        g.fillRoundedRectangle(outer, 0.45f);
        g.setColour(Colours::white.withAlpha(0.11f));
        g.fillRect(outer.withTop(outer.getBottom() - 0.18f).reduced(0.2f, 0.0f));
        g.fillRect(outer.withLeft(outer.getRight() - 0.18f).reduced(0.0f, 0.2f));
    }
    g.setColour(col::glass);
    g.fillRect(glass);
    g.setGradientFill(ColourGradient(Colours::black.withAlpha(large ? 0.55f : 0.40f), glass.getX(), glass.getY(),
                                     Colours::black.withAlpha(0.0f), glass.getX(),
                                     glass.getY() + (large ? 1.3f : 0.7f), false));
    g.fillRect(glass.withHeight(juce::jmin(large ? 1.3f : 0.7f, glass.getHeight())));
    g.setGradientFill(ColourGradient(Colours::black.withAlpha(large ? 0.42f : 0.32f), glass.getX(), glass.getY(),
                                     Colours::black.withAlpha(0.0f), glass.getX() + (large ? 1.1f : 0.6f),
                                     glass.getY(), false));
    g.fillRect(glass.withWidth(juce::jmin(large ? 1.1f : 0.6f, glass.getWidth())));
    ColourGradient sheen(Colours::white.withAlpha(large ? 0.085f : 0.06f), glass.getX(), glass.getY(),
                         Colours::white.withAlpha(0.0f), glass.getRight(), glass.getBottom(), false);
    sheen.addColour(0.24, Colours::white.withAlpha(large ? 0.045f : 0.03f));
    sheen.addColour(0.50, Colours::white.withAlpha(0.0f));
    g.setGradientFill(sheen);
    g.fillRect(glass);
}
} // namespace

void Panel::paintBackground(juce::Graphics &g)
{
    using namespace juce;
    g.addTransform(AffineTransform::translation(-X0, -Y0).scaled(MM));
    drawFace(g);
    drawKeyboardDeck(g, PITCH_SLOT, MOD_SLOT, KB_WELL);
    /* the print: the name where the logo sits, FRONT's frames, MODULATION between its rules (its capitals centred on
     * them), FRONT's box round Poly with its arrow down to PLAY and PLAY's box; EDIT's frames */
    drawPrint(g, "OpenAM-R2", Role::wordmark, {427.5f, 24.8f}, 0);
    for (auto &f : FRAMES)
        if (view == 0)
            drawFrame(g, f.r, f.title);
    for (auto &p : PRINT)
        if (view == 0 || p.top < TOP_STRIP)
            drawPrint(g, p.text, p.role, {p.x, p.top});
    {
        const auto gap = titleGap({35.0f, 14.5f, 40.0f, 0.0f}, "MODULATION");
        drawRule(g, {35.0f, 14.5f}, {gap.getStart(), 14.5f}, 0.9f);
        drawRule(g, {gap.getEnd(), 14.5f}, {75.0f, 14.5f}, 0.9f);
        drawPrint(g, "MODULATION", Role::title, {55.0f, 13.0f});
    }
    {
        const auto gap = titleGap({80.5f, 14.5f, 58.0f, 0.0f}, "UNISON");
        drawRule(g, {80.5f, 14.5f}, {gap.getStart(), 14.5f}, 0.9f);
        drawRule(g, {gap.getEnd(), 14.5f}, {138.5f, 14.5f}, 0.9f);
        drawPrint(g, "UNISON", Role::title, {109.5f, 13.0f});
    }
    if (view > 0) {
        const auto tray = snapped(g, {6.6f, 62.6f, 478.5f, 11.4f});
        g.setColour(Colours::black.withAlpha(0.24f));
        g.fillRoundedRectangle(tray, 1.4f);
        g.setColour(Colours::black.withAlpha(0.32f));
        g.fillRect(tray.withHeight(0.35f).reduced(1.0f, 0.0f));
        g.setColour(Colours::white.withAlpha(0.09f));
        g.fillRect(tray.withTop(tray.getBottom() - 0.25f).reduced(1.0f, 0.0f));
        g.setColour(col::ink.withAlpha(0.14f));
        g.fillRect(snapped(g, {76.0f, tray.getY() + 2.2f, 0.25f, tray.getHeight() - 4.4f}));
    }
    if (view == 0) {
        drawBox(g, {216.7f, 82.9f, 14.8f, 5.5f}, 1.0f, 0.6f);
        drawBox(g, {218.4f, 118.1f, 11.0f, 5.2f}, 1.0f, 0.6f);
        const float x = drawRule(g, {224.0f, 88.4f}, {224.0f, 103.8f}, 0.6f).getCentreX();
        Path head;
        head.addTriangle(x - 0.75f, 103.8f, x + 0.75f, 103.8f, x, 105.9f);
        g.fillPath(head);
    }
    /* EDIT's art: the view's frames, the numbers of its rows (the oscillators, the LFOs, the mod slots, the tracks) */
    for (const auto &f : EDIT_FRAMES) {
        if (f.view != view)
            continue;
        const float top = f.rows == 1 ? EB_TOP : EA_TOP;
        const float bottom = f.rows == 0 ? EA_BOTTOM : EB_BOTTOM;
        drawFrame(g, {f.x, top, f.w, bottom - top}, f.title);
    }
    /* row channel badges and MODULATION column divider */
    auto rowBadge = [&](const juce::String &num, float bx, float cy) {
        const auto pill = snapped(g, juce::Rectangle<float>(4.4f, 4.4f).withCentre({bx, cy}));
        g.setColour(Colours::black.withAlpha(0.28f));
        g.fillRoundedRectangle(pill, 0.7f);
        g.setColour(col::ink.withAlpha(0.14f));
        g.drawRoundedRectangle(pill, 0.7f, 0.22f);
        drawPrint(g, num, Role::numeral, {bx, cy - 1.325f});
    };
    const auto &osc = EDIT_FRAMES[F_OSC], &lfo = EDIT_FRAMES[F_LFO], &mod = EDIT_FRAMES[F_MOD];
    if (view == 2) {
        const float midMod = mod.x + 0.5f * mod.w;
        g.setColour(col::ink.withAlpha(0.16f));
        g.fillRect(snapped(g, {midMod - 0.12f, EA_TOP + 5.2f, 0.24f, EB_BOTTOM - EA_TOP - 8.4f}));
    }
    for (int r = 0; r < 4; r++) {
        if (view == 1 && r < 2)
            rowBadge(juce::String(r + 1), osc.x + 5.8f, CELL_Y[r]);
        if (view == 2) {
            rowBadge(juce::String(r + 1), frameColX(lfo, 0) - 9.7f, FULL_Y[r]);
            rowBadge(juce::String(2 * r + 1), frameColX(mod, 0) - 9.2f, FULL_Y[r]);
            rowBadge(juce::String(2 * r + 2), frameColX(mod, 3) - 9.6f, FULL_Y[r]);
        }
        if (view == 3)
            rowBadge(juce::String(r + 1), 11.8f,
                     GATED_GLASS.getY() + GATED_GLASS.getHeight() * ((float)r + 0.5f) / 4.0f);
    }
    /* the display's window: recessed black glass with top-left lip shadow and diagonal sheen */
    drawGlass(g, GLASS);
    /* the page's controls: the labels and scales, the buttons, the LEDs unlit with their names, the readouts' and the
     * grids' glass (with a faint line every four steps and between the tracks, every eight poly steps) */
    for (auto *c : getChildren()) {
        if (!c->isVisible())
            continue;
        if (auto *k = dynamic_cast<Knob *>(c)) {
            drawPrint(g, k->label, Role::label, k->c.translated(0.0f, k->labelDrop));
            if (k->scale)
                drawScale(g, k->c, *k->scale, k->size, k->ticks);
        }
        if (auto *b = dynamic_cast<Btn *>(c)) {
            const auto role = b->label == b->label.toUpperCase() ? Role::label : Role::mixed;
            if (b->label.isNotEmpty())
                drawPrint(g, b->label, role, b->c + b->labelAt, b->labelAlign);
            drawButton(g, b->c, b->wide);
        }
        if (auto *l = dynamic_cast<Leds *>(c))
            for (size_t i = 0; i < l->at.size(); i++) {
                drawLed(g, l->at[i], 0.0f);
                if (i < l->names.size())   /* (3.15 mm to its right, its capitals centred on it) */
                    drawPrint(g, l->names[i], Role::led, l->at[i].translated(3.15f, -0.5f * roleCap(Role::led)), -1);
            }
        if (auto *r = dynamic_cast<Readout *>(c))
            drawGlass(g, r->window);
        if (auto *sg = dynamic_cast<StepGrid *>(c)) {
            drawGlass(g, sg->glass);
            /* step ruler (1..16) above gated glass + alternating 4-step beat shading */
            for (int i = 0; i < GSEQ_STEPS; i++) {
                const float x = sg->glass.getX() + sg->stepW * (float)i;
                if ((i / 4) % 2 == 1) {
                    g.setColour(col::oled.withAlpha(0.03f));
                    g.fillRect(juce::Rectangle<float>(x, sg->glass.getY(), sg->stepW, sg->glass.getHeight()));
                }
                const auto numCol = i % 4 == 0 ? col::ink.withAlpha(0.88f) : col::ink.withAlpha(0.48f);
                line(g, juce::String(i + 1), Face::bold, 2.0f, {x + 0.5f * sg->stepW, sg->glass.getY() - 3.3f}, 0,
                     numCol, sg->stepW);
            }
            for (int i = 1; i < GSEQ_STEPS; i++) {
                const float x = sg->glass.getX() + sg->stepW * (float)i;
                g.setColour(col::oled.withAlpha(i % 4 == 0 ? 0.18f : 0.05f));
                g.fillRect(snapped(g, {x - 0.08f, sg->glass.getY(), 0.16f, sg->glass.getHeight()}));
            }
            g.setColour(col::oled.withAlpha(0.16f));
            for (int t = 1; t < GSEQ_TRACKS; t++) {
                const float y = sg->glass.getY() + sg->trackH * (float)t;
                g.fillRect(snapped(g, {sg->glass.getX(), y - 0.1f, sg->glass.getWidth(), 0.2f}));
            }
        }
        if (auto *pr = dynamic_cast<PolyRoll *>(c)) {
            drawGlass(g, pr->glass);
            const float stepW = pr->glass.getWidth() / (float)PSEQ_STEPS;
            for (int i = 0; i < PSEQ_STEPS; i += 4) {
                const float x = pr->glass.getX() + stepW * (float)i;
                const auto numCol = i % 8 == 0 ? col::ink.withAlpha(0.85f) : col::ink.withAlpha(0.45f);
                line(g, juce::String(i + 1), Face::bold, 1.9f, {i == 0 ? x + 0.4f : x, pr->glass.getY() - 3.2f},
                     i == 0 ? -1 : 0, numCol, stepW * 3.5f);
            }
        }
    }
    /* the knobs last: their shadows fall on the face and its print */
    for (auto *c : getChildren())
        if (auto *k = dynamic_cast<Knob *>(c); k != nullptr && k->isVisible())
            rvart::knobBody(g, k->c, k->size);
}

void Panel::paint(juce::Graphics &g)
{
    float sc = g.getInternalContext().getPhysicalPixelScaleFactor();
    /* (under the section zoom: the whole panel at the size without the zoom, the shown section sharp on top) */
    float full = sharp.full(sc);
    auto &image = background[view];
    float &made = backgroundScale[view];
    const bool remake = sharp.remake(image, made, full);
    /* (a resize drag stretches the last picture until the mouse button is up) */
    pictureHeld = remake && image.isValid() && isShowing()
                  && juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown();
    if (remake && !pictureHeld) {
        made = full;
        image = juce::Image(juce::Image::RGB, juce::jmax(1, (int)std::ceil(W * full)),
                            juce::jmax(1, (int)std::ceil(H * full)), true);
        juce::Graphics bg(image);
        bg.addTransform(juce::AffineTransform::scale(full));
        paintBackground(bg);
    }
    /* (one picture pixel to one screen pixel, except while held) */
    g.drawImageTransformed(image, juce::AffineTransform::scale(1.0f / made));
    if (!pictureHeld)
        sharp.draw(g, sc, made, [this](juce::Graphics &zg, float) { paintBackground(zg); });
}

void Panel::timerCallback()
{
    if (pictureHeld && !juce::ModifierKeys::getCurrentModifiersRealtime().isAnyMouseButtonDown())
        repaint();
    for (auto *l : live)
        if (dynamic_cast<juce::Component *>(l)->isVisible())   /* (the other pages' parts wait) */
            l->poll();
}

void Panel::showView(int v)
{
    view = v;
    if (v > 0)
        editView = v;
    for (size_t i = 0; i < parts.size(); i++) {
        const auto id = parts[i]->getComponentID();
        const bool kbPart = id == "wheel:pitch" || id == "wheel:mod" || id == "keyboard:rev2";
        parts[i]->setVisible(((partViews[i] >> v) & 1) != 0 && (!kbPart || keyboardDeckVisible_));
    }
    timerCallback();
    if (viewChanged)
        viewChanged();
    repaint();
}

void Panel::setKeyboardDeckVisible(bool visible)
{
    if (!visible)
        cancelPerformanceDrag();
    keyboardDeckVisible_ = visible;
    for (const char *id : {"wheel:pitch", "wheel:mod", "keyboard:rev2"})
        if (auto *c = findChildWithID(id))
            c->setVisible(visible);
}

void Panel::cancelPerformanceDrag()
{
    for (const char *id : {"wheel:pitch", "wheel:mod"})
        if (auto *w = dynamic_cast<Rev2Wheel *>(findChildWithID(id)))
            w->cancelDrag();
    if (auto *kb = dynamic_cast<Rev2Keyboard *>(findChildWithID("keyboard:rev2")))
        kb->cancelDrag();
}

/* ============================================================================== the editor === */
ReevesEditor::ReevesEditor(ReevesProcessor &p)
    : AudioProcessorEditor(&p),
      proc(p),
      panel(p),
      toolbar(
          suite::SuiteToolbar::Callbacks{
              [this] { toggleBrowser(); },
              [this] { panel.stepProgram(-1); },
              [this] { panel.stepProgram(1); },
              [this] { proc.performUndo(); },
              [this] { proc.performRedo(); },
              [this](int slot) { proc.selectAbSlot(slot); },
              [this] { proc.copyAbToOther(); },
              [this] {
                  releaseAllQwertyNotes();
                  panel.cancelPerformanceDrag();
                  proc.command(ReevesProcessor::C_PANIC);
                  proc.clearClipIndicator();
              },
              [this](float db) { proc.setMasterVolumeDb(db); },
              [this](int mode) { proc.setLimiterMode(static_cast<suite::SafetyLimiter::Mode>(mode)); },
              [this](bool locked) { proc.setLockMasterSection(locked); },
              [this] { proc.togglePostFxBypass(); },
              [this](float scale) { applyZoomScale(scale); },
              [this] { applyKeyboardVisible(!proc.extendedSettings.keyboardVisible); },
              [this] { toggleSettings(); },
              [this] { return proc.writeCapturedWavTemp(); },
              [this] { return proc.writeSequenceMidiTemp(); }
          },
          true, true, true)
{
    setTitle("OpenAM-R2 Synthesizer");
    setDescription("OpenAM-R2 Prophet Rev2 dual-layer analog synthesizer");
    panel.setTitle("Front Panel");
    panel.setDescription("Prophet Rev2 front panel controls");

    addAndMakeVisible(panel);
    panel.setBounds(0, 0, ReevesPanel::W, ReevesPanel::H);
    addAndMakeVisible(toolbar);
    addAndMakeVisible(hoverBar);
    hoverBar.clearInfo();

    setWantsKeyboardFocus(proc.extendedSettings.qwertyCaptureEnabled);

    /* the section zoom's sections: the page's frames, each with its title (a click there zooms) */
    panel.viewChanged = [this] {
        std::vector<Frame> frames;
        if (panel.view == 0)
            frames.assign(std::begin(FRAMES), std::end(FRAMES));
        for (const auto &f : EDIT_FRAMES) {
            if (f.view != panel.view)
                continue;
            const float top = f.rows == 1 ? EB_TOP : EA_TOP;
            const float bottom = f.rows == 0 ? EA_BOTTOM : EB_BOTTOM;
            frames.push_back({{f.x, top, f.w, bottom - top}, f.title});
        }
        std::vector<szoom::Section> sections;
        for (const auto &f : frames) {
            const auto gap = titleGap(f.r, f.title);
            const juce::Rectangle<float> tab(gap.getStart(), f.r.getY() - 2.5f, gap.getLength() + 4.5f, 5.0f);
            sections.push_back({toPanel(f.r.expanded(0.45f)), toPanel(tab)});
        }
        zoom.setSections(sections);
    };
    panel.viewChanged();

    currentPanelH = proc.extendedSettings.keyboardVisible ? ReevesPanel::H : ReevesPanel::H_NO_KB;
    panel.setKeyboardDeckVisible(proc.extendedSettings.keyboardVisible);
    panel.setSize(ReevesPanel::W, currentPanelH);
    zoom.setPanelSize((float)ReevesPanel::W, (float)currentPanelH);
    applyTheme(proc.extendedSettings.theme);

    const double W = ReevesPanel::W;
    const double H = (double)currentPanelH;
    const int chromeH = kToolbarH + (proc.extendedSettings.hoverBarEnabled ? kHoverBarH : 0);

    auto area = juce::Rectangle<int>(0, 0, 1920, 1080);
    if (auto *d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        area = d->userArea;
    double fit = juce::jmin((area.getWidth() - 40) / W, (area.getHeight() - 90 - chromeH) / H);
    fit = juce::jlimit(0.4, 2.0, fit);

    const double keptScale = (double)proc.uiScale.load();
    const bool keptSet = proc.uiScaleSet;
    setResizable(true, true);
    setLookAndFeel(&panel.getLookAndFeel());
    setResizeLimits((int)(W * 0.4), (int)(H * 0.4) + chromeH,
                    (int)(W * 2.0), (int)(H * 2.0) + chromeH);
    double s = keptScale;
    if (!keptSet)
        s = winsize::last("OpenAM-R2", 0.75);
    s = juce::jlimit(0.4, fit, s);
    sized = true;
    setSize((int)std::lround(W * s), (int)std::lround(H * s) + chromeH);
    swtd::fitToScreen(*this);

    auto tipSectionForTitle = [](const char *title) -> juce::String {
        const juce::String t(title);
        if (t == "LOW FREQUENCY OSCILLATORS")
            return "LFO";
        if (t == "AUXILIARY ENVELOPE")
            return "AUX ENVELOPE";
        if (t == "LOW-PASS FILTER")
            return "LOW PASS";
        if (t == "SEQUENCER" || t == "GATED SEQUENCER" || t == "POLY SEQUENCER")
            return "SEQ";
        return t;
    };
    auto sectionAt = [this, tipSectionForTitle](juce::Point<float> mm) -> juce::String {
        if (mm.y < TOP_STRIP)
            return "TOP";
        if (panel.view == 0) {
            for (const auto &f : FRAMES)
                if (f.r.contains(mm))
                    return tipSectionForTitle(f.title);
            return {};
        }
        for (const auto &f : EDIT_FRAMES) {
            if (f.view != panel.view)
                continue;
            const float top = f.rows == 1 ? EB_TOP : EA_TOP;
            const float bot = f.rows == 0 ? EA_BOTTOM : EB_BOTTOM;
            if (juce::Rectangle<float>(f.x, top, f.w, bot - top).contains(mm))
                return tipSectionForTitle(f.title);
        }
        return {};
    };
    tips.setFinder([sectionAt](juce::Component &c, juce::Point<int> pt) -> swtd::Found {
        if (auto *knob = dynamic_cast<Knob *>(&c)) {
            auto f = knob->tip();
            if (f.section.isEmpty())
                f.section = sectionAt(knob->c);
            return f;
        }
        if (auto *btn = dynamic_cast<Btn *>(&c)) {
            auto f = btn->tip();
            if (f.section.isEmpty())
                f.section = sectionAt(btn->c);
            return f;
        }
        if (auto *led = dynamic_cast<Leds *>(&c)) {
            auto f = led->tip(pt);
            if (f.section.isEmpty() && !led->at.empty())
                f.section = sectionAt(led->at.front());
            return f;
        }
        if (auto *ro = dynamic_cast<Readout *>(&c))
            return ro->tip();
        if (auto *oled = dynamic_cast<Oled *>(&c))
            return oled->tip();
        if (auto *grid = dynamic_cast<StepGrid *>(&c))
            return grid->tip();
        if (auto *roll = dynamic_cast<PolyRoll *>(&c))
            return roll->tip();
        if (auto *st = dynamic_cast<EditStatus *>(&c))
            return st->tip();
        if (auto *wh = dynamic_cast<Rev2Wheel *>(&c))
            return wh->tip();
        if (auto *kb = dynamic_cast<Rev2Keyboard *>(&c))
            return kb->tip();
        return {};
    });
    syncTooltipsEnabled();

    toolbar.setZoomPercent((int)std::lround(s * 100.0));
    timerCallback();
    startTimerHz(20);
}

ReevesEditor::~ReevesEditor()
{
    stopTimer();
    releaseAllQwertyNotes();
    fileChooser.reset();
    browserOverlay.reset();
    settingsOverlay.reset();
    setLookAndFeel(nullptr);
}

void ReevesEditor::syncTooltipsEnabled()
{
    tips.setEnabledState(proc.extendedSettings.tooltipsEnabled && swtd::HelpSettings::tips());
}

void ReevesEditor::applyTheme(suite::UiTheme theme)
{
    const auto pal = suite::ToolbarTheme::forTheme(theme, rvui::col::litBody);
    toolbar.setTheme(pal);
    hoverBar.setTheme(pal);
    if (browserOverlay != nullptr)
        browserOverlay->setTheme(pal);
    if (settingsOverlay != nullptr)
        settingsOverlay->setTheme(pal);
}

void ReevesEditor::applyZoomScale(float scale)
{
    auto area = juce::Rectangle<int>(0, 0, 1920, 1080);
    if (auto *d = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay())
        area = d->userArea;
    const int chromeH = kToolbarH + (proc.extendedSettings.hoverBarEnabled ? kHoverBarH : 0);
    const float fit = (float)juce::jmin((area.getWidth() - 40) / (double)ReevesPanel::W,
                                        (area.getHeight() - 90 - chromeH) / (double)currentPanelH);
    const float target = scale <= 0.0f ? juce::jlimit(0.4f, 2.0f, fit) : juce::jlimit(0.4f, 2.0f, scale);
    setSize((int)std::lround((double)ReevesPanel::W * target),
            (int)std::lround((double)currentPanelH * target) + chromeH);
    toolbar.setZoomPercent((int)std::lround(target * 100.0f));
}

void ReevesEditor::applyKeyboardVisible(bool visible)
{
    if (proc.extendedSettings.keyboardVisible == visible)
        return;
    proc.extendedSettings.keyboardVisible = visible;
    panel.setKeyboardDeckVisible(visible);
    currentPanelH = visible ? ReevesPanel::H : ReevesPanel::H_NO_KB;
    panel.setSize(ReevesPanel::W, currentPanelH);
    zoom.setPanelSize((float)ReevesPanel::W, (float)currentPanelH);
    const int chromeH = kToolbarH + (proc.extendedSettings.hoverBarEnabled ? kHoverBarH : 0);
    const float s = (float)getWidth() / (float)ReevesPanel::W;
    setResizeLimits((int)(ReevesPanel::W * 0.4), (int)(currentPanelH * 0.4) + chromeH,
                    (int)(ReevesPanel::W * 2.0), (int)(currentPanelH * 2.0) + chromeH);
    setSize(getWidth(), (int)std::lround((double)currentPanelH * s) + chromeH);
    proc.markSessionStateDirty();
}

void ReevesEditor::toggleBrowser()
{
    releaseAllQwertyNotes();
    if (settingsOverlay != nullptr)
        settingsOverlay->setVisible(false);
    if (browserOverlay == nullptr) {
        suite::PatchBrowserComponent::Callbacks cb;
        cb.onLoadPatch = [this](const suite::PatchRecord &r) { proc.loadPatchRecord(r); };
        cb.onAutoAudition = [this] { proc.triggerAuditionChord(); };
        cb.onStopAudition = [this] { proc.stopAuditionChord(); };
        cb.onSavePatch = [this](const juce::String &name, const juce::String &) {
            proc.writeProgram(name.isEmpty() ? proc.programName() : name, 0);
            if (browserOverlay)
                browserOverlay->reload();
        };
        cb.onSavePatchAs = [this](const juce::String &name, const juce::String &) {
            proc.writeProgram(name.isEmpty() ? proc.programName() : name, 0);
            if (browserOverlay)
                browserOverlay->reload();
        };
        cb.onRevertPatch = [this] { proc.revertCurrentPatch(); };
        cb.onInitPatch = [this] { proc.loadBasicProgram(); };
        cb.onMutatePatch = [this](float amt) { proc.randomizeUnlocked(amt); };
        cb.onCopyPatch = [this] { proc.copyPatchToClipboard(); };
        cb.onPastePatch = [this] { proc.pastePatchFromClipboard(); };
        cb.onImportFiles = [this] {
            fileChooser = std::make_unique<juce::FileChooser>("Import Programs (.oamr2, .syx, .mid, .zip)",
                                                              ReevesProcessor::programFolder(), "*.oamr2;*.syx;*.mid;*.zip");
            fileChooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                                         | juce::FileBrowserComponent::canSelectMultipleItems,
                                     [safe = juce::Component::SafePointer<ReevesEditor>(this)](const juce::FileChooser &fc) {
                                         if (safe == nullptr)
                                             return;
                                         const auto res = fc.getResults();
                                         if (res.isEmpty())
                                             return;
                                         pfio::importFiles(res, ReevesProcessor::programFolder(),
                                                           ReevesProcessor::IMPORT_EXT, true);
                                         safe->proc.rescanUser();
                                         if (safe->browserOverlay)
                                             safe->browserOverlay->reload();
                                     });
        };
        cb.onExportSyx = [this] {
            fileChooser = std::make_unique<juce::FileChooser>("Export Current Program (.syx)",
                                                              ReevesProcessor::programFolder().getChildFile(
                                                                  juce::File::createLegalFileName(proc.programName()) + ".syx"),
                                                              "*.syx");
            fileChooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                     [safe = juce::Component::SafePointer<ReevesEditor>(this)](const juce::FileChooser &fc) {
                                         if (safe == nullptr)
                                             return;
                                         const auto f = fc.getResult();
                                         if (f != juce::File())
                                             safe->proc.exportCurrentProgramSyx(f);
                                     });
        };
        cb.onExportZip = [this] {
            fileChooser = std::make_unique<juce::FileChooser>("Export Patch Pack (.zip)",
                                                              ReevesProcessor::programFolder().getSiblingFile("OpenAM-R2-Pack.zip"),
                                                              "*.zip");
            fileChooser->launchAsync(juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::warnAboutOverwriting,
                                     [safe = juce::Component::SafePointer<ReevesEditor>(this)](const juce::FileChooser &fc) {
                                         if (safe == nullptr)
                                             return;
                                         const auto f = fc.getResult();
                                         if (f != juce::File())
                                             safe->proc.exportAllUserProgramsZip(f);
                                     });
        };
        cb.onCreateUserBank = [this](const juce::String &name) {
            proc.createUserBankFolder(name);
            if (browserOverlay) browserOverlay->reload();
        };
        cb.onRenameUserBank = [this](const juce::String &id, const juce::String &name) {
            proc.renameUserBankFolder(id, name);
            if (browserOverlay) browserOverlay->reload();
        };
        cb.onDuplicateUserBank = [this](const juce::String &id) {
            proc.duplicateUserBankFolder(id);
            if (browserOverlay) browserOverlay->reload();
        };
        cb.onDeleteUserBank = [this](const juce::String &id) {
            proc.deleteUserBankFolder(id);
            if (browserOverlay) browserOverlay->reload();
        };
        cb.onRescan = [this] { proc.rescanUser(); };
        browserOverlay = std::make_unique<suite::PatchBrowserComponent>(proc.patchBank, std::move(cb));
        addChildComponent(*browserOverlay);
        applyTheme(proc.extendedSettings.theme);
    }
    const bool show = !browserOverlay->isVisible();
    if (show) {
        proc.refreshPatchBankIndex();
        browserOverlay->reload();
        browserOverlay->setBounds(getLocalBounds().withTrimmedTop(kToolbarH).reduced(24, 16));
        browserOverlay->setVisible(true);
        browserOverlay->toFront(true);
    } else {
        browserOverlay->setVisible(false);
    }
}

void ReevesEditor::toggleSettings()
{
    releaseAllQwertyNotes();
    if (browserOverlay != nullptr)
        browserOverlay->setVisible(false);
    const bool show = settingsOverlay == nullptr || !settingsOverlay->isVisible();
    if (show) {
        suite::HardwareRomInfo hw;
        hw.isHardwareEmulator = false;
        suite::ExtendedSettingsDialog::Callbacks cb;
        cb.onSettingsChanged = [this](const suite::ExtendedSettings &s) {
            const bool prevKb = proc.extendedSettings.keyboardVisible;
            const bool prevHover = proc.extendedSettings.hoverBarEnabled;
            if (!s.qwertyCaptureEnabled)
                releaseAllQwertyNotes();
            proc.applyExtendedSettings(s);
            swtd::HelpSettings::setTips(s.tooltipsEnabled);
            syncTooltipsEnabled();
            applyTheme(s.theme);
            setWantsKeyboardFocus(s.qwertyCaptureEnabled);
            if (prevKb != s.keyboardVisible) {
                proc.extendedSettings.keyboardVisible = prevKb;
                applyKeyboardVisible(s.keyboardVisible);
                return;
            }
            if (prevHover != s.hoverBarEnabled)
                resized();
        };
        cb.onSaveDefaults = [this] { proc.extendedSettings.saveDefaults("OpenAM-R2"); };
        cb.onLoadScala = [this](const juce::File &f) { proc.loadScalaFile(f); };
        cb.onLoadKbm = [this](const juce::File &f) { proc.loadKbmFile(f); };
        cb.onLoadTun = [this](const juce::File &f) { proc.loadTunFile(f); };
        cb.onResetTuning = [this] { proc.resetCustomTuning(); };
        cb.onSaveCcProfile = [this](const juce::File &f) { proc.midiCc.saveProfile(f); };
        cb.onLoadCcProfile = [this](const juce::File &f) { proc.midiCc.loadProfile(f); };
        suite::ExtendedSettingsCapabilities caps;
        caps.showSafetyBuffer = false;
        caps.showTurboMidi = false;
        caps.showMulticore = false;
        caps.showOpenGl = false;
        caps.showMpe = false;
        caps.showMacros = false;
        caps.showNotePriority = false;
        caps.showAuthenticDac = false;
        caps.hasPanelQuality = true;
        auto curSettings = proc.extendedSettings;
        curSettings.tooltipsEnabled = curSettings.tooltipsEnabled && swtd::HelpSettings::tips();
        settingsOverlay = std::make_unique<suite::ExtendedSettingsDialog>(
            curSettings, &proc.midiCc, &proc.mtsEspClient(), hw, std::move(cb), "OpenAM-R2", std::move(caps));
        addChildComponent(*settingsOverlay);
        applyTheme(proc.extendedSettings.theme);
        settingsOverlay->setBounds(getLocalBounds().withTrimmedTop(kToolbarH).reduced(24, 16));
        settingsOverlay->setVisible(true);
        settingsOverlay->toFront(true);
        return;
    }
    settingsOverlay->setVisible(false);
}

namespace {
int mapRev2QwertyNote(int keyCode)
{
    switch (std::toupper(keyCode)) {
        case 'Z': return 48; case 'S': return 49; case 'X': return 50; case 'D': return 51;
        case 'C': return 52; case 'V': return 53; case 'G': return 54; case 'B': return 55;
        case 'H': return 56; case 'N': return 57; case 'J': return 58; case 'M': return 59;
        case ',': return 60;
        case 'Q': return 60; case '2': return 61; case 'W': return 62; case '3': return 63;
        case 'E': return 64; case 'R': return 65; case '5': return 66; case 'T': return 67;
        case '6': return 68; case 'Y': return 69; case '7': return 70; case 'U': return 71;
        case 'I': return 72;
        default: return -1;
    }
}
} // namespace

void ReevesEditor::releaseAllQwertyNotes()
{
    const double ts = juce::Time::getMillisecondCounterHiRes() * 0.001;
    for (size_t note = 0; note < qwertyDown.size(); ++note) {
        if (!qwertyDown[note])
            continue;
        qwertyDown[note] = false;
        proc.uiMidi.addMessageToQueue(juce::MidiMessage::noteOff(1, (int)note).withTimeStamp(ts));
    }
}

void ReevesEditor::focusLost(FocusChangeType)
{
    releaseAllQwertyNotes();
}

bool ReevesEditor::keyPressed(const juce::KeyPress &key)
{
    if (dynamic_cast<juce::TextEditor *>(juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        return false;
    if (key == juce::KeyPress::escapeKey) {
        if (browserOverlay != nullptr && browserOverlay->isVisible()) {
            browserOverlay->setVisible(false);
            return true;
        }
        if (settingsOverlay != nullptr && settingsOverlay->isVisible()) {
            settingsOverlay->setVisible(false);
            return true;
        }
    }
    if ((browserOverlay != nullptr && browserOverlay->isVisible())
        || (settingsOverlay != nullptr && settingsOverlay->isVisible()))
        return false;
    const auto mods = key.getModifiers();
    if (mods.isCommandDown() && !mods.isAltDown()) {
        if (key.getKeyCode() == 'z' || key.getKeyCode() == 'Z') {
            if (mods.isShiftDown())
                return proc.performRedo();
            return proc.performUndo();
        }
        if (key.getKeyCode() == 'y' || key.getKeyCode() == 'Y')
            return proc.performRedo();
    }
    if (!proc.extendedSettings.qwertyCaptureEnabled || mods.isCommandDown() || mods.isCtrlDown() || mods.isAltDown())
        return false;
    const int note = mapRev2QwertyNote(key.getKeyCode());
    if (note >= 0 && !qwertyDown[(size_t)note]) {
        qwertyDown[(size_t)note] = true;
        const double ts = juce::Time::getMillisecondCounterHiRes() * 0.001;
        proc.uiMidi.addMessageToQueue(juce::MidiMessage::noteOn(1, note, (juce::uint8)104).withTimeStamp(ts));
        return true;
    }
    return false;
}

bool ReevesEditor::keyStateChanged(bool)
{
    if (!proc.extendedSettings.qwertyCaptureEnabled
        || (browserOverlay != nullptr && browserOverlay->isVisible())
        || (settingsOverlay != nullptr && settingsOverlay->isVisible())
        || dynamic_cast<juce::TextEditor *>(juce::Component::getCurrentlyFocusedComponent()) != nullptr) {
        releaseAllQwertyNotes();
        return false;
    }
    static constexpr int kKeys[] = {
        'Z', 'S', 'X', 'D', 'C', 'V', 'G', 'B', 'H', 'N', 'J', 'M', ',',
        'Q', '2', 'W', '3', 'E', 'R', '5', 'T', '6', 'Y', '7', 'U', 'I'
    };
    std::array<bool, 128> anyDown{};
    for (int k : kKeys) {
        const int note = mapRev2QwertyNote(k);
        if (note >= 0 && juce::KeyPress::isKeyCurrentlyDown(k))
            anyDown[(size_t)note] = true;
    }
    const double ts = juce::Time::getMillisecondCounterHiRes() * 0.001;
    bool handled = false;
    for (size_t note = 0; note < qwertyDown.size(); ++note) {
        if (qwertyDown[note] && !anyDown[note]) {
            qwertyDown[note] = false;
            proc.uiMidi.addMessageToQueue(juce::MidiMessage::noteOff(1, (int)note).withTimeStamp(ts));
            handled = true;
        }
    }
    return handled;
}

bool ReevesEditor::isInterestedInFileDrag(const juce::StringArray &files)
{
    for (const auto &f : files) {
        const juce::File file(f);
        if (file.hasFileExtension(".oamr2;.syx;.mid;.zip;.scl;.kbm;.tun"))
            return true;
    }
    return false;
}

void ReevesEditor::filesDropped(const juce::StringArray &files, int, int)
{
    juce::Array<juce::File> patches;
    for (const auto &f : files) {
        const juce::File file(f);
        if (file.hasFileExtension(".scl")) { proc.loadScalaFile(file); continue; }
        if (file.hasFileExtension(".kbm")) { proc.loadKbmFile(file); continue; }
        if (file.hasFileExtension(".tun")) { proc.loadTunFile(file); continue; }
        if (file.hasFileExtension(".oamr2;.syx;.mid;.zip"))
            patches.add(file);
    }
    if (!patches.isEmpty()) {
        pfio::importFiles(patches, ReevesProcessor::programFolder(), ReevesProcessor::IMPORT_EXT, true);
        proc.rescanUser();
        if (browserOverlay != nullptr)
            browserOverlay->reload();
    }
}

void ReevesEditor::updateHoverBarFromMouse()
{
    if (!hoverBar.isVisible())
        return;
    const auto screenPos = juce::Desktop::getInstance().getMainMouseSource().getScreenPosition().roundToInt();
    auto *under = juce::Desktop::getInstance().findComponentAt(screenPos);
    if (under != nullptr && (under == &panel || panel.isParentOf(under))) {
        if (auto *k = dynamic_cast<Knob *>(under)) {
            const auto f = k->tip();
            if (auto *rp = dynamic_cast<juce::RangedAudioParameter *>(f.param)) {
                const auto pid = rp->paramID;
                const auto fmt = rp->getText(rp->convertTo0to1(proc.midiCc.valueFor(pid)), 48);
                hoverBar.setInfo(rp->getName(40), fmt,
                                 proc.midiCc.assignment(pid), proc.midiCc.isLocked(pid),
                                 proc.midiCc.learningParamId() == pid, k->label);
                return;
            }
        }
        if (auto *b = dynamic_cast<Btn *>(under)) {
            const auto f = b->tip();
            if (auto *rp = dynamic_cast<juce::RangedAudioParameter *>(f.param)) {
                const auto pid = rp->paramID;
                const auto fmt = rp->getText(rp->convertTo0to1(proc.midiCc.valueFor(pid)), 48);
                hoverBar.setInfo(rp->getName(40), fmt,
                                 proc.midiCc.assignment(pid), proc.midiCc.isLocked(pid),
                                 proc.midiCc.learningParamId() == pid, b->label);
                return;
            }
        }
        if (auto *ro = dynamic_cast<Readout *>(under)) {
            const auto f = ro->tip();
            if (auto *rp = dynamic_cast<juce::RangedAudioParameter *>(f.param)) {
                const auto pid = rp->paramID;
                const auto fmt = rp->getText(rp->convertTo0to1(proc.midiCc.valueFor(pid)), 48);
                hoverBar.setInfo(rp->getName(40), fmt,
                                 proc.midiCc.assignment(pid), proc.midiCc.isLocked(pid),
                                 proc.midiCc.learningParamId() == pid, f.label);
                return;
            }
        }
        if (auto *wh = dynamic_cast<Rev2Wheel *>(under)) {
            const auto f = wh->tip();
            hoverBar.setInfo(f.label, "", -1, false, false, "Drag or scroll performance wheel");
            return;
        }
        if (dynamic_cast<Oled *>(under) != nullptr) {
            hoverBar.setInfo("OLED Display", proc.programName(), -1, false, false,
                             "Click for value menu; scroll to adjust active line");
            return;
        }
    }
    if (panel.shownGlobal != nullptr) {
        const auto pid = panel.shownGlobal->paramID;
        const auto fmt = panel.shownGlobal->getText(panel.shownGlobal->convertTo0to1(proc.midiCc.valueFor(pid)), 48);
        hoverBar.setInfo(panel.shownGlobal->getName(40), fmt,
                         proc.midiCc.assignment(pid), proc.midiCc.isLocked(pid),
                         proc.midiCc.learningParamId() == pid, "Active global parameter");
        return;
    }
    if (panel.shownParam >= 0) {
        auto *p = proc.lp(panel.shownLayer, panel.shownParam);
        const auto pid = p->paramID;
        hoverBar.setInfo(p->getName(40), panel.valueText(panel.shownLayer, panel.shownParam, proc.value(panel.shownLayer, panel.shownParam)),
                         proc.midiCc.assignment(pid), proc.midiCc.isLocked(pid),
                         proc.midiCc.learningParamId() == pid,
                         panel.shownLayer ? "Layer B parameter" : "Layer A parameter");
        return;
    }
    hoverBar.clearInfo();
}

void ReevesEditor::timerCallback()
{
    const auto pNum = proc.programNumber(proc.getCurrentProgram());
    toolbar.setPatchDisplay(pNum + " " + proc.programName(), proc.isPatchDirty());
    toolbar.setUndoState(proc.undoMgr.canUndo(), proc.undoMgr.canRedo());
    toolbar.setAbState(proc.abSlots.activeSlot());
    toolbar.setMasterState(proc.extendedSettings.rt.masterVolumeDb,
                           (int)proc.extendedSettings.rt.limiterMode,
                           proc.extendedSettings.rt.lockMasterSection);
    toolbar.setPostFxActive(proc.extendedSettings.rt.postFx.enabled);
    toolbar.setKeyboardVisibleState(proc.extendedSettings.keyboardVisible);
    toolbar.updateTelemetry(proc.outPeakL.load(std::memory_order_relaxed),
                            proc.outPeakR.load(std::memory_order_relaxed),
                            proc.outGrDb.load(std::memory_order_relaxed),
                            proc.outClipped.load(std::memory_order_relaxed),
                            proc.activeVoicesNow.load(std::memory_order_relaxed),
                            proc.cpuLoadNow.load(std::memory_order_relaxed) * 100.0f);
    updateHoverBarFromMouse();
}

void ReevesEditor::resized()
{
    auto b = getLocalBounds();
    const int w = std::max(1, b.getWidth());
    const float barScale = std::min(1.0f, static_cast<float>(w) / 853.0f);
    b.removeFromTop(kToolbarH);
    toolbar.setBounds(0, 0, juce::roundToInt(static_cast<float>(w) / barScale), kToolbarH);
    toolbar.setTransform(juce::AffineTransform::scale(barScale));
    const bool showHover = proc.extendedSettings.hoverBarEnabled;
    hoverBar.setVisible(showHover);
    if (showHover)
        hoverBar.setBounds(b.removeFromBottom(kHoverBarH));

    zoom.setViewport(b);
    zoom.resized();

    if (browserOverlay != nullptr && browserOverlay->isVisible())
        browserOverlay->setBounds(getLocalBounds().withTrimmedTop(kToolbarH).reduced(24, 16));
    if (settingsOverlay != nullptr && settingsOverlay->isVisible())
        settingsOverlay->setBounds(getLocalBounds().withTrimmedTop(kToolbarH).reduced(24, 16));

    const float s = (float)b.getWidth() / (float)ReevesPanel::W;
    toolbar.setZoomPercent((int)std::lround(s * 100.0f));
    if (!sized)
        return;
    proc.uiScale = s;
    proc.uiScaleSet = true;
    winsize::remember("OpenAM-R2", (double)s);
    proc.markSessionStateDirty();
}
