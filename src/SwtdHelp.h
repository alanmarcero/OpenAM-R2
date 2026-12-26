/* SwtdHelp.h: the tooltips, and a window that fits its screen.

   - swtd::Tips: a TooltipWindow over the editor. Hover over a control: its name in bold and one line on what it
     does (the line comes from TipsText.h). The plugin gives it a finder: for the component under the mouse (and the
     mouse there), the control's parameter and/or its printed label. Anything else with a JUCE tooltip (setTooltip)
     shows that. On or off on the Global page: one setting for every instance, in OpenAM-R2's folder.

   Use (in the editor):   swtd::Tips tips { this, "openamr2", kTips };    (a member, after the panel; then in the
                          constructor tips.setFinder(...): the control under the mouse -> its parameter / label)
*/
#pragma once
#include <cmath>
#include <cstdlib>
#include <juce_gui_basics/juce_gui_basics.h>
#include <juce_audio_processors/juce_audio_processors.h>
#include <functional>
#include "WindowSize.h"
#include "ui/Look.h"

namespace swtd {

struct TipText { const char *key, *text; };   /* key: a printed label in capitals ("CUTOFF"), text: one short line */

struct HelpSettings {
    static juce::PropertiesFile &file()
    {
        static juce::PropertiesFile f(winsize::file("OpenAM-R2").getSiblingFile("help.settings"),
                                      juce::PropertiesFile::Options());
        return f;
    }
    static bool tips() { return file().getBoolValue("tooltips", true); }
    static void setTips(bool on) { file().setValue("tooltips", on); file().saveIfNeeded(); }
};

/* what a finder returns for the thing under the mouse: a parameter, a printed label, or both */
struct Found {
    juce::AudioProcessorParameter *param = nullptr;
    juce::String label;
    juce::String section;
};

class Tips : public juce::TooltipWindow
{
public:
    using Finder = std::function<Found(juce::Component &, juce::Point<int>)>;   /* (point: in that component) */

    template <size_t N>
    Tips(juce::Component *editor, Finder f, const char *slug, const TipText (&table)[N])
        : juce::TooltipWindow(editor, 650), finder(std::move(f)), tips(table), nTips((int)N)
    {
        juce::ignoreUnused(slug);
        setLookAndFeel(&look);
        setAlwaysOnTop(true);
    }
    template <size_t N>
    Tips(juce::Component *editor, const char *slug, const TipText (&table)[N]) : Tips(editor, Finder(), slug, table) {}
    ~Tips() override { setLookAndFeel(nullptr); }
    void setFinder(Finder f) { finder = std::move(f); }
    void setEnabledState(bool on)
    {
        enabled_ = on;
        if (!enabled_)
            hideTip();
    }

    juce::String getTipFor(juce::Component &c) override
    {
        if (!enabled_ || !HelpSettings::tips() || juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()) return {};
        if (finder) {
            auto pos = c.getMouseXYRelative();
            Found fd = finder(c, pos);
            if (fd.param != nullptr || fd.label.isNotEmpty()) {
                juce::String full = fd.param != nullptr ? fd.param->getName(64).trim() : juce::String();
                juce::String name = (fd.label.isNotEmpty() ? fd.label : full).replaceCharacters("\n", " ").trim();
                juce::String desc = fd.section.isNotEmpty() ? describe(fd.section + " " + name) : juce::String();
                if (desc.isEmpty()) desc = describe(name);
                if (desc.isEmpty() && full.isNotEmpty()) desc = describe(full);
                if (desc.isEmpty()) desc = generic(name);
                if (desc.isEmpty() && full.isNotEmpty()) desc = generic(full);
                if (desc.isEmpty() && (name.length() <= 2 || name.containsOnly("0123456789 ."))) return {};   /* ("1": says nothing) */
                return name.toUpperCase() + (desc.isNotEmpty() ? "\n" + desc : juce::String());
            }
        }
        /* a control's own JUCE tooltip (including SuiteToolbar controls and ComboBox child labels) */
        for (auto *comp = &c; comp != nullptr; comp = comp->getParentComponent()) {
            if (comp->isCurrentlyBlockedByAnotherModalComponent())
                return {};
            const auto rawTip = comp->getPeer() != nullptr
                                    ? juce::TooltipWindow::getTipFor(*comp)
                                    : (dynamic_cast<juce::TooltipClient *>(comp) != nullptr
                                           ? dynamic_cast<juce::TooltipClient *>(comp)->getTooltip()
                                           : juce::String());
            if (rawTip.isEmpty())
                continue;
            const auto title = comp->getTitle().trim();
            if (title.isNotEmpty() && !rawTip.containsChar('\n') && !rawTip.equalsIgnoreCase(title))
                return title.toUpperCase() + "\n" + rawTip;
            auto t = rawTip;
            if (!t.containsChar('\n')) {
                auto nm = t.upToFirstOccurrenceOf(":", false, false).trim();
                auto d = describe(nm);
                if (d.isEmpty()) d = generic(nm);
                if (d.isNotEmpty()) t << "\n" << d;
            }
            return t;
        }
        return {};
    }

    /* a line for the controls every synth has, when the manual has none of its own (the last word decides) */
    static juce::String generic(const juce::String &label)
    {
        static const TipText g[] = {
            { "ATTACK", "How fast it fades in." }, { "DECAY", "How fast it falls after the start." },
            { "SUSTAIN", "The level while you hold the key." }, { "RELEASE", "How long it rings after you let go." },
            { "CUTOFF", "Bright or dark." }, { "FREQ", "The frequency: pitch, or speed." }, { "FREQUENCY", "The frequency: pitch, or speed." },
            { "RESONANCE", "The whistle at the cutoff." }, { "RESO", "The whistle at the cutoff." }, { "RES", "The whistle at the cutoff." },
            { "RATE", "Speed." }, { "SPEED", "Speed." }, { "AMOUNT", "How much." }, { "AMT", "How much." }, { "DEPTH", "How much." },
            { "LEVEL", "Loudness." }, { "VOLUME", "Loudness." }, { "PAN", "Left or right." }, { "MIX", "Dry or wet, or the balance." },
            { "WAVE", "The waveform." }, { "SHAPE", "The waveform's shape." }, { "DEST", "Where it goes." }, { "DESTINATION", "Where it goes." },
            { "SOURCE", "What moves it." }, { "GLIDE", "Notes slide into each other." }, { "PORTAMENTO", "Notes slide into each other." },
            { "DETUNE", "A little out of tune: wider, fatter." }, { "FINE", "Fine tuning." }, { "TUNE", "Tuning." }, { "COARSE", "Tuning in semitones." },
            { "OCTAVE", "Octave up or down." }, { "NOISE", "Hiss." }, { "SYNC", "Locks to the tempo, or to the other oscillator." },
            { "TRACK", "High notes brighter (keyboard tracking)." }, { "KB TRACK", "High notes brighter (keyboard tracking)." }, { "KEYTRACK", "High notes brighter (keyboard tracking)." },
            { "VELOCITY", "Play harder: more of it." }, { "VELO", "Play harder: more of it." }, { "DRIVE", "Dirt." },
            { "PW", "Pulse width: hollow to thin." }, { "PULSE WIDTH", "Pulse width: hollow to thin." }, { "FEEDBACK", "How often it repeats." },
            { "TIME", "Time." }, { "SWING", "Groove: every second step later." }, { "TEMPO", "Speed." }, { "BPM", "Speed." },
            { "SPREAD", "Wider in stereo." }, { "WIDTH", "Stereo width." }, { "GATE", "Note length." }, { "LENGTH", "How many steps." },
            { "DELAY", "Echo, or a wait before it starts." }, { "REVERB", "Room." }, { "CHORUS", "Wider, shimmering." },
            { "HOLD", "Notes keep playing." }, { "LATCH", "Notes keep playing after you let go." }, { "UNISON", "All voices on one note: fat." },
            { "SUB", "An octave below." }, { "RING", "Ring modulation: bells and metal." }, { "ENV", "Envelope amount." },
            { "ENV AMT", "How much the envelope moves it." }, { "MONO", "One note at a time." }, { "LOOP", "Repeats like an LFO." },
        };
        auto words = juce::StringArray::fromTokens(label.toUpperCase().replaceCharacters("_-/.:", "     "), " ", "");
        words.removeEmptyStrings();
        for (int k = juce::jmin(2, words.size()); k >= 1; --k) {
            juce::StringArray tail; for (int i = words.size() - k; i < words.size(); ++i) tail.add(words[i]);
            auto key = tail.joinIntoString(" ");
            for (auto &t : g) if (key == t.key) return t.text;
        }
        return {};
    }

    /* the manual's line for a label: the whole label, then its words from the end ("FILTER CUTOFF": "CUTOFF") */
    juce::String describe(juce::String label) const
    {
        auto norm = [](juce::String s) {
            s = s.toUpperCase().replaceCharacters("_-/.:", "     ");
            auto w = juce::StringArray::fromTokens(s.retainCharacters("ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 +>&"), " ", "");
            w.removeEmptyStrings();   /* (" / " leaves three spaces) */
            return w.joinIntoString(" ");
        };
        juce::String n = norm(label);
        auto find = [&](const juce::String &k) -> juce::String {
            for (int i = 0; i < nTips; ++i) if (k == tips[i].key) return juce::String::fromUTF8(tips[i].text);
            return {};
        };
        if (auto t = find(n); t.isNotEmpty()) return t;
        auto words = juce::StringArray::fromTokens(n, " ", "");
        for (int start = 1; start < words.size(); ++start) {           /* drop words from the front */
            juce::StringArray rest; for (int i = start; i < words.size(); ++i) rest.add(words[i]);
            if (auto t = find(rest.joinIntoString(" ")); t.isNotEmpty()) return t;
        }
        for (int end = words.size() - 1; end > 0; --end) {             /* or a number at the back ("CUTOFF 1") */
            if (words[end].length() > 2 && !words[end].containsOnly("0123456789")) break;
            juce::StringArray head; for (int i = 0; i < end; ++i) head.add(words[i]);
            if (auto t = find(head.joinIntoString(" ")); t.isNotEmpty()) return t;
        }
        return {};
    }

private:
    struct Look : juce::LookAndFeel_V4 {
        static juce::Font nameFont() { return rvui::font(rvui::Face::bold, 15.0f); }
        static juce::Font textFont() { return rvui::font(rvui::Face::oled, 14.0f); }
        static constexpr int W = 280, P = 10;
        juce::Rectangle<int> getTooltipBounds(const juce::String &tip, juce::Point<int> pos, juce::Rectangle<int> area) override
        {
            float w = 0.0f;
            juce::AttributedString as = text(tip);
            juce::TextLayout tl; tl.createLayout(as, (float)(W - 2 * P - 4));
            for (int i = 0; i < tl.getNumLines(); ++i) w = juce::jmax(w, tl.getLine(i).getLineBoundsX().getLength());
            int ww = juce::jmin(W, (int)std::ceil(w) + 2 * P + 6), hh = (int)std::ceil(tl.getHeight()) + 2 * P;
            int x = pos.x + 14, y = pos.y + 20;
            if (x + ww > area.getRight()) x = pos.x - ww - 6;
            if (y + hh > area.getBottom()) y = pos.y - hh - 8;
            return juce::Rectangle<int>(x, y, ww, hh).constrainedWithin(area);
        }
        void drawTooltip(juce::Graphics &g, const juce::String &tip, int w, int h) override
        {
            auto r = juce::Rectangle<float>(0.0f, 0.0f, (float)w, (float)h).reduced(0.5f);
            g.setColour(rvui::col::menu.withAlpha(0.97f)); g.fillRoundedRectangle(r, 4.0f);
            g.setColour(rvui::col::litBody.withAlpha(0.75f));
            g.fillRoundedRectangle(r.getX() + 1.0f, r.getY() + 4.0f, 2.2f, r.getHeight() - 8.0f, 1.0f);
            g.setColour(rvui::col::ink.withAlpha(0.28f)); g.drawRoundedRectangle(r, 4.0f, 1.0f);
            juce::TextLayout tl; tl.createLayout(text(tip), (float)juce::jmax(1, w - 2 * P - 4));
            tl.draw(g, juce::Rectangle<float>((float)P + 3.0f, (float)P - 1.0f, (float)(w - 2 * P - 4), (float)(h - 2 * P + 2)));
        }
        static juce::AttributedString text(const juce::String &tip)
        {
            juce::AttributedString as;
            auto lines = juce::StringArray::fromLines(tip);
            as.append(lines[0], nameFont(), rvui::col::ink);
            if (lines.size() > 1) {
                lines.remove(0);
                as.append("\n" + lines.joinIntoString(" "), textFont(), rvui::col::ink.withAlpha(0.8f));
            }
            as.setWordWrap(juce::AttributedString::byWord);
            as.setLineSpacing(2.0f);
            return as;
        }
    } look;

    Finder finder;
    const TipText *tips;
    int nTips;
    bool enabled_ = true;
};

/* ------------------------------------------------------------------------------------------------ fitToScreen --- */
/* A plugin window never opens larger than the screen it is on: at most ~86 % of its width and ~78 % of its height
 * (room for the DAW's window frame and title bar, so the resize corner stays reachable). Called at the end of the
 * editor's constructor; it shrinks the window, keeping its proportions, only when it would not fit - whether it is a
 * fresh install (no size kept yet) or a size kept from a bigger screen. Checked again once the window is on screen,
 * on the display it actually opened on. */
inline void fitToScreen(juce::Component &ed)
{
    if (std::getenv("SWTD_NO_FIT") != nullptr) return;   /* headless size tests */
    auto fit = [](juce::Component &c, const juce::Displays::Display *d) {
        if (d == nullptr || c.getWidth() <= 0 || c.getHeight() <= 0)
            return;
        const auto a = d->userArea;
        const double maxW = a.getWidth() - 16.0, maxH = a.getHeight() - 64.0;   /* only when it truly does not fit */
        const double k = juce::jmin(1.0, maxW / c.getWidth(), maxH / c.getHeight());
        if (k < 0.999)
            c.setSize(juce::jmax(1, (int)std::floor(c.getWidth() * k)), juce::jmax(1, (int)std::floor(c.getHeight() * k)));
    };
    auto &ds = juce::Desktop::getInstance().getDisplays();
    const juce::Displays::Display *d = ds.getDisplayForPoint(juce::Desktop::getMousePosition());
    if (d == nullptr)
        d = ds.getPrimaryDisplay();
    fit(ed, d);
    juce::Component::SafePointer<juce::Component> sp(&ed);
    juce::Timer::callAfterDelay(300, [sp, fit] {
        if (sp != nullptr && sp->isShowing())
            fit(*sp, juce::Desktop::getInstance().getDisplays().getDisplayForRect(sp->getScreenBounds()));
    });
}

} // namespace swtd
