/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* Host checks, then the editor's checks (ok or FAIL each), then a PNG of the editor without a window, all in an empty
 * home of its own.
 *   OpenAMR2Shot out.png [scale] [program] [layer B: 0/1] [display page] [line] [lit] [edit | edit2 | edit3]
 * the numbers in that order; a word anywhere after out.png. lit: the lights the photos show, with ARP ON/OFF, PLAY,
 * 4 POLE, the LFO and beat LEDs full and a touched control on the display (else those LEDs dark). edit: EDIT's
 * first view (edit2, edit3: its others).
 * The editor's checks: PREV and NEXT go round and repeat held; every knob, encoder and key on both pages, for both
 * layers, changes what it sets; every parameter has a control; the step grid writes the sequence; every name and value
 * text fits its display slots with no ellipsis, and the longest names stay inside the display's glass. The tool exits 1
 * if a check fails. */
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "BinaryData.h"
#include "P08Program.h"
#include "P08Syx.h"
#include "PanelDialog.h"
#include "PatchFolderIO.h"
#include <filesystem>
#include <set>
#if !defined(_WIN32)
#include <sys/wait.h>
#include <unistd.h>
#endif

static int fails = 0;
static void check(bool ok, const char *what)
{
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    fails += ok ? 0 : 1;
}

#if !defined(_WIN32)
/* JUCE's home is NSHomeDirectory(), which follows CFFIXED_USER_HOME, not HOME: the tool runs itself again in a new
 * home in TMPDIR, then removes it */
static int inOwnHome(char **argv)
{
    const char *tmp = std::getenv("TMPDIR");
    auto dir = (std::filesystem::path(tmp != nullptr ? tmp : "/tmp") / "OpenAMR2Shot.XXXXXX").string();
    if (mkdtemp(dir.data()) == nullptr)
        return 1;
    std::filesystem::create_directory(std::filesystem::path(dir) / "Documents");
    setenv("CFFIXED_USER_HOME", dir.c_str(), 1);
    int status = 1;
    pid_t pid = fork();
    if (pid == 0) {
        execvp(argv[0], argv);
        _exit(127);
    }
    if (pid > 0)
        waitpid(pid, &status, 0);
    std::filesystem::remove_all(dir);
    return WIFEXITED(status) ? WEXITSTATUS(status) : 1;
}
#endif

static bool sameParams(const rv::Program &a, const rv::Program &b)
{
    return std::memcmp(a.layer, b.layer, sizeof a.layer) == 0 && std::memcmp(a.prog, b.prog, sizeof a.prog) == 0;
}

/* ---------------------------------------------------------------------------- the editor's checks --- */
/* a mouse event (left button unless mods says otherwise) at c's centre, dy pixels above it */
static juce::MouseEvent mouseAt(juce::Component &c, float dy, bool dragged,
                                int mods = juce::ModifierKeys::leftButtonModifier)
{
    const auto mid = c.getLocalBounds().getCentre().toFloat();
    const auto t = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), mid.translated(0.0f, -dy),
                            juce::ModifierKeys(mods), 0.0f, 0.0f, 0.0f, 0.0f, 0.0f,
                            &c, &c, t, mid, t, 1, dragged);
}

/* a click on c, or (drag) a drag 60 px up, then 60 px down if moved() says the first moved nothing */
static void press(juce::Component &c, bool drag, const std::function<bool()> &moved)
{
    c.mouseDown(mouseAt(c, 0.0f, false));
    if (drag) {
        c.mouseDrag(mouseAt(c, 60.0f, true));
        if (!moved())
            c.mouseDrag(mouseAt(c, -60.0f, true));
    }
    c.mouseUp(mouseAt(c, 0.0f, false));
}

/* what a control can change: each parameter (a millionth apart counts), the program, the panel's choices, the
 * display's page and line */
static std::vector<long> state(ReevesProcessor &proc, const ReevesPanel &panel)
{
    std::vector<long> s;
    for (auto *q : proc.getParameters())
        s.push_back(std::lround(q->getValue() * 1.0e6f));
    for (const int v : {proc.getCurrentProgram(), panel.lfoSel, panel.modSlot, panel.track, panel.step,
                        (int)panel.page, panel.item})
        s.push_back(v);
    return s;
}

int main(int argc, char **argv)
{
    std::setvbuf(stdout, nullptr, _IONBF, 0);
#if !defined(_WIN32)
    if (std::getenv("CFFIXED_USER_HOME") == nullptr)
        return inOwnHome(argv);
#endif
    juce::ScopedJuceInitialiser_GUI gui;
#if defined(_WIN32)
    const juce::File winTmpRoot = juce::File::getSpecialLocation(juce::File::tempDirectory)
                                      .getChildFile("OpenAMR2Shot-" + juce::String::toHexString(
                                                                          juce::Random::getSystemRandom().nextInt64()));
    const juce::File winDocs = winTmpRoot.getChildFile("Documents");
    winDocs.createDirectory();
    pdlg::setTestRoot(winDocs);
    struct CleanTmp {
        juce::File dir;
        ~CleanTmp() { dir.deleteRecursively(); }
    } cleanTmp{winTmpRoot};
#endif
    juce::String out = argc > 1 ? argv[1] : "shot.png";
    juce::StringArray words;
    std::vector<double> num;
    for (int i = 2; i < argc; i++) {
        const juce::String a(argv[i]);
        if (a.containsOnly("0123456789.-")) {
            num.push_back(a.getDoubleValue());
            continue;
        }
        words.add(a);
    }
    const float scale = num.size() > 0 ? (float)num[0] : 1.0f;
    const int prog = num.size() > 1 ? (int)num[1] : 0;
    ReevesProcessor proc;
    /* OPENAMR2_IMPORT=<file>: IMPORT takes the file first */
    auto imp = juce::SystemStats::getEnvironmentVariable("OPENAMR2_IMPORT", {});
    if (imp.isNotEmpty()) {
        pfio::importFiles({juce::File(imp)}, ReevesProcessor::programFolder(), ReevesProcessor::IMPORT_EXT, true);
        proc.rescanUser();
        std::printf("%d programs in all\n", proc.programCount());
    }
    proc.setCurrentProgram(prog);
    proc.uiScale = 1.0f;
    proc.setPlayConfigDetails(0, 2, 48000.0, 512);
    proc.prepareToPlay(48000.0, 512);
    juce::AudioBuffer<float> buf(2, 512);
    auto block = [&](juce::MidiBuffer m) {
        buf.clear();
        proc.processBlock(buf, m);
        return buf.getMagnitude(0, 512);
    };
    auto pump = [] { juce::MessageManager::getInstance()->runDispatchLoopUntil(200); };
    auto send = [&](std::initializer_list<juce::MidiMessage> list) {
        juce::MidiBuffer m;
        for (const auto &msg : list)
            m.addEvent(msg, 0);
        block(m);
        pump();
    };
    auto record = [&](int l, int note) {   /* a one-step poly sequence on layer l, through RECORD */
        proc.command(ReevesProcessor::C_RECORD, l, 0, 0, 1);
        send({juce::MidiMessage::noteOn(1, note, (juce::uint8)100), juce::MidiMessage::noteOff(1, note)});
        proc.command(ReevesProcessor::C_RECORD, l, 0, 0, 0);
        send({});
    };
    const bool shotOnly = words.contains("shot");
    if (!shotOnly) {
    {
        /* with a device manager, the bridge acts as in the Standalone */
        auto &bridge = suite::StandaloneAudioBridge::instance();
        juce::AudioDeviceManager devices;
        bridge.setDeviceManager(&devices);
        const auto wav = juce::File::createTempFile(".wav");
        bridge.startRecordingWav(wav, 48000.0);
        bridge.setMetronomeEnabled(true);
        float peak = 0.0f;
        for (int b = 0; b < 4; b++)
            peak = juce::jmax(peak, block({}));
        bridge.setMetronomeEnabled(false);
        bridge.stopRecordingWav();
        bridge.setDeviceManager(nullptr);
        juce::WavAudioFormat format;
        std::unique_ptr<juce::AudioFormatReader> rec(format.createReaderFor(wav.createInputStream().release(), true));
        check(rec != nullptr && rec->lengthInSamples == 4 * 512, "Rec WAV records the Standalone's output");
        check(peak > 0.1f, "the Standalone's metronome clicks");
        rec.reset();
        wav.deleteFile();
    }
    {
        float peak = 0.0f;
        for (int b = 0; b < 200; b++) {
            juce::MidiBuffer m;
            if (b == 2)
                m.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)100), 10);
            if (b == 150)
                m.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
            peak = juce::jmax(peak, block(m));
        }
        check(peak > 0.01f && peak < 2.0f, "a note sounds through processBlock");
    }
    {
        /* a host bypass drops MIDI: the note-off and the pedal-up sent then are lost */
        juce::MidiBuffer m;
        m.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
        m.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)100), 0);
        block(m);
        for (int b = 0; b < 20; b++)
            block({});
        juce::MidiBuffer off;
        off.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        off.addEvent(juce::MidiMessage::controllerEvent(1, 64, 0), 0);
        buf.clear();
        proc.processBlockBypassed(buf, off);
        juce::MidiBuffer next;   /* a note after the bypass, with no pedal */
        next.addEvent(juce::MidiMessage::noteOn(1, 64, (juce::uint8)100), 0);
        next.addEvent(juce::MidiMessage::noteOff(1, 64), 256);
        block(next);
        float tail = 0.0f;
        for (int b = 0; b < 940; b++)   /* 10 s */
            tail = block({});
        check(tail < 1e-4f, "a note-off and a pedal-up sent during a host bypass still end the notes");
        check(!proc.keyboardState.isNoteOn(1, 60), "a note-off sent during a host bypass also lifts its key");
    }
    {
        /* the MIDI channel changes while a note and the pedal are down: their note-off and pedal-up come on the old one */
        juce::MidiBuffer m;
        m.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
        m.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)100), 0);
        block(m);
        auto es = proc.extendedSettings;
        es.rt.midiChannelFilter = 2;
        proc.applyExtendedSettings(es);
        juce::MidiBuffer off;
        off.addEvent(juce::MidiMessage::noteOff(1, 60), 0);
        off.addEvent(juce::MidiMessage::controllerEvent(1, 64, 0), 0);
        off.addEvent(juce::MidiMessage::noteOn(2, 64, (juce::uint8)100), 10);
        off.addEvent(juce::MidiMessage::noteOff(2, 64), 256);
        block(off);
        float tail = 0.0f;
        for (int b = 0; b < 940; b++)   /* 10 s */
            tail = block({});
        es.rt.midiChannelFilter = 0;
        proc.applyExtendedSettings(es);
        check(tail < 1e-4f, "a note and the pedal held when the MIDI channel changes still end");
    }
    {
        /* a VST3 host can flush with no samples; a note-off in that call still counts */
        block(juce::MidiBuffer(juce::MidiMessage::noteOn(1, 60, (juce::uint8)100)));
        for (int b = 0; b < 20; b++)
            block({});
        juce::AudioBuffer<float> none(2, 0);
        juce::MidiBuffer off(juce::MidiMessage::noteOff(1, 60));
        proc.processBlock(none, off);
        float tail = 0.0f;
        for (int b = 0; b < 940; b++)   /* 10 s */
            tail = block({});
        std::printf("    empty: last block peak %.6f\n", tail);
        check(tail < 1e-4f, "a note-off in a block of no samples still ends the note");
    }
    {
        juce::MemoryBlock st;
        proc.getStateInformation(st);
        const rv::Program before = proc.currentProgram();
        proc.setCurrentProgram(prog + 7);
        proc.setStateInformation(st.getData(), (int)st.getSize());
        const rv::Program after = proc.currentProgram();
        check(proc.getCurrentProgram() == prog && sameParams(before, after) && std::strcmp(before.name, after.name) == 0
                  && std::memcmp(before.seq, after.seq, sizeof before.seq) == 0 && after.fromP08 == before.fromP08
                  && std::memcmp(before.p08, after.p08, sizeof before.p08) == 0,
              "the state brings the program back: parameters, name, sequences and the '08 bytes");

        // Regression: lockMasterSection preserves master volume & limiter across setStateInformation()
        proc.setMasterVolumeDb(-5.5f);
        proc.setLimiterMode(suite::SafetyLimiter::Mode::Brickwall);
        proc.setLockMasterSection(true);
        if (auto *vp = proc.apvts.getParameter("volume"))
            vp->setValueNotifyingHost(0.37f);
        proc.setStateInformation(st.getData(), (int)st.getSize());
        const float lockedVol = proc.apvts.getParameter("volume") != nullptr
                                    ? proc.apvts.getParameter("volume")->getValue()
                                    : 0.0f;
        check(proc.extendedSettings.rt.lockMasterSection
                  && std::abs(proc.extendedSettings.rt.masterVolumeDb - (-5.5f)) < 0.01f
                  && proc.extendedSettings.rt.limiterMode == static_cast<int>(suite::SafetyLimiter::Mode::Brickwall)
                  && std::abs(lockedVol - 0.37f) < 0.01f,
              "lockMasterSection preserves master volume & limiter across setStateInformation()");
        proc.setLockMasterSection(false);
        proc.setStateInformation(st.getData(), (int)st.getSize());

        // Regression: mono 1-channel 2048-sample buffer under stereo bus layout never reads OOB
        {
            juce::AudioBuffer<float> monoBuf(1, 2048);
            bool allFinite = true;
            float monoPeak = 0.0f;
            for (int b = 0; b < 8; ++b) {
                monoBuf.clear();
                juce::MidiBuffer mm;
                if (b == 0)
                    mm.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)110), 0);
                proc.processBlock(monoBuf, mm);
                for (int i = 0; i < monoBuf.getNumSamples(); ++i) {
                    const float s = monoBuf.getSample(0, i);
                    if (!std::isfinite(s)) allFinite = false;
                    monoPeak = juce::jmax(monoPeak, std::abs(s));
                }
            }
            juce::MidiBuffer moff;
            moff.addEvent(juce::MidiMessage::controllerEvent(1, 120, 0), 0);
            proc.processBlock(monoBuf, moff);
            check(allFinite && monoPeak > 0.001f,
                  "mono 1-ch 2048-sample buffer renders finite audio safely under stereo bus layout");
        }
    }
    {
        proc.setCurrentProgram(5);
        const rv::Program want = proc.currentProgram();
        proc.setCurrentProgram(0);
        send({juce::MidiMessage::programChange(1, 5)});
        check(proc.getCurrentProgram() == 5 && sameParams(proc.currentProgram(), want)
                  && proc.getProgramName(5).startsWith("2-006 "),
              "program change 5 selects 2-006; the host's program and parameters follow");
    }
    {
        const int u = proc.writeProgram("HOSTCHECK", 0).program;
        proc.setCurrentProgram(0);
        send({juce::MidiMessage::controllerEvent(1, 0, 0), juce::MidiMessage::controllerEvent(1, 32, u / 128),
                       juce::MidiMessage::programChange(1, u % 128)});
        check(u >= NFACTORY && proc.getCurrentProgram() == u && proc.programName() == "HOSTCHECK",
              "bank select (CC 0 and 32) and a program change select a user program");
        send({juce::MidiMessage::controllerEvent(1, 32, 9), juce::MidiMessage::programChange(1, 0)});
        check(proc.getCurrentProgram() == u, "a program change past the last program changes nothing");
        send({juce::MidiMessage::controllerEvent(1, 32, 0), juce::MidiMessage::programChange(1, prog)});
    }
    const juce::MemoryBlock bank(BinaryData::AlanM_Prophet_08_Patches_rev4_syx,
                                 (size_t)BinaryData::AlanM_Prophet_08_Patches_rev4_syxSize);
    const auto dumps = rv::p08ReadSyx((const uint8_t *)bank.getData(), bank.getSize());
    auto programOf = [&dumps](int i) {
        rv::Program p;
        rv::p08ToProgram(dumps[(size_t)i].raw.data(), p);
        return p;
    };
    {
        /* a zipped bank with a text file, and a MIDI file of two dumps */
#if defined(_WIN32)
        const auto src = winTmpRoot.getChildFile("import");
#else
        const auto src = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("import");
#endif
        src.createDirectory();
        const juce::MemoryBlock text("notes", 5);
        juce::ZipFile::Builder zip;
        zip.addEntry(new juce::MemoryInputStream(bank, false), 9, "Alan bank/Alan bank.syx", juce::Time());
        zip.addEntry(new juce::MemoryInputStream(text, false), 9, "Alan bank/readme.txt", juce::Time());
        const auto zipFile = src.getChildFile("Alan bank.zip");
        {
            juce::FileOutputStream os(zipFile);
            zip.writeToStream(os, nullptr);
        }
        juce::MidiMessageSequence seq;
        for (int i : {5, 6}) {
            const auto bytes = rv::p08WriteSyx(dumps[(size_t)i]);
            seq.addEvent(juce::MidiMessage::createSysExMessage(bytes.data() + 1, (int)bytes.size() - 2), i);
        }
        juce::MidiFile midi;
        midi.addTrack(seq);
        const auto midFile = src.getChildFile("Two.mid");
        {
            juce::FileOutputStream os(midFile);
            midi.writeTo(os);
        }
        const int before = proc.programCount();
        const auto folder = ReevesProcessor::programFolder();
        const auto r = pfio::importFiles({zipFile, midFile}, folder, ReevesProcessor::IMPORT_EXT, true);
        proc.rescanUser();
        check(r.added == 2 && r.other == 1 && folder.getChildFile("Alan bank/Alan bank.syx").existsAsFile()
                  && folder.getChildFile("Two.mid").existsAsFile(),
              "IMPORT copies a zipped '08 bank and a MIDI file into the folder; the zip's text file stays out");
        const auto &u = proc.userPrograms;   /* (by name: an OPENAMR2_IMPORT bank can sort first) */
        const auto bank = std::find_if(u.begin(), u.end(), [](const auto &e) { return e.group == "Alan bank"; });
        const auto two = std::find_if(u.begin(), u.end(), [](const auto &e) { return e.group == "Two"; });
        check(proc.programCount() == before + 130 && bank != u.end() && sameParams(bank->program, programOf(0))
                  && two != u.end() && sameParams(two->program, programOf(5)),
              "the folder lists the bank's 128 programs and the MIDI file's two after the user's own");
    }
    {
        auto sysex = [](const std::vector<uint8_t> &b) { return juce::MidiMessage(b.data(), (int)b.size()); };
        const int before = proc.programCount();
        rv::P08Dump edit = dumps[10];
        edit.number = -1;
        send({sysex({0xF0, 0x7E, 0x7F, 0x06, 0x01, 0xF7}), sysex(rv::p08WriteSyx(edit))});
        const int at = proc.getCurrentProgram();
        check(proc.programCount() == before + 1 && at >= NFACTORY && sameParams(proc.currentProgram(), programOf(10))
                  && proc.userPrograms[(size_t)(at - NFACTORY)].file.getFileName().startsWith("Received "),
              "an edit buffer dump on the MIDI input is saved and plays at once; an inquiry is not saved");
        send({sysex(rv::p08WriteSyx(dumps[20])), sysex(rv::p08WriteSyx(dumps[21])), sysex(rv::p08WriteSyx(dumps[22]))});
        const size_t k = (size_t)(proc.getCurrentProgram() - NFACTORY);
        check(proc.programCount() == before + 4 && sameParams(proc.currentProgram(), programOf(20))
                  && proc.userPrograms[k].group.startsWith("Received ")
                  && sameParams(proc.userPrograms[k + 2].program, programOf(22)),
              "three program dumps in a row are saved as one bank file; the first plays at once");
    }
    {
        const auto p08Dir = ReevesProcessor::programFolder().getSiblingFile("08 SysEx");
        p08Dir.deleteRecursively();
        proc.setCurrentProgram(2);
        auto bytes = [](const juce::File &f) {
            juce::MemoryBlock mb;   /* (loadFileAsData appends) */
            f.loadFileAsData(mb);
            return mb;
        };
        const auto same = proc.writeProgram(proc.programName(), 2);
        const auto want = rv::p08WriteSyx(dumps[2]);
        check(same.program >= NFACTORY && same.losses.empty()
                  && bytes(same.p08File) == juce::MemoryBlock(want.data(), want.size()) && bytes(same.bankFile) == bank,
              "WRITE of an unchanged '08 program saves its own file, its '08 dump and the factory bank, byte for byte");
        proc.setValue(0, rv::L_FX_ON, 1);
        const auto fx = proc.writeProgram("WRITECHECK", 5);
        const auto single = bytes(fx.p08File), all = bytes(fx.bankFile);
        const auto mine = rv::p08ReadSyx((const uint8_t *)single.getData(), single.getSize());
        const auto inBank = rv::p08ReadSyx((const uint8_t *)all.getData(), all.getSize());
        const bool listed = std::any_of(fx.losses.begin(), fx.losses.end(),
                                        [](const std::string &l) { return l.rfind("A FX On/Off", 0) == 0; });
        const auto &kept = proc.userPrograms[(size_t)(fx.program - NFACTORY)].program;
        check(fx.program == proc.getCurrentProgram() && kept.layer[0][rv::L_FX_ON] == 1 && listed && mine.size() == 1
                  && inBank.size() == 128 && inBank[5].raw == mine[0].raw && inBank[2].raw == dumps[2].raw,
              "WRITE lists the '08 dump's losses (layer A's effect), puts the dump in its slot, and keeps the effect");
        proc.loadBasicProgram();
        const auto basic = proc.writeProgram("BASICCHECK", 0);
        check(basic.program >= NFACTORY && basic.p08File == juce::File()
                  && !p08Dir.getChildFile("BASICCHECK.syx").exists(),
              "WRITE of a program that did not come from an '08 saves no '08 dump");
    }
    auto ccs = [&](std::initializer_list<std::pair<int, int>> list) {
        juce::MidiBuffer m;
        for (const auto &[n, v] : list)
            m.addEvent(juce::MidiMessage::controllerEvent(1, n, v), 0);
        block(m);
        pump();
    };
    auto host = [&](int l, int p) { return (int)std::lround(proc.lp(l, p)->convertFrom0to1(proc.lp(l, p)->getValue())); };
    {
        proc.editLayer = 0;
        ccs({{102, 127}});
        check(proc.value(0, rv::L_CUTOFF) == 164 && host(0, rv::L_CUTOFF) == 164,
              "CC 102 (the chart's CUTOFF) 127 sets CUTOFF to 164; the host follows");
        proc.editLayer = 1;
        const int resoA = proc.value(0, rv::L_RESO);
        ccs({{103, 64}});
        check(proc.value(1, rv::L_RESO) == 64 && proc.value(0, rv::L_RESO) == resoA,
              "with layer B edited, CC 103 sets layer B's RESONANCE");
        proc.editLayer = 0;
    }
    {
        const juce::String reso = ReevesProcessor::layerId(0, rv::L_RESO);
        ccs({{102, 0}, {103, 10}});
        proc.midiCc.assignCc(reso, 102);
        ccs({{102, 127}});
        check(proc.value(0, rv::L_RESO) == 127 && host(0, rv::L_RESO) == 10 && proc.value(0, rv::L_CUTOFF) == 0,
              "a mapped CC 102 moves RESONANCE, not CUTOFF; the host's RESONANCE stays");
        juce::MemoryBlock st;
        proc.getStateInformation(st);
        proc.midiCc.assignCc(reso, -1);
        proc.setStateInformation(st.getData(), (int)st.getSize());
        check(proc.midiCc.assignment(reso) == 102, "the CC mapping comes back with the state");
        proc.midiCc.assignCc(reso, 6);
        ccs({{99, 0}, {98, 15}, {6, 0}, {38, 100}});
        check(proc.value(0, rv::L_CUTOFF) == 100 && host(0, rv::L_CUTOFF) == 100,
              "NRPN 15 sets CUTOFF to 100 with CC 6 mapped; the host follows");
        proc.midiCc.assignCc(reso, -1);
    }
    {
        ccs({{99, 16}, {98, 15}, {6, 1}, {38, 0}, {96, 0}});
        check(proc.value(1, rv::L_CUTOFF) == 129, "NRPN 2063 sets layer B's CUTOFF to 128, and CC 96 steps it to 129");
        ccs({{99, 1}, {98, 65}, {6, 0}, {38, 127}});
        check(proc.seqCopy(0).gated[0][1] == rv::GSEQ_REST, "NRPN 193 (127) makes step 2 of gated track 1 a rest");
        ccs({{101, 127}, {100, 127}, {6, 0}, {38, 5}});
        check(proc.seqCopy(0).gated[0][1] == rv::GSEQ_REST, "after the RPN null, data entry changes nothing");
    }
    {
        proc.loadBasicProgram();
        const float vol = proc.apvts.getRawParameterValue("volume")->load();
        auto level = [&](const juce::MidiMessage &msg) {   /* a held note's peak, after 20 blocks to settle */
            send({msg});
            float peak = 0.0f;
            for (int b = 0; b < 40; b++)
                if (const float m = block({}); b >= 20)
                    peak = juce::jmax(peak, m);
            return peak;
        };
        const float full = level(juce::MidiMessage::noteOn(1, 60, (juce::uint8)100));
        const float part = level(juce::MidiMessage::controllerEvent(1, 7, 64));
        const float back = level(juce::MidiMessage::controllerEvent(1, 121, 0));
        send({juce::MidiMessage::noteOff(1, 60)});
        check(std::abs(part / full - 64.0f * 64.0f / (127.0f * 127.0f)) < 0.02f && std::abs(back / full - 1.0f) < 0.02f
                  && proc.apvts.getRawParameterValue("volume")->load() == vol,
              "CC 7 at 64 scales a note by (64/127)^2 and CC 121 restores it; the master volume stays");
        proc.setValue(0, rv::L_BPM, 90);
        block({});
        check(proc.bpmNow.load() == 90.0f, "HOST SYNC with no host tempo plays the program's own BPM");
        proc.editLayer = 1;
        juce::MidiBuffer pc;
        pc.addEvent(juce::MidiMessage::programChange(1, 4), 0);
        block(pc);
        const bool midiReset = proc.editLayer.load() == 0;
        pump();
        proc.editLayer = 1;
        proc.setCurrentProgram(prog);
        check(midiReset && proc.editLayer.load() == 0, "a program change, from MIDI or the host, edits layer A");
    }
    {
        /* SINGLE with layer A silent: a note sounds only with EDIT LAYER B on */
        proc.loadBasicProgram();
        proc.setValue(0, rv::L_PGM_VOL, 0);
        auto peak = [&] {
            send({juce::MidiMessage::noteOn(1, 60, (juce::uint8)100)});
            float p = 0.0f;
            for (int b = 0; b < 20; b++)
                p = juce::jmax(p, block({}));
            send({juce::MidiMessage::noteOff(1, 60)});
            return p;
        };
        const float a = peak();
        proc.editLayer = 1;
        const float b = peak();
        check(a < 0.01f * b && b > 0.01f && proc.progValue(rv::G_EDIT_B) == 1,   /* (A 40 dB under B) */
              "in SINGLE, EDIT LAYER B plays layer B alone; the host's edit_b follows");
        proc.setProgValue(rv::G_EDIT_B, 0);
        block({});
        const bool hostMoves = proc.editLayer.load() == 0;
        proc.editLayer = 1;
        send({});
        proc.setCurrentProgram(prog);
        send({});
        check(hostMoves && proc.editLayer.load() == 0 && proc.progValue(rv::G_EDIT_B) == 0,
              "the host's edit_b sets EDIT LAYER, and a recalled program sets both to layer A");
    }
    {
        /* Pressure +24 to cutoff, and TRANSPOSE +1: key 48 plays note 60 */
        proc.loadBasicProgram();
        proc.setValue(0, rv::L_CUTOFF, 60);
        proc.setValue(0, rv::L_POLE4, 0);
        proc.setValue(0, rv::L_AT_AMT, 127 + 24);
        proc.setValue(0, rv::L_AT_DST, rv::MD_CUTOFF);
        auto *tr = proc.apvts.getParameter("transpose");
        tr->setValueNotifyingHost(tr->convertTo0to1(1.0f));
        auto level = [&](std::initializer_list<juce::MidiMessage> list) {   /* the peak 20 blocks after list */
            send(list);
            float peak = 0.0f;
            for (int b = 0; b < 40; b++)
                if (const float m = block({}); b >= 20)
                    peak = juce::jmax(peak, m);
            return peak;
        };
        level({juce::MidiMessage::noteOn(1, 48, (juce::uint8)100)});
        const float held = level({});            /* (past the amp envelope's decay) */
        const float other = level({juce::MidiMessage::aftertouchChange(1, 50, 127)});
        const float own = level({juce::MidiMessage::aftertouchChange(1, 48, 127)});
        const float cleared = level({juce::MidiMessage::controllerEvent(1, 121, 0)});
        const float bright = level({juce::MidiMessage::controllerEvent(1, 74, 127)});
        const float back = level({juce::MidiMessage::controllerEvent(1, 121, 0)});
        send({juce::MidiMessage::noteOff(1, 48)});
        tr->setValueNotifyingHost(tr->convertTo0to1(0.0f));
        check(std::abs(other / held - 1.0f) < 0.02f && own > 1.5f * held && std::abs(cleared / held - 1.0f) < 0.02f,
              "with TRANSPOSE, poly pressure reaches the held key's note and no other; CC 121 clears it");
        check(bright > 1.5f * held && std::abs(back / held - 1.0f) < 0.02f,
              "CC 74 at 127 opens the filter, and CC 121 closes it again");
    }
    {
        /* a program change while PLAY runs (Rev2 UG 1.2.4 p.46): PLAY goes on, in both layers of a STACK */
        proc.loadBasicProgram();
        record(0, 48);
        const int single = proc.writeProgram("PLAYSINGLE", 0).program;
        proc.setProgValue(rv::G_LAYER_MODE, rv::LM_STACK);
        record(1, 55);
        const int stack = proc.writeProgram("PLAYSTACK", 0).program;
        auto change = [&](int index) {   /* bank select and a program change, from MIDI */
            send({juce::MidiMessage::controllerEvent(1, 0, 0), juce::MidiMessage::controllerEvent(1, 32, index / 128),
                  juce::MidiMessage::programChange(1, index % 128)});
            send({});
        };
        auto playing = [&](bool stacked) {   /* A plays, B when stacked, and the host's seq_on shows it */
            return proc.seqStepNow[0].load() >= 0 && (proc.seqStepNow[1].load() >= 0) == stacked
                   && host(0, rv::L_SEQ_ON) == 1 && host(1, rv::L_SEQ_ON) == (int)stacked;
        };
        proc.setCurrentProgram(single);
        proc.command(ReevesProcessor::C_PLAY, 0, 0, 0, 1);
        send({});
        change(stack);
        const bool midiStack = playing(true);
        change(single);
        check(midiStack && playing(false),
              "a MIDI program change while PLAY runs: a STACK plays both layers, then SINGLE layer A; seq_on follows");
        proc.setCurrentProgram(stack);
        send({});
        const bool hostStack = playing(true);
        proc.setCurrentProgram(single);
        send({});
        check(hostStack && playing(false),
              "a host program change while PLAY runs: a STACK plays both layers, then SINGLE layer A; seq_on follows");
        proc.command(ReevesProcessor::C_PLAY, 0, 0, 0, 0);
        send({});
    }
    {
        /* PLAY off turns the arp off too (Rev2 UG 1.2.4 p.46), in the host as well; a recall turns it back on */
        proc.loadBasicProgram();
        proc.setValue(0, rv::L_ARP_ON, 1);
        const int arp = proc.writeProgram("PLAYARP", 0).program;
        proc.command(ReevesProcessor::C_PLAY, 0, 0, 0, 1);
        send({});
        proc.command(ReevesProcessor::C_PLAY, 0, 0, 0, 0);
        send({});
        const bool panelOff = host(0, rv::L_SEQ_ON) == 0 && host(0, rv::L_ARP_ON) == 0;
        proc.setCurrentProgram(arp);
        send({});
        check(panelOff && host(0, rv::L_ARP_ON) == 1,
              "PLAY off from the panel turns the arp off; a recall turns it on");
        proc.setValue(0, rv::L_SEQ_ON, 1);
        send({});
        proc.setValue(0, rv::L_SEQ_ON, 0);
        send({});
        const bool hostOff = host(0, rv::L_ARP_ON) == 0;
        proc.setCurrentProgram(arp);
        send({});
        check(hostOff && host(0, rv::L_ARP_ON) == 1,
              "PLAY off from the host's seq_on turns the arp off; a recall turns it on");
    }
    {
        /* estimate: a project saved with PLAY on restores with PLAY on */
        proc.loadBasicProgram();
        record(0, 48);
        proc.command(ReevesProcessor::C_PLAY, 0, 0, 0, 1);
        send({});
        juce::MemoryBlock st;
        proc.getStateInformation(st);
        proc.command(ReevesProcessor::C_PLAY, 0, 0, 0, 0);
        send({});
        proc.setStateInformation(st.getData(), (int)st.getSize());
        send({});
        check(proc.seqStepNow[0].load() >= 0 && host(0, rv::L_SEQ_ON) == 1,
              "a state saved with PLAY on restores with PLAY on");
        proc.command(ReevesProcessor::C_PLAY, 0, 0, 0, 0);
        send({});
    }
    {
        /* RECORD held while PLAY runs (Rev2 UG 1.2.4 p.48): a key transposes the sequence from middle C */
        proc.loadBasicProgram();
        proc.setValue(0, rv::L_O1_SHAPE, rv::SH_TRI);
        proc.setValue(0, rv::L_AREL, 0);
        proc.setValue(0, rv::L_BPM, 30);
        proc.setValue(0, rv::L_DIVIDE, rv::DV_QUARTER);
        ccs({{99, 127}, {98, 127}, {6, 0}, {38, 1}});   /* (NRPN 16383 on with PLAY off: RECORD, so the key records) */
        send({juce::MidiMessage::noteOn(1, 48, (juce::uint8)100), juce::MidiMessage::noteOff(1, 48),
              juce::MidiMessage::controllerEvent(1, 38, 0)});
        proc.command(ReevesProcessor::C_PLAY, 0, 0, 0, 1);
        block({});
        auto stepNote = [&] {   /* the next step's note, from its zero crossings; it returns once the note dies away */
            while (!proc.beatLed[0].load())   /* (a quarter-note step starts with the beat) */
                block({});
            constexpr int blocks = 90;   /* (0.96 s of the step's 1 s gate) */
            int crossings = 0;
            float last = 0.0f;
            for (int b = 0; b < blocks; b++) {
                block({});
                for (int i = 0; i < 512; i++) {
                    crossings += (buf.getSample(0, i) >= 0.0f) != (last >= 0.0f);
                    last = buf.getSample(0, i);
                }
            }
            while (proc.beatLed[0].load() || buf.getMagnitude(0, 512) > 1e-5f)
                block({});
            return (int)std::lround(69.0 + 12.0 * std::log2(crossings * 48000.0 / (2.0 * blocks * 512) / 440.0));
        };
        const int start = stepNote();
        record(0, 55);
        send({juce::MidiMessage::noteOn(1, 67, (juce::uint8)100), juce::MidiMessage::noteOff(1, 67)});
        const int panel = stepNote();
        ccs({{99, 127}, {98, 127}, {6, 0}, {38, 1}});
        send({juce::MidiMessage::noteOn(1, 64, (juce::uint8)100), juce::MidiMessage::noteOff(1, 64)});
        const float held = buf.getMagnitude(0, 512);   /* (the gate is shut: only the key could sound) */
        send({juce::MidiMessage::controllerEvent(1, 38, 0), juce::MidiMessage::noteOn(1, 72, (juce::uint8)100),
              juce::MidiMessage::noteOff(1, 72)});
        const int nrpn = stepNote();
        proc.command(ReevesProcessor::C_PLAY, 0, 0, 0, 0);
        send({});
        check(start == 48 && panel == 43,
              "RECORD down, key 55 and RECORD up from the panel move the sequence's 48 to 43; a key after does not");
        check(nrpn == 52 && held < 1e-4f,
              "NRPN 16383 on, key 64 and off move the sequence to 52, and the key is silent; a key after does not");
    }
    {
        /* Phase 0 & Suite regression checks: OOB PC bounds-check, CC 120/123 panic with CC mappings,
         * CC 121 clears midiCc performance overrides, param lock blocks CC chart, Layer A/B copy+swap,
         * Undo/Redo, A/B Compare, ExtendedSettings state round-trip, PatchBankManager, Arp MIDI Out. */
        proc.setCurrentProgram(3);
        proc.editLayer = 1;
        send({juce::MidiMessage::controllerEvent(1, 0, 12), juce::MidiMessage::controllerEvent(1, 32, 12),
              juce::MidiMessage::programChange(1, 127)});
        check(proc.getCurrentProgram() == 3 && proc.editLayer.load() == 1,
              "out-of-bounds MIDI program change does not mutate editLayer or program");
        send({juce::MidiMessage::controllerEvent(1, 0, 0), juce::MidiMessage::controllerEvent(1, 32, 0)});
        proc.editLayer = 0;

        /* CC 120/123 still silence audio even if mapped to a parameter, and CC 121 clears performance override */
        const auto cutId = ReevesProcessor::layerId(0, rv::L_CUTOFF);
        proc.loadBasicProgram();
        proc.setValue(0, rv::L_CUTOFF, 100);
        proc.midiCc.assignCc(cutId, 120);
        send({juce::MidiMessage::noteOn(1, 60, (juce::uint8)110)});
        for (int b = 0; b < 6; ++b) block({});
        send({juce::MidiMessage::controllerEvent(1, 120, 0)});
        const float afterPanic = block({});
        proc.midiCc.assignCc(cutId, 71);
        ccs({{71, 20}});
        const int overridden = proc.value(0, rv::L_CUTOFF);
        ccs({{121, 0}});
        const int resetVal = proc.value(0, rv::L_CUTOFF);
        proc.midiCc.assignCc(cutId, -1);
        check(afterPanic < 1e-5f && overridden != 100 && resetVal == 100,
              "CC 120 panic runs even when mapped and CC 121 clears midiCc performance overrides");

        /* Regression: C_PANIC + reset() must NOT inject stale MidiKeyboardState NoteOff on next block */
        send({juce::MidiMessage::noteOn(1, 60, (juce::uint8)110)});
        block({});
        proc.command(ReevesProcessor::C_PANIC, 0, 0, 0, 0);
        block({});
        juce::MidiBuffer nextNote;
        nextNote.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)110), 0);
        float postPanicPeak = block(nextNote);
        for (int b = 0; b < 3; ++b) postPanicPeak = juce::jmax(postPanicPeak, block({}));
        send({juce::MidiMessage::noteOff(1, 60)});
        block({});
        check(postPanicPeak > 0.005f, "Note-On immediately after C_PANIC sounds cleanly (keyboardState.reset() fix)");

        /* Parameter lock blocks CC chart writes */
        proc.setValue(0, rv::L_CUTOFF, 90);
        proc.midiCc.setLocked(cutId, true);
        ccs({{102, 127}});
        const bool lockedHeld = proc.value(0, rv::L_CUTOFF) == 90;
        proc.midiCc.setLocked(cutId, false);
        check(lockedHeld, "locked parameter ignores hardware CC chart writes");

        /* Layer A <-> B copy & swap */
        proc.loadBasicProgram();
        proc.setValue(0, rv::L_CUTOFF, 42);
        proc.setValue(1, rv::L_CUTOFF, 133);
        proc.copyLayer(0, 1);
        const bool copiedOk = proc.value(1, rv::L_CUTOFF) == 42;
        proc.setValue(1, rv::L_CUTOFF, 111);
        proc.swapLayers();
        const bool swappedOk = proc.value(0, rv::L_CUTOFF) == 111 && proc.value(1, rv::L_CUTOFF) == 42;
        check(copiedOk && swappedOk, "Layer copy A->B and swap A<->B preserve layer parameters");

        /* Undo / Redo + A/B Compare + ExtendedSettings round-trip */
        proc.undoMgr.reset(proc.currentProgram().name[0] ? juce::MemoryBlock() : juce::MemoryBlock());
        proc.setCurrentProgram(0);
        proc.setValue(0, rv::L_CUTOFF, 55);
        proc.setValue(0, rv::L_CUTOFF, 120);
        const bool didUndo = proc.performUndo() && proc.value(0, rv::L_CUTOFF) == 55;
        const bool didRedo = proc.performRedo() && proc.value(0, rv::L_CUTOFF) == 120;
        check(didUndo && didRedo, "Undo and Redo round-trip discrete parameter edits");

        proc.selectAbSlot(0);
        proc.setValue(0, rv::L_CUTOFF, 33);
        proc.selectAbSlot(1);
        proc.setValue(0, rv::L_CUTOFF, 144);
        proc.selectAbSlot(0);
        const bool abOk = proc.value(0, rv::L_CUTOFF) == 33;
        auto es = proc.extendedSettings;
        es.rt.ignoreProgramChange = true;
        es.rt.limiterMode = static_cast<int>(suite::SafetyLimiter::Mode::Brickwall);
        es.rt.postFx.enabled = true;
        proc.applyExtendedSettings(es);
        juce::MemoryBlock st;
        proc.getStateInformation(st);
        es.rt.ignoreProgramChange = false;
        es.rt.postFx.enabled = false;
        proc.applyExtendedSettings(es);
        proc.setStateInformation(st.getData(), (int)st.getSize());
        const bool extRestored = proc.extendedSettings.rt.ignoreProgramChange
            && proc.extendedSettings.rt.limiterMode == static_cast<int>(suite::SafetyLimiter::Mode::Brickwall)
            && proc.extendedSettings.rt.postFx.enabled;
        es.rt.ignoreProgramChange = false;
        es.rt.limiterMode = static_cast<int>(suite::SafetyLimiter::Mode::SoftClip);
        es.rt.postFx.enabled = false;
        proc.applyExtendedSettings(es);
        check(abOk && extRestored, "A/B compare and ExtendedSettings round-trip through DAW state");

        /* Arp MIDI Output emitted in processBlock */
        proc.loadBasicProgram();
        proc.setValue(0, rv::L_ARP_ON, 1);
        juce::MidiBuffer arpMidi;
        arpMidi.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)100), 0);
        buf.clear();
        proc.processBlock(buf, arpMidi);
        int outNotes = 0;
        for (const auto meta : arpMidi)
            if (meta.getMessage().isNoteOn())
                ++outNotes;
        proc.command(ReevesProcessor::C_PANIC);
        block({});
        check(outNotes > 0, "arpeggiator emits MIDI Note-On events on plugin MIDI output");

        /* Interactive MIDI Learn: CC 120/121/123 ignored, CC 64 learned & applied immediately, flushHostNotification(), unlearn */
        {
            const auto learnId = ReevesProcessor::layerId(0, rv::L_CUTOFF);
            proc.loadBasicProgram();
            proc.setValue(0, rv::L_CUTOFF, 90);
            proc.midiCc.assignCc(learnId, -1);
            proc.midiCc.startLearn(learnId);
            const bool armed = proc.midiCc.isLearning(learnId) && proc.midiCc.learningDisplayName() == "A Cutoff";

            juce::MidiBuffer modeMsgs;
            modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 120, 0), 0);
            modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 121, 0), 4);
            modeMsgs.addEvent(juce::MidiMessage::controllerEvent(1, 123, 0), 8);
            block(modeMsgs);
            const bool ignoredMode = proc.midiCc.isLearning(learnId) && proc.midiCc.assignment(learnId) == -1;

            juce::MidiBuffer learnCc64;
            learnCc64.addEvent(juce::MidiMessage::controllerEvent(1, 64, 0), 0);
            block(learnCc64);
            const bool bound64 = !proc.midiCc.isLearning() && proc.midiCc.assignment(learnId) == 64;
            const bool appliedNow = proc.value(0, rv::L_CUTOFF) == 0;
            const bool hostNotified = proc.midiCc.flushHostNotification() && !proc.midiCc.flushHostNotification();

            proc.midiCc.assignCc(learnId, -1);
            block({});
            const bool unlearned = proc.midiCc.assignment(learnId) == -1 && proc.value(0, rv::L_CUTOFF) == 90;

            /* Unmapped CC 64 resumes holding sustain pedal */
            juce::MidiBuffer susHold;
            susHold.addEvent(juce::MidiMessage::controllerEvent(1, 64, 127), 0);
            susHold.addEvent(juce::MidiMessage::noteOn(1, 60, (juce::uint8)100), 2);
            susHold.addEvent(juce::MidiMessage::noteOff(1, 60), 64);
            block(susHold);
            float susPeak = 0.0f;
            for (int b = 0; b < 30; ++b)
                susPeak = block({});
            juce::MidiBuffer susUp;
            susUp.addEvent(juce::MidiMessage::controllerEvent(1, 64, 0), 0);
            block(susUp);
            proc.command(ReevesProcessor::C_PANIC);
            block({});
            check(armed && ignoredMode && bound64 && appliedNow && hostNotified && unlearned && susPeak > 0.005f,
                  "MIDI Learn ignores CC 120/121/123, binds and applies CC 64 immediately, flushes host notification, and restores sustain after unlearn");
        }
    }
    std::printf("host checks: %d failed\n", fails);
    }

    if (num.size() > 2)                          /* (after the host checks, which leave layer A) */
        proc.editLayer = (int)num[2];
    std::unique_ptr<juce::AudioProcessorEditor> ed(proc.createEditor());
    ed->setSize(ReevesPanel::W, ReevesPanel::H + ReevesEditor::kToolbarH + ReevesEditor::kHoverBarH);
    ReevesPanel *panel = nullptr;
    for (auto *c : ed->getChildren())            /* (the zoom's and the tips' parts come first) */
        if (auto *p = dynamic_cast<ReevesPanel *>(c))
            panel = p;
    const auto params = proc.getParameters();
    std::vector<float> kept;
    for (auto *q : params)
        kept.push_back(q->getValue());
    const int keptLayer = proc.editLayer;
    const int picks[4] = {panel->lfoSel, panel->modSlot, panel->track, panel->step};
    if (!shotOnly) {
    {
        /* PREV from the first program goes round to the last, NEXT back to the first; NEXT held repeats */
        auto *prev = panel->findChildWithID("PREV");
        auto *next = panel->findChildWithID("NEXT");
        proc.setCurrentProgram(0);
        press(*prev, false, {});
        check(proc.getCurrentProgram() == proc.programCount() - 1,
              "PREV from the first program goes round to the last");
        press(*next, false, {});
        check(proc.getCurrentProgram() == 0, "NEXT from the last program goes round to the first");
        next->mouseDown(mouseAt(*next, 0.0f, false));
        juce::MessageManager::getInstance()->runDispatchLoopUntil(1000);
        next->mouseUp(mouseAt(*next, 0.0f, false));
        check(proc.getCurrentProgram() >= 4, "NEXT held a second steps on by itself");
    }
    proc.setCurrentProgram(prog);
    {
        /* a right-click or Alt-click on the layer pill or a Layer key opens the G_EDIT_B menu and keeps the layer.
         * Only G_EDIT_B is locked, so only its menu shows Lock Param ticked. */
        auto opensLockedMenu = [](juce::Component &c, int mods) {
            auto &desk = juce::Desktop::getInstance();
            const int windows = desk.getNumComponents();
            c.mouseDown(mouseAt(c, 0.0f, false, mods));
            if (desk.getNumComponents() == windows)
                return false;
            for (auto *item : desk.getComponent(desk.getNumComponents() - 1)->getChildren())   /* (the new menu) */
                if (auto *h = item->getAccessibilityHandler(); h != nullptr && h->getTitle() == "Lock Param")
                    return h->getCurrentState().isChecked();
            return false;
        };
        const int rightClick = juce::ModifierKeys::rightButtonModifier;
        const int altClick = juce::ModifierKeys::leftButtonModifier | juce::ModifierKeys::altModifier;
        const auto editB = proc.pp(rv::G_EDIT_B)->paramID;
        proc.midiCc.setLocked(editB, true);
        panel->showView(1);
        bool opens = true, keeps = true;
        for (const char *id : {"EditStatus", "Layer A", "Layer B"})
            for (const int mods : {rightClick, altClick}) {
                auto *c = panel->findChildWithID(id);
                const int layer = panel->layer();
                const bool opened = c != nullptr && opensLockedMenu(*c, mods);
                juce::PopupMenu::dismissAllActiveMenus();
                pump();
                const bool kept = panel->layer() == layer;
                if (!opened || !kept)
                    std::printf("  %s, %s:%s%s\n", id, mods == rightClick ? "right-click" : "Alt-click",
                                c == nullptr ? " not found" : (opened ? "" : " no G_EDIT_B menu"),
                                kept ? "" : " the layer changed");
                opens = opens && opened;
                keeps = keeps && kept;
            }
        proc.midiCc.setLocked(editB, false);
        panel->showView(0);
        check(opens, "a right-click or Alt-click on the layer pill or a Layer key opens the G_EDIT_B menu");
        check(keeps, "a right-click or Alt-click on the layer pill or a Layer key keeps the layer");
    }
    {
        /* every knob and encoder dragged, every key clicked, on each page for both layers (the page's layer
         * buttons switch them): each must change what it sets. The knobs, the keys and the layer buttons must
         * reach every parameter, and the step grid must write the layer's sequence. */
        const auto nParams = (size_t)proc.getParameters().size();
        std::vector<bool> reached(nParams);
        /* press c; true if the press moves the state. With reach, each parameter it moves counts as reached. */
        auto drive = [&](juce::Component &c, bool drag, bool reach) {
            const auto before = state(proc, *panel);
            press(c, drag, [&] { return state(proc, *panel) != before; });
            const auto after = state(proc, *panel);
            for (size_t i = 0; reach && i < nParams; i++)
                if (after[i] != before[i])
                    reached[i] = true;
            return after != before;
        };
        const juce::StringArray kinds{"knob", "encoder", "key"};
        const char *const pageName[4] = {"FRONT", "EDIT Osc / Filter / Amp", "EDIT LFO / Mod / FX",
                                         "EDIT Seq / Arp / Global"};
        int all = 0, moved = 0;
        for (int v = 0; v < 4; v++) {
            panel->showView(v);
            for (int l = 0; l < 2; l++) {
                juce::String layerButton = "Edit Layer B";
                if (v > 0)
                    layerButton = l ? "Layer B" : "Layer A";
                if (panel->layer() != l)
                    drive(*panel->findChildWithID(layerButton), false, true);
                int n[3] = {}, m[3] = {};
                for (auto *c : panel->getChildren()) {
                    const int kind = kinds.indexOf(c->getComponentID());
                    if (kind < 0 || !c->isVisible())
                        continue;
                    n[kind]++;
                    m[kind] += drive(*c, kind < 2, kind != 1) ? 1 : 0;
                    if (panel->layer() != l)        /* (PROGRAM and BANK recall a program, which edits layer A) */
                        drive(*panel->findChildWithID(layerButton), false, true);
                }
                std::printf("  %s, layer %c: %d of %d knobs, %d of %d encoders, %d of %d keys changed what they set\n",
                            pageName[v], "AB"[l], m[0], n[0], m[1], n[1], m[2], n[2]);
                all += n[0] + n[1] + n[2];
                moved += m[0] + m[1] + m[2];
                auto *grid = panel->findChildWithID("steps");
                if (grid == nullptr || !grid->isVisible())
                    continue;
                const auto seq = proc.seqCopy(l);
                auto written = [&] {
                    block({});
                    const auto now = proc.seqCopy(l);
                    return std::memcmp(&now, &seq, sizeof now) != 0;
                };
                press(*grid, true, written);
                check(written(), l ? "the step grid writes layer B's gated sequence"
                                   : "the step grid writes layer A's gated sequence");
            }
        }
        juce::PopupMenu::dismissAllActiveMenus();
        pump();
        check(all > 0 && moved == all,
              "every knob, encoder and key changes what it sets, on both pages for both layers");
        size_t missing = 0;
        for (size_t i = 0; i < nParams; i++)
            if (!reached[i]) {
                std::printf("  no control moves %s\n", proc.getParameters()[(int)i]->getName(40).toRawUTF8());
                missing++;
            }
        std::printf("  %d of %d parameters have a control that moves them\n", (int)(nParams - missing), (int)nParams);
        check(missing == 0 && nParams == 2 * rv::NLAYER + rv::NPROGRAM + 5,
              "every parameter (both layers', the program's three, the plugin's five) has a control");
        auto *analogBtn = panel->findChildWithID("ANALOG");
        check(analogBtn != nullptr, "top-strip ANALOG unison button exists");
        if (analogBtn != nullptr) {
            const int startModel = proc.extendedSettings.rt.unisonModel;
            press(*analogBtn, false, {});
            const int m1 = proc.extendedSettings.rt.unisonModel;
            press(*analogBtn, false, {});
            const int m2 = proc.extendedSettings.rt.unisonModel;
            press(*analogBtn, false, {});
            const int m3 = proc.extendedSettings.rt.unisonModel;
            check(startModel == 1 && m1 == 2 && m2 == 0 && m3 == 1,
                  "ANALOG button cycles Analog 60% -> Analog Full -> Classic -> Analog 60%");
        }
        auto *pw = panel->findChildWithID("wheel:pitch");
        auto *mw = panel->findChildWithID("wheel:mod");
        auto *kb = panel->findChildWithID("keyboard:rev2");
        check(pw != nullptr && mw != nullptr && kb != nullptr, "pitch wheel, mod wheel, and 61-key keyboard exist");
        if (pw != nullptr && mw != nullptr && kb != nullptr) {
            pw->mouseDown(mouseAt(*pw, 0.0f, false));
            pw->mouseDrag(mouseAt(*pw, 50.0f, true));
            const float bent = proc.pitchBendNow.load();
            pw->mouseUp(mouseAt(*pw, 50.0f, false));
            check(bent > 0.25f && std::abs(proc.pitchBendNow.load()) < 0.01f,
                  "pitch wheel bends up on drag and spring-returns to center on release");

            mw->mouseDown(mouseAt(*mw, 0.0f, false));
            mw->mouseDrag(mouseAt(*mw, 60.0f, true));
            mw->mouseUp(mouseAt(*mw, 60.0f, false));
            const float modHeld = proc.modWheelNow.load();
            mw->mouseDoubleClick(mouseAt(*mw, 0.0f, false));
            check(modHeld > 0.25f && proc.modWheelNow.load() < 0.01f,
                  "mod wheel holds value on release and resets on double-click");

            const auto t = juce::Time::getCurrentTime();
            const juce::Point<float> keyPt((float)kb->getWidth() * 0.42f, (float)kb->getHeight() * 0.82f);
            const auto src = juce::Desktop::getInstance().getMainMouseSource();
            const auto left = juce::ModifierKeys(juce::ModifierKeys::leftButtonModifier);
            kb->mouseDown(juce::MouseEvent(src, keyPt, left, 0.0f, 0, 0, 0, 0, kb, kb, t, keyPt, t, 1, false));
            float kbPeak = 0.0f;
            for (int b = 0; b < 30; b++)
                kbPeak = juce::jmax(kbPeak, block({}));
            kb->mouseUp(juce::MouseEvent(src, keyPt, left, 0.0f, 0, 0, 0, 0, kb, kb, t, keyPt, t, 1, false));
            for (int b = 0; b < 10; b++)
                block({});
            check(kbPeak > 0.01f, "clicking the 61-key keyboard sounds audio through processBlock");
        }
    }
    {
        /* every factory name, parameter name and value text in its slots, through ReevesPanel::fit as line() draws
         * it: no ellipsis */
        std::set<juce::String> names, values;
        juce::String longest;
        for (int i = 0; i < NFACTORY; i++) {
            const auto name = proc.getProgramName(i).fromFirstOccurrenceOf(" ", false, false);
            names.insert(name);
            if (name.length() > longest.length())
                longest = name;
        }
        for (int p = 0; p < rv::NLAYER; p++) {
            names.insert(rv::LAYER[p].name);
            for (int v = rv::LAYER[p].lo; v <= rv::LAYER[p].hi; v++)
                values.insert(panel->valueText(0, p, v));
        }
        values.insert(std::begin(rv::LFOSYNC_NAME), std::end(rv::LFOSYNC_NAME));
        for (const char *d : rv::MODDST_NAME)
            names.insert("Track 4  " + juce::String(d));
        std::vector<ReevesPanel::Entry> entries;
        for (const auto page : {ReevesPanel::P_MISC, ReevesPanel::P_MOD, ReevesPanel::P_ARP, ReevesPanel::P_GSEQ,
                                ReevesPanel::P_GLOBAL}) {
            panel->openPage(page);
            const auto es = panel->entries();
            entries.insert(entries.end(), es.begin(), es.end());
        }
        for (const auto &e : entries) {
            names.insert(e.label);
            for (int v = e.lo; v <= e.hi; v++)
                values.insert(e.text(v));
        }
        for (int i = 2 * rv::NLAYER; i < params.size(); i++) {
            const auto *q = params[i];
            const int steps = q->getNumSteps();
            const int n = steps < juce::AudioProcessor::getDefaultNumParameterSteps() ? steps : 101;
            names.insert(q->getName(30));
            for (int v = 0; v < n; v++)
                values.insert(q->getText((float)v / (float)(n - 1), 20));
        }
        int smaller = 0, shortForm = 0;
        juce::StringArray cut;
        const auto tally = [&](const juce::String &t, rvui::Face f, float cap, float w) {
            const auto fit = ReevesPanel::fit(t, f, cap, w);
            smaller += fit.cap < cap ? 1 : 0;
            shortForm += fit.text != t && !fit.cut ? 1 : 0;
            if (fit.cut)
                cut.addIfNotAlreadyThere(t);
        };
        for (const auto &t : names)
            tally(t, rvui::Face::oled, 2.62f, ReevesPanel::TEXT_W);
        for (const auto &t : values) {
            tally(t, rvui::Face::oled, 2.62f, ReevesPanel::READOUT_W);
            tally(t, rvui::Face::condensed, 3.4f, ReevesPanel::TEXT_W);
            tally(t, rvui::Face::condensed, 4.2f, ReevesPanel::TEXT_W);
        }
        std::printf("  %d names and %d value texts in their slots: %d set smaller, %d in a short form, %d cut: %s\n",
                    (int)names.size(), (int)values.size(), smaller, shortForm, cut.size(),
                    cut.joinIntoString(" | ").toRawUTF8());
        check(cut.isEmpty(),
              "every factory name, parameter name and value text fits its slots whole or in a short form");

        /* the longest factory name and as many W's as a name holds, on the display at 1, 0.75, 0.5 and 0.4: no ink
         * in the glass's outer columns (a line too wide would run into them) */
        const auto keptName = proc.programName();
        auto *oled = panel->oledView;
        bool inside = true;
        for (const auto &name : {longest, juce::String::repeatedString("W", rv::NAME_LEN - 1)})
            for (const float s : {1.0f, 0.75f, 0.5f, 0.4f}) {
                proc.setProgramName(name);
                dynamic_cast<ReevesPanel::Live *>(oled)->poll();
                const auto img = oled->createComponentSnapshot(oled->getLocalBounds(), true, s);
                for (int y = 0; y < img.getHeight(); y++)
                    for (const int x : {0, img.getWidth() - 1})
                        inside = inside && img.getPixelAt(x, y).getFloatAlpha() < 0.25f;
            }
        proc.setProgramName(keptName);
        std::printf("  on the display: \"%s\" (%d characters) and %d W's\n", longest.toRawUTF8(), longest.length(),
                    rv::NAME_LEN - 1);
        check(inside, "the longest names stay inside the display's glass at 1, 0.75, 0.5 and 0.4");
    }
    {
        /* FRONT's and EDIT's RECORD keys (Rev2 UG 1.2.4 p.48) */
        const int l = panel->layer();
        proc.loadBasicProgram();
        record(l, 48);
        bool held = true, toggles = true;
        for (const int v : {0, 3}) {
            panel->showView(v);
            juce::Component *key = nullptr;
            for (auto *c : panel->getChildren())
                if (c->getComponentID() == "RECORD" && c->isVisible())
                    key = c;
            proc.command(ReevesProcessor::C_PLAY, l, 0, 0, 1);
            key->mouseDown(mouseAt(*key, 0.0f, false));
            block({});
            const bool down = proc.recHold.load();
            key->mouseUp(mouseAt(*key, 0.0f, false));
            block({});
            held = held && down && !proc.recHold.load();
            proc.command(ReevesProcessor::C_PLAY, l, 0, 0, 0);
            press(*key, false, {});
            block({});
            const bool on = proc.recording[l].load();
            press(*key, false, {});
            block({});
            toggles = toggles && on && !proc.recording[l].load();
        }
        check(held, "while PLAY runs, FRONT's and EDIT's RECORD hold only while they are down");
        check(toggles, "with PLAY off, a click on RECORD turns recording on, and the next click turns it off");
    }
    {   /* a tooltip's line describes its own control, not another one with the same last word */
        juce::TooltipWindow *tips = nullptr;
        for (auto *c : ed->getChildren())
            if (auto *t = dynamic_cast<juce::TooltipWindow *>(c))
                tips = t;
        /* the lines of the controls on a view whose tooltip names them */
        auto linesOf = [&](int view, const juce::String &name) {
            panel->showView(view);
            juce::StringArray lines;
            for (auto *c : panel->getChildren()) {
                const auto t = tips != nullptr && c->isVisible() ? tips->getTipFor(*c) : juce::String();
                if (t.upToFirstOccurrenceOf("\n", false, false) == name)
                    lines.addIfNotAlreadyThere(t.fromFirstOccurrenceOf("\n", false, false));
            }
            return lines.joinIntoString(" | ");
        };
        const struct { int view; const char *name, *line; } want[] = {
            {0, "STACK A+B", "Layer A and Layer B play together."},
            {0, "CLK SYNC", "In time."}, {0, "KEY SYNC", "Restarts the LFO on each note."}, {0, "SYNC", "Hard sync."},
            {2, "LFO 1 CLOCK SYNC", "In time."}, {2, "FX CLOCK SYNC", "In time."}, {2, "LFO 1 KEY SYNC", "Restarts the LFO on each note."},
            {1, "MODE", "Fixed rate or fixed time, each with an A version."}, {1, "PAN MOD MODE", "Stereo voice panning order."},
            {1, "KEY MODE", "Which held note plays: low, high or last, with or without retrigger."},
            {3, "SEQ MODE", "Normal, no reset, no gate, no gate/reset, key step."}, {3, "ARP MODE", "Up, down, up+down, random, assign."},
            {3, "LAYER MODE", "Single, Stack A+B, or Split A|B layer routing."},
            {1, "OSC / FILTER / AMP", "Oscillators, glide, misc, filter, amplifier, and aux envelope."},
            {1, "LFO / MOD / FX", "All 4 LFOs, 8 mod slots, controllers, and effect."},
            {1, "SEQ / ARP / GLOBAL", "Gated and poly sequencers, clock, arp, layers, and global settings."},
            {3, "TRANSPOSE", "Keyboard transpose in octaves."},
            {0, "ON/OFF", "On / off."}, {2, "ON/OFF", "On / off."}, {2, "FX ON/OFF", "On / off."},
            {0, "KEYBOARD", "61-key Prophet Rev2 keyboard (C1 to C6); click or drag to play."},
            {0, "ARP MODE", "Up, down, up+down, random, assign."},
            {0, "SEQ MODE", "Normal, no reset, no gate, no gate/reset, key step."},
            {0, "EFFECT CLK SYNC", "Delay in time."},
            {0, "HOLD", "Latch held notes, arpeggio, or sequence after releasing keys."},
            {0, "LFO 1", "Select LFO 1 for front-panel editing."},
            {0, "LFO 4", "Select LFO 4 for front-panel editing."},
            {0, "LFO 1 LED", "Live modulation pulse for LFO 1."},
            {0, "PARAM 1", "Primary effect control (delay time, rate, decay, or cutoff)."},
            {0, "PARAM 2", "Secondary effect control (feedback, depth, tone, or drive)."},
            {1, "OSC 1 KEY ON/OFF", "Oscillator follows keyboard pitch."},
            {1, "PITCHBEND RANGE", "Pitch bend depth in semitones."},
            {3, "ARP RANGE", "Arpeggiator octave span (1 to 3 octaves)."},
        };
        for (const auto &w : want)
            check(linesOf(w.view, w.name) == juce::String::fromUTF8(w.line),
                  (juce::String(w.name) + " on view " + juce::String(w.view) + " reads \"" + w.line + "\"").toRawUTF8());
        /* R2-c11: section-prefixed TipsText.h keys disambiguate LFO SHAPE vs OSCILLATORS SHAPE and AUX vs AMP VELOCITY */
        check(linesOf(0, "SHAPE").contains("Triangle, saw, reverse saw, square, random.")
                  && linesOf(0, "SHAPE").contains("Saw, saw+tri, triangle, pulse.")
                  && linesOf(0, "SELECT").contains("Pick: delays, chorus")
                  && linesOf(0, "VELOCITY").contains("Harder = more.")
                  && linesOf(0, "VELOCITY").contains("Harder = louder."),
              "section-prefixed TipsText.h keys resolve distinct LFO/Osc SHAPE, Effect SELECT, and Aux/Amp VELOCITY tooltips");
        /* R2-c10: every visible control on views 0..3 has a 2-line tooltip (no empty or header-only tooltips) */
        int missingPanelTips = 0;
        for (int v = 0; v < 4; ++v) {
            panel->showView(v);
            for (auto *c : panel->getChildren()) {
                if (!c->isVisible())
                    continue;
                const auto t = tips != nullptr ? tips->getTipFor(*c) : juce::String();
                if (!t.containsChar('\n') || t.fromFirstOccurrenceOf("\n", false, false).trim().isEmpty()) {
                    std::printf("  missing panel tip on view %d: id=\"%s\" tip=\"%s\"\n",
                                v, c->getComponentID().toRawUTF8(), t.toRawUTF8());
                    ++missingPanelTips;
                }
            }
        }
        check(missingPanelTips == 0, "every visible control across views 0..3 exposes a 2-line tooltip");
        /* R2-c13 + SuiteToolbar A>B width: every visible SuiteToolbar child exposes a tooltip and A>B is >= 42 px */
        suite::SuiteToolbar *tb = nullptr;
        for (auto *c : ed->getChildren())
            if (auto *bar = dynamic_cast<suite::SuiteToolbar *>(c))
                tb = bar;
        int missingToolbarTips = 0, abCopyW = 0;
        if (tb != nullptr) {
            for (auto *c : tb->getChildren()) {
                if (!c->isVisible())
                    continue;
                if (auto *b = dynamic_cast<juce::Button *>(c); b != nullptr && b->getButtonText() == "A>B")
                    abCopyW = b->getWidth();
                const auto t = tips != nullptr ? tips->getTipFor(*c) : juce::String();
                if (t.isEmpty())
                    ++missingToolbarTips;
            }
        }
        check(tb != nullptr && missingToolbarTips == 0 && abCopyW >= 42,
              "every SuiteToolbar child exposes a tooltip through ReevesEditor TooltipWindow and A>B is >= 42 px");
        const auto &edChildren = ed->getChildren();
        const auto hbIt = std::find_if(edChildren.begin(), edChildren.end(), [](juce::Component *c) {
            return dynamic_cast<suite::HoverInfoBar *>(c) != nullptr;
        });
        auto *hb = hbIt != edChildren.end() ? static_cast<suite::HoverInfoBar *>(*hbIt) : nullptr;
        const juce::String wantVersion = juce::String("v") + JucePlugin_VersionString;
        check(hb != nullptr && hb->isVisible() && hb->versionText() == wantVersion,
              ("HoverInfoBar displays " + wantVersion).toRawUTF8());
        auto *volP = proc.apvts.getParameter("volume");
        const auto fineId = proc.lp(0, rv::L_O1_FINE)->paramID;
        check(volP != nullptr
                  && proc.midiCc.setParamFromText("volume", "0")
                  && volP->getCurrentValueAsText() == "0.0 dB"
                  && proc.midiCc.setParamFromText("volume", "-6 dB")
                  && volP->getCurrentValueAsText() == "-6.0 dB"
                  && proc.midiCc.setParamFromText(fineId, "-12")
                  && proc.value(0, rv::L_O1_FINE) == 38,
              "Direct numeric entry parses formatted dB on volume and signed -50..+50 fine tune");
        if (volP != nullptr)
            volP->setValueNotifyingHost(volP->getDefaultValue());
        proc.setValue(0, rv::L_O1_FINE, rv::LAYER[rv::L_O1_FINE].def);
        panel->showView(0);

        // SUITE-005: default realtimeQuality (-1) follows Global QUALITY, overrides force 1x/2x/4x, and v1 XML migrates 1 -> -1.
        juce::XmlElement v1("OpenAMExtendedSettings");
        v1.setAttribute("version", 1);
        v1.setAttribute("realtimeQuality", 1);
        juce::XmlElement v2("OpenAMExtendedSettings");
        v2.setAttribute("version", 2);
        v2.setAttribute("realtimeQuality", 1);
        suite::ExtendedSettings migrated, explicit2x;
        migrated.fromXml(&v1);
        explicit2x.fromXml(&v2);
        auto renderQual = [](int rtQual, int panelQual) {
            ReevesProcessor qp;
            qp.setPlayConfigDetails(0, 2, 48000.0, 256);
            qp.prepareToPlay(48000.0, 256);
            qp.setCurrentProgram(0);
            if (auto *qParam = qp.apvts.getParameter("quality"))
                qParam->setValueNotifyingHost(panelQual != 0 ? 1.0f : 0.0f);
            auto s = qp.extendedSettings;
            s.rt.vintageDrift = 0.0f;
            s.rt.unisonModel = 0;
            s.rt.realtimeQuality = rtQual;
            qp.applyExtendedSettings(s);
            juce::AudioBuffer<float> b(2, 256);
            juce::MidiBuffer on;
            on.addEvent(juce::MidiMessage::noteOn(1, 96, (juce::uint8)110), 0);
            b.clear();
            qp.processBlock(b, on);
            return std::vector<float>(b.getReadPointer(0), b.getReadPointer(0) + 256);
        };
        const auto autoEco = renderQual(-1, 0);
        const auto autoHigh = renderQual(-1, 1);
        const auto force1x = renderQual(0, 1);
        const auto force2x = renderQual(1, 1);
        const auto force4x = renderQual(2, 0);
        check(proc.extendedSettings.rt.realtimeQuality == -1 && migrated.rt.realtimeQuality == -1
                  && explicit2x.rt.realtimeQuality == 1 && autoEco != autoHigh && force1x != force2x
                  && force2x == autoEco && force4x == autoHigh,
              "Realtime Quality defaults to Auto (Panel Quality), migrates v1, and forces 1x/2x/4x overrides");

        // Wave 2: 125% zoom is not clamped by screen fit, off-bounds keybed drag releases note immediately,
        // secondary right-click mouseUp preserves held note & pitch bend, hiding keyboard mid-drag resets pitch bend,
        // locked knob & gated step ignore direct drag, and overlay blocks Cmd+Z / QWERTY notes.
        if (auto *rvEd = dynamic_cast<ReevesEditor *>(ed.get())) {
            const auto prevBounds = ed->getBounds();
            rvEd->applyZoomScale(1.25f);
            const bool zoom125Ok = std::abs(ed->getWidth() - (int)std::lround((double)ReevesPanel::W * 1.25)) <= 1;
            ed->setBounds(prevBounds);

            auto src = juce::Desktop::getInstance().getMainMouseSource();
            const juce::ModifierKeys left(juce::ModifierKeys::leftButtonModifier);
            const juce::ModifierKeys rightMods(juce::ModifierKeys::rightButtonModifier);
            const auto t = juce::Time::getCurrentTime();
            auto *pw = panel->findChildWithID("wheel:pitch");
            auto *kb = panel->findChildWithID("keyboard:rev2");
            bool rightUpKeptNote = false, offBoundsReleased = false, rightUpKeptBend = false, hideSnappedBend = false;
            if (pw != nullptr && kb != nullptr) {
                const juce::Point<float> keyPt((float)kb->getWidth() * 0.42f, (float)kb->getHeight() * 0.82f);
                kb->mouseDown(juce::MouseEvent(src, keyPt, left, 0.0f, 0, 0, 0, 0, kb, kb, t, keyPt, t, 1, false));
                int heldNote = -1;
                for (int n = 36; n <= 96; ++n)
                    if (proc.keyboardState.isNoteOn(1, n))
                        heldNote = n;
                kb->mouseDown(juce::MouseEvent(src, keyPt, rightMods, 0.0f, 0, 0, 0, 0, kb, kb, t, keyPt, t, 1, false));
                kb->mouseUp(juce::MouseEvent(src, keyPt, rightMods, 0.0f, 0, 0, 0, 0, kb, kb, t, keyPt, t, 1, false));
                rightUpKeptNote = heldNote >= 0 && proc.keyboardState.isNoteOn(1, heldNote);
                kb->mouseDrag(juce::MouseEvent(src, {-20.0f, -20.0f}, left, 0.0f, 0, 0, 0, 0, kb, kb, t, keyPt, t, 1, true));
                offBoundsReleased = heldNote >= 0 && !proc.keyboardState.isNoteOn(1, heldNote);
                kb->mouseUp(juce::MouseEvent(src, {-20.0f, -20.0f}, left, 0.0f, 0, 0, 0, 0, kb, kb, t, keyPt, t, 1, false));

                const auto pwMid = pw->getLocalBounds().getCentre().toFloat();
                pw->mouseDown(juce::MouseEvent(src, pwMid, left, 0.0f, 0, 0, 0, 0, pw, pw, t, pwMid, t, 1, false));
                pw->mouseDrag(juce::MouseEvent(src, pwMid.translated(0.0f, -55.0f), left, 0.0f, 0, 0, 0, 0, pw, pw, t, pwMid, t, 1, true));
                pw->mouseUp(juce::MouseEvent(src, pwMid.translated(0.0f, -55.0f), rightMods, 0.0f, 0, 0, 0, 0, pw, pw, t, pwMid, t, 1, false));
                rightUpKeptBend = proc.pitchBendNow.load() > 0.25f;
                rvEd->applyKeyboardVisible(false);
                hideSnappedBend = std::abs(proc.pitchBendNow.load()) < 0.01f && !pw->isVisible() && !kb->isVisible();
                rvEd->applyKeyboardVisible(true);
            }

            auto *volKnob = panel->findChildWithID("knob");
            bool lockHeldUi = false;
            if (auto *vp = proc.apvts.getParameter("volume"); vp != nullptr && volKnob != nullptr) {
                vp->setValueNotifyingHost(0.5f);
                proc.midiCc.setLocked("volume", true);
                const auto vMid = volKnob->getLocalBounds().getCentre().toFloat();
                volKnob->mouseDown(juce::MouseEvent(src, vMid, left, 0.0f, 0, 0, 0, 0, volKnob, volKnob, t, vMid, t, 1, false));
                volKnob->mouseDrag(juce::MouseEvent(src, vMid.translated(0.0f, -70.0f), left, 0.0f, 0, 0, 0, 0, volKnob, volKnob, t, vMid, t, 1, true));
                volKnob->mouseUp(juce::MouseEvent(src, vMid, left, 0.0f, 0, 0, 0, 0, volKnob, volKnob, t, vMid, t, 1, false));
                lockHeldUi = std::abs(vp->getValue() - 0.5f) < 1e-4f;
                proc.midiCc.setLocked("volume", false);
            }

            panel->showView(3);
            bool stepLockHeld = false;
            if (auto *sg = panel->findChildWithID("steps")) {
                proc.command(ReevesProcessor::C_GSTEP, 0, 0, 0, 42);
                block({});
                proc.setGatedStepLocked(0, 0, 0, true);
                const juce::Point<float> stepPt(4.0f, 4.0f);
                sg->mouseDown(juce::MouseEvent(src, stepPt, left, 0.0f, 0, 0, 0, 0, sg, sg, t, stepPt, t, 1, false));
                sg->mouseUp(juce::MouseEvent(src, stepPt, left, 0.0f, 0, 0, 0, 0, sg, sg, t, stepPt, t, 1, false));
                block({});
                stepLockHeld = proc.seqCopy(0).gated[0][0] == 42;
                proc.setGatedStepLocked(0, 0, 0, false);
            }
            panel->showView(0);

            rvEd->toggleBrowser();
            const bool blockedInOverlay = !rvEd->keyPressed(juce::KeyPress('z', juce::ModifierKeys::commandModifier, 0))
                                       && !rvEd->keyPressed(juce::KeyPress('Z'));
            rvEd->toggleBrowser();

            /* Editor-anchored MIDI Learn banner attaches to ReevesEditor and Esc cancels cleanly */
            const int kidsBeforeLearn = ed->getNumChildComponents();
            proc.midiCc.startLearn("a_cutoff", panel);
            const bool bannerAttached = proc.midiCc.isLearning("a_cutoff")
                                     && ed->getNumChildComponents() == kidsBeforeLearn + 1;
            const bool escCanceled = rvEd->keyPressed(juce::KeyPress(juce::KeyPress::escapeKey))
                                  && !proc.midiCc.isLearning()
                                  && ed->getNumChildComponents() == kidsBeforeLearn;
            check(bannerAttached && escCanceled,
                  "MIDI Learn banner attaches to ReevesEditor and Escape cancels and detaches cleanly");

            check(zoom125Ok && rightUpKeptNote && offBoundsReleased && rightUpKeptBend && hideSnappedBend
                      && lockHeldUi && stepLockHeld && blockedInOverlay,
                  "125% zoom works, off-bounds keybed drag releases note, right-click mouseUp preserves drag, hiding keyboard resets bend, locked controls ignore drag, and overlay blocks shortcuts/QWERTY");

            // Reset to Default clears active MIDI CC override even when host parameter already equals getDefaultValue().
            if (auto *cutParam = proc.apvts.getParameter("a_cutoff")) {
                proc.loadBasicProgram();
                cutParam->setValueNotifyingHost(cutParam->getDefaultValue());
                proc.midiCc.assignCc("a_cutoff", 74);
                juce::MidiBuffer ccBuf;
                ccBuf.addEvent(juce::MidiMessage::controllerEvent(1, 74, 0), 0);
                block(ccBuf);
                const bool ccOverrodeAtDefault = (proc.value(0, rv::L_CUTOFF) == 0)
                                              && std::abs(cutParam->getValue() - cutParam->getDefaultValue()) < 1e-5f;
                proc.midiCc.resetParamToDefault("a_cutoff");
                block({});
                const bool resetClearedOverride = (proc.value(0, rv::L_CUTOFF) == rv::LAYER[rv::L_CUTOFF].def);
                proc.midiCc.assignCc("a_cutoff", -1);

                // Built-in chart CC 102 (Cutoff) sets follow[L_CUTOFF] while host param is still at default before timer tick.
                juce::MidiBuffer chartBuf;
                chartBuf.addEvent(juce::MidiMessage::controllerEvent(1, 102, 0), 0);
                block(chartBuf);
                const bool hostStillDef = std::abs(cutParam->getValue() - cutParam->getDefaultValue()) < 1e-5f;
                proc.midiCc.resetParamToDefault("a_cutoff");
                ((juce::Timer *)&proc)->timerCallback();
                block({});
                const bool chartCleared = (proc.value(0, rv::L_CUTOFF) == rv::LAYER[rv::L_CUTOFF].def);
                check(ccOverrodeAtDefault && resetClearedOverride && hostStillDef && chartCleared,
                      "Reset to Default clears active mapped CC and chart CC overrides even when host parameter already equals default");
            }

            // All-parameter getText -> getValueForText round-trip across min, default, mid, and max.
            int badRoundTrip = 0;
            for (auto *ap : proc.getParameters()) {
                auto *rp = dynamic_cast<juce::RangedAudioParameter *>(ap);
                if (rp == nullptr)
                    continue;
                for (const float norm : {0.0f, rp->getDefaultValue(), 0.5f, 1.0f}) {
                    const auto txt = rp->getText(norm, 64);
                    const float parsed = rp->getValueForText(txt);
                    if (!std::isfinite(parsed) || rp->getText(juce::jlimit(0.0f, 1.0f, parsed), 64) != txt)
                        ++badRoundTrip;
                }
            }
            check(badRoundTrip == 0, "Every parameter round-trips getText(norm) through getValueForText()");
        }
    }
    std::printf("host and editor checks: %d failed\n", fails);
    }
    /* (the checks undone: the parameters, the program, the layer, the LFO, mod slot, track and step picked, the
     * display's line) */
    for (int i = 0; i < params.size(); i++)
        params[i]->setValueNotifyingHost(kept[(size_t)i]);
    proc.setCurrentProgram(prog);
    proc.editLayer = keptLayer;
    panel->lfoSel = picks[0];
    panel->modSlot = picks[1];
    panel->track = picks[2];
    panel->step = picks[3];
    panel->shownParam = -1;
    panel->shownGlobal = nullptr;
    panel->statusTitle.clear();
    panel->statusValue.clear();
    panel->openPage(ReevesPanel::P_HOME);
    if (num.size() > 3)
        panel->openPage((ReevesPanel::Page)(int)num[3], num.size() > 4 ? (int)num[4] : 0);
    const char *edit[] = {"edit", "edit2", "edit3"};
    panel->showView(0);
    for (int v = 1; v <= 3; v++)
        if (words.contains(edit[v - 1]))
            panel->showView(v);
    const bool lit = words.contains("lit");
    if (lit) {
        /* the lights the photos show ([W]'s: GLIDE, UNISON, HOLD, Compare, Stack A+B, LFO 1 and its CLK SYNC,
         * EFFECT ON/OFF and CLK SYNC; LFO Triangle, Poly, OSC 1 Pulse, OSC 2 Sawtooth; the four LFOs' LEDs, which
         * need an amount), with ARP ON/OFF, PLAY and 4 POLE, and CUTOFF in hand on the display */
        const int l = panel->layer();
        proc.command(ReevesProcessor::C_HOLD, 0, 0, 0, 1);
        block({});
        proc.setCompare(true);
        const std::pair<int, int> on[] = {{rv::L_GLIDE, 1}, {rv::L_UNISON, 1}, {rv::L_LFO1 + rv::LFO_CLK, 1},
                                          {rv::L_LFO1 + rv::LFO_SHAPE, rv::LS_TRI}, {rv::L_FX_ON, 1},
                                          {rv::L_FX_CLK, 1}, {rv::L_SEQ_TYPE, rv::ST_POLY},
                                          {rv::L_O1_SHAPE, rv::SH_PULSE}, {rv::L_O2_SHAPE, rv::SH_SAW},
                                          {rv::L_ARP_ON, 1}, {rv::L_SEQ_ON, 1}, {rv::L_POLE4, 1}};
        for (const auto &[p, v] : on)
            proc.setValue(l, p, v);
        for (int k = 0; k < 4; k++)
            proc.setValue(l, rv::L_LFO1 + k * rv::LFO_N + rv::LFO_AMT, 64);
        proc.setProgValue(rv::G_LAYER_MODE, rv::LM_STACK);
        panel->lfoSel = 0;
        panel->touch(l, rv::L_CUTOFF);
        proc.modWheelNow = 0.55f;
        for (const int n : {48, 55, 59, 62, 64})
            proc.keyboardState.noteOn(1, n, 0.85f);
    }
    for (int l = 0; l < 2; l++) {                /* (the moving lights still: full when lit, else dark) */
        for (auto &v : proc.lfoNow[l])
            v = lit ? 1.0f : 0.0f;
        proc.beatLed[l] = lit;
    }
    for (auto *k : panel->getChildren())         /* (the live parts: their state, as the timer would) */
        if (auto *lv = dynamic_cast<ReevesPanel::Live *>(k))
            lv->poll();
    proc.cpuLoadNow.store(0.0f);
    if (auto *rvEd = dynamic_cast<ReevesEditor *>(ed.get())) {
        if (shotOnly && std::abs(scale - 1.0f) > 1e-4f)
            rvEd->applyZoomScale(scale);
        if (words.contains("browser"))
            rvEd->toggleBrowser();
        if (words.contains("settings"))
            rvEd->toggleSettings();
        ((juce::Timer *)rvEd)->timerCallback();
    }
    auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, shotOnly ? 1.0f : scale);
    juce::File f = juce::File::getCurrentWorkingDirectory().getChildFile(out);
    f.deleteFile();
    juce::FileOutputStream os(f);
    juce::PNGImageFormat().writeImageToStream(img, os);
    std::printf("wrote %s (%d x %d)\n", f.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
    ed.reset();
    return fails > 0 ? 1 : 0;
}
