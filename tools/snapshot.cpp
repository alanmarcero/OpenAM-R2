/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* Host checks (ok or FAIL each), then a PNG of the editor without a window, all in an empty home of its own.
 *   OpenAMR2Shot out.png [scale] [program] [layer B: 0/1] [display page] [line] */
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <filesystem>
#include <sys/wait.h>
#include <unistd.h>

static int fails = 0;
static void check(bool ok, const char *what)
{
    std::printf("  [%s] %s\n", ok ? " ok " : "FAIL", what);
    fails += ok ? 0 : 1;
}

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

static bool sameParams(const rv::Program &a, const rv::Program &b)
{
    return std::memcmp(a.layer, b.layer, sizeof a.layer) == 0 && std::memcmp(a.prog, b.prog, sizeof a.prog) == 0;
}

int main(int argc, char **argv)
{
    if (std::getenv("CFFIXED_USER_HOME") == nullptr)
        return inOwnHome(argv);
    juce::ScopedJuceInitialiser_GUI gui;
    juce::String out = argc > 1 ? argv[1] : "shot.png";
    float scale = argc > 2 ? (float)std::atof(argv[2]) : 1.0f;
    int prog = argc > 3 ? std::atoi(argv[3]) : 0;
    ReevesProcessor proc;
    /* OPENAMR2_IMPORT=<file.syx>: a Rev2 SysEx file imported first (its programs then follow the factory ones) */
    auto imp = juce::SystemStats::getEnvironmentVariable("OPENAMR2_IMPORT", {});
    if (imp.isNotEmpty())
        std::printf("imported %d programs; %d in all\n", proc.importRev2(juce::File(imp)), proc.getNumPrograms());
    proc.setCurrentProgram(prog);
    if (argc > 4)
        proc.editLayer = std::atoi(argv[4]);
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
    auto programChange = [&](std::initializer_list<juce::MidiMessage> list) {
        juce::MidiBuffer m;
        for (const auto &msg : list)
            m.addEvent(msg, 0);
        block(m);
        pump();
    };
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
    }
    {
        proc.setCurrentProgram(5);
        const rv::Program want = proc.currentProgram();
        proc.setCurrentProgram(0);
        programChange({juce::MidiMessage::programChange(1, 5)});
        check(proc.getCurrentProgram() == 5 && sameParams(proc.currentProgram(), want)
                  && proc.getProgramName(5).startsWith("2-006 "),
              "program change 5 selects 2-006; the host's program and parameters follow");
    }
    {
        const int u = proc.writeProgram("HOSTCHECK");
        proc.setCurrentProgram(0);
        programChange({juce::MidiMessage::controllerEvent(1, 0, 0), juce::MidiMessage::controllerEvent(1, 32, u / 128),
                       juce::MidiMessage::programChange(1, u % 128)});
        check(u >= NFACTORY && proc.getCurrentProgram() == u && proc.programName() == "HOSTCHECK",
              "bank select (CC 0 and 32) and a program change select a user program");
        programChange({juce::MidiMessage::controllerEvent(1, 32, 9), juce::MidiMessage::programChange(1, 0)});
        check(proc.getCurrentProgram() == u, "a program change past the last program changes nothing");
        programChange({juce::MidiMessage::controllerEvent(1, 32, 0), juce::MidiMessage::programChange(1, prog)});
    }
    std::printf("host checks: %d failed\n", fails);

    std::unique_ptr<juce::AudioProcessorEditor> ed(proc.createEditor());
    ed->setSize(ReevesPanel::W, ReevesPanel::H);
    if (argc > 5)
        if (auto *panel = dynamic_cast<ReevesPanel *>(ed->getChildComponent(0)))
            panel->openPage((ReevesPanel::Page)std::atoi(argv[5]), argc > 6 ? std::atoi(argv[6]) : 0);
    for (auto *c : ed->getChildren())             /* (the live parts: their state, as the timer would) */
        for (auto *k : c->getChildren())
            if (auto *lv = dynamic_cast<ReevesPanel::Live *>(k))
                lv->poll();
    auto img = ed->createComponentSnapshot(ed->getLocalBounds(), true, scale);
    juce::File f = juce::File::getCurrentWorkingDirectory().getChildFile(out);
    f.deleteFile();
    juce::FileOutputStream os(f);
    juce::PNGImageFormat().writeImageToStream(img, os);
    std::printf("wrote %s (%d x %d)\n", f.getFullPathName().toRawUTF8(), img.getWidth(), img.getHeight());
    ed.reset();
    return fails > 0 ? 1 : 0;
}
