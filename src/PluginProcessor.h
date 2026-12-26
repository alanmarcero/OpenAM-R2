/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* OpenAM-R2 as a plugin (VST3, AU on the Mac) and a standalone app: the engine (dsp/Engine.h), both layers' parameters
 * for the host (automation, saved with the project), the factory programs and the user's own as the host's programs,
 * MIDI in (notes, velocity, pressure, pitch bend, mod wheel, breath, foot, expression, sustain), the host's tempo and
 * position for the clocks. The panel's buttons that act on the engine (PLAY, RECORD, HOLD, ...) come through a small
 * queue; what the engine changes itself (a recorded sequence, a chord memory) comes back for the editor and the
 * project. */
#pragma once
#include <juce_audio_utils/juce_audio_utils.h>
#include <atomic>
#include <memory>
#include "Engine.h"
#include "Rev2Midi.h"
#include "suite/AbSlots.h"
#include "suite/ExtendedSettings.h"
#include "suite/LastSessionState.h"
#include "suite/LockFreeQueue.h"
#include "suite/MidiCcMapping.h"
#include "suite/ParameterUndo.h"
#include "suite/PatchBankManager.h"
#include "suite/PostFxRack.h"
#include "suite/SafetyLimiter.h"
#include "suite/StandaloneAudioBridge.h"
#include "suite/WavDragButton.h"

/* the '08 bank in presets/ */
constexpr int NFACTORY = 128;

class ReevesProcessor : public juce::AudioProcessor, private juce::Timer
{
public:
    ReevesProcessor();
    ~ReevesProcessor() override
    {
        stopTimer();
        lastSession.shutdown();
    }

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void reset() override
    {
        engine.panic();
        safetyLimiter.reset();
        resetAuxDelay();
        postFxRack.reset();
        keysUp();
        keyboardState.reset();
    }
    void releaseResources() override {}
    bool isBusesLayoutSupported(const BusesLayout &layouts) const override;
    void processBlock(juce::AudioBuffer<float> &, juce::MidiBuffer &) override;
    void processBlockBypassed(juce::AudioBuffer<float> &, juce::MidiBuffer &) override;

    juce::AudioProcessorEditor *createEditor() override;
    bool hasEditor() const override { return true; }
    const juce::String getName() const override { return "OpenAM-R2"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    /* RELEASE 127 to -60 dB (56.9 s) plus DELAY MONO's ring at TIME 255 and FEEDBACK 127 (496.8 s), rounded up */
    double getTailLengthSeconds() const override { return 554.0; }

    /* A VST3 host (Cubase, FL Studio) sizes its program parameter when the plugin opens: a patch saved later lay
     * past that size, so the host answered the save with another patch. The VST3 host is told a fixed number
     * of slots instead; the slots past the real patches are empty. */
    static constexpr int HOST_PROGRAMS = 1024;
    int getNumPrograms() override { return wrapperType == wrapperType_VST3 ? juce::jmax(HOST_PROGRAMS, programCount()) : programCount(); }
    int programCount() const { return NFACTORY + (int)userPrograms.size(); }
    int getCurrentProgram() override { return program; }
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    juce::String programNumber(int index) const;
    void changeProgramName(int, const juce::String &) override {}
    void getStateInformation(juce::MemoryBlock &destData) override;
    void setStateInformation(const void *data, int sizeInBytes) override;

    /* the parameters: a layer's ("a_cutoff", "b_cutoff"), the program's, the plugin's */
    static juce::String layerId(int layer, int p) { return juce::String(layer ? "b_" : "a_") + rv::LAYER[p].id; }
    juce::AudioProcessorValueTreeState apvts;
    MidiCcMapping midiCc{apvts};                /* right-click CC mapping: a mapped CC leaves the chart */
    juce::RangedAudioParameter *lp(int layer, int p) const { return lparam[layer][p]; }
    juce::RangedAudioParameter *pp(int p) const { return pparam[p]; }
    int value(int layer, int p) const;          /* a layer's parameter now (its integer) */
    int progValue(int p) const;
    void setValue(int layer, int p, int v);     /* (from the editor: a gesture, the host told) */
    void setProgValue(int p, int v);

    /* the panel's commands to the engine (any thread; done at the next block) */
    enum Cmd { C_PLAY, C_RECORD, C_RECORD_UP, C_REST, C_TIE, C_BACK, C_HOLD, C_CHORD, C_GSTEP, C_PANIC };
    void command(Cmd c, int layer = 0, int a = 0, int b = 0, int v = 0);

    /* what the engine shows (the editor's LEDs and display) */
    std::atomic<float> voiceLevel[rv::MAXV] = {};
    std::atomic<int> voiceLayer[rv::MAXV] = {};
    std::atomic<int> seqStepNow[2] = {-1, -1};
    std::atomic<int> recStepNow[2] = {};
    std::atomic<bool> recording[2] = {};
    std::atomic<bool> recHold{false};           /* RECORD held while PLAY runs: a key transposes (RECORD lights) */
    std::atomic<bool> beatLed[2] = {};
    std::atomic<float> bpmNow{120.0f};
    std::atomic<float> lfoNow[2][4] = {};
    std::atomic<float> pitchBendNow{0.0f}, modWheelNow{0.0f};
    std::atomic<bool> holdNow{false};
    juce::MidiKeyboardState keyboardState;
    juce::MidiMessageCollector uiMidi;          /* the editor's wheels */
    std::atomic<float> uiScale{0.75f};
    std::atomic<bool> uiScaleSet{false};         /* (a size chosen: else the window opens at 0.75) */
    std::atomic<int> editLayer{0};              /* EDIT LAYER B: the panel shows layer B */

    /* the program's name and its sequences and chord memories (the engine's live copy) */
    juce::String programName() const;
    void setProgramName(const juce::String &);
    rv::SeqData seqCopy(int layer) const;
    std::array<int8_t, 16> chordCopy(int layer) const;

    /* the user's programs (Documents/OpenAM-R2/Programs); group: its folder's or bank file's name */
    struct UserProgram {
        rv::Program program;
        juce::String group;
        juce::File file;
    };
    std::vector<UserProgram> userPrograms;
    static juce::File programFolder();
    static constexpr const char *PROGRAM_EXT = ".oamr2";   /* the plugin's own program file */
    static constexpr const char *PROGRAM_TAG = "OAMR2PROGRAM";
    /* what IMPORT copies, also from a .zip */
    static constexpr const char *IMPORT_EXT = ".oamr2;.syx;.mid";
    void loadUserPrograms();
    /* the folder read again (after an import): the sound playing keeps its number */
    void rescanUser()
    {
        auto cur = getProgramName(program);
        loadUserPrograms();
        if (getProgramName(program) != cur)
            for (int i = programCount(); --i >= 0;)
                if (getProgramName(i) == cur) {
                    program = i;
                    break;
                }
        updateHostDisplay(ChangeDetails().withProgramChanged(true));
    }
    /* WRITE's files: an '08 program adds its dump and bank slot */
    struct Written {
        int program = -1;                       /* -1: not saved */
        juce::File file, p08File, bankFile;
        std::vector<std::string> losses;        /* what the '08 dump cannot hold */
    };
    Written writeProgram(const juce::String &name, int slot);
    rv::Program currentProgram() const;         /* the sound as it is now, whole */
    void loadBasicProgram();
    bool compare = false;                       /* COMPARE: the stored program heard, the edit kept aside */
    void setCompare(bool on);
    bool isGatedStepLocked(int layer, int track, int step) const noexcept;
    void setGatedStepLocked(int layer, int track, int step, bool locked) noexcept;
    void markSessionStateDirty() noexcept { lastSession.markDirty(); }
    suite::LastSessionState &lastSessionForTesting() noexcept { return lastSession; }

    /* Layer A/B copy & swap */
    void copyLayer(int fromLayer, int toLayer);
    void swapLayers();

    /* Suite workflow: Extended Settings, Patch Bank, Undo/Redo, A/B, Audition, Drag-to-DAW */
    suite::ExtendedSettings extendedSettings;
    suite::PatchBankManager patchBank{"OpenAM-R2"};
    suite::StateUndoManager undoMgr;
    suite::AbCompareSlots abSlots;

    void applyExtendedSettings(const suite::ExtendedSettings &s);
    const suite::MtsEspClient &mtsEspClient() const noexcept { return mtsClient; }
    void loadScalaFile(const juce::File &f);
    void loadKbmFile(const juce::File &f);
    void loadTunFile(const juce::File &f);
    void resetCustomTuning();
    void refreshPatchBankIndex();
    bool loadPatchRecord(const suite::PatchRecord &r);
    void revertCurrentPatch();
    void randomizeUnlocked(float amount01);
    void copyPatchToClipboard();
    bool pastePatchFromClipboard();
    void triggerAuditionChord();
    void stopAuditionChord();
    void captureUndoSnapshot(const juce::String &tag = {});
    void commitUiParameterEdit();
    bool performUndo();
    bool performRedo();
    void selectAbSlot(int slot);
    void copyAbToOther();
    bool isPatchDirty() const noexcept { return patchDirty.load(std::memory_order_relaxed); }
    void markPatchClean();
    void setMasterVolumeDb(float db);
    void setLimiterMode(suite::SafetyLimiter::Mode m);
    void setLockMasterSection(bool locked);
    void togglePostFxBypass();
    void clearClipIndicator() noexcept { clearClipPending.store(true, std::memory_order_relaxed); }
    juce::File writeCapturedWavTemp();
    juce::File writeSequenceMidiTemp();
    bool exportCurrentProgramSyx(const juce::File &dest) const;
    bool exportAllUserProgramsZip(const juce::File &dest) const;
    void createUserBankFolder(const juce::String &bankName);
    void renameUserBankFolder(const juce::String &bankId, const juce::String &newName);
    void duplicateUserBankFolder(const juce::String &bankId);
    void deleteUserBankFolder(const juce::String &bankId);

    std::atomic<float> outPeakL{0.0f}, outPeakR{0.0f}, outGrDb{0.0f}, cpuLoadNow{0.0f};
    std::atomic<bool> outClipped{false};
    std::atomic<int> activeVoicesNow{0};
    std::atomic<bool> patchDirty{false};
    juce::String lastLoadedHash;

private:
    struct LiveSeqFeedback {
        rv::SeqData seq[2];
        int8_t chord[2][16];
    };
    struct TuningSnapshot {
        float cents[128] = {};
        float masterCents = 0.0f;
        bool custom = false;
    };
    rv::Engine engine;
    juce::RangedAudioParameter *lparam[2][rv::NLAYER] = {};
    juce::RangedAudioParameter *pparam[rv::NPROGRAM] = {};
    int16_t sentL[2][rv::NLAYER] = {}, sentP[rv::NPROGRAM] = {};
    int hostSeen = 0, editSeen = 0;             /* edit_b and editLayer at the last sendParams */
    int sentVoices = -1;
    bool started = false;
    int program = 0;
    int transpose = 0;
    std::array<int, 128> keyNote;               /* each key's note after TRANSPOSE (-1: none) */
    std::atomic<bool> panicPending{false};

    /* Lock-free UI <-> Audio program/feedback transfer (zero SpinLock in processBlock) */
    rv::Program live;                           /* message-thread copy of name/seq/chord/fromP08 */
    suite::SpscRing<rv::Program, 8> pendingProgFifo;
    mutable suite::TripleBuffer<LiveSeqFeedback> liveFeedback;
    std::atomic<bool> liveFeedbackReady{false};
    std::vector<std::unique_ptr<std::vector<rv::Program>>> userBankSnapshots;
    std::atomic<const std::vector<rv::Program> *> rtUserPrograms{nullptr};
    std::atomic<int> totalPrograms{NFACTORY};
    std::array<std::array<std::array<std::atomic<bool>, rv::GSEQ_STEPS>, rv::GSEQ_TRACKS>, 2> lockedGatedSteps{};
    std::atomic<bool> restorePlay{false};       /* state restore: keep PLAY on if saved with PLAY on */
    /* a program change: the engine takes it at once, the timer sets the host's parameters */
    std::atomic<int> pcProgram{-1};
    std::atomic<uint32_t> pcSeq{0}, pcDone{0};
    int bankMsb = 0, bankLsb = 0;
    std::atomic<float> *lraw[2][rv::NLAYER] = {}, *praw[rv::NPROGRAM] = {}, *volumeRaw = nullptr;
    const MidiCcMapping::Entry *lcc_[2][rv::NLAYER] = {};
    const MidiCcMapping::Entry *pcc_[rv::NPROGRAM] = {};
    const MidiCcMapping::Entry *volumeCc_ = nullptr;
    std::atomic<float> *voicesRaw_ = nullptr;
    std::atomic<float> *transposeRaw_ = nullptr;
    std::atomic<float> *qualityRaw_ = nullptr;
    std::atomic<float> *hostSyncRaw_ = nullptr;
    /* a value from MIDI until the host's parameter has it (-1: none): the layers', then the program's */
    std::array<std::atomic<int>, 2 * rv::NLAYER + rv::NPROGRAM> follow;
    std::atomic<float> midiVolume{1.0f};        /* CC 7, 0..1: scales MASTER VOLUME */
    int nrpnMsb = 0, nrpn = -1, dataMsb = 0;   /* the NRPN being received (-1: none) */
    suite::TripleBuffer<suite::RtSettings> rtSettingsBuf;
    suite::TripleBuffer<TuningSnapshot> rtTuningBuf;
    suite::TuningTable tuningTable;
    suite::MtsEspClient mtsClient;
    suite::SafetyLimiter safetyLimiter;
    std::array<std::array<float, suite::SafetyLimiter::kRingSize>, 4> auxDelayRing{};
    int auxDelayPos = 0;
    bool auxDelayActive = false;
    void resetAuxDelay() noexcept
    {
        for (auto &ch : auxDelayRing)
            ch.fill(0.0f);
        auxDelayPos = 0;
        auxDelayActive = false;
    }
    suite::PostFxRack postFxRack;
    std::atomic<bool> clearClipPending{false};
    std::atomic<bool> auditionPending{false};
    std::atomic<bool> stopAuditionPending{false};
    int auditionSamplesLeft = 0;
    bool auditionActive = false;
    bool bypassed = false;                      /* the host bypasses: its first bypassed block let the notes go */
    int midiChannel = 0;                        /* the MIDI channel setting the notes held came in on */
    double currentSampleRate = 48000.0;
    std::vector<float> monoScratchR;
    juce::AudioBuffer<float> captureRing;
    std::atomic<int> captureWritePos{0};
    bool applyingState = false;
    rv::Program cleanProgram;
    juce::String patchClipboardXml;
    void publishRtSettings();
    void updateTuningSnapshot();
    juce::MemoryBlock captureFullStateBlob() const;
    void applyFullStateBlob(const juce::MemoryBlock &mb);
    static uint64_t computeProgramHash(const rv::Program &p);
    /* MIDI-input SysEx, up to a Rev2 program dump */
    struct Sysex {
        int len = 0;
        std::array<uint8_t, 2346> data;
    };
    static constexpr int NSYSEX = 64;
    juce::AbstractFifo sysexFifo{NSYSEX};
    std::array<Sysex, NSYSEX> sysexSlots;
    static constexpr double RECEIVE_GAP_MS = 2000.0;   /* estimate: a longer pause ends a bank's run of dumps */
    double lastDumpMs = -RECEIVE_GAP_MS;
    juce::File receiving;                       /* the run's file */
    rv::Program editKept;                       /* COMPARE's: the edit, while the stored one plays */

    struct Command {
        int c, layer, a, b, v;
    };
    juce::AbstractFifo fifo{256};
    std::array<Command, 256> cmds;

    void handleMidi(const juce::MidiMessage &m);
    void queueSysex(const juce::MidiMessage &m);
    bool saveSysex(const uint8_t *d, size_t n, juce::File &play);
    void keysUp();
    void releaseAll();
    void applyProgram(const rv::Program &p, bool toHost);
    void setEngineProgram(const rv::Program &p);
    void programChange(int pc);
    void timerCallback() override;
    void sendParams();
    void setLayerParam(int l, int p, int v);
    void dataEntry(int cc, int v);
    void nrpnIn(int number, int v, int step);
    void midiValue(int layer, const rv::MidiTarget &t, int v);
    static juce::AudioProcessorValueTreeState::ParameterLayout createLayout();
    static void programToXml(const rv::Program &p, juce::XmlElement &x);
    static bool programFromXml(const juce::XmlElement &x, rv::Program &p);
    static std::vector<rv::Program> programsIn(const juce::File &f);

    suite::LastSessionState lastSession{*this, "OpenAM-R2"};

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(ReevesProcessor)
};
