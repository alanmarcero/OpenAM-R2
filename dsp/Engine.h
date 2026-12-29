/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* REEVES' engine: a Prophet Rev2 in the manner of PROPHET 67 (its oscillators, ladder and envelopes).
 *
 *   voices     8, 16 or 24 (the Rev2 has 8 or 16), shared by the layers: SINGLE all to A, STACK A+B and SPLIT A|B half
 *              each. Two oscillators (sawtooth, saw+tri, triangle, pulse, each with SHAPE MOD), a square sub an octave
 *              under oscillator 1, white noise, hard sync, OSC SLOP (each oscillator's own slow drift), glide (four
 *              modes, each oscillator its own rate), KEY ON/OFF and NOTE RESET per oscillator
 *   filter     a PA397 OTA low-pass, 4-pole (24 dB, four saturating OTA stages, self-oscillating) or 2-pole (12 dB, a
 *              state-variable), at 4x (HIGH) or 2x (ECO), with AUDIO MOD (oscillator 1 into the cutoff, per sample)
 *   envelopes  three DADSR (LPF, VCA, AUX with REPEAT), the Rev2's digital shapes: an attack that rises fast and
 *              levels off, exponential decay and release
 *   modulation four LFOs per voice (free or KEY SYNC, CLK SYNC), eight mod slots of 22 sources and 53 destinations,
 *              the dedicated mod wheel, pressure, breath, velocity and foot routes, the gated sequencer's four tracks
 *   layers     two of everything, each with its own EFFECT, clock, ARP, poly sequencer (64 steps of up to six notes)
 *              and gated sequencer (four tracks of 16 steps, SLEW)
 *   unison     1..24 voices on a note, DETUNE, KEY MODE; CHORD memory
 *
 * The engine renders in chunks of 16 samples (0.36 ms at 44.1 kHz); envelopes, audio-rate modulation (LFOs, Audio
 * Out, Noise), filters, and AUDIO MOD update per sample (or 2x/4x oversampled for filters and AUDIO MOD). All
 * calls from the audio thread. */
#pragma once
#include "AnalogUnison.h"
#include "Dsp.h"
#include "Fx.h"
#include "Params.h"
#include <atomic>
#include <vector>

namespace rv
{
constexpr int MAXV = 24, VOICE_POOL = MAXV * MAXV, CH = 16, NKEYS = 128;
/* MASTER VOLUME (0..1): about 0 dB at 0.7, +6 dB at 1 */
constexpr float VOLUME_DEFAULT = 0.7f;
constexpr float volumeGain(float v) { return 2.0f * v * v; }
/* the values ramped across a chunk */
enum { SM_G1, SM_G2, SM_GS, SM_GN, SM_CUT, SM_ENV, SM_RES, SM_AM, SM_AMT, SM_BASE, SM_PGM, SM_PAN, SM_INC1, SM_INC2, NSM };

class Engine
{
public:
    Engine();
    void prepare(double sampleRate);
    /* the sound: the whole program (both layers), any time (a block's start) */
    void setProgram(const Program &p);
    const Program &program() const { return prog; }
    void setParam(int layer, int p, int v);      /* one of a layer's (the host's automation) */
    void setProgramParam(int p, int v);
    void setVoices(int n);                       /* 8, 16 or 24 */
    void setQuality(int q) { quality = q ? 1 : 0; }   /* 1 HIGH: the filters at 4x; 0 ECO: at 2x */
    void setQualityOverride(int q) { qualityOverride = q; } /* -1 = APVTS, 0 = 1x, 1 = 2x, 2 = 4x */
    void setVolume(float v) { vol = volumeGain(v); }
    void setAnalogUnison(int model, float vintage, float body)
    {
        unison = {model, clampf(vintage, 0.0f, 1.0f), clampf(body, 0.0f, 1.0f)};
    }
    void setVintageDriftScale(float s) { vintageDriftScale = clampf(s, 0.0f, 2.0f); }
    void setStereoVoiceSpread(float s) { stereoVoiceSpread = clampf(s, 0.0f, 1.0f); }
    void setBendRangeOverride(int semis) { bendRangeOverride = semis < 0 ? 0 : (semis > 48 ? 48 : semis); }
    void setPolyLimitOverride(int lim) { polyLimitOverride = lim < 0 ? 0 : (lim > MAXV ? MAXV : lim); }
    void setVoiceStealMode(int mode) { voiceStealMode = mode; }
    void setMicrotuning(const float *cents128, float masterCents, bool custom)
    {
        masterTuneCents = masterCents;
        const bool wantCustom = custom && cents128 != nullptr;
        if (wantCustom && (!useCustomTuning || std::memcmp(tuningCents, cents128, sizeof(tuningCents)) != 0))
            std::memcpy(tuningCents, cents128, sizeof(tuningCents));
        useCustomTuning = wantCustom;
    }
    bool consumeSeqChordDirty() noexcept
    {
        const bool d = seqChordDirty;
        seqChordDirty = false;
        return d;
    }
    int voiceCount() const { return nVoices; }

    struct MidiOutEvent {
        uint8_t status = 0, d1 = 0, d2 = 0;
        int sampleOffset = 0;
    };
    static constexpr int MAX_MIDI_OUT = 128;
    int drainMidiOut(MidiOutEvent *dst, int maxCount)
    {
        const int n = std::min(midiOutCount, maxCount);
        for (int i = 0; i < n; ++i)
            dst[i] = midiOutBuf[i];
        midiOutCount = 0;
        return n;
    }

    void noteOn(int note, float vel);            /* vel 0..1 */
    void noteOff(int note);
    void sustain(bool on);
    void bend(float v);                          /* -1..1 */
    void modWheel(float v);                      /* 0..1 */
    void pressure(float v);
    void polyPressure(int key, float v);         /* one key's pressure (poly aftertouch): the voices it plays */
    void breath(float v);
    void foot(float v);
    void expression(float v);
    void brightness(float v);                    /* CC 74, 0..1 */
    void allOff();
    void panic();
    /* the host's transport: playing, its position (quarters), its tempo; sync: follow it (else the layers' BPM) */
    void host(bool playing, double ppq, double bpm, bool sync);

    void render(float *L, float *R, int n);
    void renderMulti(float *L, float *R, float *lAL, float *lAR, float *lBL, float *lBR, int n);

    /* the panel's buttons that act on the engine */
    void seqPlay(int layer, bool on);            /* the poly sequencer's PLAY */
    void seqRecord(int layer, bool on);          /* RECORD: notes played go into the poly sequence */
    void seqTranspose(int note);                 /* RECORD held and a key: the playing sequences transpose (p.48) */
    void seqRest(int layer);                     /* while recording: a rest, the next step */
    void seqTie(int layer);                      /* a tie */
    void seqBack(int layer);                     /* a step back */
    int seqRecStep(int layer) const { return L_[layer].recStep; }
    bool seqRecording(int layer) const { return L_[layer].rec; }
    bool seqPlaying() const { return L_[0].playing || L_[1].playing; }
    void hold(bool on);
    bool holding() const { return holdOn; }
    void unisonChord(int layer);                 /* UNISON pressed with keys held and CHORD set: the chord kept */
    const SeqData &seqData(int layer) const { return prog.seq[layer]; }
    void setGatedStep(int layer, int track, int step, int v);

    /* for the editor */
    int voicesSounding() const;
    float voiceLevel(int v) const { return v >= 0 && v < (int)V.size() ? (float)V[v].e[1].v : 0.0f; }
    int voiceLayer(int v) const { return v >= 0 && v < (int)V.size() ? V[v].layer : -1; }
    int seqStep(int layer) const;                /* the step playing (-1 none) */
    bool clockBeat(int layer) const;             /* the TAP TEMPO LED: on for the first half of a beat */
    float bpmNow(int layer) const { return L_[layer].bpmNow; }
    float lfoValue(int layer, int k) const { return L_[layer].lfoShow[k]; }

private:
    static constexpr int VOICE_WORDS = (VOICE_POOL + 63) / 64;

    struct Env {
        double v = 0.0;                          /* double: float rounds away a step under half a float step */
        double cachedK = 0.0;
        float cachedTgt = 0.0f;
        float cachedParam = -1e9f;
        float cachedCal = -1.0f;
        float dly = 0.0f;
        int16_t cachedSus = -1;
        uint8_t st = 0;                          /* ES_* */
        uint8_t cachedSt = 255;
    };
    enum { ES_IDLE, ES_DELAY, ES_ATT, ES_DEC, ES_REL };

    struct Voice {
        int layer = -1, note = -1, key = -1;     /* key: the id of what plays it (a key, the arp's, the seq's) */
        bool gate = false, sus = false, stepGate = true;
        float vel = 0.0f;
        int uniIdx = 0, uniCount = 1;             /* position in a UNISON stack (uniCount == 1 otherwise) */
        uint32_t groupId = 0, pendGroupId = 0;   /* shared by all voices of one poly-unison note */
        int pUniIdx = 0, pUniCount = 1;
        float p1 = 60.0f, p2 = 60.0f, t1 = 60.0f, t2 = 60.0f;   /* the oscillators' pitch now, where it glides */
        float n1 = 60.0f;                        /* OSC 1's pitch with its modulation (RING MOD tracks it) */
        float gr1 = 0.0f, gr2 = 0.0f;            /* glide speed (semitones a second), 0: none */
        Osc o1, o2;
        uint64_t lastActive = 0;
        openam_unison::Body body;
        openam_unison::Transition transition;
        BlRing subR;
        float flip = 1.0f;
        Env e[3];
        float lph[4] = {}, lsh[4] = {};
        float f[4] = {};                         /* the filter's TPT states (2-pole uses the first two stages) */
        HalfBand os1, os2;                       /* its 2x and 4x */
        float sm[NSM] = {};                      /* the ramped values, where the last chunk ended */
        bool smOk = false;
        float kCut = 0.0f, kRes = 0.0f;          /* CUTOFF and RESONANCE eased (smOk: from the start) */
        float dr1 = 0, dr2 = 0, dt1 = 0, dt2 = 0;
        float ds1 = 0, ds2 = 0;                  /* per-note thermal slop offset (-1..1) */
        int drn = 0;
        float calCut = 0.0f;                     /* per-voice PA397 tolerance: cutoff (octaves) */
        float calRes = 1.0f;                     /* resonance scale */
        float calEnv = 1.0f;                     /* envelope time scale */
        float calGain = 1.0f;                    /* VCA gain scale */
        uint32_t seed = 1, age = 0;
        float dst[NMODDST] = {};
        float fade = 1.0f;
        int pnote = -1, pkey = -1, player = -1;
        float pvel = 0.0f;
        bool pend = false;
        float panSlot = 0.0f;                    /* its place in PAN SPREAD (-1..1) */
        float press = 0.0f, pressTo = 0.0f;      /* its key's pressure (poly aftertouch), gliding to pressTo */
        float lastOut = 0.0f;                    /* its last output sample: the Audio Out source */
        float prevO1 = 0.0f;                     /* previous sample's Osc 1 for oversampled AUDIO MOD */
        float prevG = -1.0f;                     // Previous sample's prewarped cutoff g for substep interpolation.
        float noiseLp = 0.0f;                    /* gentle analog noise-amp high-frequency rolloff */
    };

    struct Layer {
        const int16_t *P = nullptr;              /* the program's layer */
        Fx fx;
        float lfoPh[4] = {}, lfoSh[4] = {}, lfoShow[4] = {};   /* estimate: all in phase at power-on */
        uint32_t lfoSeed = 0x9E3779B9u;
        /* keys held (in order), for unison, the arp */
        int8_t keys[NKEYS];
        float keyVel[NKEYS];
        int nKeys = 0;
        int uniKey = -1;                         /* the held key the unison plays */
        int lastNote = 60;
        float lastPitch = 60.0f;
        bool anyHeld = false;
        /* the clock */
        double pos = 0.0;                        /* in quarters */
        float bpmNow = 120.0f;
        long stepIdx = -1;
        bool stepHigh = false;
        float stepPhase = 0.0f;
        /* the arp */
        int8_t arpNotes[NKEYS];
        float arpVel[NKEYS];
        int arpN = 0, arpI = -1, arpDir = 1, arpRep = 0, arpOct = 0, arpPlaying = -1;
        bool arpLatched = false;
        /* the poly sequencer */
        bool playing = false, rec = false;
        int pStep = -1, recStep = 0, recHeld = 0;
        int shift = 0;                           /* semitones: the transpose (p.48) */
        bool recFresh = true;
        uint8_t sounding[PSEQ_NOTES] = {};       /* each slot's stored value (note + 2) while it sounds, 0 none */
        /* the gated sequencer */
        int gStep = 0;
        double gateEnd = 0.0;
        float gVal[4] = {}, gTarget[4] = {}, gSlew[4] = {};
        bool gRunning = false;
        float outLvl = 0.0f;
        float trackHz = 0.0f;
        float dcL = 0, dcR = 0, dcxL = 0, dcxR = 0;   /* the DC blocker */
        float lpL = 0, lpR = 0;                  /* gentle analog output-stage HF warmth */
        float fxDst[3] = {};                     /* FX MIX, P1, P2 from the newest voice's modulation */
    };

    Program prog;
    Layer L_[2];
    std::vector<Voice> V;
    uint64_t activeVoiceMask[VOICE_WORDS] = {};
    void markVoiceActive(int i) noexcept { activeVoiceMask[(unsigned)i >> 6] |= 1ull << (i & 63); }
    void clearVoiceActive(int i) noexcept { activeVoiceMask[(unsigned)i >> 6] &= ~(1ull << (i & 63)); }
    int nVoices = MAXV, quality = 1;
    uint32_t groupSeq = 0;
    float sr = 44100.0f, isr = 1.0f / 44100.0f, sqrtSrRatio = 1.0f;
    float vol = volumeGain(VOLUME_DEFAULT), volNow = volumeGain(VOLUME_DEFAULT);
    const float *tab = nullptr;
    uint32_t ageN = 0, noiseSeed = 0x2545F491u;
    float bendV = 0, mwV = 0, prV = 0, brV = 0, ftV = 0, exV = 0, brightV = 0;
    float ctl[7] = {};                           /* the same, gliding (chunk) */
    float ctlK = 0.0f, slopKd = 0.0f, cutSmoothKa = 0.0f;
    float dcR = 0.999f;
    float lpK = 1.0f;
    float noiseLpK = 1.0f;
    bool susOn = false, holdOn = false;   /* estimate: HOLD is not program data */
    bool seqChordDirty = true;
    bool layerOutsValid = false;
    bool hostPlaying = false, hostSync = true;
    double hostPpq = 0.0, hostBpm = 120.0;
    float bufL[2][CH] = {}, bufR[2][CH] = {};
    float layerOutL[2][CH] = {}, layerOutR[2][CH] = {};
    float outL[CH] = {}, outR[CH] = {};
    int gpos = CH;
    int renderSampleCursor = 0;

    openam_unison::Settings unison;
    uint64_t renderedSamples = 0;
    float vintageDriftScale = 1.0f;
    float stereoVoiceSpread = 0.0f;
    int bendRangeOverride = 0;
    int polyLimitOverride = 0;
    int voiceStealMode = 0;
    int qualityOverride = -1;
    float masterTuneCents = 0.0f;
    bool useCustomTuning = false;
    float tuningCents[128] = {};
    MidiOutEvent midiOutBuf[MAX_MIDI_OUT] = {};
    int midiOutCount = 0;
    void pushMidiOut(uint8_t status, uint8_t d1, uint8_t d2)
    {
        if (midiOutCount < MAX_MIDI_OUT)
            midiOutBuf[midiOutCount++] = {status, d1, d2, renderSampleCursor};
    }
    float tuneOffsetSemis(float midiNote) const
    {
        float semis = masterTuneCents * 0.01f;
        if (!useCustomTuning)
            return semis;
        const int lo = std::max(0, std::min(127, (int)std::floor(midiNote)));
        const int hi = std::min(127, lo + 1);
        const float frac = clampf(midiNote - (float)lo, 0.0f, 1.0f);
        const float c = tuningCents[lo] + (tuningCents[hi] - tuningCents[lo]) * frac;
        return (c - midiNote * 100.0f) * 0.01f;   /* the custom table holds the master tune */
    }

    /* parts */
    int cap(int layer) const;
    void poolRange(int layer, int &first, int &count) const;
    bool layerActive(int layer) const;
    void layerKey(int l, int note, float vel, bool down);
    void layerModeChange(int l, int oldUni, int oldArp, int oldUniPoly);
    void playNote(int l, int key, int note, float vel);
    void polyUnisonOn(int l, int key, int note, float vel);
    void stopNote(int l, int key);
    void startVoice(Voice &v, int l, int key, int note, float vel, bool retrig, int uniIdx = 0, int uniCount = 1,
                    uint32_t groupId = 0);
    int findVoice(int l);
    void unisonUpdate(int l, bool strike);
    void assignRoles(int l, int note, int base, const int *indices, int count, int (&roles)[MAXV]);
    void releaseVoice(Voice &v);
    void voiceKill(Voice &v);
    void chunk(bool wantLayerOuts = false);
    void clockChunk(int l);
    void arpStep(int l);
    void arpRebuild(int l);
    void polyStep(int l);
    void polyNotesOff(int l);
    void gatedStep(int l, bool fromKey);
    struct VoiceBatchSlot;
    bool prepareVoiceBatchSlot(Voice &v, VoiceBatchSlot &slot);
    void runVoiceBatch4(int layer, VoiceBatchSlot *slots, int count, float *Lo, float *Ro);
    bool voiceChunk(Voice &v, float *L, float *R);
    void modulate(Voice &v, Layer &ly, float *src);
    float lfoHz(const Layer &ly, int k, float extra) const;
    double lfoCycle(const Layer &ly, int k) const;
    float stepsPerBeat(int l) const;
    void envGate(Env &e, const int16_t *P, int base, const Voice &v, int ei);
    void envChunk(Env &e, int ei, const Voice &v, const int16_t *P, float *tgt, double *k);
    void envStepSample(Env &e, int ei, const Voice &v, const int16_t *P, float &tgt, double &k);
};
} // namespace rv
