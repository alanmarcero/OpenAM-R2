/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
#include "PluginProcessor.h"
#include "BinaryData.h"
#include "P08Program.h"
#include "P08Syx.h"
#include "PanelDialog.h"
#include "Rev2Syx.h"
#include "PluginEditor.h"
#include <algorithm>

using namespace rv;

namespace
{
suite::SafetyLimiter::Mode effectiveLimiterMode(const suite::RtSettings &rt) noexcept
{
    return suite::SafetyLimiter::effectiveMode(rt.limiterMode, rt.zeroLatencyMode);
}

std::vector<P08Dump> factoryDumps()
{
    return p08ReadSyx((const uint8_t *)BinaryData::AlanM_Prophet_08_Patches_rev4_syx,
                      (size_t)BinaryData::AlanM_Prophet_08_Patches_rev4_syxSize);
}

const std::vector<Program> &factory()
{
    static const std::vector<Program> bank = [] {
        std::vector<Program> list;
        for (const auto &d : factoryDumps()) {
            Program p;
            p08ToProgram(d.raw.data(), p);
            list.push_back(p);
        }
        jassert((int)list.size() == NFACTORY);
        return list;
    }();
    return bank;
}

/* the '08 bank file starts as the factory bank */
bool writeP08(const Program &p, int slot, const juce::File &folder, ReevesProcessor::Written &w)
{
    P08Dump dump;
    programToP08(p, dump.raw.data(), w.losses);
    w.bankFile = folder.getChildFile("08 bank.syx");
    juce::MemoryBlock old;
    std::vector<P08Dump> bank;
    if (w.bankFile.loadFileAsData(old))
        bank = p08ReadSyx((const uint8_t *)old.getData(), old.getSize());
    if ((int)bank.size() != NFACTORY)
        bank = factoryDumps();
    dump.bank = bank[(size_t)slot].bank;
    dump.number = slot;
    bank[(size_t)slot] = dump;
    std::vector<uint8_t> all;
    for (const auto &d : bank) {
        const auto b = p08WriteSyx(d);
        all.insert(all.end(), b.begin(), b.end());
    }
    const auto single = p08WriteSyx(dump);
    w.p08File = folder.getChildFile(juce::File::createLegalFileName(p.name) + ".syx");
    return folder.createDirectory().wasOk() && w.p08File.replaceWithData(single.data(), single.size())
           && w.bankFile.replaceWithData(all.data(), all.size());
}

/* a MIDI file's SysEx events, or another file's bytes */
juce::MemoryBlock sysexIn(const juce::File &f)
{
    juce::MemoryBlock mb;
    if (!f.hasFileExtension("mid")) {
        f.loadFileAsData(mb);
        return mb;
    }
    juce::FileInputStream in(f);
    juce::MidiFile midi;
    if (in.openedOk() && midi.readFrom(in))
        for (int t = 0; t < midi.getNumTracks(); t++)
            for (const auto *e : *midi.getTrack(t))
                if (e->message.isSysEx())
                    mb.append(e->message.getRawData(), (size_t)e->message.getRawDataSize());
    return mb;
}
} // namespace

/* ------------------------------------------------------------------------------- parameters --- */
juce::AudioProcessorValueTreeState::ParameterLayout ReevesProcessor::createLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    for (int l = 0; l < 2; l++) {
        auto group = std::make_unique<juce::AudioProcessorParameterGroup>(l ? "layerB" : "layerA", l ? "Layer B" : "Layer A", " | ");
        for (int p = 0; p < NLAYER; p++) {
            const ParamDef &d = LAYER[p];
            juce::String name = juce::String(l ? "B " : "A ") + d.name;
            auto fmtLayer = [p](int v) {
                char t[32];
                paramText(p, v, t, sizeof t);
                return juce::String(t);
            };
            group->addChild(std::make_unique<juce::AudioParameterInt>(
                juce::ParameterID{layerId(l, p), 1}, name, d.lo, d.hi, d.def,
                juce::AudioParameterIntAttributes()
                    .withStringFromValueFunction([fmtLayer](int v, int) { return fmtLayer(v); })
                    .withValueFromStringFunction([lo = d.lo, hi = d.hi, def = d.def, fmtLayer](const juce::String &s) {
                        return MidiCcMapping::parseFormattedIntParam(lo, hi, def, fmtLayer, s);
                    })));
        }
        layout.add(std::move(group));
    }
    auto progGroup = std::make_unique<juce::AudioProcessorParameterGroup>("program", "Program", " | ");
    for (int p = 0; p < NPROGRAM; p++) {
        const ParamDef &d = PROGRAM[p];
        auto fmtProg = [p](int v) {
            const ParamDef &q = PROGRAM[p];
            if (q.kind == K_CHOICE)
                return juce::String(q.choice[juce::jlimit(q.lo, q.hi, v)]);
            static const char *const N[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
            const int cv = juce::jlimit(q.lo, q.hi, v);
            return juce::String(N[cv % 12]) + juce::String(cv / 12 - 2);
        };
        progGroup->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{d.id, 1}, d.name, d.lo, d.hi, d.def,
            juce::AudioParameterIntAttributes()
                .withStringFromValueFunction([fmtProg](int v, int) { return fmtProg(v); })
                .withValueFromStringFunction([lo = d.lo, hi = d.hi, def = d.def, fmtProg](const juce::String &s) {
                    return MidiCcMapping::parseFormattedIntParam(lo, hi, def, fmtProg, s);
                })));
    }
    layout.add(std::move(progGroup));
    auto globGroup = std::make_unique<juce::AudioProcessorParameterGroup>("global", "Global", " | ");
    globGroup->addChild(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"voices", 1}, "Voices",
                                                            juce::StringArray{"8 Voice", "16 Voice", "24 Voice"}, 2));
    globGroup->addChild(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"host_sync", 1}, "Host Sync", true));
    globGroup->addChild(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"quality", 1}, "Quality",
                                                            juce::StringArray{"ECO (2x)", "HIGH (4x)"}, 1));
    globGroup->addChild(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"transpose", 1}, "Transpose", -2, 2, 0));
    globGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"volume", 1}, "Master Volume", juce::NormalisableRange<float>(0.0f, 1.0f), VOLUME_DEFAULT,
        juce::AudioParameterFloatAttributes()
            .withStringFromValueFunction([](float v, int) {
                if (v <= 0.0001f)
                    return juce::String("-inf");
                const float db = 20.0f * std::log10(volumeGain(v));
                return juce::String(std::abs(db) < 0.05f ? 0.0f : db, 1) + " dB";
            })
            .withValueFromStringFunction([](const juce::String &s) {
                const auto t = s.trim();
                if (t.startsWithIgnoreCase("-inf"))
                    return 0.0f;
                const double db = static_cast<double>(t.getFloatValue());
                if (db <= -140.0)
                    return 0.0f;
                return juce::jlimit(0.0f, 1.0f, static_cast<float>(std::sqrt(0.5 * std::pow(10.0, db / 20.0))));
            })));
    layout.add(std::move(globGroup));
    return layout;
}

ReevesProcessor::ReevesProcessor()
    : AudioProcessor(BusesProperties()
                         .withOutput("Output", juce::AudioChannelSet::stereo(), true)
                         .withOutput("Layer A", juce::AudioChannelSet::stereo(), false)
                         .withOutput("Layer B", juce::AudioChannelSet::stereo(), false)),
      apvts(*this, nullptr, "OpenAM-R2", createLayout())
{
    suite::StandaloneAudioBridge::instance();
    extendedSettings.loadDefaults("OpenAM-R2");
    for (int l = 0; l < 2; l++)
        for (int p = 0; p < NLAYER; p++) {
            lparam[l][p] = apvts.getParameter(layerId(l, p));
            lraw[l][p] = apvts.getRawParameterValue(layerId(l, p));
            lcc_[l][p] = midiCc.findEntry(lraw[l][p]);
        }
    for (int p = 0; p < NPROGRAM; p++) {
        pparam[p] = apvts.getParameter(PROGRAM[p].id);
        praw[p] = apvts.getRawParameterValue(PROGRAM[p].id);
        pcc_[p] = midiCc.findEntry(praw[p]);
    }
    volumeRaw = apvts.getRawParameterValue("volume");
    volumeCc_ = midiCc.findEntry(volumeRaw);
    voicesRaw_ = apvts.getRawParameterValue("voices");
    transposeRaw_ = apvts.getRawParameterValue("transpose");
    qualityRaw_ = apvts.getRawParameterValue("quality");
    hostSyncRaw_ = apvts.getRawParameterValue("host_sync");
    for (auto &f : follow)
        f.store(-1);
    midiCc.setOverrideClearedHook([](void *ctx, const juce::RangedAudioParameter *param) noexcept {
        auto *self = static_cast<ReevesProcessor *>(ctx);
        if (param == nullptr) {
            for (auto &f : self->follow)
                f.store(-1, std::memory_order_relaxed);
            self->midiVolume.store(1.0f, std::memory_order_relaxed);
            return;
        }
        if (self->volumeCc_ != nullptr && param == &self->volumeCc_->parameter) {
            self->midiVolume.store(1.0f, std::memory_order_relaxed);
            return;
        }
        for (int l = 0; l < 2; ++l) {
            for (int p = 0; p < NLAYER; ++p) {
                if (self->lparam[l][p] == param) {
                    self->follow[(size_t)(l * NLAYER + p)].store(-1, std::memory_order_relaxed);
                    return;
                }
            }
        }
        for (int p = 0; p < NPROGRAM; ++p) {
            if (self->pparam[p] == param) {
                self->follow[(size_t)(2 * NLAYER + p)].store(-1, std::memory_order_relaxed);
                return;
            }
        }
    }, this);
    keyNote.fill(-1);
    if (wrapperType != wrapperType_Undefined)
        patchBank.loadDatabase();
    loadUserPrograms();
    live = factory()[0];
    cleanProgram = live;
    applyProgram(factory()[0], true);
    markPatchClean();
    publishRtSettings();
    updateTuningSnapshot();
    refreshPatchBankIndex();
    undoMgr.reset(captureFullStateBlob());
    abSlots.captureCurrentIntoActive(captureFullStateBlob());
    lastSession.initialize();
    startTimerHz(30);
}


int ReevesProcessor::value(int l, int p) const { return (int)std::lround(MidiCcMapping::valueForEntry(lcc_[l][p])); }
int ReevesProcessor::progValue(int p) const { return (int)std::lround(MidiCcMapping::valueForEntry(pcc_[p])); }
void ReevesProcessor::setValue(int l, int p, int v)
{
    auto *q = lparam[l][p];
    v = juce::jlimit(LAYER[p].lo, LAYER[p].hi, v);
    q->beginChangeGesture();
    q->setValueNotifyingHost(q->convertTo0to1((float)v));
    q->endChangeGesture();
    patchDirty.store(true, std::memory_order_relaxed);
    captureUndoSnapshot();
}
void ReevesProcessor::setProgValue(int p, int v)
{
    auto *q = pparam[p];
    q->beginChangeGesture();
    q->setValueNotifyingHost(q->convertTo0to1((float)juce::jlimit(PROGRAM[p].lo, PROGRAM[p].hi, v)));
    q->endChangeGesture();
    commitUiParameterEdit();
}

void ReevesProcessor::commitUiParameterEdit()
{
    patchDirty.store(true, std::memory_order_relaxed);
    captureUndoSnapshot();
    lastSession.markDirty();
}

void ReevesProcessor::command(Cmd c, int layer, int a, int b, int v)
{
    int s1, n1, s2, n2;
    fifo.prepareToWrite(1, s1, n1, s2, n2);
    if (n1 > 0)
        cmds[(size_t)s1] = {(int)c, layer, a, b, v};
    else if (n2 > 0)
        cmds[(size_t)s2] = {(int)c, layer, a, b, v};
    fifo.finishedWrite(n1 + n2);
    if (c == C_GSTEP || c == C_CHORD || c == C_RECORD || c == C_REST || c == C_TIE || c == C_BACK)
        lastSession.markDirty();
}

bool ReevesProcessor::isGatedStepLocked(int layer, int track, int step) const noexcept
{
    if (layer < 0 || layer >= 2 || track < 0 || track >= GSEQ_TRACKS || step < 0 || step >= GSEQ_STEPS)
        return false;
    return lockedGatedSteps[(size_t)layer][(size_t)track][(size_t)step].load(std::memory_order_relaxed);
}

void ReevesProcessor::setGatedStepLocked(int layer, int track, int step, bool locked) noexcept
{
    if (layer < 0 || layer >= 2 || track < 0 || track >= GSEQ_TRACKS || step < 0 || step >= GSEQ_STEPS)
        return;
    lockedGatedSteps[(size_t)layer][(size_t)track][(size_t)step].store(locked, std::memory_order_relaxed);
    lastSession.markDirty();
}

/* ------------------------------------------------------------------------------- programs --- */
void ReevesProcessor::applyProgram(const Program &p, bool toHost)
{
    Program kept = p;
    const LiveSeqFeedback fb = liveFeedbackReady.load(std::memory_order_acquire) ? liveFeedback.read() : LiveSeqFeedback{};
    for (int l = 0; l < 2; l++) {
        for (int i = 0; i < NLAYER; i++) {
            if (midiCc.isLocked(lparam[l][i]->paramID))
                kept.layer[l][i] = (int16_t)value(l, i);
        }
        for (int t = 0; t < GSEQ_TRACKS; t++) {
            for (int s = 0; s < GSEQ_STEPS; s++) {
                if (isGatedStepLocked(l, t, s))
                    kept.seq[l].gated[t][s] = liveFeedbackReady.load(std::memory_order_acquire) ? fb.seq[l].gated[t][s] : live.seq[l].gated[t][s];
            }
        }
    }
    for (int i = 0; i < NPROGRAM; i++) {
        if (midiCc.isLocked(pparam[i]->paramID))
            kept.prog[i] = (int16_t)progValue(i);
    }
    live = kept;
    LiveSeqFeedback initFb{};
    std::memcpy(initFb.seq, kept.seq, sizeof(initFb.seq));
    std::memcpy(initFb.chord, kept.chord, sizeof(initFb.chord));
    liveFeedback.publish(initFb);
    liveFeedbackReady.store(false, std::memory_order_release);
    if (!pendingProgFifo.push(kept)) {
        Program dropped;
        pendingProgFifo.pop(dropped);
        pendingProgFifo.push(kept);
    }
    if (toHost) {
        for (int l = 0; l < 2; l++)
            for (int i = 0; i < NLAYER; i++) {
                if (i == L_SEQ_ON && kept.layer[l][L_SEQ_TYPE] == ST_POLY)
                    continue;   /* (the engine keeps PLAY; follow[] shows it) */
                auto *q = lparam[l][i];
                if (!midiCc.isLocked(q->paramID))
                    q->setValueNotifyingHost(q->convertTo0to1((float)kept.layer[l][i]));
            }
        for (int i = 0; i < NPROGRAM; i++)
            if (i != G_EDIT_B && !midiCc.isLocked(pparam[i]->paramID))
                pparam[i]->setValueNotifyingHost(pparam[i]->convertTo0to1((float)kept.prog[i]));
    }
}

void ReevesProcessor::setCurrentProgram(int index)
{
    if (index < 0 || index >= programCount())
        return;
    program = index;
    compare = false;
    editLayer = 0;                              /* a recalled program edits layer A (the guide, p.6) */
    restorePlay.store(false);
    midiCc.clearPerformance();
    const Program &src = index < NFACTORY ? factory()[(size_t)index] : userPrograms[(size_t)(index - NFACTORY)].program;
    applyProgram(src, true);
    cleanProgram = currentProgram();
    markPatchClean();
    if (!applyingState)
        captureUndoSnapshot();
    updateHostDisplay(ChangeDetails().withProgramChanged(true).withNonParameterStateChanged(true));
    lastSession.markDirty();
}

const juce::String ReevesProcessor::getProgramName(int index)
{
    if (index >= 0 && index < NFACTORY)
        return programNumber(index) + " " + factory()[(size_t)index].name;
    if (index >= NFACTORY && index < programCount())
        return juce::String(userPrograms[(size_t)(index - NFACTORY)].program.name);
    return {};
}

/* the bank's dumps have bank byte 1, the '08's Bank 2 */
juce::String ReevesProcessor::programNumber(int index) const
{
    if (index < NFACTORY)
        return "2-" + juce::String(index + 1).paddedLeft('0', 3);
    return "U" + juce::String(index - NFACTORY + 1).paddedLeft('0', 2);
}

juce::String ReevesProcessor::programName() const
{
    return juce::String(live.name);
}
void ReevesProcessor::setProgramName(const juce::String &n)
{
    std::snprintf(live.name, NAME_LEN, "%s", n.substring(0, NAME_LEN - 1).toRawUTF8());
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    lastSession.markDirty();
}
SeqData ReevesProcessor::seqCopy(int l) const
{
    if (liveFeedbackReady.load(std::memory_order_acquire))
        return liveFeedback.read().seq[l];
    return live.seq[l];
}
std::array<int8_t, 16> ReevesProcessor::chordCopy(int l) const
{
    std::array<int8_t, 16> c;
    const auto &src = liveFeedbackReady.load(std::memory_order_acquire) ? liveFeedback.read().chord[l] : live.chord[l];
    for (int i = 0; i < 16; i++)
        c[(size_t)i] = src[i];
    return c;
}

Program ReevesProcessor::currentProgram() const
{
    Program p = live;
    if (liveFeedbackReady.load(std::memory_order_acquire)) {
        const auto fb = liveFeedback.read();
        std::memcpy(p.seq, fb.seq, sizeof(p.seq));
        std::memcpy(p.chord, fb.chord, sizeof(p.chord));
    }
    for (int l = 0; l < 2; l++)
        for (int i = 0; i < NLAYER; i++)
            p.layer[l][i] = (int16_t)value(l, i);
    for (int i = 0; i < NPROGRAM; i++)
        p.prog[i] = (int16_t)progValue(i);
    return p;
}

void ReevesProcessor::setCompare(bool on)
{
    if (on == compare)
        return;
    if (on) {
        editKept = currentProgram();
        compare = true;
        restorePlay.store(false);
        applyProgram(program < NFACTORY ? factory()[(size_t)program]
                                        : userPrograms[(size_t)(program - NFACTORY)].program, true);
    } else {
        compare = false;
        restorePlay.store(false);
        applyProgram(editKept, true);
    }
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    lastSession.markDirty();
}

void ReevesProcessor::loadBasicProgram()
{
    Program p;
    programInit(p);
    compare = false;
    restorePlay.store(false);
    midiCc.clearPerformance();
    applyProgram(p, true);
    markPatchClean();
    captureUndoSnapshot();
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    lastSession.markDirty();
}

juce::File ReevesProcessor::programFolder()
{
    return pdlg::docsOrAppData().getChildFile("OpenAM-R2").getChildFile("Programs");
}

void ReevesProcessor::programToXml(const Program &p, juce::XmlElement &x)
{
    x.setAttribute("name", juce::String(p.name));
    x.setAttribute("version", 1);
    for (int l = 0; l < 2; l++)
        for (int i = 0; i < NLAYER; i++)
            x.setAttribute(layerId(l, i), (int)p.layer[l][i]);
    for (int i = 0; i < NPROGRAM; i++)
        x.setAttribute(PROGRAM[i].id, (int)p.prog[i]);
    juce::MemoryBlock mb(p.seq, sizeof p.seq);
    x.setAttribute("seq", mb.toBase64Encoding());
    juce::MemoryBlock cb(p.chord, sizeof p.chord);
    x.setAttribute("chord", cb.toBase64Encoding());
    if (p.fromP08)
        x.setAttribute("p08", juce::MemoryBlock(p.p08, sizeof p.p08).toBase64Encoding());
}

bool ReevesProcessor::programFromXml(const juce::XmlElement &x, Program &p)
{
    programInit(p);
    std::snprintf(p.name, NAME_LEN, "%s", x.getStringAttribute("name", "Program").substring(0, NAME_LEN - 1).toRawUTF8());
    for (int l = 0; l < 2; l++)
        for (int i = 0; i < NLAYER; i++)
            p.layer[l][i] = (int16_t)juce::jlimit(LAYER[i].lo, LAYER[i].hi, x.getIntAttribute(layerId(l, i), LAYER[i].def));
    for (int i = 0; i < NPROGRAM; i++)
        p.prog[i] = (int16_t)juce::jlimit(PROGRAM[i].lo, PROGRAM[i].hi, x.getIntAttribute(PROGRAM[i].id, PROGRAM[i].def));
    juce::MemoryBlock mb;
    if (mb.fromBase64Encoding(x.getStringAttribute("seq")) && mb.getSize() == sizeof p.seq)
        std::memcpy(p.seq, mb.getData(), sizeof p.seq);
    juce::MemoryBlock cb;
    if (cb.fromBase64Encoding(x.getStringAttribute("chord")) && cb.getSize() == sizeof p.chord)
        std::memcpy(p.chord, cb.getData(), sizeof p.chord);
    juce::MemoryBlock pb;
    p.fromP08 = pb.fromBase64Encoding(x.getStringAttribute("p08")) && pb.getSize() == sizeof p.p08;
    if (p.fromP08)
        std::memcpy(p.p08, pb.getData(), sizeof p.p08);
    for (int l = 0; l < 2; l++) {
        auto &s = p.seq[l];
        if (s.length > PSEQ_STEPS)
            s.length = PSEQ_STEPS;
    }
    return true;
}

/* the own program file, or the '08 and Rev2 programs in SysEx */
std::vector<Program> ReevesProcessor::programsIn(const juce::File &f)
{
    std::vector<Program> list;
    if (f.hasFileExtension(PROGRAM_EXT)) {
        Program p;
        auto xml = juce::XmlDocument::parse(f);
        if (xml != nullptr && xml->hasTagName(PROGRAM_TAG) && programFromXml(*xml, p))
            list.push_back(p);
        return list;
    }
    const juce::MemoryBlock mb = sysexIn(f);
    const auto *d = (const uint8_t *)mb.getData();
    for (const auto &dump : p08ReadSyx(d, mb.getSize())) {
        Program p;
        p08ToProgram(dump.raw.data(), p);
        list.push_back(p);
    }
    for (const auto &r : rev2ReadSyx(d, mb.getSize()))
        list.push_back(r.program);
    return list;
}

void ReevesProcessor::loadUserPrograms()
{
    constexpr juce::int64 MAXBYTES = 4 << 20;   /* IMPORT's limit */
    const auto folder = programFolder();
    const auto zipCache = patchBank.zipCacheDirectory();
    std::vector<UserProgram> list;
    auto addFromFiles = [&](const std::vector<juce::File> &files, const juce::String &fallbackGroup) {
        for (const auto &f : files) {
            if (f.getFileName().startsWith("._") || f.getSize() > MAXBYTES)
                continue;
            const auto programs = programsIn(f);
            juce::String group;
            if (f.isAChildOf(folder)) {
                const auto dir = f.getParentDirectory();
                group = (dir == folder) ? juce::String() : dir.getRelativePathFrom(folder);
            } else {
                group = fallbackGroup;
            }
            if (group.isEmpty() && programs.size() > 1)
                group = f.getFileNameWithoutExtension();
            for (const auto &p : programs)
                list.push_back({p, group, f});
        }
    };
    if (folder.isDirectory()) {
        const bool skipCache = (zipCache != juce::File() && zipCache.isAChildOf(folder));
        addFromFiles(suite::PatchBankManager::collectPatchFiles(folder, IMPORT_EXT, juce::File(), false), {});
        for (const auto &f : folder.findChildFiles(juce::File::findFiles, false)) {
            if (!f.isSymbolicLink() && f.hasFileExtension(".zip"))
                addFromFiles(suite::PatchBankManager::collectPatchFiles(f, IMPORT_EXT, zipCache, false),
                             f.getFileNameWithoutExtension());
        }
        for (const auto &sub : folder.findChildFiles(juce::File::findDirectories, false)) {
            if (sub.isSymbolicLink() || (skipCache && (sub == zipCache || sub.isAChildOf(zipCache))))
                continue;
            addFromFiles(suite::PatchBankManager::collectPatchFiles(sub, IMPORT_EXT, zipCache, true),
                         sub.getFileName());
        }
    }
    std::stable_sort(list.begin(), list.end(), [](const UserProgram &a, const UserProgram &b) {
        return a.file.getFullPathName().compareNatural(b.file.getFullPathName()) < 0;
    });
    /* banks last */
    std::stable_partition(list.begin(), list.end(), [](const UserProgram &u) { return u.group.isEmpty(); });
    userPrograms.swap(list);
    auto snap = std::make_unique<std::vector<rv::Program>>();
    snap->reserve(userPrograms.size());
    for (const auto &u : userPrograms)
        snap->push_back(u.program);
    const auto *ptr = snap.get();
    userBankSnapshots.push_back(std::move(snap));
    rtUserPrograms.store(ptr, std::memory_order_release);
    totalPrograms.store(NFACTORY + (int)userPrograms.size(), std::memory_order_release);
    refreshPatchBankIndex();
}

ReevesProcessor::Written ReevesProcessor::writeProgram(const juce::String &name, int slot)
{
    Written w;
    auto clean = name.trim().substring(0, NAME_LEN - 1);
    if (clean.isEmpty() || slot < 0 || slot >= NFACTORY)
        return w;
    Program p = currentProgram();
    std::snprintf(p.name, NAME_LEN, "%s", clean.toRawUTF8());
    juce::XmlElement xml(PROGRAM_TAG);
    programToXml(p, xml);
    auto folder = programFolder();
    folder.createDirectory();
    w.file = folder.getChildFile(juce::File::createLegalFileName(clean) + PROGRAM_EXT);
    if (!xml.writeTo(w.file) || (p.fromP08 && !writeP08(p, slot, folder.getSiblingFile("08 SysEx"), w)))
        return w;
    setProgramName(clean);
    loadUserPrograms();
    for (size_t i = 0; i < userPrograms.size(); i++)
        if (userPrograms[i].file == w.file) {
            program = w.program = NFACTORY + (int)i;
            markPatchClean();
            updateHostDisplay(ChangeDetails().withProgramChanged(true));
            break;
        }
    return w;
}

/* ------------------------------------------------------------------------------- the block --- */
bool ReevesProcessor::isBusesLayoutSupported(const BusesLayout &layouts) const
{
    if (layouts.getMainOutputChannelSet() != juce::AudioChannelSet::stereo())
        return false;
    for (int bus = 1; bus < layouts.outputBuses.size(); ++bus) {
        const auto &cs = layouts.outputBuses.getReference(bus);
        if (!cs.isDisabled() && cs != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void ReevesProcessor::prepareToPlay(double sampleRate, int samplesPerBlock)
{
    currentSampleRate = sampleRate > 8000.0 ? sampleRate : 48000.0;
    monoScratchR.assign(static_cast<size_t>(std::max(16384, samplesPerBlock)), 0.0f);
    uiMidi.reset(currentSampleRate);
    engine.prepare(currentSampleRate);
    safetyLimiter.prepare(currentSampleRate);
    safetyLimiter.setMode(effectiveLimiterMode(extendedSettings.rt));
    resetAuxDelay();
    postFxRack.prepare(currentSampleRate);
    captureRing.setSize(2, (int)(currentSampleRate * 8.0), false, true, true);
    captureWritePos.store(0, std::memory_order_relaxed);
    keysUp();
    Program cur = currentProgram();
    if (!pendingProgFifo.push(cur)) {
        Program dropped;
        pendingProgFifo.pop(dropped);
        pendingProgFifo.push(cur);
    }
    started = false;
    sentVoices = -1;
    setLatencySamples(safetyLimiter.latencySamples());
}

void ReevesProcessor::keysUp() { keyNote.fill(-1); }

/* every note let go and the pedal up, for when their note-offs could be lost */
void ReevesProcessor::releaseAll()
{
    engine.allOff();
    engine.sustain(false);
    auditionPending.store(false, std::memory_order_relaxed);
    stopAuditionPending.store(false, std::memory_order_relaxed);
    auditionActive = false;
    auditionSamplesLeft = 0;
    keysUp();
}

/* the parameters, when they change: none while the host still has the old program's, and none whose MIDI value
 * the host does not have yet */
void ReevesProcessor::sendParams()
{
    if (pcSeq.load() != pcDone.load())
        return;
    for (int l = 0; l < 2; l++)
        for (int i = 0; i < NLAYER; i++) {
            int v = value(l, i);
            if (v != sentL[l][i] && follow[(size_t)(l * NLAYER + i)].load(std::memory_order_relaxed) < 0)
                setLayerParam(l, i, v);
        }
    for (int i = 0; i < NPROGRAM; i++) {
        int v = progValue(i);
        if (i != G_EDIT_B && v != sentP[i] && follow[(size_t)(2 * NLAYER + i)].load(std::memory_order_relaxed) < 0) {
            engine.setProgramParam(i, v);
            sentP[i] = (int16_t)v;
        }
    }
    /* EDIT LAYER: a new edit_b moves editLayer unless editLayer moved too; edit_b and the engine follow editLayer */
    auto &f = follow[(size_t)(2 * NLAYER + G_EDIT_B)];
    const int host = progValue(G_EDIT_B), asked = f.load();
    int seen = editSeen;
    if (asked < 0 && host != hostSeen)
        editLayer.compare_exchange_strong(seen, host);
    const int edit = editLayer.load();
    if (asked < 0 ? edit != host : asked != edit)
        f.store(edit);                          /* (the timer sets edit_b) */
    hostSeen = host;
    editSeen = edit;
    if (edit != sentP[G_EDIT_B]) {
        engine.setProgramParam(G_EDIT_B, edit);
        sentP[G_EDIT_B] = (int16_t)edit;
    }
}

void ReevesProcessor::setLayerParam(int l, int p, int v)
{
    if (p == L_SEQ_ON && LAYER[p].kind == K_ONOFF && engine.program().layer[l][L_SEQ_TYPE] == ST_POLY)
        engine.seqPlay(l, v != 0);
    engine.setParam(l, p, v);
    sentL[l][p] = (int16_t)v;
}

void ReevesProcessor::setEngineProgram(const Program &p)
{
    const bool restore = restorePlay.exchange(false);
    Program loaded = p;
    const Program curEngine = engine.program();
    for (int l = 0; l < 2; l++) {
        for (int i = 0; i < NLAYER; i++) {
            if (midiCc.isLocked(lparam[l][i]->paramID))
                loaded.layer[l][i] = (int16_t)value(l, i);
        }
        for (int t = 0; t < GSEQ_TRACKS; t++) {
            for (int s = 0; s < GSEQ_STEPS; s++) {
                if (isGatedStepLocked(l, t, s))
                    loaded.seq[l].gated[t][s] = curEngine.seq[l].gated[t][s];
            }
        }
    }
    for (int i = 0; i < NPROGRAM; i++) {
        if (midiCc.isLocked(pparam[i]->paramID))
            loaded.prog[i] = (int16_t)progValue(i);
    }
    loaded.prog[G_EDIT_B] = (int16_t)editLayer.load();   /* (SINGLE plays the edited layer, not the stored one) */
    engine.setProgram(loaded);
    if (restore) {
        /* estimate: restoring a project keeps PLAY on when saved with PLAY on */
        for (int l = 0; l < 2; l++)
            if (p.layer[l][L_SEQ_TYPE] == ST_POLY && p.layer[l][L_SEQ_ON]
                && (loaded.prog[G_LAYER_MODE] != LM_SINGLE || l == loaded.prog[G_EDIT_B]))
                engine.seqPlay(l, true);
    }
    for (int l = 0; l < 2; l++)
        for (int i = 0; i < NLAYER; i++)
            sentL[l][i] = engine.program().layer[l][i];
    for (int i = 0; i < NPROGRAM; i++)
        sentP[i] = loaded.prog[i];
    for (int l = 0; l < 2; l++)   /* (the host's seq_on takes the engine's PLAY, through the timer) */
        follow[(size_t)(l * NLAYER + L_SEQ_ON)].store(sentL[l][L_SEQ_ON]);
    started = true;
}

/* bank select counts in 128s: bank 0 is the factory bank */
void ReevesProcessor::programChange(int pc)
{
    if (rtSettingsBuf.read().ignoreProgramChange)
        return;
    const int index = (bankMsb * 128 + bankLsb) * 128 + pc;
    const int count = totalPrograms.load(std::memory_order_acquire);
    if (index < 0 || index >= count)
        return;
    editLayer = 0;                              /* (now: the CCs after it edit layer A) */
    restorePlay.store(false);
    midiCc.clearPerformance();
    for (auto &f : follow)   /* (the program replaces the values that MIDI set before it) */
        f.store(-1);
    if (index < NFACTORY)
        setEngineProgram(factory()[(size_t)index]);
    else if (const auto *uList = rtUserPrograms.load(std::memory_order_acquire)) {
        const size_t uIdx = (size_t)(index - NFACTORY);
        if (uIdx < uList->size())
            setEngineProgram((*uList)[uIdx]);
    }
    pcProgram.store(index);
    pcSeq.fetch_add(1);
}

/* the host's parameters and display take a program change */
void ReevesProcessor::timerCallback()
{
    const int wantedLat = safetyLimiter.latencySamples();
    if (getLatencySamples() != wantedLat)
        setLatencySamples(wantedLat);
    const uint32_t seq = pcSeq.load();
    const int index = pcProgram.exchange(-1);
    if (index >= 0 && index < programCount())
        setCurrentProgram(index);
    pcDone.store(seq);
    for (size_t k = 0; k < follow.size(); k++) {
        int v = follow[k].load();
        if (v < 0)
            continue;
        auto *q = k < 2 * NLAYER ? lparam[k / NLAYER][k % NLAYER] : pparam[k - 2 * NLAYER];
        q->setValueNotifyingHost(q->convertTo0to1((float)v));
        follow[k].compare_exchange_strong(v, -1);
    }
    juce::File play;
    bool saved = false;
    while (sysexFifo.getNumReady() > 0) {
        const auto scope = sysexFifo.read(1);
        const Sysex &s = sysexSlots[(size_t)scope.startIndex1];
        saved = saveSysex(s.data.data(), (size_t)s.len, play) || saved;
    }
    if (saved) {
        rescanUser();
        for (size_t i = 0; i < userPrograms.size(); i++)
            if (userPrograms[i].file == play) {
                setCurrentProgram(NFACTORY + (int)i);
                break;
            }
    }
}

void ReevesProcessor::queueSysex(const juce::MidiMessage &m)
{
    const int len = m.getRawDataSize();
    if (len > (int)sizeof(Sysex::data))
        return;
    const auto scope = sysexFifo.write(1);
    if (scope.blockSize1 == 0)
        return;
    Sysex &s = sysexSlots[(size_t)scope.startIndex1];
    std::memcpy(s.data.data(), m.getRawData(), (size_t)len);
    s.len = len;
}

/* into the program folder; a bank's run of dumps shares a file. play: a new file */
bool ReevesProcessor::saveSysex(const uint8_t *d, size_t n, juce::File &play)
{
    const auto p08 = p08ReadSyx(d, n);
    const auto rev2 = rev2ReadSyx(d, n);
    if (p08.empty() && rev2.empty())
        return false;
    const bool editBuffer = p08.empty() ? rev2[0].number < 0 : p08[0].number < 0;
    const double now = juce::Time::getMillisecondCounterHiRes();
    const bool first = editBuffer || now - lastDumpMs > RECEIVE_GAP_MS;
    auto file = receiving;
    if (first) {
        const auto folder = programFolder();
        folder.createDirectory();
        const auto name = "Received " + juce::Time::getCurrentTime().formatted("%Y-%m-%d %H%M%S");
        file = folder.getNonexistentChildFile(name, ".syx", true);
    }
    if (!file.appendData(d, n))
        return false;
    if (!editBuffer) {
        receiving = file;
        lastDumpMs = now;
    }
    if (first)
        play = file;
    return true;
}

/* NRPN data entry: CC 99 and 98 pick the number, CC 6 holds the value's MSB until CC 38 sends the value, and CC 96
 * and 97 step it by 1 */
void ReevesProcessor::dataEntry(int cc, int v)
{
    switch (cc) {
    case 99: nrpnMsb = v; break;
    case 98: nrpn = nrpnMsb * 128 + v; break;
    case 6: dataMsb = v; break;
    case 38:
        if (nrpn >= 0)
            nrpnIn(nrpn, dataMsb * 128 + v, 0);
        break;
    case 96:
    case 97:
        if (nrpn >= 0)
            nrpnIn(nrpn, 0, cc == 96 ? 1 : -1);
        break;
    // estimate: any RPN ends the NRPN. The Rev2 honors only the RPN null (127, 127), and a host's RPN 0 (bend
    // range) must not change the last NRPN's parameter.
    case 100:
    case 101: nrpn = -1; break;
    default: break;
    }
}

/* an NRPN: a value in the Rev2's stored units, or a step of 1 from the value now */
void ReevesProcessor::nrpnIn(int number, int v, int step)
{
    const int edit = editLayer.load();
    if (number == 4190 || number == 16383) {      /* Layer A/B Switch, Seq Rec On/Off */
        if (step == 0 && number == 4190)
            editLayer = v != 0;
        else if (step == 0) {   /* estimate: while PLAY runs, on holds RECORD and off lets it go */
            recHold = v != 0 && engine.seqPlaying();
            engine.seqRecord(edit, v != 0);
        }
        return;
    }
    int layer = number >= 2048 && number < 4096 ? 1 : 0;
    MidiTarget t = nrpnTarget(number - 2048 * layer);
    if (number == 1088 || number == 4188) {       /* Seq Play/Stop (4188: what a user saw a Rev2 send) */
        t = {MidiTarget::LAYER, L_SEQ_ON};
        layer = edit;
    }
    if (t.kind == MidiTarget::NONE || (t.kind == MidiTarget::PROGRAM && layer == 1))
        return;                                   /* (A/B Mode and Split Point have no layer B number) */
    if (step != 0) {
        const Program &p = engine.program();
        const int now = t.kind == MidiTarget::PROGRAM ? p.prog[t.param]
                        : t.kind == MidiTarget::GATED ? p.seq[layer].gated[t.param / GSEQ_STEPS][t.param % GSEQ_STEPS]
                                                      : p.layer[layer][t.param];
        v = clampValue(t, now + step);
    } else
        v = nrpnValue(t, v);
    midiValue(layer, t, v);
}

/* a value from MIDI: the engine takes it at once, the timer sets the host's parameter */
void ReevesProcessor::midiValue(int layer, const MidiTarget &t, int v)
{
    switch (t.kind) {
    case MidiTarget::LAYER:
        if (midiCc.isLocked(lparam[layer][t.param]->paramID))
            return;
        setLayerParam(layer, t.param, v);
        follow[(size_t)(layer * NLAYER + t.param)].store(v);
        break;
    case MidiTarget::PROGRAM:
        if (midiCc.isLocked(pparam[t.param]->paramID))
            return;
        engine.setProgramParam(t.param, v);
        sentP[t.param] = (int16_t)v;
        follow[(size_t)(2 * NLAYER + t.param)].store(v);
        break;
    case MidiTarget::GATED:
        if (isGatedStepLocked(layer, t.param / GSEQ_STEPS, t.param % GSEQ_STEPS))
            return;
        engine.setGatedStep(layer, t.param / GSEQ_STEPS, t.param % GSEQ_STEPS, v);
        break;
    case MidiTarget::NONE: break;
    }
}

void ReevesProcessor::handleMidi(const juce::MidiMessage &m)
{
    const auto &rt = rtSettingsBuf.read();
    if (!m.isSysEx() && rt.midiChannelFilter > 0 && m.getChannel() > 0 && m.getChannel() != rt.midiChannelFilter)
        return;

    if (m.isNoteOn() || m.isNoteOff()) {
        const int rawKey = m.getNoteNumber();
        int &played = keyNote[(size_t)rawKey];
        if (played >= 0)
            engine.noteOff(played);
        int note = rawKey + 12 * transpose;
        if (m.isNoteOn() && rt.scaleLockType != 0 && note >= 0 && note <= 127)
            note = suite::applyScaleLock(note, rt.scaleLockRoot, static_cast<suite::ScaleLockType>(rt.scaleLockType));
        played = note;
        /* p.48: RECORD held, the key transposes the sequences. estimate: it is silent and counts after TRANSPOSE */
        const bool holdKey = m.isNoteOn() && recHold.load();
        if (holdKey)
            engine.seqTranspose(played);
        if (m.isNoteOff() || played < 0 || played > 127 || holdKey)
            played = -1;
        else {
            const float vel = rt.velocityCurve == 0.0f
                ? m.getFloatVelocity()
                : (float)suite::shapeVelocity127(m.getVelocity(), rt.velocityCurve) / 127.0f;
            engine.noteOn(played, vel);
        }
    } else if (m.isPitchWheel()) {   /* estimate: the bend, both pressures and the CCs below act linearly */
        const float bend = (float)(m.getPitchWheelValue() - 8192) / 8192.0f;
        engine.bend(bend);
        pitchBendNow.store(bend, std::memory_order_relaxed);
    } else if (m.isChannelPressure()) {
        const float p = suite::shapeCurve01((float)m.getChannelPressureValue() / 127.0f, rt.aftertouchCurve);
        engine.pressure(p);
    } else if (m.isAftertouch()) {
        if (const int note = keyNote[(size_t)m.getNoteNumber()]; note >= 0) {
            const float p = suite::shapeCurve01((float)m.getAfterTouchValue() / 127.0f, rt.aftertouchCurve);
            engine.polyPressure(note, p);
        }
    } else if (m.isProgramChange()) {
        programChange(m.getProgramChangeNumber());
    } else if (m.isSysEx()) {
        queueSysex(m);
    } else if (m.isController()) {
        const int cc = m.getControllerNumber(), raw = m.getControllerValue();
        const float v = (float)raw / 127.0f;
        /* Panic / All Notes Off / Reset All Controllers always execute even if CCs are mapped */
        if (cc == 120) {
            engine.panic();
            safetyLimiter.reset();
            resetAuxDelay();
            postFxRack.reset();
            keysUp();
            keyboardState.reset();
            return;
        }
        if (cc == 123) {
            engine.allOff();
            keysUp();
            return;
        }
        if (cc == 121) {
            engine.bend(0.0f);
            engine.modWheel(0.0f);
            pitchBendNow.store(0.0f, std::memory_order_relaxed);
            modWheelNow.store(0.0f, std::memory_order_relaxed);
            engine.pressure(0.0f);
            for (int note = 0; note < 128; note++)
                engine.polyPressure(note, 0.0f);
            engine.breath(0.0f);
            engine.foot(0.0f);
            engine.expression(0.0f);
            engine.brightness(0.0f);
            engine.sustain(false);
            midiVolume.store(1.0f);
            midiCc.clearPerformance();
            return;
        }
        if (cc == 64) {
            const bool down = raw >= 64;
            engine.sustain(rt.sustainInverted ? !down : down);
            return;
        }
        dataEntry(cc, raw);                       /* (NRPN data entry works on a mapped CC too) */
        if (midiCc.applyCc(cc, raw)) {
            sendParams();
            return;
        }
        switch (cc) {
        case 0: bankMsb = raw; break;
        case 32: bankLsb = raw; break;
        case 1:
            engine.modWheel(v);
            modWheelNow.store(v, std::memory_order_relaxed);
            break;
        case 2: engine.breath(v); break;
        case 4: engine.foot(v); break;
        case 7: midiVolume.store(v); break;
        case 11: engine.expression(v); break;
        case 74: engine.brightness(v); break;
        default:
            if (const int n = ccNrpn(cc); n >= 0) {   /* the chart, on the layer the panel edits */
                const MidiTarget t = nrpnTarget(n);
                midiValue(editLayer.load(), t, ccValue(t, raw));
            }
            break;
        }
    }
}

/* a host bypass drops MIDI, so a note-off or a pedal-up sent then is lost: the first bypassed block lets every note go */
void ReevesProcessor::processBlockBypassed(juce::AudioBuffer<float> &buffer, juce::MidiBuffer &midi)
{
    if (!bypassed)
        releaseAll();
    bypassed = true;
    keyboardState.processNextMidiBuffer(midi, 0, buffer.getNumSamples(), false);
    buffer.clear();
}

void ReevesProcessor::processBlock(juce::AudioBuffer<float> &buffer, juce::MidiBuffer &midi)
{
    juce::ScopedNoDenormals noDenormals;
    bypassed = false;
    const double tStartMs = juce::Time::getMillisecondCounterHiRes();
    const int n = buffer.getNumSamples();
    const int totalBufCh = buffer.getNumChannels();
    if (n <= 0 || totalBufCh <= 0) {
        for (const auto meta : midi)             /* (no audio to render, but a note-off still counts) */
            handleMidi(meta.getMessage());
        return;
    }

    // Bounds-check bus pointers directly against buffer.getNumChannels() so 1-ch buffers never read OOB.
    const int bus0Ch = getChannelCountOfBus(false, 0);
    const int mainCh = std::min(totalBufCh, std::max(1, bus0Ch));
    const bool isStereoMain = (mainCh > 1);
    float *L = buffer.getWritePointer(0);
    float *R = isStereoMain ? buffer.getWritePointer(1) : nullptr;
    const bool useMonoScratch = (!isStereoMain && n <= static_cast<int>(monoScratchR.size()));
    if (useMonoScratch)
        R = monoScratchR.data();

    float *lAL = nullptr, *lAR = nullptr, *lBL = nullptr, *lBR = nullptr;
    int chOff = bus0Ch;
    const int bus1Ch = (getBusCount(false) > 1) ? getChannelCountOfBus(false, 1) : 0;
    if (getBusCount(false) > 1 && getBus(false, 1)->isEnabled() && bus1Ch >= 2 && chOff + 2 <= totalBufCh) {
        lAL = buffer.getWritePointer(chOff);
        lAR = buffer.getWritePointer(chOff + 1);
    }
    chOff += bus1Ch;
    const int bus2Ch = (getBusCount(false) > 2) ? getChannelCountOfBus(false, 2) : 0;
    if (getBusCount(false) > 2 && getBus(false, 2)->isEnabled() && bus2Ch >= 2 && chOff + 2 <= totalBufCh) {
        lBL = buffer.getWritePointer(chOff);
        lBR = buffer.getWritePointer(chOff + 1);
    }

    const auto &rt = rtSettingsBuf.read();
    if (rt.midiChannelFilter != midiChannel) {   /* (the old channel's note-offs and pedal-up are dropped now) */
        midiChannel = rt.midiChannelFilter;
        releaseAll();
    }
    const auto &ts = rtTuningBuf.read();
    engine.setMicrotuning(ts.cents, ts.masterCents, ts.custom);
    engine.setVintageDriftScale(rt.vintageDrift * 2.0f);
    engine.setAnalogUnison(rt.unisonModel, rt.unisonVintage, rt.unisonBody);
    engine.setStereoVoiceSpread(rt.voiceSpread);
    engine.setBendRangeOverride(rt.pitchBendRangeOverride);
    engine.setPolyLimitOverride(rt.polyphonyLimit);
    engine.setVoiceStealMode(rt.voiceStealPriority);
    const int qSetting = isNonRealtime() ? rt.offlineQuality : rt.realtimeQuality;
    engine.setQualityOverride(qSetting == 0 ? 0 : (qSetting == 1 ? 1 : (qSetting == 2 ? 2 : -1)));

    /* a whole program (a program change, a project): drain SPSC queue to latest */
    Program latestProg;
    bool gotProg = false;
    while (pendingProgFifo.pop(latestProg))
        gotProg = true;
    if (gotProg)
        setEngineProgram(latestProg);

    sendParams();
    int voices = 8 * (1 + (int)std::lround(voicesRaw_->load(std::memory_order_relaxed)));
    if (voices != sentVoices) {
        engine.setVoices(voices);
        sentVoices = voices;
    }
    transpose = (int)std::lround(transposeRaw_->load(std::memory_order_relaxed));
    engine.setQuality(qualityRaw_->load(std::memory_order_relaxed) > 0.5f ? 1 : 0);
    /* CC 7 scales MASTER VOLUME (the guide); estimate: its gain is its square (volumeGain squares the product) */
    engine.setVolume(MidiCcMapping::valueForEntry(volumeCc_) * midiVolume.load(std::memory_order_relaxed));

    /* the panel's commands */
    {
        int s1, n1, s2, n2;
        fifo.prepareToRead(fifo.getNumReady(), s1, n1, s2, n2);
        auto run = [&](const Command &c) {
            switch (c.c) {
            case C_PLAY: engine.seqPlay(c.layer, c.v != 0); break;
            case C_RECORD:   /* (while PLAY runs, v is the button: 1 down, 0 up) */
                recHold = c.v != 0 && engine.seqPlaying();
                engine.seqRecord(c.layer, c.v != 0);
                break;
            case C_RECORD_UP: recHold = false; break;   /* (the panel's RECORD key comes up) */
            case C_REST: engine.seqRest(c.layer); break;
            case C_TIE: engine.seqTie(c.layer); break;
            case C_BACK: engine.seqBack(c.layer); break;
            case C_HOLD: engine.hold(c.v != 0); break;
            case C_CHORD: engine.unisonChord(c.layer); break;
            case C_GSTEP: engine.setGatedStep(c.layer, c.a, c.b, c.v); break;
            case C_PANIC:
                engine.panic();
                engine.bend(0.0f);
                pitchBendNow.store(0.0f, std::memory_order_relaxed);
                auditionPending.store(false, std::memory_order_relaxed);
                stopAuditionPending.store(false, std::memory_order_relaxed);
                auditionActive = false;
                auditionSamplesLeft = 0;
                safetyLimiter.reset();
                resetAuxDelay();
                postFxRack.reset();
                keysUp();
                keyboardState.reset();
                break;
            default: break;
            }
        };
        for (int i = 0; i < n1; i++)
            run(cmds[(size_t)(s1 + i)]);
        for (int i = 0; i < n2; i++)
            run(cmds[(size_t)(s2 + i)]);
        fifo.finishedRead(n1 + n2);
    }

    if (stopAuditionPending.exchange(false, std::memory_order_acq_rel)) {
        auditionPending.store(false, std::memory_order_relaxed);
        if (auditionActive) {
            engine.noteOff(60);
            engine.noteOff(64);
            engine.noteOff(67);
            auditionActive = false;
        }
        auditionSamplesLeft = 0;
    }
    if (auditionPending.exchange(false, std::memory_order_acq_rel)) {
        if (auditionActive) {
            engine.noteOff(60);
            engine.noteOff(64);
            engine.noteOff(67);
        }
        engine.noteOn(60, 0.78f);
        engine.noteOn(64, 0.72f);
        engine.noteOn(67, 0.72f);
        auditionActive = true;
        auditionSamplesLeft = (int)(currentSampleRate * 0.45);
    }

    /* the host's tempo and position; with no tempo (the standalone app) each layer keeps its own BPM */
    bool sync = false;
    double bpm = 120.0, ppq = 0.0;
    bool playing = false;
    if (auto *ph = getPlayHead())
        if (auto pos = ph->getPosition()) {
            if (auto b = pos->getBpm()) {
                bpm = *b;
                sync = hostSyncRaw_->load(std::memory_order_relaxed) > 0.5f;
            }
            playing = pos->getIsPlaying();
            if (auto q = pos->getPpqPosition())
                ppq = *q;
        }
    engine.host(playing, ppq, bpm, sync);

    uiMidi.removeNextBlockOfMessages(midi, n);
    keyboardState.processNextMidiBuffer(midi, 0, n, true);

    juce::MidiBuffer midiOut;
    rv::Engine::MidiOutEvent outEv[rv::Engine::MAX_MIDI_OUT];
    auto flushMidiOut = [&](int baseSample) {
        const int cnt = engine.drainMidiOut(outEv, rv::Engine::MAX_MIDI_OUT);
        for (int i = 0; i < cnt; ++i) {
            const uint8_t bytes[3] = {outEv[i].status, outEv[i].d1, outEv[i].d2};
            midiOut.addEvent(bytes, 3, juce::jlimit(0, juce::jmax(0, n - 1), baseSample + outEv[i].sampleOffset));
        }
    };

    auto renderSpan = [&](int start, int count) {
        if (count <= 0)
            return;
        if (R != nullptr) {
            engine.renderMulti(L + start, R + start,
                               lAL ? lAL + start : nullptr, lAR ? lAR + start : nullptr,
                               lBL ? lBL + start : nullptr, lBR ? lBR + start : nullptr,
                               count);
            return;
        }
        const int scratchCap = static_cast<int>(monoScratchR.size());
        int pos = 0;
        while (pos < count) {
            const int chunk = scratchCap > 0 ? std::min(count - pos, scratchCap) : (count - pos);
            float *tmpR = scratchCap > 0 ? monoScratchR.data() : (L + start + pos);
            engine.renderMulti(L + start + pos, tmpR,
                               lAL ? lAL + start + pos : nullptr, lAR ? lAR + start + pos : nullptr,
                               lBL ? lBL + start + pos : nullptr, lBR ? lBR + start + pos : nullptr,
                               chunk);
            if (tmpR != L + start + pos) {
                for (int i = 0; i < chunk; ++i)
                    L[start + pos + i] = 0.5f * (L[start + pos + i] + tmpR[i]);
            }
            pos += chunk;
        }
    };

    int done = 0;
    for (const auto meta : midi) {
        int at = juce::jlimit(0, n, meta.samplePosition);
        if (at > done) {
            renderSpan(done, at - done);
            flushMidiOut(done);
            done = at;
        }
        handleMidi(meta.getMessage());
    }
    if (n > done) {
        renderSpan(done, n - done);
        flushMidiOut(done);
    }

    if (auditionActive) {
        auditionSamplesLeft -= n;
        if (auditionSamplesLeft <= 0) {
            engine.noteOff(60);
            engine.noteOff(64);
            engine.noteOff(67);
            auditionActive = false;
        }
    }

    /* Optional Post-FX Rack (bypassed by default) + Safety Limiter */
    if (R != nullptr) {
        postFxRack.process(L, R, n, rt.postFx, (float)bpm);
        if (useMonoScratch) {
            for (int i = 0; i < n; ++i)
                L[i] = 0.5f * (L[i] + R[i]);
        }
    } else {
        const int scratchCap = static_cast<int>(monoScratchR.size());
        int pos = 0;
        while (pos < n) {
            const int chunk = scratchCap > 0 ? std::min(n - pos, scratchCap) : (n - pos);
            float *tmpR = scratchCap > 0 ? monoScratchR.data() : (L + pos);
            if (tmpR != L + pos)
                std::memcpy(tmpR, L + pos, static_cast<size_t>(chunk) * sizeof(float));
            postFxRack.process(L + pos, tmpR, chunk, rt.postFx, (float)bpm);
            if (tmpR != L + pos) {
                for (int i = 0; i < chunk; ++i)
                    L[pos + i] = 0.5f * (L[pos + i] + tmpR[i]);
            }
            pos += chunk;
        }
    }

    if (clearClipPending.exchange(false, std::memory_order_relaxed))
        safetyLimiter.clearClip();
    const auto limiterMode = effectiveLimiterMode(rt);
    safetyLimiter.setMode(limiterMode);
    safetyLimiter.setMasterVolumeDb(rt.masterVolumeDb);
    safetyLimiter.setCeilingDb(rt.limiterCeilingDb);
    safetyLimiter.process(L, isStereoMain ? R : nullptr, n);

    auto &bridge = suite::StandaloneAudioBridge::instance();
    bridge.mixMetronomeIfEnabled(L, isStereoMain ? R : nullptr, n, currentSampleRate);
    const float *tapPtrs[2] = {L, isStereoMain ? R : L};
    bridge.tapAudioBlock(tapPtrs, 2, n);

    if (limiterMode == suite::SafetyLimiter::Mode::Lookahead) {
        float *const auxPtrs[4] = {lAL, lAR, lBL, lBR};
        const bool anyAux = (lAL || lAR || lBL || lBR);
        if (!anyAux) {
            if (auxDelayActive)
                resetAuxDelay();
        } else {
            if (!auxDelayActive) {
                resetAuxDelay();
                auxDelayActive = true;
            }
            for (int i = 0; i < n; ++i) {
                const int readPos = (auxDelayPos - suite::SafetyLimiter::kLookaheadSamples) & suite::SafetyLimiter::kRingMask;
                for (int c = 0; c < 4; ++c) {
                    auto &ring = auxDelayRing[(size_t)c];
                    if (auxPtrs[c] != nullptr) {
                        const float in = auxPtrs[c][i];
                        auxPtrs[c][i] = ring[(size_t)readPos];
                        ring[(size_t)auxDelayPos] = in;
                    } else {
                        ring[(size_t)auxDelayPos] = 0.0f;
                    }
                }
                auxDelayPos = (auxDelayPos + 1) & suite::SafetyLimiter::kRingMask;
            }
        }
    } else if (auxDelayActive) {
        resetAuxDelay();
    }

    outPeakL.store(safetyLimiter.peakL(), std::memory_order_relaxed);
    outPeakR.store(safetyLimiter.peakR(), std::memory_order_relaxed);
    outGrDb.store(safetyLimiter.gainReductionDb(), std::memory_order_relaxed);
    outClipped.store(safetyLimiter.clipped(), std::memory_order_relaxed);

    /* Capture ring for Drag-to-DAW WAV */
    const int ringLen = captureRing.getNumSamples();
    if (ringLen > 0) {
        int wp = captureWritePos.load(std::memory_order_relaxed);
        float *cL = captureRing.getWritePointer(0);
        float *cR = captureRing.getWritePointer(1);
        const float *srcR = isStereoMain ? R : L;
        for (int i = 0; i < n; ++i) {
            cL[wp] = L[i];
            cR[wp] = srcR[i];
            if (++wp >= ringLen) wp = 0;
        }
        captureWritePos.store(wp, std::memory_order_relaxed);
    }

    midi.swapWith(midiOut);

    /* for the editor */
    for (int v = 0; v < MAXV; v++) {
        voiceLevel[v].store(engine.voiceLevel(v), std::memory_order_relaxed);
        voiceLayer[v].store(engine.voiceLayer(v), std::memory_order_relaxed);
    }
    for (int l = 0; l < 2; l++) {
        seqStepNow[l].store(engine.seqStep(l), std::memory_order_relaxed);
        recStepNow[l].store(engine.seqRecStep(l), std::memory_order_relaxed);
        recording[l].store(engine.seqRecording(l), std::memory_order_relaxed);
        beatLed[l].store(engine.clockBeat(l), std::memory_order_relaxed);
        for (int k = 0; k < 4; k++)
            lfoNow[l][k].store(engine.lfoValue(l, k), std::memory_order_relaxed);
    }
    bpmNow.store(engine.bpmNow(0), std::memory_order_relaxed);
    holdNow.store(engine.holding(), std::memory_order_relaxed);
    activeVoicesNow.store(engine.voicesSounding(), std::memory_order_relaxed);
    /* what the engine changed itself: PLAY and the arp (PLAY's stop turns it off), for the host's parameters */
    for (int l = 0; l < 2; l++)
        for (const int i : {L_SEQ_ON, L_ARP_ON})
            if (engine.program().layer[l][i] != sentL[l][i]) {
                sentL[l][i] = engine.program().layer[l][i];
                follow[(size_t)(l * NLAYER + i)].store(sentL[l][i]);
            }
    /* what the engine changed itself: wait-free TripleBuffer publish of sequences & chords when dirty */
    if (pendingProgFifo.empty()
        && (engine.consumeSeqChordDirty() || !liveFeedbackReady.load(std::memory_order_relaxed))) {
        const Program &ep = engine.program();
        auto &fb = liveFeedback.writeSlot();
        std::memcpy(fb.seq, ep.seq, sizeof(fb.seq));
        std::memcpy(fb.chord, ep.chord, sizeof(fb.chord));
        liveFeedback.publish();
        liveFeedbackReady.store(true, std::memory_order_release);
    }

    const double blockBudgetMs = 1000.0 * (double)n / currentSampleRate;
    const float load = blockBudgetMs > 0.0 ? (float)((juce::Time::getMillisecondCounterHiRes() - tStartMs) / blockBudgetMs) : 0.0f;
    cpuLoadNow.store(cpuLoadNow.load(std::memory_order_relaxed) * 0.85f + load * 0.15f, std::memory_order_relaxed);
}

/* ------------------------------------------------------------------------------ state --- */
void ReevesProcessor::getStateInformation(juce::MemoryBlock &destData)
{
    auto state = apvts.copyState();
    midiCc.writeState(state);
    state.setProperty("program", program, nullptr);
    state.setProperty("uiScale", (double)uiScale.load(), nullptr);
    state.setProperty("uiScaleSet", uiScaleSet.load(), nullptr);
    state.setProperty("editLayer", editLayer.load(), nullptr);
    juce::StringArray lockedSteps;
    for (int l = 0; l < 2; l++)
        for (int t = 0; t < GSEQ_TRACKS; t++)
            for (int s = 0; s < GSEQ_STEPS; s++)
                if (isGatedStepLocked(l, t, s))
                    lockedSteps.add(juce::String(l) + ":" + juce::String(t) + ":" + juce::String(s));
    if (!lockedSteps.isEmpty())
        state.setProperty("lockedGatedSteps", lockedSteps.joinIntoString(","), nullptr);
    std::unique_ptr<juce::XmlElement> xml(state.createXml());
    auto *pg = xml->createNewChildElement(PROGRAM_TAG);
    programToXml(currentProgram(), *pg);
    if (auto extXml = extendedSettings.toXml())
        xml->addChildElement(extXml.release());
    if (auto abXml = abSlots.toXml())
        xml->addChildElement(abXml.release());
    copyXmlToBinary(*xml, destData);
}

void ReevesProcessor::setStateInformation(const void *data, int sizeInBytes)
{
    if (lastSession.shouldIgnoreIncomingState())
        return;

    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (!xml || !xml->hasTagName(apvts.state.getType()))
        return;

    {
        auto suppressDirty = lastSession.suppressMarkingDirty();
        applyingState = true;

        const bool prevLock = extendedSettings.rt.lockMasterSection;
        const float prevMasterDb = extendedSettings.rt.masterVolumeDb;
        const int prevLimiterMode = extendedSettings.rt.limiterMode;
        const float prevCeilingDb = extendedSettings.rt.limiterCeilingDb;
        auto *volParam = apvts.getParameter("volume");
        const float prevVolNorm = volParam != nullptr ? volParam->getValue() : VOLUME_DEFAULT;

        Program p;
        bool hasProg = false;
        if (auto *pg = xml->getChildByName(PROGRAM_TAG)) {
            hasProg = programFromXml(*pg, p);
            xml->removeChildElement(pg, true);
        }
        if (auto *extXml = xml->getChildByName("OpenAMExtendedSettings")) {
            suite::ExtendedSettings restored;
            restored.fromXml(extXml);
            if (prevLock) {
                restored.rt.masterVolumeDb = prevMasterDb;
                restored.rt.limiterMode = prevLimiterMode;
                restored.rt.limiterCeilingDb = prevCeilingDb;
                restored.rt.lockMasterSection = true;
            }
            extendedSettings = restored;
            publishRtSettings();
            updateTuningSnapshot();
            xml->removeChildElement(extXml, true);
        } else {
            extendedSettings.rt.unisonModel = 0;
            extendedSettings.rt.unisonVintage = 1.0f;
            extendedSettings.rt.unisonBody = 1.0f;
            publishRtSettings();
        }
        if (auto *abXml = xml->getChildByName("OpenAMAbCompare")) {
            abSlots.fromXml(abXml);
            xml->removeChildElement(abXml, true);
        }
        auto state = juce::ValueTree::fromXml(*xml);
        midiCc.restoreState(state);
        state.removeChild(state.getChildWithName("MidiCcMappings"), nullptr);
        state.removeChild(state.getChildWithName("LockedParams"), nullptr);
        for (int l = 0; l < 2; l++)
            for (int t = 0; t < GSEQ_TRACKS; t++)
                for (int s = 0; s < GSEQ_STEPS; s++)
                    setGatedStepLocked(l, t, s, false);
        const auto lockedStepsStr = state.getProperty("lockedGatedSteps").toString();
        if (lockedStepsStr.isNotEmpty()) {
            for (const auto &tok : juce::StringArray::fromTokens(lockedStepsStr, ",", "")) {
                const auto parts = juce::StringArray::fromTokens(tok, ":", "");
                if (parts.size() == 3)
                    setGatedStepLocked(parts[0].getIntValue(), parts[1].getIntValue(), parts[2].getIntValue(), true);
            }
            state.removeProperty("lockedGatedSteps", nullptr);
        }
        program = juce::jlimit(0, juce::jmax(0, programCount() - 1), (int)state.getProperty("program", 0));
        compare = false;
        uiScale = (float)(double)state.getProperty("uiScale", 0.75);
        uiScaleSet = (bool)state.getProperty("uiScaleSet", false);
        editLayer = (int)state.getProperty("editLayer", 0);
        apvts.replaceState(state);
        /* replaceState does not change a bool whose raw value (such as 0.6) snaps to the state value */
        for (auto *prm : getParameters())
            if (prm->isBoolean())
                prm->setValue(prm->getValue() < 0.5f ? 0.0f : 1.0f);
        if (prevLock && volParam != nullptr)
            volParam->setValueNotifyingHost(prevVolNorm);
        if (hasProg) {
            /* the parameters came with the state; the sequences, chords and name with the program */
            for (int l = 0; l < 2; l++)
                for (int i = 0; i < NLAYER; i++)
                    p.layer[l][i] = (int16_t)value(l, i);
            for (int i = 0; i < NPROGRAM; i++)
                p.prog[i] = (int16_t)progValue(i);
            restorePlay.store(true);
            applyProgram(p, false);
        }
        applyingState = false;
    }

    lastSession.onExternalStateRestored();
}

/* ----------------------------------------------------------- Suite Workflow & Layer Ops --- */
void ReevesProcessor::copyLayer(int fromLayer, int toLayer)
{
    if (fromLayer < 0 || fromLayer > 1 || toLayer < 0 || toLayer > 1 || fromLayer == toLayer)
        return;
    Program p = currentProgram();
    for (int i = 0; i < NLAYER; ++i)
        p.layer[toLayer][i] = p.layer[fromLayer][i];
    p.seq[toLayer] = p.seq[fromLayer];
    std::memcpy(p.chord[toLayer], p.chord[fromLayer], sizeof(p.chord[toLayer]));
    applyProgram(p, true);
    patchDirty.store(true, std::memory_order_relaxed);
    captureUndoSnapshot();
    lastSession.markDirty();
}

void ReevesProcessor::swapLayers()
{
    Program p = currentProgram();
    for (int i = 0; i < NLAYER; ++i)
        std::swap(p.layer[0][i], p.layer[1][i]);
    std::swap(p.seq[0], p.seq[1]);
    int8_t tmp[16];
    std::memcpy(tmp, p.chord[0], sizeof(tmp));
    std::memcpy(p.chord[0], p.chord[1], sizeof(tmp));
    std::memcpy(p.chord[1], tmp, sizeof(tmp));
    applyProgram(p, true);
    patchDirty.store(true, std::memory_order_relaxed);
    captureUndoSnapshot();
    lastSession.markDirty();
}

void ReevesProcessor::publishRtSettings()
{
    rtSettingsBuf.publish(extendedSettings.rt);
    const auto mode = effectiveLimiterMode(extendedSettings.rt);
    safetyLimiter.setMode(mode);
    const int lat = (mode == suite::SafetyLimiter::Mode::Lookahead)
                        ? suite::SafetyLimiter::kLookaheadSamples
                        : 0;
    if (auto *mm = juce::MessageManager::getInstanceWithoutCreating(); mm == nullptr || mm->isThisTheMessageThread()) {
        if (getLatencySamples() != lat)
            setLatencySamples(lat);
    }
}

void ReevesProcessor::updateTuningSnapshot()
{
    TuningSnapshot ts{};
    const double a4 = juce::jlimit(415.0, 466.0, (double)extendedSettings.rt.masterTuneA4Hz);
    ts.masterCents = extendedSettings.rt.masterTuneCents + (float)(1200.0 * std::log2(a4 / 440.0));
    tuningTable.resetTo12Tet(a4, (double)extendedSettings.rt.masterTuneCents);
    bool loadedCustom = false;
    if (extendedSettings.sclFilePath.isNotEmpty()) {
        const juce::File f(extendedSettings.sclFilePath);
        if (f.existsAsFile()) {
            std::string kbmText;
            if (extendedSettings.kbmFilePath.isNotEmpty()) {
                const juce::File kf(extendedSettings.kbmFilePath);
                if (kf.existsAsFile())
                    kbmText = kf.loadFileAsString().toStdString();
            }
            loadedCustom = tuningTable.loadSclText(f.loadFileAsString().toStdString(), kbmText);
        }
    } else if (extendedSettings.tunFilePath.isNotEmpty()) {
        const juce::File f(extendedSettings.tunFilePath);
        if (f.existsAsFile())
            loadedCustom = tuningTable.loadTunText(f.loadFileAsString().toStdString());
    }
    const bool hasMts = mtsClient.hasMaster();
    ts.custom = loadedCustom || hasMts;
    for (int n = 0; n < 128; ++n) {
        const double hz = tuningTable.noteToHz(n, hasMts ? &mtsClient : nullptr);
        ts.cents[n] = (float)(1200.0 * std::log2(juce::jmax(1.0, hz) / 440.0) + 6900.0);
    }
    rtTuningBuf.publish(ts);
}

void ReevesProcessor::applyExtendedSettings(const suite::ExtendedSettings &s)
{
    extendedSettings = s;
    publishRtSettings();
    updateTuningSnapshot();
    lastSession.markDirty();
}

void ReevesProcessor::loadScalaFile(const juce::File &f)
{
    extendedSettings.sclFilePath = f.getFullPathName();
    extendedSettings.tunFilePath.clear();
    updateTuningSnapshot();
    lastSession.markDirty();
}

void ReevesProcessor::loadKbmFile(const juce::File &f)
{
    extendedSettings.kbmFilePath = f.getFullPathName();
    updateTuningSnapshot();
    lastSession.markDirty();
}

void ReevesProcessor::loadTunFile(const juce::File &f)
{
    extendedSettings.tunFilePath = f.getFullPathName();
    extendedSettings.sclFilePath.clear();
    extendedSettings.kbmFilePath.clear();
    updateTuningSnapshot();
    lastSession.markDirty();
}

void ReevesProcessor::resetCustomTuning()
{
    extendedSettings.sclFilePath.clear();
    extendedSettings.kbmFilePath.clear();
    extendedSettings.tunFilePath.clear();
    updateTuningSnapshot();
    lastSession.markDirty();
}

uint64_t ReevesProcessor::computeProgramHash(const Program &p)
{
    uint64_t h = 14695981039346656037ull;
    auto mix = [&](const void *ptr, size_t len) {
        const auto *b = static_cast<const uint8_t *>(ptr);
        for (size_t i = 0; i < len; ++i) {
            h ^= b[i];
            h *= 1099511628211ull;
        }
    };
    mix(p.layer, sizeof(p.layer));
    mix(p.prog, sizeof(p.prog));
    mix(p.seq, sizeof(p.seq));
    return h;
}

void ReevesProcessor::refreshPatchBankIndex()
{
    std::vector<suite::BankRecord> banks;
    {
        suite::BankRecord fb;
        fb.id = "factory";
        fb.name = "Alan M '08 Bank";
        fb.kind = suite::BankKind::Factory;
        fb.readOnly = true;
        fb.originalIndex = 0;
        fb.patches.reserve(NFACTORY);
        for (int i = 0; i < NFACTORY; ++i) {
            const auto &p = factory()[(size_t)i];
            suite::PatchRecord r;
            r.uri = "factory::" + juce::String(i);
            r.bankId = fb.id;
            r.bankIndex = 0;
            r.slotIndex = i;
            r.name = juce::String(p.name).trim();
            r.stdCategory = suite::mapNativeCategoryToStandard({}, r.name);
            r.contentHash = computeProgramHash(p);
            r.readOnly = true;
            fb.patches.push_back(std::move(r));
        }
        banks.push_back(std::move(fb));
    }

    std::map<juce::String, int> groupToBankIdx;
    auto ensureUserBank = [&](const juce::String &grp, const juce::File &folder) -> suite::BankRecord & {
        const auto key = grp.isEmpty() ? juce::String("User Programs") : grp;
        auto it = groupToBankIdx.find(key);
        if (it != groupToBankIdx.end())
            return banks[(size_t)it->second];
        suite::BankRecord ub;
        ub.id = "user:" + key;
        ub.name = key;
        ub.kind = suite::BankKind::User;
        ub.readOnly = false;
        ub.originalIndex = (int)banks.size();
        ub.folderPath = folder;
        const int idx = (int)banks.size();
        banks.push_back(std::move(ub));
        groupToBankIdx[key] = idx;
        return banks[(size_t)idx];
    };
    ensureUserBank({}, programFolder());
    for (int i = 0; i < (int)userPrograms.size(); ++i) {
        const auto &u = userPrograms[(size_t)i];
        auto &ub = ensureUserBank(u.group, u.file.getParentDirectory());
        suite::PatchRecord r;
        r.uri = ub.id + "::" + juce::String(NFACTORY + i);
        r.bankId = ub.id;
        r.bankIndex = ub.originalIndex;
        r.slotIndex = NFACTORY + i;
        r.name = juce::String(u.program.name).trim();
        r.stdCategory = suite::mapNativeCategoryToStandard({}, r.name);
        r.contentHash = computeProgramHash(u.program);
        r.readOnly = false;
        r.sourceFile = u.file;
        ub.patches.push_back(std::move(r));
    }
    for (const auto &src : patchBank.externalSources()) {
        if (!src.enabled)
            continue;
        const juce::File target(src.path);
        if (!target.exists())
            continue;
        const auto files = suite::PatchBankManager::collectPatchFiles(
            target, IMPORT_EXT, patchBank.zipCacheDirectory(), true);
        suite::BankRecord eb;
        eb.id = "ext_" + src.id;
        eb.name = target.getFileNameWithoutExtension();
        eb.kind = suite::BankKind::User;
        eb.readOnly = true;
        eb.originalIndex = (int)banks.size();
        eb.folderPath = target;
        int bankSlot = 0;
        for (size_t fi = 0; fi < files.size(); ++fi) {
            const auto &f = files[fi];
            if (f.getFileName().startsWith("._") || f.getSize() > (4 << 20))
                continue;
            const auto progs = programsIn(f);
            for (size_t pi = 0; pi < progs.size(); ++pi) {
                suite::PatchRecord r;
                r.uri = eb.id + "::" + juce::String((int)fi) + "::" + juce::String((int)pi);
                r.bankId = eb.id;
                r.bankIndex = eb.originalIndex;
                r.slotIndex = bankSlot++;
                r.name = juce::String(progs[pi].name).trim();
                r.stdCategory = suite::mapNativeCategoryToStandard({}, r.name);
                r.contentHash = computeProgramHash(progs[pi]);
                r.readOnly = true;
                r.sourceFile = f;
                eb.patches.push_back(std::move(r));
            }
        }
        banks.push_back(std::move(eb));
    }
    patchBank.setBanks(std::move(banks));
}

bool ReevesProcessor::loadPatchRecord(const suite::PatchRecord &r)
{
    if (!r.bankId.startsWith("ext_") && r.slotIndex >= 0 && r.slotIndex < programCount()) {
        setCurrentProgram(r.slotIndex);
        patchBank.recordRecent(r.uri);
        return true;
    }
    if (r.sourceFile.existsAsFile()) {
        auto progs = programsIn(r.sourceFile);
        if (!progs.empty()) {
            const size_t idx = r.bankId.startsWith("ext_")
                                   ? (size_t)juce::jlimit(0, (int)progs.size() - 1,
                                                          r.uri.fromLastOccurrenceOf("::", false, false).getIntValue())
                                   : 0u;
            compare = false;
            editLayer = 0;
            restorePlay.store(false);
            midiCc.clearPerformance();
            applyProgram(progs[idx], true);
            markPatchClean();
            patchBank.recordRecent(r.uri);
            captureUndoSnapshot();
            lastSession.markDirty();
            return true;
        }
    }
    return false;
}

bool ReevesProcessor::exportCurrentProgramSyx(const juce::File &dest) const
{
    const Program p = currentProgram();
    P08Dump d;
    std::vector<std::string> losses;
    programToP08(p, d.raw.data(), losses);
    d.bank = 1;
    d.number = -1;
    const auto bytes = p08WriteSyx(d);
    return !bytes.empty() && dest.replaceWithData(bytes.data(), bytes.size());
}

bool ReevesProcessor::exportAllUserProgramsZip(const juce::File &dest) const
{
    auto files = programFolder().findChildFiles(juce::File::findFiles, true, "*");
    std::vector<juce::File> vec;
    for (const auto &f : files)
        vec.push_back(f);
    if (vec.empty()) {
        auto tmp = juce::File::createTempFile(".oamr2");
        juce::XmlElement xml(PROGRAM_TAG);
        programToXml(currentProgram(), xml);
        xml.writeTo(tmp);
        vec.push_back(tmp);
        const bool ok = suite::PatchBankManager::exportFilesToZip(dest, vec);
        tmp.deleteFile();
        return ok;
    }
    return suite::PatchBankManager::exportFilesToZip(dest, vec);
}

void ReevesProcessor::createUserBankFolder(const juce::String &bankName)
{
    const auto clean = juce::File::createLegalFileName(bankName.trim());
    if (clean.isEmpty())
        return;
    programFolder().getChildFile(clean).createDirectory();
    rescanUser();
}

void ReevesProcessor::renameUserBankFolder(const juce::String &bankId, const juce::String &newName)
{
    const auto clean = juce::File::createLegalFileName(newName.trim());
    if (clean.isEmpty() || !bankId.startsWith("user:"))
        return;
    const auto oldRel = bankId.fromFirstOccurrenceOf("user:", false, false);
    if (oldRel == "User Programs")
        return;
    auto oldDir = programFolder().getChildFile(oldRel);
    if (oldDir.isDirectory()) {
        oldDir.moveFileTo(oldDir.getSiblingFile(clean));
        rescanUser();
    }
}

void ReevesProcessor::duplicateUserBankFolder(const juce::String &bankId)
{
    if (!bankId.startsWith("user:"))
        return;
    const auto oldRel = bankId.fromFirstOccurrenceOf("user:", false, false);
    if (oldRel == "User Programs")
        return;
    auto oldDir = programFolder().getChildFile(oldRel);
    if (oldDir.isDirectory()) {
        auto dest = oldDir.getNonexistentSibling();
        oldDir.copyDirectoryTo(dest);
        rescanUser();
    }
}

void ReevesProcessor::deleteUserBankFolder(const juce::String &bankId)
{
    if (!bankId.startsWith("user:"))
        return;
    const auto oldRel = bankId.fromFirstOccurrenceOf("user:", false, false);
    if (oldRel == "User Programs")
        return;
    auto oldDir = programFolder().getChildFile(oldRel);
    if (oldDir.isDirectory()) {
        oldDir.deleteRecursively();
        rescanUser();
    }
}

void ReevesProcessor::revertCurrentPatch()
{
    applyProgram(cleanProgram, true);
    markPatchClean();
    captureUndoSnapshot();
    lastSession.markDirty();
}

void ReevesProcessor::randomizeUnlocked(float amount01)
{
    suite::PatchBankManager::mutateApvtsParameters(
        apvts, amount01,
        [this](const juce::String &id) { return midiCc.isLocked(id); },
        [](const juce::String &id) {
            return id == "volume" || id == "voices" || id == "host_sync" || id == "quality" || id == "transpose" || id == "edit_b";
        },
        (uint32_t)juce::Time::getMillisecondCounter());
    patchDirty.store(true, std::memory_order_relaxed);
    captureUndoSnapshot();
    lastSession.markDirty();
}

void ReevesProcessor::copyPatchToClipboard()
{
    juce::XmlElement xml(PROGRAM_TAG);
    programToXml(currentProgram(), xml);
    patchClipboardXml = xml.toString();
    juce::SystemClipboard::copyTextToClipboard(patchClipboardXml);
}

bool ReevesProcessor::pastePatchFromClipboard()
{
    auto text = juce::SystemClipboard::getTextFromClipboard();
    if (text.isEmpty())
        text = patchClipboardXml;
    auto xml = juce::XmlDocument::parse(text);
    if (!xml || !xml->hasTagName(PROGRAM_TAG))
        return false;
    Program p;
    if (!programFromXml(*xml, p))
        return false;
    applyProgram(p, true);
    patchDirty.store(true, std::memory_order_relaxed);
    captureUndoSnapshot();
    lastSession.markDirty();
    return true;
}

void ReevesProcessor::triggerAuditionChord()
{
    stopAuditionPending.store(false, std::memory_order_relaxed);
    auditionPending.store(true, std::memory_order_release);
}

void ReevesProcessor::stopAuditionChord()
{
    auditionPending.store(false, std::memory_order_relaxed);
    stopAuditionPending.store(true, std::memory_order_release);
}

juce::MemoryBlock ReevesProcessor::captureFullStateBlob() const
{
    juce::MemoryBlock mb;
    const_cast<ReevesProcessor *>(this)->getStateInformation(mb);
    return mb;
}

void ReevesProcessor::applyFullStateBlob(const juce::MemoryBlock &mb)
{
    if (mb.isEmpty())
        return;
    setStateInformation(mb.getData(), (int)mb.getSize());
}

void ReevesProcessor::captureUndoSnapshot(const juce::String &tag)
{
    if (applyingState)
        return;
    undoMgr.pushSnapshot(captureFullStateBlob(), tag);
}

bool ReevesProcessor::performUndo()
{
    juce::MemoryBlock mb;
    if (!undoMgr.undo(mb))
        return false;
    applyFullStateBlob(mb);
    return true;
}

bool ReevesProcessor::performRedo()
{
    juce::MemoryBlock mb;
    if (!undoMgr.redo(mb))
        return false;
    applyFullStateBlob(mb);
    return true;
}

void ReevesProcessor::selectAbSlot(int slot)
{
    abSlots.selectSlot(slot, [this] { return captureFullStateBlob(); },
                       [this](const juce::MemoryBlock &mb) { applyFullStateBlob(mb); });
}

void ReevesProcessor::copyAbToOther()
{
    abSlots.copyActiveToOther([this] { return captureFullStateBlob(); });
}

void ReevesProcessor::markPatchClean()
{
    cleanProgram = currentProgram();
    lastLoadedHash = juce::String::toHexString((juce::int64)computeProgramHash(cleanProgram));
    patchDirty.store(false, std::memory_order_relaxed);
}

void ReevesProcessor::setMasterVolumeDb(float db)
{
    extendedSettings.rt.masterVolumeDb = juce::jlimit(-24.0f, 12.0f, db);
    publishRtSettings();
    lastSession.markDirty();
}

void ReevesProcessor::setLimiterMode(suite::SafetyLimiter::Mode m)
{
    extendedSettings.rt.limiterMode = static_cast<int>(m);
    publishRtSettings();
    lastSession.markDirty();
}

void ReevesProcessor::setLockMasterSection(bool locked)
{
    extendedSettings.rt.lockMasterSection = locked;
    publishRtSettings();
    lastSession.markDirty();
}

void ReevesProcessor::togglePostFxBypass()
{
    extendedSettings.rt.postFx.enabled = !extendedSettings.rt.postFx.enabled;
    publishRtSettings();
    lastSession.markDirty();
}

juce::File ReevesProcessor::writeCapturedWavTemp()
{
    const int ringLen = captureRing.getNumSamples();
    if (ringLen <= 0)
        return {};
    const int copyLen = juce::jmin(ringLen, (int)(currentSampleRate * 4.0));
    juce::AudioBuffer<float> out(2, copyLen);
    const int wp = captureWritePos.load(std::memory_order_relaxed);
    int rp = (wp - copyLen + ringLen) % ringLen;
    for (int i = 0; i < copyLen; ++i) {
        out.setSample(0, i, captureRing.getSample(0, rp));
        out.setSample(1, i, captureRing.getSample(1, rp));
        if (++rp >= ringLen) rp = 0;
    }
    return suite::WavDragButton::writeTempWav("OpenAM-R2_" + programName(), out, currentSampleRate);
}

juce::File ReevesProcessor::writeSequenceMidiTemp()
{
    const int l = editLayer.load();
    const auto sd = seqCopy(l);
    juce::MidiMessageSequence seq;
    constexpr int tpq = 480;
    const int steps = sd.length > 0 ? (int)sd.length : 16;
    const int stepTicks = tpq / 4; // 16th-note grid
    for (int s = 0; s < steps; ++s) {
        const double t0 = (double)(s * stepTicks);
        const double t1 = t0 + stepTicks * 0.8;
        bool hasAny = false;
        for (int k = 0; k < PSEQ_NOTES; ++k) {
            const uint8_t raw = sd.note[s][k];
            if (raw >= 2) {
                const int note = juce::jlimit(0, 127, (int)raw - 2);
                const uint8_t vel = juce::jlimit<uint8_t>(1, 127, sd.vel[s][k] ? sd.vel[s][k] : 100);
                seq.addEvent(juce::MidiMessage::noteOn(1, note, vel), t0);
                seq.addEvent(juce::MidiMessage::noteOff(1, note), t1);
                hasAny = true;
            }
        }
        if (!hasAny && sd.length == 0 && s < 8) {
            static constexpr int arpPreview[8] = {60, 64, 67, 72, 67, 64, 60, 55};
            seq.addEvent(juce::MidiMessage::noteOn(1, arpPreview[s], (juce::uint8)100), t0);
            seq.addEvent(juce::MidiMessage::noteOff(1, arpPreview[s]), t1);
        }
    }
    seq.updateMatchedPairs();
    const double bpm = bpmNow.load(std::memory_order_relaxed) > 1.0f
                           ? static_cast<double>(bpmNow.load(std::memory_order_relaxed))
                           : static_cast<double>(value(l, L_BPM));
    return suite::MidiDragButton::writeTempMidi("OpenAM-R2_Seq_" + programName(), seq, bpm, tpq);
}

juce::AudioProcessorEditor *ReevesProcessor::createEditor() { return new ReevesEditor(*this); }

juce::AudioProcessor *JUCE_CALLTYPE createPluginFilter() { return new ReevesProcessor(); }
