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
            group->addChild(std::make_unique<juce::AudioParameterInt>(
                juce::ParameterID{layerId(l, p), 1}, name, d.lo, d.hi, d.def,
                juce::AudioParameterIntAttributes().withStringFromValueFunction([p](int v, int) {
                    char t[32];
                    paramText(p, v, t, sizeof t);
                    return juce::String(t);
                })));
        }
        layout.add(std::move(group));
    }
    for (int p = 0; p < NPROGRAM; p++) {
        const ParamDef &d = PROGRAM[p];
        layout.add(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID{d.id, 1}, d.name, d.lo, d.hi, d.def,
            juce::AudioParameterIntAttributes().withStringFromValueFunction([p](int v, int) {
                const ParamDef &q = PROGRAM[p];
                if (q.kind == K_CHOICE)
                    return juce::String(q.choice[juce::jlimit(q.lo, q.hi, v)]);
                static const char *const N[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
                return juce::String(N[v % 12]) + juce::String(v / 12 - 2);
            })));
    }
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"voices", 1}, "Voices",
                                                            juce::StringArray{"8 Voice", "16 Voice", "24 Voice"}, 2));
    layout.add(std::make_unique<juce::AudioParameterBool>(juce::ParameterID{"host_sync", 1}, "Host Sync", true));
    layout.add(std::make_unique<juce::AudioParameterChoice>(juce::ParameterID{"quality", 1}, "Quality",
                                                            juce::StringArray{"ECO (2x)", "HIGH (4x)"}, 1));
    layout.add(std::make_unique<juce::AudioParameterInt>(juce::ParameterID{"transpose", 1}, "Transpose", -2, 2, 0));
    layout.add(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID{"volume", 1}, "Master Volume", juce::NormalisableRange<float>(0.0f, 1.0f), VOLUME_DEFAULT,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction([](float v, int) {
            return v <= 0.0001f ? juce::String("-inf") : juce::String(20.0f * std::log10(volumeGain(v)), 1) + " dB";
        })));
    return layout;
}

ReevesProcessor::ReevesProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts(*this, nullptr, "OpenAM-R2", createLayout())
{
    for (int l = 0; l < 2; l++)
        for (int p = 0; p < NLAYER; p++) {
            lparam[l][p] = apvts.getParameter(layerId(l, p));
            lraw[l][p] = apvts.getRawParameterValue(layerId(l, p));
        }
    for (int p = 0; p < NPROGRAM; p++) {
        pparam[p] = apvts.getParameter(PROGRAM[p].id);
        praw[p] = apvts.getRawParameterValue(PROGRAM[p].id);
    }
    volumeRaw = apvts.getRawParameterValue("volume");
    for (auto &f : follow)
        f.store(-1);
    keyNote.fill(-1);
    loadUserPrograms();
    live = factory()[0];
    applyProgram(factory()[0], true);
    lastSession.initialize();
    startTimerHz(30);
}


int ReevesProcessor::value(int l, int p) const { return (int)std::lround(midiCc.valueFor(lraw[l][p])); }
int ReevesProcessor::progValue(int p) const { return (int)std::lround(midiCc.valueFor(praw[p])); }
void ReevesProcessor::setValue(int l, int p, int v)
{
    auto *q = lparam[l][p];
    v = juce::jlimit(LAYER[p].lo, LAYER[p].hi, v);
    q->beginChangeGesture();
    q->setValueNotifyingHost(q->convertTo0to1((float)v));
    q->endChangeGesture();
}
void ReevesProcessor::setProgValue(int p, int v)
{
    auto *q = pparam[p];
    q->beginChangeGesture();
    q->setValueNotifyingHost(q->convertTo0to1((float)juce::jlimit(PROGRAM[p].lo, PROGRAM[p].hi, v)));
    q->endChangeGesture();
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
    {
        juce::SpinLock::ScopedLockType lock(progLock);
        for (int l = 0; l < 2; l++) {
            for (int i = 0; i < NLAYER; i++) {
                if (midiCc.isLocked(lparam[l][i]->paramID))
                    kept.layer[l][i] = (int16_t)value(l, i);
            }
            for (int t = 0; t < GSEQ_TRACKS; t++) {
                for (int s = 0; s < GSEQ_STEPS; s++) {
                    if (isGatedStepLocked(l, t, s))
                        kept.seq[l].gated[t][s] = live.seq[l].gated[t][s];
                }
            }
        }
        for (int i = 0; i < NPROGRAM; i++) {
            if (midiCc.isLocked(pparam[i]->paramID))
                kept.prog[i] = (int16_t)progValue(i);
        }
        pending = kept;
        live = kept;
    }
    pendingSet.store(true);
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
    applyProgram(index < NFACTORY ? factory()[(size_t)index] : userPrograms[(size_t)(index - NFACTORY)].program, true);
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
    juce::SpinLock::ScopedLockType lock(progLock);
    return juce::String(live.name);
}
void ReevesProcessor::setProgramName(const juce::String &n)
{
    {
        juce::SpinLock::ScopedLockType lock(progLock);
        std::snprintf(live.name, NAME_LEN, "%s", n.substring(0, NAME_LEN - 1).toRawUTF8());
    }
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    lastSession.markDirty();
}
SeqData ReevesProcessor::seqCopy(int l) const
{
    juce::SpinLock::ScopedLockType lock(progLock);
    return live.seq[l];
}
std::array<int8_t, 16> ReevesProcessor::chordCopy(int l) const
{
    juce::SpinLock::ScopedLockType lock(progLock);
    std::array<int8_t, 16> c;
    for (int i = 0; i < 16; i++)
        c[(size_t)i] = live.chord[l][i];
    return c;
}

Program ReevesProcessor::currentProgram() const
{
    Program p;
    {
        juce::SpinLock::ScopedLockType lock(progLock);
        p = live;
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
    applyProgram(p, true);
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
    auto files = folder.findChildFiles(juce::File::findFiles, true, "*" + juce::String(IMPORT_EXT).replace(";", ";*"));
    std::sort(files.begin(), files.end(), [](const juce::File &a, const juce::File &b) {
        return a.getFullPathName().compareNatural(b.getFullPathName()) < 0;
    });
    std::vector<UserProgram> list;
    for (const auto &f : files) {
        if (f.getFileName().startsWith("._") || f.getSize() > MAXBYTES)
            continue;
        const auto programs = programsIn(f);
        const auto dir = f.getParentDirectory();
        auto group = dir == folder ? juce::String() : dir.getRelativePathFrom(folder);
        if (group.isEmpty() && programs.size() > 1)
            group = f.getFileNameWithoutExtension();
        for (const auto &p : programs)
            list.push_back({p, group, f});
    }
    /* banks last */
    std::stable_partition(list.begin(), list.end(), [](const UserProgram &u) { return u.group.isEmpty(); });
    juce::SpinLock::ScopedLockType lock(progLock);   /* (the audio thread reads it on a program change) */
    userPrograms.swap(list);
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
            updateHostDisplay(ChangeDetails().withProgramChanged(true));
            break;
        }
    return w;
}

/* ------------------------------------------------------------------------------- the block --- */
bool ReevesProcessor::isBusesLayoutSupported(const BusesLayout &layouts) const
{
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void ReevesProcessor::prepareToPlay(double sampleRate, int)
{
    uiMidi.reset(sampleRate);
    engine.prepare(sampleRate);
    keysUp();
    Program cur = currentProgram();             /* (it takes the lock itself: not inside it) */
    {
        juce::SpinLock::ScopedLockType lock(progLock);
        pending = cur;
    }
    pendingSet.store(true);
    started = false;
    sentVoices = -1;
}

void ReevesProcessor::keysUp() { keyNote.fill(-1); }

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
    const int index = (bankMsb * 128 + bankLsb) * 128 + pc;
    editLayer = 0;                              /* (now: the CCs after it edit layer A) */
    restorePlay.store(false);
    for (auto &f : follow)   /* (the program replaces the values that MIDI set before it) */
        f.store(-1);
    if (index < NFACTORY)
        setEngineProgram(factory()[(size_t)index]);
    else {
        juce::SpinLock::ScopedTryLockType lock(progLock);   /* (if the list is locked, the timer sets it) */
        if (lock.isLocked() && index - NFACTORY < (int)userPrograms.size())
            setEngineProgram(userPrograms[(size_t)(index - NFACTORY)].program);
    }
    pcProgram.store(index);
    pcSeq.fetch_add(1);
}

/* the host's parameters and display take a program change */
void ReevesProcessor::timerCallback()
{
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
        setLayerParam(layer, t.param, v);
        follow[(size_t)(layer * NLAYER + t.param)].store(v);
        break;
    case MidiTarget::PROGRAM:
        engine.setProgramParam(t.param, v);
        sentP[t.param] = (int16_t)v;
        follow[(size_t)(2 * NLAYER + t.param)].store(v);
        break;
    case MidiTarget::GATED: engine.setGatedStep(layer, t.param / GSEQ_STEPS, t.param % GSEQ_STEPS, v); break;
    case MidiTarget::NONE: break;
    }
}

void ReevesProcessor::handleMidi(const juce::MidiMessage &m)
{
    if (m.isNoteOn() || m.isNoteOff()) {
        int &played = keyNote[(size_t)m.getNoteNumber()];
        if (played >= 0)
            engine.noteOff(played);
        played = m.getNoteNumber() + 12 * transpose;
        /* p.48: RECORD held, the key transposes the sequences. estimate: it is silent and counts after TRANSPOSE */
        const bool holdKey = m.isNoteOn() && recHold.load();
        if (holdKey)
            engine.seqTranspose(played);
        if (m.isNoteOff() || played < 0 || played > 127 || holdKey)
            played = -1;
        else   /* (velocity from MIDI skips the global velocity curve: Sequential support, one source) */
            engine.noteOn(played, m.getFloatVelocity());
    } else if (m.isPitchWheel()) {   /* estimate: the bend, both pressures and the CCs below act linearly */
        const float bend = (float)(m.getPitchWheelValue() - 8192) / 8192.0f;
        engine.bend(bend);
        pitchBendNow.store(bend, std::memory_order_relaxed);
    } else if (m.isChannelPressure())
        engine.pressure((float)m.getChannelPressureValue() / 127.0f);
    else if (m.isAftertouch()) {
        if (const int note = keyNote[(size_t)m.getNoteNumber()]; note >= 0)   /* (the key after TRANSPOSE) */
            engine.polyPressure(note, (float)m.getAfterTouchValue() / 127.0f);
    } else if (m.isSustainPedalOn() || m.isSustainPedalOff())
        engine.sustain(m.isSustainPedalOn());
    else if (m.isProgramChange())
        programChange(m.getProgramChangeNumber());
    else if (m.isSysEx())
        queueSysex(m);
    else if (m.isController()) {
        const int cc = m.getControllerNumber(), raw = m.getControllerValue();
        const float v = (float)raw / 127.0f;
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
        case 120:
            engine.panic();
            keysUp();
            break;
        case 123:
            engine.allOff();
            keysUp();
            break;
        case 121:                                 /* the guide: every controller to 0, MIDI volume to full */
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
            break;
        default:
            if (const int n = ccNrpn(cc); n >= 0) {   /* the chart, on the layer the panel edits */
                const MidiTarget t = nrpnTarget(n);
                midiValue(editLayer.load(), t, ccValue(t, raw));
            }
            break;
        }
    } else if (m.isAllNotesOff() || m.isAllSoundOff()) {
        engine.allOff();
        keysUp();
    }
}

void ReevesProcessor::processBlock(juce::AudioBuffer<float> &buffer, juce::MidiBuffer &midi)
{
    juce::ScopedNoDenormals noDenormals;
    const int n = buffer.getNumSamples();
    float *L = buffer.getWritePointer(0), *R = buffer.getWritePointer(buffer.getNumChannels() > 1 ? 1 : 0);

    /* a whole program (a program change, a project): its sequences and chords, then the parameters below */
    if (pendingSet.exchange(false)) {
        Program p;
        {
            juce::SpinLock::ScopedLockType lock(progLock);
            p = pending;
        }
        setEngineProgram(p);
    }
    sendParams();
    int voices = 8 * (1 + (int)std::lround(apvts.getRawParameterValue("voices")->load()));
    if (voices != sentVoices) {
        engine.setVoices(voices);
        sentVoices = voices;
    }
    transpose = (int)std::lround(apvts.getRawParameterValue("transpose")->load());
    engine.setQuality(apvts.getRawParameterValue("quality")->load() > 0.5f ? 1 : 0);
    /* CC 7 scales MASTER VOLUME (the guide); estimate: its gain is its square (volumeGain squares the product) */
    engine.setVolume(midiCc.valueFor(volumeRaw) * midiVolume.load(std::memory_order_relaxed));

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
                keysUp();
                keyboardState.allNotesOff(0);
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

    /* the host's tempo and position; with no tempo (the standalone app) each layer keeps its own BPM */
    bool sync = false;
    double bpm = 120.0, ppq = 0.0;
    bool playing = false;
    if (auto *ph = getPlayHead())
        if (auto pos = ph->getPosition()) {
            if (auto b = pos->getBpm()) {
                bpm = *b;
                sync = apvts.getRawParameterValue("host_sync")->load() > 0.5f;
            }
            playing = pos->getIsPlaying();
            if (auto q = pos->getPpqPosition())
                ppq = *q;
        }
    engine.host(playing, ppq, bpm, sync);

    uiMidi.removeNextBlockOfMessages(midi, n);
    keyboardState.processNextMidiBuffer(midi, 0, n, true);

    int done = 0;
    for (const auto meta : midi) {
        int at = juce::jlimit(0, n, meta.samplePosition);
        if (at > done) {
            engine.render(L + done, R + done, at - done);
            done = at;
        }
        handleMidi(meta.getMessage());
    }
    if (n > done)
        engine.render(L + done, R + done, n - done);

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
    /* what the engine changed itself: PLAY and the arp (PLAY's stop turns it off), for the host's parameters */
    for (int l = 0; l < 2; l++)
        for (const int i : {L_SEQ_ON, L_ARP_ON})
            if (engine.program().layer[l][i] != sentL[l][i]) {
                sentL[l][i] = engine.program().layer[l][i];
                follow[(size_t)(l * NLAYER + i)].store(sentL[l][i]);
            }
    /* what the engine changed itself: the sequences, the chords */
    {
        const Program &ep = engine.program();
        juce::SpinLock::ScopedTryLockType lock(progLock);
        if (lock.isLocked() && !pendingSet.load()) {
            std::memcpy(live.seq, ep.seq, sizeof live.seq);
            std::memcpy(live.chord, ep.chord, sizeof live.chord);
        }
    }

    for (int c = 2; c < buffer.getNumChannels(); c++)
        buffer.clear(c, 0, n);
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

        Program p;
        bool hasProg = false;
        if (auto *pg = xml->getChildByName(PROGRAM_TAG)) {
            hasProg = programFromXml(*pg, p);
            xml->removeChildElement(pg, true);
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
    }

    lastSession.onExternalStateRestored();
}

juce::AudioProcessorEditor *ReevesProcessor::createEditor() { return new ReevesEditor(*this); }

juce::AudioProcessor *JUCE_CALLTYPE createPluginFilter() { return new ReevesProcessor(); }
