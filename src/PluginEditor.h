/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* The editor: the Prophet Rev2 desktop module's front panel, drawn at 1864 x 714 and scaled to the window (drag the
 * corner). Its top strip (MASTER VOLUME, MODULATION, DETUNE and VOICES, RATE/TIME, GLIDE, UNISON, HOLD, MISC PARAMS,
 * the display with PARAMETER, VALUE, PROGRAM and BANK, the program and layer buttons, the name), then LOW FREQUENCY
 * OSCILLATORS, CLOCK, ARP, SEQUENCER, EFFECT, AUXILIARY ENVELOPE, then
 * OSCILLATORS, LOW-PASS FILTER, AMPLIFIER. No keys: played from MIDI (the standalone app: a MIDI keyboard).
 *
 * The OLED works as the Rev2's: it shows what was touched last; MISC PARAMS, the modulation's SOURCE and
 * DESTINATION, the ARP's MODE, the sequencer's MODE, DESTINATION and RECORD and GLOBAL open their pages, PARAMETER
 * picks a line and VALUE sets it. With the mouse: the wheel over the display is VALUE, a click picks from a list, and
 * the gated sequencer's steps are drawn with the mouse.
 *
 * Front and Edit switch the page under the top strip. EDIT gives every parameter a control with its value in words
 * under it, in three views (Osc / Filter / Amp, LFO / Mod / FX, Seq / Arp / Global) of the layer shown. */
#pragma once
#include "TipsText.h"
#include "PluginProcessor.h"
#include "ui/Look.h"
#include "SectionZoom.h"
#include "ui/Render.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/PatchBrowserComponent.h"
#include "suite/SuiteToolbar.h"
#include "suite/WavDragButton.h"

class ReevesPanel : public juce::Component, private juce::Timer
{
public:
    static constexpr int W = 1864, H = 980, H_NO_KB = 714;
    explicit ReevesPanel(ReevesProcessor &);
    ~ReevesPanel() override;
    void paint(juce::Graphics &) override;

    ReevesProcessor &proc;
    szoom::Sharp sharp;                      /* (the section zoom: the shown section drawn sharp) */
    int layer() const { return proc.editLayer.load(); }

    /* the page under the top strip: FRONT (0) or one of EDIT's views (1 to 3) */
    int view = 0, editView = 1;
    void showView(int v);
    void setKeyboardDeckVisible(bool visible);
    void cancelPerformanceDrag();
    std::function<void()> viewChanged;       /* (the editor's: the zoom's sections follow the page) */

    /* what the display shows */
    enum Page { P_HOME, P_MISC, P_MOD, P_ARP, P_GSEQ, P_STEPS, P_GLOBAL, P_POLYREC };
    struct Entry {
        juce::String label;
        std::function<int()> get;
        std::function<void(int)> set;
        int lo = 0, hi = 127;
        std::function<juce::String(int)> text;
    };
    Page page = P_HOME;
    int item = 0;
    std::vector<Entry> entries() const;
    Entry globalEntry(const char *id, const char *label) const;   /* the program's and the plugin's parameters */
    void openPage(Page p, int at = 0);
    void parameterTurn(int d);
    void valueTurn(int d);
    void touch(int layerIdx, int p);                 /* a layer's parameter in hand */
    void touchGlobal(juce::RangedAudioParameter *);
    void showStatus(const juce::String &title, const juce::String &val);
    void entryMenu(juce::Rectangle<int> screen);    /* the current line's choices, as a menu */
    void programMenu(juce::Rectangle<int> screen);
    void stepProgram(int d);                         /* the next or the previous program, wrapping at both ends */
    void writeDialog();
    void writtenMessage(const ReevesProcessor::Written &w, int slot);
    bool folderButton(int result);               /* Folder or Import...: true if handled */
    juce::String valueText(int l, int p, int v) const;
    /* how a display line fits a slot (a cut, a cap, a width in mm): Bold's condensed cut, then caps down to 2.2 mm,
     * then a short form, then an ellipsis */
    struct Fit {
        juce::String text;
        rvui::Face face;
        float cap;
        bool cut;
    };
    static Fit fit(const juce::String &, rvui::Face, float cap, float w);
    static constexpr float TEXT_W = 27.3f, READOUT_W = 19.6f;   /* (the display's lines; a readout's) */

    int lfoSel = 0, modSlot = 0, track = 0, step = 0;
    int shownLayer = 0, shownParam = -1;
    juce::RangedAudioParameter *shownGlobal = nullptr;
    juce::String statusTitle, statusValue;
    juce::Component *oledView = nullptr;

    /* the hand-drawn parts poll what they show, and repaint when it changed */
    struct Live {
        virtual ~Live() = default;
        virtual void poll() = 0;
    };

private:
    void timerCallback() override;
    void build();
    void paintBackground(juce::Graphics &);

    rvui::Look look;
    std::vector<std::unique_ptr<juce::Component>> parts;
    std::vector<int> partViews;              /* (each part's views: bit v for view v) */
    int building = 15;                       /* (the views of the parts being added) */
    std::vector<Live *> live;
    juce::Image background[4];               /* (each view's, made when first shown) */
    float backgroundScale[4] = {};
    bool pictureHeld = false;
    bool keyboardDeckVisible_ = true;
    std::vector<double> taps;
    juce::Component::SafePointer<juce::AlertWindow> dialog;
    template <class T, class... A> T *add(A &&...a);
    friend class Oled;
};

class ReevesEditor : public juce::AudioProcessorEditor,
                     public juce::FileDragAndDropTarget,
                     private juce::Timer
{
public:
    static constexpr int kToolbarH = suite::SuiteToolbar::kBarHeight;
    static constexpr int kHoverBarH = suite::HoverInfoBar::kBarHeight;

    explicit ReevesEditor(ReevesProcessor &);
    ~ReevesEditor() override;
    void resized() override;
    bool keyPressed(const juce::KeyPress &key) override;
    bool keyStateChanged(bool isKeyDown) override;
    void focusLost(FocusChangeType cause) override;
    bool isInterestedInFileDrag(const juce::StringArray &files) override;
    void filesDropped(const juce::StringArray &files, int x, int y) override;
    void applyZoomScale(float scale);
    void applyKeyboardVisible(bool visible);
    void toggleBrowser();
    void toggleSettings();
    void syncTooltipsEnabled();
    bool sized = false;                      /* (resizes during the constructor keep nothing) */

private:
    void timerCallback() override;
    void releaseAllQwertyNotes();
    void updateHoverBarFromMouse();
    void applyTheme(suite::UiTheme theme);

    ReevesProcessor &proc;
    juce::SharedResourcePointer<rvui::UiResources> resources;   // (before the panel: freed after it)
    ReevesPanel panel;
    suite::SuiteToolbar toolbar;
    suite::HoverInfoBar hoverBar;
    std::unique_ptr<suite::PatchBrowserComponent> browserOverlay;
    std::unique_ptr<suite::ExtendedSettingsDialog> settingsOverlay;
    std::unique_ptr<juce::FileChooser> fileChooser;
    szoom::Driver zoom{*this, panel, (float)ReevesPanel::W, (float)ReevesPanel::H, rvui::col::ink, rvui::col::ink,
                       rvui::col::closeTop, rvui::col::closeBottom, &panel.sharp};
    /* tooltips (the control under the mouse: its name and a line on what it does; SwtdHelp.h) */
    swtd::Tips tips { this, "openamr2", kTips };
    int currentPanelH = ReevesPanel::H;
    std::array<bool, 128> qwertyDown{};
    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ReevesEditor)
};
