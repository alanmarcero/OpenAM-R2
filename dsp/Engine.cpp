/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
#include "Engine.h"
#include <algorithm>
#include <vector>

namespace rv
{
/* ------------------------------------------------------------------ tables --- */
const float *blepTables()
{
    /* PROPHET 67's: a Kaiser-windowed sinc (cutoff 0.9 of Nyquist, beta 8) over 16 samples, integrated once (the
     * band-limited step) and its residual once more (the ramp's), 1024 points a sample. Made once, shared */
    static const std::vector<float> t = [] {
        const int H = BL_H, OS = BL_OS, N = BL_N;
        const double fc = 0.9, beta = 8.0, pi = 3.14159265358979323846;
        auto i0 = [](double x) {
            double s = 1, term = 1;
            for (int k = 1; k < 60; k++) {
                term *= (x / (2 * k)) * (x / (2 * k));
                s += term;
            }
            return s;
        };
        std::vector<double> h(N), B(N), R(N);
        for (int i = 0; i < N; i++) {
            double x = -H + (double)i / OS, r = x / H;
            double w = std::fabs(r) <= 1 ? i0(beta * std::sqrt(1 - r * r)) / i0(beta) : 0;
            double sc = x == 0 ? 1.0 : std::sin(pi * fc * x) / (pi * fc * x);
            h[i] = fc * sc * w;
        }
        double acc = 0;
        B[0] = 0;
        for (int i = 1; i < N; i++)
            B[i] = (acc += 0.5 * (h[i - 1] + h[i]) / OS);
        double total = B[2 * H * OS];
        for (int i = 0; i < N; i++)
            B[i] /= total;
        acc = 0;
        R[0] = 0;
        for (int i = 1; i < N; i++) {
            double x0 = -H + (double)(i - 1) / OS, x1 = -H + (double)i / OS;
            double e0 = B[i - 1] - (x0 >= 0 ? 1.0 : 0.0), e1 = B[i] - (x1 >= 0 ? 1.0 : 0.0);
            if (x0 < 0 && x1 >= 0)
                e0 = B[i - 1];
            R[i] = (acc += 0.5 * (e0 + e1) / OS);
        }
        double drift = R[2 * H * OS];
        std::vector<float> out(2 * N);
        for (int i = 0; i < N; i++) {
            out[i] = (float)B[i];
            out[N + i] = (float)(R[i] - drift * std::min(1.0, (double)i / (2 * H * OS)));
        }
        out[N - 1] = 1.0f;
        out[2 * N - 1] = 0.0f;
        return out;
    }();
    return t.data();
}

namespace
{
/* symmetric unison detune (-1..+1) and alternating L/R stereo spread (-1..+1) */
inline float uniNorm(int idx, int count)
{
    if (count <= 1)
        return 0.0f;
    return 2.0f * (float)idx / (float)(count - 1) - 1.0f;
}
inline float uniPan(int idx, int count)
{
    if (count <= 1)
        return 0.0f;
    const int mirror = idx < count / 2 ? idx : count - 1 - idx;
    return uniNorm(idx, count) * ((mirror & 1) ? -1.0f : 1.0f);
}
/* estimate: how far each voice goes at PAN SPREAD 127; every other voice the other way, as documented */
const float PAN_SLOT[MAXV] = {-1.0f, 1.0f, -0.6f, 0.6f, -0.85f, 0.85f, -0.4f, 0.4f,
                              -0.95f, 0.95f, -0.7f, 0.7f, -0.5f, 0.5f, -0.75f, 0.75f,
                              -0.9f, 0.9f, -0.65f, 0.65f, -0.45f, 0.45f, -0.8f, 0.8f};
const float LFO_SYNC_STEPS[16] = {32, 16, 8, 6, 4, 3, 2, 1.5f, 1, 2.0f / 3.0f, 0.5f, 1.0f / 3.0f, 0.25f,
                                  1.0f / 6.0f, 0.125f, 0.0625f};
const float DIV_SPB[NDIVIDE] = {0.5f, 1, 2, 2, 2, 3, 4, 4, 4, 6, 8, 12, 24};   /* steps a beat */
/* estimate: swing; the first step of a pair takes 58.3 % of it at half swing, 66.7 % at full */
const float DIV_SWING[NDIVIDE] = {0, 0, 0, 0.1667f, 0.3333f, 0, 0, 0.1667f, 0.3333f, 0, 0, 0, 0};

inline bool gatesEnvelopes(int mode) { return mode == GS_NORMAL || mode == GS_NORESET; }

/* Each integer is a step boundary, including the delayed odd steps under swing. */
inline double stepPosition(double ppq, int division)
{
    const double x = ppq * DIV_SPB[division];
    const double swing = DIV_SWING[division];
    if (swing == 0.0)
        return x;
    const double pair = 2.0 * std::floor(x * 0.5);
    const double within = x - pair;
    if (within < 1.0 + swing)
        return pair + within / (1.0 + swing);
    return pair + 1.0 + (within - 1.0 - swing) / (1.0 - swing);
}

/* the gated sequencer's count wraps here: every track length (1..16) divides it, so each track loops on its own */
constexpr int GSEQ_LOOP = 720720;

enum { K_ARP = 1000, K_UNI = 2000, K_SEQ = 3000 };
/* 24 BASIC PROGRAM voices stay under the safety at the default volume */
constexpr float VOICE_GAIN = 0.13f;

/* estimate: between two points of a table, a straight line on a log scale */
inline float logInterp(const float *x, const float *y, int n, float v)
{
    v = clampf(v, x[0], x[n - 1]);
    int i = 0;
    while (i < n - 2 && v > x[i + 1])
        i++;
    return y[i] * std::pow(y[i + 1] / y[i], (v - x[i]) / (x[i + 1] - x[i]));
}
/* ATTACK: the time to full level (measured on a Rev2) */
/* estimate: DECAY uses these times to fall 40 dB; an '08 uses the same times */
static const float ATT_V[17] = {0, 7, 15, 23, 31, 39, 47, 55, 63, 71, 79, 87, 95, 103, 111, 119, 127};
static const float ATT_SEC[17] = {0.003f, 0.010f, 0.031f, 0.075f, 0.135f, 0.195f, 0.260f, 0.390f, 0.605f,
                                  0.735f, 0.950f, 1.260f, 1.830f, 3.060f, 6.080f, 14.22f, 24.66f};
inline float attSec(float v) { return logInterp(ATT_V, ATT_SEC, 17, v); }
/* estimate: RELEASE, the time to -40 dB (ATTACK * 1.6 at 0 -> 4.8 ms, scaling smoothly through Dafonk's curve to 37 s) */
static const float AREL_V[6] = {0.0f, 23.0f, 40.0f, 64.0f, 96.0f, 127.0f};
static const float AREL_SEC[6] = {0.0048f, 0.095f, 0.249f, 0.758f, 2.469f, 37.0f};
inline float relSec(float v) { return logInterp(AREL_V, AREL_SEC, 6, v); }
/* Gaussian-like white noise via 4-sample Irwin-Hall sum (unit-uniform RMS = 1/sqrt(3) preserved) */
inline float gaussNoise(uint32_t &s) { return 0.5f * (rndF(s) + rndF(s) + rndF(s) + rndF(s)); }
/* estimate: VELOCITY x velocity adds to an envelope amount, away from zero */
inline float velAmt(float amt, int velocity, float vel)
{
    return clampf(amt + (amt < 0.0f ? -1.0f : 1.0f) * (float)velocity * vel, -127.0f, 127.0f);
}
// 4-pole resonance (0..1) -> feedback k: Curtis 4-pole Q curve up to 78 % (0.88 at 20 %, 1.42 at 40 %,
// 2.15 at 50 %), then linear to 1.2 so self-oscillation starts at RESONANCE 112 ('08 BD at 114, Drop Da Bomb at 116).
inline float reso4(float r)
{
    static const float R[5] = {0.0f, 0.2f, 0.4f, 0.5f, 1.0f};
    static const float Q[5] = {0.5f, 0.88f, 1.42f, 2.15f, 30.4f};
    static const float S[4] = {
        std::log2(0.88f / 0.5f) / 0.2f,
        std::log2(1.42f / 0.88f) / 0.2f,
        std::log2(2.15f / 1.42f) / 0.1f,
        std::log2(30.4f / 2.15f) / 0.5f
    };
    auto kOf = [](float x) {
        int i = 0;
        while (i < 3 && x > R[i + 1])
            i++;
        float q = Q[i] * fexp2(S[i] * (x - R[i]));
        float a = 0.7071f * q;
        return 1.04f * (a - 0.25f) / (1.0f + a);
    };
    static const float k0 = kOf(0.78f);
    r = clampf(r, 0.0f, 1.0f);
    if (r <= 0.78f)
        return kOf(r);
    return k0 + (1.2f - k0) * (r - 0.78f) * (1.0f / 0.22f);
}
/* estimate: the 2-pole's PA397 resonance via bandpass feedback in the first two OTA stages (Q 0.707 to 1.50, never oscillates) */
inline float reso2(float r)
{
    float q = 0.7071f + 0.7929f * clampf(r, 0.0f, 1.0f);
    return 2.0f - 1.0f / q;
}
/* estimate: DELAY, a curve through 1 s at 64 and 6 s at 127 */
inline float delaySec(float v) { return 0.24f * (std::pow(1.026f, v) - 1.0f); }
/* estimate: the glide time, 0.5 ms at 0 to 10 s at 127 */
inline float glideSec(float v) { return 0.0005f * std::exp2(v * (14.3f / 127.0f)); }
struct FastRoute {
    uint8_t src = 0, dst = 0;
    float w = 0.0f;
};
} // namespace

/* ------------------------------------------------------------------- setup --- */
Engine::Engine()
{
    programInit(prog);
    tab = blepTables();
    for (int l = 0; l < 2; l++)
        L_[l].P = prog.layer[l];
    V.resize(VOICE_POOL);
    uint32_t calSeed = 0x503038u;                /* deterministic PA397 voice-card spread (voice 0 centered) */
    for (int i = 0; i < VOICE_POOL; i++) {
        V[i].seed = 0x1234567u + 7919u * (uint32_t)i;
        V[i].panSlot = PAN_SLOT[i % MAXV];
        if (i > 0) {
            // Post-autotune 8-voice Curtis voice-card component tolerances (voice 0 centered).
            V[i].calCut = rndF(calSeed) * 0.0075f;
            V[i].calRes = 1.0f + rndF(calSeed) * 0.022f;
            V[i].calEnv = 1.0f + rndF(calSeed) * 0.036f;
            V[i].calGain = 1.0f + rndF(calSeed) * 0.025f;
        }
    }
}

void Engine::prepare(double sampleRate)
{
    renderedSamples = 0;
    sr = sampleRate > 1.0 ? (float)sampleRate : 44100.0f;
    for (auto &v : V) {
        uint32_t s = v.seed;
        float ps = v.panSlot, cc = v.calCut, cr = v.calRes, ce = v.calEnv, cg = v.calGain;
        v = Voice();
        v.seed = s;
        v.panSlot = ps;
        v.calCut = cc;
        v.calRes = cr;
        v.calEnv = ce;
        v.calGain = cg;
    }
    for (int l = 0; l < 2; l++) {
        Layer &ly = L_[l];
        ly.fx.prepare(sr);
        ly.P = prog.layer[l];
        ly.nKeys = ly.arpN = ly.recStep = ly.recHeld = ly.shift = 0;
        ly.arpI = ly.arpPlaying = ly.pStep = ly.uniKey = -1;
        ly.arpLatched = ly.playing = ly.rec = ly.gRunning = ly.anyHeld = false;
        std::memset(ly.sounding, 0, sizeof ly.sounding);
        ly.dcL = ly.dcR = ly.dcxL = ly.dcxR = 0.0f;
        ly.lpL = ly.lpR = 0.0f;
    }
    dcR = std::exp(-2.0f * PI * 8.8f / sr);
    lpK = 1.0f - std::exp(-2.0f * PI * 14800.0f / sr);
    noiseLpK = 1.0f - std::exp(-2.0f * PI * 14000.0f / sr);
    volNow = vol;
    for (float &c : ctl)
        c = 0.0f;
    gpos = CH;
}

void Engine::setProgram(const Program &p)
{
    const Layer &run = L_[L_[1].playing ? 1 : 0];   /* (a layer PLAY runs on, if any) */
    const bool running = run.playing;
    const int oldUni[2] = {prog.layer[0][L_UNISON], prog.layer[1][L_UNISON]};
    const int oldArp[2] = {prog.layer[0][L_ARP_ON], prog.layer[1][L_ARP_ON]};
    const int oldUniPoly[2] = {prog.layer[0][L_UNI_POLY], prog.layer[1][L_UNI_POLY]};
    prog = p;   /* estimate: held keys, HOLD and a latched arp carry over */
    for (int l = 0; l < 2; l++) {
        L_[l].P = prog.layer[l];
        L_[l].fx.flush();                       /* estimate: a new program empties the effect (the research) */
        if (prog.layer[l][L_SEQ_TYPE] == ST_POLY)
            prog.layer[l][L_SEQ_ON] = 0;
        L_[l].rec = false;
        layerModeChange(l, oldUni[l], oldArp[l], oldUniPoly[l]);
    }
    /* PLAY goes on (p.46). estimate: at its step, clock and transpose, which a layer that starts takes; only in a
     * layer the program plays with a poly sequence */
    for (int l = 0; l < 2; l++) {
        Layer &ly = L_[l];
        const bool play = running && prog.layer[l][L_SEQ_TYPE] == ST_POLY && layerActive(l);
        if (play && !ly.playing) {
            ly.pos = run.pos;
            ly.stepIdx = run.stepIdx;
            ly.pStep = run.pStep;
            ly.shift = run.shift;
        }
        if (!play && ly.playing)
            polyNotesOff(l);
        if (play)
            prog.layer[l][L_SEQ_ON] = 1;
        ly.playing = play;
    }
}
void Engine::setParam(int l, int p, int v)
{
    if (l < 0 || l > 1 || p < 0 || p >= NLAYER)
        return;
    const int oldUni = prog.layer[l][L_UNISON], oldArp = prog.layer[l][L_ARP_ON],
              oldUniPoly = prog.layer[l][L_UNI_POLY];
    prog.layer[l][p] = (int16_t)clampf((float)v, (float)LAYER[p].lo, (float)LAYER[p].hi);
    if (p == L_UNISON || p == L_ARP_ON || p == L_UNI_POLY)
        layerModeChange(l, oldUni, oldArp, oldUniPoly);
    if (p == L_SEQ_TYPE && prog.layer[l][L_SEQ_TYPE] != ST_POLY && L_[l].playing)
        seqPlay(l, false);
}
void Engine::layerModeChange(int l, int oldUni, int oldArp, int oldUniPoly)
{
    Layer &ly = L_[l];
    if (oldArp && !ly.P[L_ARP_ON]) {
        if (ly.arpPlaying >= 0) {
            pushMidiOut((uint8_t)(0x80 | (l & 1)), (uint8_t)ly.arpPlaying, 0);
            stopNote(l, K_ARP);
            ly.arpPlaying = -1;
        }
        ly.arpLatched = false;
        ly.arpN = 0;
        ly.arpI = -1;
    }
    if ((oldUni && !ly.P[L_UNISON]) || (ly.P[L_UNISON] && oldUniPoly != ly.P[L_UNI_POLY])) {
        stopNote(l, K_UNI);
        for (int i = 0; i < ly.nKeys; i++)
            stopNote(l, ly.keys[i]);
    }
}
void Engine::setProgramParam(int p, int v)
{
    if (p < 0 || p >= NPROGRAM)
        return;
    int old = prog.prog[p];
    prog.prog[p] = (int16_t)v;
    if (p == G_LAYER_MODE && old != v)
        allOff();
    /* estimate: switching EDIT LAYER in SINGLE stops PLAY on the inactive old layer */
    if (p == G_EDIT_B && old != v && prog.prog[G_LAYER_MODE] == LM_SINGLE)
        seqPlay(old, false);
}
void Engine::setVoices(int n)
{
    n = n <= 8 ? 8 : n <= 16 ? 16 : 24;
    if (n == nVoices)
        return;
    nVoices = n;
    for (int i = n; i < VOICE_POOL; i++)
        if (V[i].layer >= 0 && V[i].e[1].st != ES_IDLE)
            voiceKill(V[i]);
}

int Engine::cap(int l) const
{
    int eff = polyLimitOverride > 0 ? std::min(nVoices, polyLimitOverride) : nVoices;
    int m = prog.prog[G_LAYER_MODE];
    if (m == LM_SINGLE)
        return l == prog.prog[G_EDIT_B] ? eff : 0;
    return std::max(1, eff / 2);
}
void Engine::poolRange(int l, int &first, int &count) const
{
    int m = prog.prog[G_LAYER_MODE];
    if (m == LM_SINGLE) {
        first = 0;
        count = l == prog.prog[G_EDIT_B] ? VOICE_POOL : 0;
        return;
    }
    first = l * (VOICE_POOL / 2);
    count = VOICE_POOL / 2;
}
bool Engine::layerActive(int l) const { return l == prog.prog[G_EDIT_B] || prog.prog[G_LAYER_MODE] != LM_SINGLE; }

/* ------------------------------------------------------------------- notes --- */
void Engine::noteOn(int note, float vel)
{
    int m = prog.prog[G_LAYER_MODE];
    if (m == LM_SPLIT)   /* estimate: in STACK both arps take every key; in SPLIT each takes its side */
        layerKey(note < prog.prog[G_SPLIT_POINT] ? 0 : 1, note, vel, true);
    else {
        layerKey(m == LM_SINGLE ? prog.prog[G_EDIT_B] : 0, note, vel, true);   /* (SINGLE: the edited layer only) */
        if (m == LM_STACK)
            layerKey(1, note, vel, true);
    }
}
void Engine::noteOff(int note)
{
    for (int l = 0; l < 2; l++)                /* (both: a split point moved while a key was held) */
        layerKey(l, note, 0.0f, false);
}

void Engine::layerKey(int l, int note, float vel, bool down)
{
    Layer &ly = L_[l];
    const int16_t *P = ly.P;
    /* the keys held, in order */
    int at = -1;
    for (int i = 0; i < ly.nKeys; i++)
        if (ly.keys[i] == note)
            at = i;
    if (down) {
        if (at >= 0 || ly.nKeys >= NKEYS)
            return;
        bool wasHeld = ly.nKeys > 0;
        ly.keys[ly.nKeys] = (int8_t)note;
        ly.keyVel[ly.nKeys++] = vel;
        /* RECORD: into the poly sequence (and heard) */
        if (ly.rec) {
            SeqData &s = prog.seq[l];
            if (ly.recFresh) {
                for (int k = 0; k < PSEQ_NOTES; k++)
                    s.note[ly.recStep][k] = PN_REST;
                ly.recFresh = false;
            }
            for (int k = 0; k < PSEQ_NOTES; k++)
                if (s.note[ly.recStep][k] == PN_REST) {
                    s.note[ly.recStep][k] = (uint8_t)(note + 2);
                    s.vel[ly.recStep][k] = (uint8_t)clampf(vel * 127.0f, 1.0f, 127.0f);
                    break;
                }
            ly.recHeld++;
        }
        if (P[L_ARP_ON] && !(ly.playing)) {   /* estimate: while PLAY runs, keys skip the arp */
            if (P[L_ARP_RELATCH] && holdOn && !wasHeld)   /* estimate: the walk and the clock go on */
                ly.arpLatched = false;      /* a new chord: the old one goes */
            if (ly.arpLatched && !wasHeld && !holdOn)   /* estimate: a new chord ends the pedal's latch */
                ly.arpLatched = false;
            arpRebuild(l);
            if (ly.arpI < 0 && !(hostSync && hostPlaying)) {   /* first note at once; estimate: the clock starts here */
                ly.pos = 0.0;
                ly.stepIdx = 0;
                ly.stepHigh = true;
                arpStep(l);
            }
            return;   /* estimate: the '08's gated sequencer gets no keys either */
        }
        if (P[L_SEQ_ON] && P[L_SEQ_TYPE] == ST_GATED) {
            const int mode = P[L_SEQ_MODE];
            const bool restart = mode == GS_NORMAL || mode == GS_NOGATE;
            if (mode == GS_KEYSTEP)
                gatedStep(l, true);
            else if (restart || !ly.gRunning) {
                if (restart)
                    ly.gStep = -1;
                ly.gRunning = true;
                const bool followHost = hostSync && hostPlaying;
                if (!followHost)
                    ly.pos = 0.0;
                if (!followHost || gatesEnvelopes(mode)) {
                    const double start = stepPosition(followHost ? hostPpq : 0.0, P[L_DIVIDE]);
                    ly.stepIdx = (long)std::floor(start);
                    ly.stepHigh = true;
                    ly.gateEnd = start + 0.5;
                }
                /* Strike held voices before playNote starts the new voice's envelopes. */
                gatedStep(l, false);
            }
        }
        ly.anyHeld = wasHeld;                   /* (glide's A modes: legato or not) */
        const bool monoUni = P[L_UNISON] && (!P[L_UNI_POLY] || P[L_UNI_MODE] == UNI_CHORD);
        if (monoUni) {
            /* the retrigger modes strike on each key, the others on the first */
            unisonUpdate(l, !wasHeld || P[L_KEY_MODE] >= KM_LOW_R);
        } else {
            playNote(l, note, note, vel);
        }
    } else {
        if (at < 0)
            return;
        for (int i = at; i < ly.nKeys - 1; i++) {
            ly.keys[i] = ly.keys[i + 1];
            ly.keyVel[i] = ly.keyVel[i + 1];
        }
        ly.nKeys--;
        if (ly.rec && ly.recHeld > 0 && --ly.recHeld == 0) {
            SeqData &s = prog.seq[l];
            ly.recStep = (ly.recStep + 1) % PSEQ_STEPS;   /* estimate: after step 64, step 1 */
            s.length = (uint8_t)std::max<int>(s.length, ly.recStep == 0 ? PSEQ_STEPS : ly.recStep);
            ly.recFresh = true;
        }
        if (ly.nKeys == 0)
            ly.gRunning = false;
        if (P[L_ARP_ON] && !ly.playing) {
            if (holdOn || susOn)                 /* estimate: the pedal latches the arp, as Arp Hold Mom */
                ly.arpLatched = true;
            if (!holdOn && !susOn)
                arpRebuild(l);
            stopNote(l, note);                   /* (a key held before ARP turned on) */
            if (ly.nKeys == 0)
                stopNote(l, K_UNI);
            return;
        }
        if (ly.nKeys == 0 && !ly.arpLatched) {
            ly.arpN = 0;
            ly.arpI = -1;
        }
        stopNote(l, note);
        const bool monoUni = P[L_UNISON] && (!P[L_UNI_POLY] || P[L_UNI_MODE] == UNI_CHORD);
        if (monoUni) {
            unisonUpdate(l, false);              /* estimate: back to a key still held */
            return;
        }
        if (ly.nKeys == 0)
            stopNote(l, K_UNI);                  /* (a key held before UNISON turned off) */
    }
}

void Engine::playNote(int l, int key, int note, float vel)
{
    const int16_t *P = L_[l].P;
    if (P[L_UNISON] && P[L_UNI_MODE] != UNI_CHORD && (P[L_UNI_POLY] || key >= K_ARP)) {
        polyUnisonOn(l, key, note, vel);
        return;
    }
    int i = findVoice(l);
    if (i < 0)
        return;
    startVoice(V[i], l, key, note, vel, true);
}

void Engine::polyUnisonOn(int l, int key, int note, float vel)
{
    int first = 0, poolCount = 0;
    poolRange(l, first, poolCount);
    const int polyCount = cap(l);
    if (poolCount == 0 || polyCount == 0)
        return;
    const int uv = std::max(1, std::min<int>(poolCount, L_[l].P[L_UNI_MODE] + 1));
    const int maxGroups = std::max(1, std::min(polyCount, poolCount / uv));

    struct GroupInfo {
        uint32_t id;
        uint32_t age;
        bool held;
    };
    GroupInfo groups[VOICE_POOL];
    int nGroups = 0;
    for (int i = first; i < first + poolCount; i++) {
        const Voice &v = V[i];
        const bool pending = v.pend && v.pendGroupId != 0;
        const bool active = !pending && v.layer == l && (v.gate || v.sus || v.e[1].st != ES_IDLE) && v.groupId != 0;
        if (!pending && !active)
            continue;
        const uint32_t gid = pending ? v.pendGroupId : v.groupId;
        const bool held = pending || v.gate || v.sus;
        int at = -1;
        for (int g = 0; g < nGroups; g++) {
            if (groups[g].id == gid) {
                at = g;
                break;
            }
        }
        if (at >= 0) {
            groups[at].held = groups[at].held || held;
            groups[at].age = std::min(groups[at].age, v.age);
            continue;
        }
        if (nGroups < VOICE_POOL)
            groups[nGroups++] = {gid, v.age, held};
    }

    int chosen[MAXV];
    int nChosen = 0;
    const auto alreadyChosen = [&](int idx) {
        for (int c = 0; c < nChosen; c++)
            if (chosen[c] == idx)
                return true;
        return false;
    };
    const auto pickOldestGroup = [&]() -> uint32_t {
        int best = -1;
        for (int g = 0; g < nGroups; g++) {
            if (best < 0) {
                best = g;
                continue;
            }
            if (groups[g].held != groups[best].held) {
                if (!groups[g].held)
                    best = g;
                continue;
            }
            if (groups[g].age < groups[best].age)
                best = g;
        }
        if (best < 0)
            return 0;
        const uint32_t gid = groups[best].id;
        groups[best] = groups[--nGroups];
        return gid;
    };
    const auto evictGroup = [&](uint32_t gid) {
        for (int i = first; i < first + poolCount; i++) {
            Voice &v = V[i];
            const bool match = (v.pend && v.pendGroupId == gid) ||
                               (!v.pend && v.groupId == gid && (v.gate || v.sus || v.e[1].st != ES_IDLE));
            if (!match)
                continue;
            if (nChosen < uv && !alreadyChosen(i)) {
                chosen[nChosen++] = i;
                continue;
            }
            v.pend = false;
            v.pendGroupId = 0;
            v.player = -1;
            v.groupId = 0;
            v.key = -1;
            v.gate = v.sus = false;
            if (v.e[1].st != ES_IDLE && v.e[1].v > 0.001f) {
                if (v.fade >= 1.0f)
                    v.fade = 0.9999f;
                continue;
            }
            v.layer = -1;
            for (auto &e : v.e) {
                e.v = 0.0f;
                e.st = ES_IDLE;
            }
        }
    };

    while (nGroups >= maxGroups) {
        const uint32_t gid = pickOldestGroup();
        if (gid == 0)
            break;
        evictGroup(gid);
    }
    for (int i = first; nChosen < uv && i < first + poolCount; i++) {
        const Voice &v = V[i];
        if (!v.gate && !v.sus && !v.pend && v.e[1].st == ES_IDLE && !alreadyChosen(i))
            chosen[nChosen++] = i;
    }
    for (int i = first; nChosen < uv && i < first + poolCount; i++) {
        const Voice &v = V[i];
        if (!v.gate && !v.sus && !v.pend && v.groupId == 0 && !alreadyChosen(i))
            chosen[nChosen++] = i;
    }
    while (nChosen < uv && nGroups > 0) {
        const uint32_t gid = pickOldestGroup();
        if (gid == 0)
            break;
        evictGroup(gid);
    }
    if (nChosen == 0)
        return;

    if (++groupSeq == 0)
        ++groupSeq;
    const uint32_t gid = groupSeq;
    int roles[MAXV];
    assignRoles(l, note, 0, chosen, nChosen, roles);
    for (int j = 0; j < nChosen; j++)
        startVoice(V[chosen[j]], l, key, note, vel, true, roles[j], nChosen, gid);
}

void Engine::stopNote(int l, int key)
{
    for (int i = 0; i < VOICE_POOL; i++) {
        Voice &v = V[i];
        if (v.pend && v.player == l && v.pkey == key) {
            v.pend = false;                      /* (the note it was taken for, let go before it began) */
            v.pendGroupId = 0;
            v.player = -1;
            continue;
        }
        if (v.layer != l)
            continue;
        if (v.key == key && v.gate) {
            /* estimate: HOLD and the pedal sustain the poly sequencer's notes */
            if ((susOn || holdOn) && key != K_ARP)   /* (HOLD and the pedal latch the arp; its notes still end) */
                v.sus = true;
            else
                releaseVoice(v);
            v.gate = false;
        }
    }
}

int Engine::findVoice(int l)
{
    /* estimate: within the layer's share (fixed halves, as on the '08), a free one (the longest silent), else the
     * oldest let go, else the oldest */
    int c = cap(l), base = (prog.prog[G_LAYER_MODE] == LM_SINGLE) ? 0 : l * (nVoices / 2);
    int best = -1;
    uint32_t bestAge = 0xFFFFFFFFu;
    for (int i = base; i < base + c; i++) {
        Voice &v = V[i];
        if (v.e[1].st == ES_IDLE && !v.pend && !v.gate && v.age < bestAge) {
            best = i;
            bestAge = v.age;
        }
    }
    if (best >= 0)
        return best;
    for (int pass = 0; pass < 2 && best < 0; pass++) {
        bestAge = 0xFFFFFFFFu;
        float bestLevel = 1e9f;
        int bestPitch = voiceStealMode == 3 ? -1 : 999;
        for (int i = base; i < base + c; i++) {
            Voice &v = V[i];
            if (pass == 0 && (v.gate || v.sus))
                continue;
            if (voiceStealMode == 1) {
                const float lvl = (float)v.e[1].v;
                if (best < 0 || lvl < bestLevel || (lvl == bestLevel && v.age < bestAge)) {
                    best = i;
                    bestLevel = lvl;
                    bestAge = v.age;
                }
            } else if (voiceStealMode == 2) {
                if (best < 0 || v.note < bestPitch || (v.note == bestPitch && v.age < bestAge)) {
                    best = i;
                    bestPitch = v.note;
                    bestAge = v.age;
                }
            } else if (voiceStealMode == 3) {
                if (best < 0 || v.note > bestPitch || (v.note == bestPitch && v.age < bestAge)) {
                    best = i;
                    bestPitch = v.note;
                    bestAge = v.age;
                }
            } else if (v.age < bestAge) {
                best = i;
                bestAge = v.age;
            }
        }
    }
    return best;
}

/* estimate: a strike keeps the level; DELAY holds it, then the attack rises from it */
void Engine::envGate(Env &e, const int16_t *P, int base, const Voice &v, int ei)
{
    float d = delaySec((float)P[base]);
    (void)v;
    (void)ei;
    e.dly = d;
    e.st = d > 0.0f ? ES_DELAY : ES_ATT;
}

void Engine::startVoice(Voice &v, int l, int key, int note, float vel, bool retrig, int uniIdx, int uniCount,
                        uint32_t groupId)
{
    const int16_t *P = L_[l].P;
    Layer &ly = L_[l];
    bool busy = v.e[1].st != ES_IDLE && v.layer >= 0;
    if (busy && (v.layer != l || v.key != key || groupId != 0) && retrig && v.e[1].v > 0.001f) {
        /* taken while it sounds: out in 4.5 ms, then this note */
        v.pend = true;
        v.pnote = note;
        v.pkey = key;
        v.player = l;
        v.pvel = vel;
        v.pUniIdx = uniIdx;
        v.pUniCount = uniCount;
        v.pendGroupId = groupId;
        if (v.fade >= 1.0f)
            v.fade = 0.9999f;
        v.gate = false;
        v.sus = false;
        v.age = ++ageN;
        return;
    }
    bool fresh = v.e[1].st == ES_IDLE;
    v.layer = l;
    v.key = key;
    v.press = v.pressTo = 0.0f;
    v.note = note;
    v.vel = vel;
    v.uniIdx = uniIdx;
    v.uniCount = uniCount;
    v.groupId = groupId;
    v.pendGroupId = 0;
    v.player = -1;
    v.gate = true;
    v.sus = false;
    v.stepGate = true;
    v.age = ++ageN;
    v.fade = 1.0f;
    v.pend = false;
    /* a glide starts at the pitch of the layer's last note, whichever voice played it (Rev2 UG p.59) */
    float from = ly.lastPitch;
    /* estimate: legato means another key of the layer is held */
    bool legato = ly.anyHeld;
    /* estimate: outside UNISON the '08's A modes glide on every note (P08 manual p.19 names UNISON only) */
    bool glideOn = P[L_GLIDE] && (P[L_GLIDE_MODE] == GM_RATE || P[L_GLIDE_MODE] == GM_TIME || legato ||
                                  (prog.fromP08 && !P[L_UNISON]));
    v.t1 = v.t2 = (float)note;
    if (glideOn && (P[L_O1_GLIDE] > 0 || P[L_O2_GLIDE] > 0)) {
        bool timeMode = P[L_GLIDE_MODE] >= GM_TIME;
        float T1 = glideSec(P[L_O1_GLIDE]), T2 = glideSec(P[L_O2_GLIDE]);
        float dist = std::fabs((float)note - from);
        if (!fresh || true) {
            v.p1 = P[L_O1_GLIDE] > 0 ? from : (float)note;
            v.p2 = P[L_O2_GLIDE] > 0 ? from : (float)note;
        }
        /* estimate: Fixed Rate moves an octave in the glide time */
        v.gr1 = P[L_O1_GLIDE] > 0 ? (timeMode ? maxf(dist, 0.01f) / T1 : 12.0f / T1) : 0.0f;
        v.gr2 = P[L_O2_GLIDE] > 0 ? (timeMode ? maxf(dist, 0.01f) / T2 : 12.0f / T2) : 0.0f;
    } else {
        v.p1 = v.p2 = (float)note;
        v.gr1 = v.gr2 = 0.0f;
    }
    ly.lastPitch = (float)note;
    ly.lastNote = note;
    if (fresh) {
        v.body = {};
        if (!unison.model || uniCount == 1 || (P[L_O1_RESET] && P[L_O2_RESET])) {
            v.o1.ph = 0.5f * (rndF(v.seed) + 1.0f);
            v.o2.ph = 0.5f * (rndF(v.seed) + 1.0f);
        }
        v.ds1 = rndF(v.seed);
        v.ds2 = rndF(v.seed);
    }
    if (retrig || fresh) {
        /* estimate: NOTE RESET restarts a wave at phase 0, and Osc 1's restarts the sub in its upper half */
        if (P[L_O1_RESET])
            v.o1.ph = 0.0f;
        if (P[L_O2_RESET])
            v.o2.ph = 0.0f;
        if (P[L_O1_RESET])
            v.flip = 1.0f;
        envGate(v.e[0], P, L_FDEL, v, 0);
        envGate(v.e[1], P, L_ADEL, v, 1);
        envGate(v.e[2], P, L_E3DEL, v, 2);
        /* the LFOs: KEY SYNC from the start (when no other key is held), else in step with the layer's */
        /* estimate: KEY SYNC restarts at phase 0 with a new random value; a key held keeps the phase in UNISON only */
        for (int k = 0; k < 4; k++) {
            const int16_t *Q = P + L_LFO1 + k * LFO_N;
            if (Q[LFO_KEY] && (fresh || !legato || P[L_UNISON] == 0)) {
                v.lph[k] = 0.0f;
                v.lsh[k] = rndF(ly.lfoSeed);
            } else if (fresh) {
                v.lph[k] = ly.lfoPh[k];
                v.lsh[k] = ly.lfoSh[k];
            }
        }
    }
    if (fresh) {
        for (float &d : v.dst)
            d = 0.0f;
        for (float &fs : v.f)
            fs = 0.0f;
        v.prevO1 = 0.0f;
        v.noiseLp = 0.0f;
        v.smOk = false;
        v.e[0].v = v.e[1].v = v.e[2].v = 0.0f;
    }
}

void Engine::releaseVoice(Voice &v)
{
    for (auto &e : v.e)
        if (e.st != ES_IDLE)
            e.st = ES_REL;
    v.sus = false;
}

void Engine::voiceKill(Voice &v)
{
    v.pend = false;
    v.pendGroupId = 0;
    v.player = -1;
    v.groupId = 0;
    v.uniIdx = 0;
    v.uniCount = 1;
    v.gate = v.sus = false;
    if (v.fade >= 1.0f)
        v.fade = 0.9999f;
}

void Engine::assignRoles(int l, int note, int base, const int *indices, int count, int (&roles)[MAXV])
{
    const int16_t *P = L_[l].P;
    const bool freeRun = unison.model && count > 1 && !(P[L_O1_RESET] && P[L_O2_RESET]);
    bool select = freeRun && count >= 2 && !P[L_GLIDE] && !P[L_SYNC] && !P[L_O1_RESET]
                  && P[L_O1_KEY] && P[L_O1_SHAPE] != SH_OFF && P[L_OSC_MIX] < 40 && !P[L_AUDIOMOD];
    const double p1 = static_cast<double>(note + P[L_O1_FREQ] - 24) + (P[L_O1_FINE] - 50) * 0.01;
    const double p2 = static_cast<double>(note + P[L_O2_FREQ] - 24) + (P[L_O2_FINE] - 50) * 0.01;
    const double baseInc1 = 440.0 * std::exp2((p1 - 69.0) / 12.0) / static_cast<double>(sr);
    const double baseInc2 = 440.0 * std::exp2((p2 - 69.0) / 12.0) / static_cast<double>(sr);
    float phases[MAXV];
    for (int j = 0; j < count; ++j) {
        roles[j] = j;
        const int i = indices ? indices[j] : base + j;
        Voice &v = V[i];
        if (!freeRun || v.e[1].st != ES_IDLE || v.gate || v.pend) {
            select = false;
            continue;
        }
        double inc1 = v.sm[SM_INC1];
        double inc2 = v.sm[SM_INC2];
        if (v.lastActive == 0) {
            v.o1.ph = 0.5f + 0.5f * openam_unison::trim(static_cast<uint32_t>(i), 13);
            v.o2.ph = 0.5f + 0.5f * openam_unison::trim(static_cast<uint32_t>(i), 14);
            v.flip = openam_unison::trim(static_cast<uint32_t>(i), 15) < 0.0f ? -1.0f : 1.0f;
            const double card1 = std::exp2(static_cast<double>(openam_unison::trim(static_cast<uint32_t>(i), 0)) * 3.2
                                           * static_cast<double>(unison.vintage) / 1200.0);
            const double card2 = std::exp2(static_cast<double>(openam_unison::trim(static_cast<uint32_t>(i), 1)) * 3.2
                                           * static_cast<double>(unison.vintage) / 1200.0);
            inc1 = baseInc1 * card1;
            inc2 = baseInc2 * card2;
        } else {
            if (inc1 <= 0.0)
                inc1 = baseInc1;
            if (inc2 <= 0.0)
                inc2 = baseInc2;
        }
        const double idle = static_cast<double>(renderedSamples - v.lastActive);
        if (idle > 0.0) {
            const double a = v.o1.ph + idle * inc1;
            const double b = v.o2.ph + idle * inc2;
            v.o1.ph = static_cast<float>(a - std::floor(a));
            v.o2.ph = static_cast<float>(b - std::floor(b));
            if (static_cast<uint64_t>(a) & 1)
                v.flip = -v.flip;
        }
        phases[j] = v.o1.ph;
    }
    if (select) {
        const float pitch = static_cast<float>(note + P[L_O1_FREQ] - 24);
        const float hz = 440.0f * fexp2((pitch - 69.0f) / 12.0f);
        openam_unison::chooseSlots(roles, phases, count, hz, P[L_UNI_DETUNE] * 2.5f, unison, ageN + 1);
    }
}

void Engine::unisonUpdate(int l, bool strike)
{
    Layer &ly = L_[l];
    const int16_t *P = ly.P;
    if (ly.nKeys == 0) {
        stopNote(l, K_UNI);
        ly.anyHeld = false;
        return;
    }
    /* the note with priority (estimate: Last is the latest key still held) */
    int km = P[L_KEY_MODE], pick = ly.nKeys - 1;
    for (int i = 0; i < ly.nKeys; i++) {
        if ((km == KM_LOW || km == KM_LOW_R) && ly.keys[i] < ly.keys[pick])
            pick = i;
        if ((km == KM_HIGH || km == KM_HIGH_R) && ly.keys[i] > ly.keys[pick])
            pick = i;
    }
    int note = ly.keys[pick];
    ly.uniKey = note;
    float vel = ly.keyVel[pick];
    /* the voices: N stacked (or the chord's notes) */
    int base = 0, poolCount = 0;
    poolRange(l, base, poolCount);
    int c = std::min(cap(l), poolCount);
    int offs[MAXV], n = 0;
    if (P[L_UNI_MODE] == UNI_CHORD) {   /* estimate: a voice a chord note */
        for (int i = 0; i < 16 && n < c; i++)
            if (prog.chord[l][i] >= 0)
                offs[n++] = prog.chord[l][i];
        if (n == 0)
            offs[n++] = 0;
    } else {
        n = std::min<int>(P[L_UNI_MODE] + 1, c);   /* estimate: no more than the layer's share */
        for (int i = 0; i < n; i++)
            offs[i] = 0;
    }
    bool chord = P[L_UNI_MODE] == UNI_CHORD;   /* estimate: a chord without detune */
    /* voices already on the unison: move them (legato) or strike again */
    /* estimate: with no strike (a key let go, or a legato key in the plain modes) the envelopes keep running */
    int k = 0;
    for (int i = base; i < base + c; i++) {
        Voice &v = V[i];
        if (v.layer == l && v.key == K_UNI && (v.gate || v.sus) && !strike) {
            if (k >= n) {
                v.key = -1;
                releaseVoice(v);
                v.gate = v.sus = false;
                continue;
            }
            float tgt = (float)(note + offs[k]);
            /* Fixed Time: a new note glides from the pitch now, in the glide time */
            bool retime = tgt != v.t1 && P[L_GLIDE_MODE] >= GM_TIME;
            v.t1 = v.t2 = tgt;
            if (retime || !(P[L_GLIDE] && (v.gr1 > 0 || v.gr2 > 0))) {
                const float d = tgt - v.p1;
                if (P[L_GLIDE] && (P[L_O1_GLIDE] || P[L_O2_GLIDE])) {
                    bool tm = P[L_GLIDE_MODE] >= GM_TIME;
                    /* estimate: Fixed Rate moves an octave in the glide time */
                    v.gr1 = P[L_O1_GLIDE] ? (tm ? std::fabs(d) / glideSec(P[L_O1_GLIDE]) : 12.0f / glideSec(P[L_O1_GLIDE])) : 0.0f;
                    v.gr2 = P[L_O2_GLIDE] ? (tm ? std::fabs(d) / glideSec(P[L_O2_GLIDE]) : 12.0f / glideSec(P[L_O2_GLIDE])) : 0.0f;
                } else {
                    v.p1 = v.p2 = tgt;
                }
            }
            v.note = note + offs[k];
            v.gate = true;
            v.sus = false;
            k++;
        }
    }
    if (k == 0) {
        /* strike: free the layer's unison voices and start n (estimate: the share's first n, at their pan places) */
        for (int i = base; i < base + c; i++)
            if (V[i].layer == l && V[i].key == K_UNI && i - base >= n) {
                V[i].key = -1;
                if (V[i].gate || V[i].sus)
                    releaseVoice(V[i]);
                V[i].gate = V[i].sus = false;
            }
        int roles[MAXV];
        if (!chord)
            assignRoles(l, note, base, nullptr, n, roles);
        for (int j = 0; j < n; j++) {
            int i = base + j;
            if (i >= VOICE_POOL)
                break;
            startVoice(V[i], l, K_UNI, note + offs[j], vel, true, chord ? 0 : roles[j], chord ? 1 : n, 0);
        }
    }
}

void Engine::sustain(bool on)
{
    susOn = on;
    if (!on && !holdOn)
        for (auto &v : V)
            if (v.sus) {
                releaseVoice(v);
                v.sus = false;
            }
    if (!on && !holdOn)
        for (int l = 0; l < 2; l++)
            if (L_[l].arpLatched) {
                L_[l].arpLatched = false;
                arpRebuild(l);
            }
}
void Engine::hold(bool on)
{
    holdOn = on;
    if (!on)
        sustain(susOn);
}
void Engine::bend(float v) { bendV = clampf(v, -1.0f, 1.0f); }
void Engine::modWheel(float v) { mwV = clampf(v, 0.0f, 1.0f); }
void Engine::pressure(float v) { prV = clampf(v, 0.0f, 1.0f); }
/* estimate: a key's pressure reaches the voices it plays, a unison stack too, but not the arp's or a sequence's */
void Engine::polyPressure(int key, float v)
{
    for (auto &vo : V)
        if (vo.key == key || (vo.key == K_UNI && L_[vo.layer].uniKey == key))
            vo.pressTo = clampf(v, 0.0f, 1.0f);
}
void Engine::breath(float v) { brV = clampf(v, 0.0f, 1.0f); }
void Engine::foot(float v) { ftV = clampf(v, 0.0f, 1.0f); }
void Engine::expression(float v) { exV = clampf(v, 0.0f, 1.0f); }
void Engine::brightness(float v) { brightV = clampf(v, 0.0f, 1.0f); }

void Engine::allOff()
{
    for (int l = 0; l < 2; l++) {
        Layer &ly = L_[l];
        if (ly.arpPlaying >= 0) {
            pushMidiOut((uint8_t)(0x80 | (l & 1)), (uint8_t)ly.arpPlaying, 0);
            ly.arpPlaying = -1;
        }
        for (int k = 0; k < PSEQ_NOTES; k++) {
            if (ly.sounding[k] >= 2) {
                const int n = clampf((float)(ly.sounding[k] - 2 + ly.shift), 0.0f, 127.0f);
                pushMidiOut((uint8_t)(0x80 | (l & 1)), (uint8_t)n, 0);
            }
            ly.sounding[k] = 0;
        }
        ly.nKeys = 0;
        ly.arpN = 0;
        ly.arpI = -1;
        ly.arpLatched = false;
        ly.gRunning = false;
        ly.anyHeld = false;
        ly.recHeld = 0;
    }
    for (auto &v : V) {
        v.gate = v.sus = false;
        v.pend = false;
        v.pendGroupId = 0;
        v.player = -1;
        v.groupId = 0;
        releaseVoice(v);
    }
}
void Engine::panic()
{
    allOff();
    for (auto &v : V) {
        for (auto &e : v.e) {
            e.v = 0.0f;
            e.st = ES_IDLE;
        }
        v.layer = -1;
        v.key = -1;
        v.groupId = 0;
        v.uniIdx = 0;
        v.uniCount = 1;
        v.fade = 1.0f;
    }
    for (int l = 0; l < 2; l++) {
        L_[l].fx.clear();
        L_[l].dcL = L_[l].dcR = L_[l].dcxL = L_[l].dcxR = 0.0f;
        L_[l].lpL = L_[l].lpR = 0.0f;
        seqPlay(l, false);
    }
    std::memset(outL, 0, sizeof(outL));
    std::memset(outR, 0, sizeof(outR));
    std::memset(layerOutL, 0, sizeof(layerOutL));
    std::memset(layerOutR, 0, sizeof(layerOutR));
    gpos = CH;
}

void Engine::host(bool playing, double ppq, double bpm, bool sync)
{
    hostSync = sync;
    if (bpm > 10.0)
        hostBpm = bpm;
    if (playing && !hostPlaying) {
        for (int l = 0; l < 2; l++)        /* the host starts: the poly sequencers with it (PLAY on) */
            L_[l].stepIdx = -1;
    }
    hostPlaying = playing;
    hostPpq = ppq;
    if (sync && playing)
        for (int l = 0; l < 2; l++)
            L_[l].pos = ppq;
}

/* ----------------------------------------------------------------- the sequencers --- */
void Engine::seqPlay(int l, bool on)
{
    Layer &ly = L_[l];
    if (on && prog.layer[l][L_SEQ_TYPE] != ST_POLY)   /* (Rev2 UG 1.2.4 pp.45, 50: Poly Seq Only) */
        return;
    if (on == ly.playing)
        return;
    ly.playing = on;
    prog.layer[l][L_SEQ_ON] = on ? 1 : 0;
    if (on) {
        if (ly.arpPlaying >= 0) {
            pushMidiOut((uint8_t)(0x80 | (l & 1)), (uint8_t)ly.arpPlaying, 0);
            stopNote(l, K_ARP);
            ly.arpPlaying = -1;
        }
        ly.pStep = -1;
        ly.shift = 0;   /* estimate: a transpose lasts until PLAY stops; a program change keeps it */
        if (!(hostSync && hostPlaying)) {
            ly.pos = 0.0;
            ly.stepIdx = 0;
            ly.stepHigh = true;
            polyStep(l);
        }
    } else {
        polyNotesOff(l);
        ly.pStep = -1;
        prog.layer[l][L_ARP_ON] = 0;   /* (p.46: the arp stops too, until a recall) estimate: in this layer only */
        layerModeChange(l, prog.layer[l][L_UNISON], 1, prog.layer[l][L_UNI_POLY]);
    }
}
void Engine::seqRecord(int l, bool on)
{
    Layer &ly = L_[l];
    if (on && ly.playing)   /* (while PLAY runs, RECORD held with a key transposes) */
        return;
    ly.rec = on;
    /* p.47-48: RECORD keeps the steps. estimate: from step 1 it rewrites each step it reaches; the length only grows */
    if (on) {
        ly.recStep = 0;
        ly.recHeld = 0;
        ly.recFresh = true;
    }
}
void Engine::seqTranspose(int note)
{
    for (auto &ly : L_)   /* estimate: each layer that plays (a STACK's two layers make one sound) */
        if (ly.playing)
            ly.shift = note - 60;   /* (from middle C) */
}
void Engine::seqRest(int l)
{
    Layer &ly = L_[l];
    if (!ly.rec)
        return;
    for (int k = 0; k < PSEQ_NOTES; k++)
        prog.seq[l].note[ly.recStep][k] = PN_REST;
    ly.recStep = (ly.recStep + 1) % PSEQ_STEPS;   /* estimate: after step 64, step 1 */
    prog.seq[l].length = (uint8_t)std::max<int>(prog.seq[l].length, ly.recStep == 0 ? PSEQ_STEPS : ly.recStep);
    ly.recFresh = true;
}
void Engine::seqTie(int l)
{
    Layer &ly = L_[l];
    if (!ly.rec)
        return;
    for (int k = 0; k < PSEQ_NOTES; k++)
        prog.seq[l].note[ly.recStep][k] = k == 0 ? PN_TIE : PN_REST;
    ly.recStep = (ly.recStep + 1) % PSEQ_STEPS;   /* estimate: after step 64, step 1 */
    prog.seq[l].length = (uint8_t)std::max<int>(prog.seq[l].length, ly.recStep == 0 ? PSEQ_STEPS : ly.recStep);
    ly.recFresh = true;
}
void Engine::seqBack(int l)
{
    Layer &ly = L_[l];
    if (ly.rec && ly.recStep > 0) {
        ly.recStep--;
        ly.recFresh = true;
    }
}
void Engine::setGatedStep(int l, int t, int s, int v)
{
    if (l < 0 || l > 1 || t < 0 || t > 3 || s < 0 || s >= GSEQ_STEPS)
        return;
    prog.seq[l].gated[t][s] = gatedValue(t, v);
}
void Engine::unisonChord(int l)
{
    Layer &ly = L_[l];
    if (ly.nKeys == 0)
        return;
    int lo = 127;
    for (int i = 0; i < ly.nKeys; i++)
        lo = std::min<int>(lo, ly.keys[i]);
    int8_t sorted[NKEYS];
    int n = ly.nKeys;
    for (int i = 0; i < n; i++)
        sorted[i] = ly.keys[i];
    std::sort(sorted, sorted + n);
    for (int i = 0; i < 16; i++)   /* estimate: 16 notes; a Rev2 program holds 4 */
        prog.chord[l][i] = i < n ? (int8_t)(sorted[i] - lo) : (int8_t)-1;
}

float Engine::stepsPerBeat(int l) const { return DIV_SPB[L_[l].P[L_DIVIDE]]; }

int Engine::seqStep(int l) const
{
    const Layer &ly = L_[l];
    if (ly.P[L_SEQ_TYPE] == ST_POLY)
        return ly.playing ? ly.pStep : (ly.rec ? ly.recStep : -1);
    return ly.gRunning || ly.P[L_SEQ_MODE] == GS_KEYSTEP ? ly.gStep % GSEQ_STEPS : -1;
}
bool Engine::clockBeat(int l) const
{
    double f = L_[l].pos - std::floor(L_[l].pos);
    return f < 0.5;
}

void Engine::clockChunk(int l)
{
    Layer &ly = L_[l];
    const int16_t *P = ly.P;
    float dt = (float)CH / sr;
    ly.bpmNow = hostSync ? (float)hostBpm : (float)P[L_BPM];   /* estimate: the host's tempo replaces MIDI clock */
    ly.pos += (double)(dt * ly.bpmNow / 60.0f);
    const double x = stepPosition(ly.pos, P[L_DIVIDE]);
    const double stepStart = std::floor(x);
    const long eff = (long)stepStart;
    bool arp = P[L_ARP_ON] && !ly.playing && ly.arpN > 0;   /* estimate: PLAY silences the arp */
    bool poly = ly.playing;
    bool gated = P[L_SEQ_ON] && P[L_SEQ_TYPE] == ST_GATED && ly.gRunning && P[L_SEQ_MODE] != GS_KEYSTEP;
    const bool envelopeGate = gated && gatesEnvelopes(P[L_SEQ_MODE]);
    if (eff != ly.stepIdx) {
        /* Key-down started the gate immediately. Its first half-step can span the next beat. */
        const bool alreadyPlayed = envelopeGate && eff == ly.stepIdx + 1 && stepStart <= ly.gateEnd;
        ly.stepIdx = eff;
        ly.stepHigh = true;
        if (arp)
            arpStep(l);
        if (poly)
            polyStep(l);
        if (gated && !alreadyPlayed) {
            ly.gateEnd = stepStart + 0.5;
            gatedStep(l, false);
        }
    } else if (ly.stepHigh && x >= (envelopeGate ? ly.gateEnd : stepStart + 0.5)) {
        ly.stepHigh = false;
        /* the gate's second half: the arp's note let go, the poly step's (unless the next is a tie), the
         * gated sequencer's envelopes */
        if (ly.arpPlaying >= 0) {   /* estimate: an arp note lasts half a step */
            pushMidiOut((uint8_t)(0x80 | (l & 1)), (uint8_t)ly.arpPlaying, 0);
            stopNote(l, K_ARP);
            ly.arpPlaying = -1;
        }
        if (poly && ly.pStep >= 0) {   /* estimate: a poly step's notes last half a step, or through a tie */
            const SeqData &sd = prog.seq[l];
            int nx = sd.length ? (ly.pStep + 1) % sd.length : 0;
            if (sd.note[nx][0] != PN_TIE)
                polyNotesOff(l);
        }
        if (envelopeGate)
            for (auto &v : V)
                if (v.layer == l && v.gate) {
                    v.stepGate = false;
                    for (auto &e : v.e)
                        if (e.st != ES_IDLE)
                            e.st = ES_REL;
                }
    }
    ly.stepPhase = (float)(x - stepStart);
}

void Engine::arpRebuild(int l)
{
    Layer &ly = L_[l];
    if (ly.arpLatched && ly.nKeys == 0)
        return;                                 /* (held: the notes stay) */
    if (ly.arpLatched && ly.nKeys > 0 && !ly.P[L_ARP_RELATCH]) {
        /* held, more keys: added */
        for (int i = 0; i < ly.nKeys; i++) {
            bool in = false;
            for (int j = 0; j < ly.arpN; j++)
                if (ly.arpNotes[j] == ly.keys[i]) {   /* estimate: it keeps its first place */
                    in = true;
                    ly.arpVel[j] = ly.keyVel[i];        /* (latched again: the latest hit's velocity) */
                }
            if (!in && ly.arpN < NKEYS) {
                ly.arpNotes[ly.arpN] = ly.keys[i];
                ly.arpVel[ly.arpN++] = ly.keyVel[i];
            }
        }
        return;
    }
    ly.arpN = ly.nKeys;
    for (int i = 0; i < ly.nKeys; i++) {
        ly.arpNotes[i] = ly.keys[i];
        ly.arpVel[i] = ly.keyVel[i];
    }
    if (ly.arpN == 0) {
        ly.arpI = -1;
        if (ly.arpPlaying >= 0) {
            pushMidiOut((uint8_t)(0x80 | (l & 1)), (uint8_t)ly.arpPlaying, 0);
            stopNote(l, K_ARP);
            ly.arpPlaying = -1;
        }
    }
}

void Engine::arpStep(int l)
{
    Layer &ly = L_[l];
    const int16_t *P = ly.P;
    if (ly.arpN == 0)
        return;
    if (ly.arpPlaying >= 0) {
        pushMidiOut((uint8_t)(0x80 | (l & 1)), (uint8_t)ly.arpPlaying, 0);
        stopNote(l, K_ARP);
        ly.arpPlaying = -1;
    }
    /* the walk: the notes (sorted, or as played), each REPEATS times, over RANGE octaves */
    int8_t order[NKEYS];
    float ov[NKEYS];
    int n = ly.arpN;
    for (int i = 0; i < n; i++) {
        order[i] = ly.arpNotes[i];
        ov[i] = ly.arpVel[i];
    }
    int mode = P[L_ARP_MODE];
    if (mode != AM_ASSIGN)
        for (int i = 1; i < n; i++)
            for (int j = i; j > 0 && order[j] < order[j - 1]; j--) {
                std::swap(order[j], order[j - 1]);
                std::swap(ov[j], ov[j - 1]);
            }
    int oct = P[L_ARP_RANGE] + 1, rep = P[L_ARP_REPEAT] + 1;   /* estimate: Repeats n plays a note n + 1 times */
    int total = n * oct;
    if (ly.arpRep + 1 < rep && ly.arpI >= 0) {
        ly.arpRep++;
    } else {
        ly.arpRep = 0;
        switch (mode) {
        case AM_DOWN: ly.arpI = ly.arpI <= 0 ? total - 1 : ly.arpI - 1; break;
        case AM_UPDOWN:   /* estimate: each end once */
            if (total == 1)
                ly.arpI = 0;
            else {
                if (ly.arpI < 0) {
                    ly.arpI = 0;
                    ly.arpDir = 1;
                } else {
                    ly.arpI += ly.arpDir;
                    if (ly.arpI >= total) {
                        ly.arpI = total - 2;
                        ly.arpDir = -1;
                    } else if (ly.arpI < 0) {
                        ly.arpI = 1;
                        ly.arpDir = 1;
                    }
                }
            }
            break;
        case AM_RANDOM: ly.arpI = (int)(rndU(noiseSeed) % (uint32_t)total); break;   /* estimate: a note can repeat */
        default: ly.arpI = ly.arpI + 1 >= total ? 0 : ly.arpI + 1;
        }
    }
    if (ly.arpI >= total)
        ly.arpI = 0;
    int idx = mode == AM_DOWN ? ly.arpI : ly.arpI;
    int o = idx / n, k = idx % n;   /* estimate: one pass an octave, so a wide chord leaves pitch order */
    if (mode == AM_DOWN) {                       /* (down: from the top octave) */
        o = idx / n;
        k = idx % n;
    }
    if (mode == AM_ASSIGN) {                     /* (assign: each key, then its octaves) */
        o = idx % oct;
        k = idx / oct;
    }
    int note = order[k] + 12 * o;
    if (note > 127)   /* estimate: down by octaves */
        note -= 12 * ((note - 116) / 12 + 1);
    ly.arpPlaying = note;
    ly.anyHeld = false;
    if (P[L_SEQ_ON] && P[L_SEQ_TYPE] == ST_GATED && P[L_SEQ_MODE] == GS_KEYSTEP)
        gatedStep(l, true);                      /* (key step: an arp note is a key) */
    playNote(l, K_ARP, note, ov[k]);   /* estimate: at its key's velocity */
    pushMidiOut((uint8_t)(0x90 | (l & 1)), (uint8_t)note, (uint8_t)clampf(ov[k] * 127.0f, 1.0f, 127.0f));
}

void Engine::polyStep(int l)
{
    Layer &ly = L_[l];
    const SeqData &s = prog.seq[l];
    if (s.length == 0)
        return;
    ly.pStep = (ly.pStep + 1) % s.length;
    const uint8_t *st = s.note[ly.pStep];
    if (st[0] == PN_TIE)   /* estimate: only slot 1's tie holds; one in slots 2-6 is a rest */
        return;                                 /* the notes before go on */
    polyNotesOff(l);
    /* mono UNISON: one note a step (estimate: the one the key mode picks, Last the last slot's) */
    const bool monoUni = ly.P[L_UNISON] && (!ly.P[L_UNI_POLY] || ly.P[L_UNI_MODE] == UNI_CHORD);
    const bool low = ly.P[L_KEY_MODE] == KM_LOW || ly.P[L_KEY_MODE] == KM_LOW_R;
    const bool high = ly.P[L_KEY_MODE] == KM_HIGH || ly.P[L_KEY_MODE] == KM_HIGH_R;
    int pick = -1;
    for (int k = 0; k < PSEQ_NOTES; k++)
        if (st[k] >= 2 && (pick < 0 || !(low || high) || (low && st[k] < st[pick]) || (high && st[k] > st[pick])))
            pick = k;
    for (int k = 0; k < PSEQ_NOTES; k++) {
        const int note = st[k] - 2 + ly.shift;   /* estimate: a note out of 0-127 does not play */
        if (st[k] >= 2 && (!monoUni || k == pick) && note >= 0 && note <= 127) {
            playNote(l, K_SEQ + k, note, s.vel[ly.pStep][k] / 127.0f);   /* estimate: the stored velocity */
            pushMidiOut((uint8_t)(0x90 | (l & 1)), (uint8_t)note, (uint8_t)std::max(1, (int)s.vel[ly.pStep][k]));
            ly.sounding[k] = st[k];
        }
    }
}
void Engine::polyNotesOff(int l)
{
    Layer &ly = L_[l];
    for (int k = 0; k < PSEQ_NOTES; k++)
        if (ly.sounding[k]) {
            if (ly.sounding[k] >= 2) {
                const int n = clampf((float)(ly.sounding[k] - 2 + ly.shift), 0.0f, 127.0f);
                pushMidiOut((uint8_t)(0x80 | (l & 1)), (uint8_t)n, 0);
            }
            stopNote(l, K_SEQ + k);
            ly.sounding[k] = 0;
        }
}

void Engine::gatedStep(int l, bool fromKey)
{
    Layer &ly = L_[l];
    const int16_t *P = ly.P;
    const SeqData &s = prog.seq[l];
    (void)fromKey;
    /* each track its own length: up to its RESET */
    ly.gStep = (ly.gStep + 1) % GSEQ_LOOP;
    int st = ly.gStep;
    bool rest = false;
    for (int t = 0; t < 4; t++) {
        int len = GSEQ_STEPS;
        for (int i = 0; i < GSEQ_STEPS; i++)
            if (s.gated[t][i] == GSEQ_RESET) {
                len = i;
                break;
            }
        if (len == 0)
            continue;
        int sp = st % len;
        if (s.gated[t][sp] == GSEQ_REST) {   /* estimate: track 1 holds its value */
            rest = true;
            continue;
        }
        float val = (float)s.gated[t][sp];
        ly.gTarget[t] = val;
    }
    /* SLEW: track 2 slews track 1, track 4 track 3 */
    ly.gSlew[0] = P[L_SEQ_D2] == MD_SLEW ? ly.gTarget[1] : 0.0f;
    ly.gSlew[2] = P[L_SEQ_D4] == MD_SLEW ? ly.gTarget[3] : 0.0f;
    ly.gSlew[1] = ly.gSlew[3] = 0.0f;
    for (int t = 0; t < 4; t++)
        if (ly.gSlew[t] <= 0.0f)
            ly.gVal[t] = ly.gTarget[t];
    /* NORMAL and NO RESET: each step strikes the envelopes of the keys held, except on a rest */
    /* estimate: Key Step strikes them too */
    int mode = P[L_SEQ_MODE];
    if (!rest && (gatesEnvelopes(mode) || mode == GS_KEYSTEP))
        for (auto &v : V)
            if (v.layer == l && v.gate) {
                v.stepGate = true;
                envGate(v.e[0], P, L_FDEL, v, 0);
                envGate(v.e[1], P, L_ADEL, v, 1);
                envGate(v.e[2], P, L_E3DEL, v, 2);
            }
}

/* --------------------------------------------------------------- modulation --- */
/* a synced cycle in quarter notes, in steps of CLOCK DIVIDE: the sequencer's step, as the '08 manual says */
/* estimate: division FREQ / 9 (as Edisyn reads the Rev2) */
double Engine::lfoCycle(const Layer &ly, int k) const
{
    const int16_t *Q = ly.P + L_LFO1 + k * LFO_N;
    return LFO_SYNC_STEPS[std::min(Q[LFO_FREQ] / 9, 15)] / DIV_SPB[ly.P[L_DIVIDE]];
}
float Engine::lfoHz(const Layer &ly, int k, float extra) const
{
    const int16_t *Q = ly.P + L_LFO1 + k * LFO_N;
    /* estimate: rate modulation adds to FREQ, a step a unit; a synced LFO ignores it */
    if (Q[LFO_CLK])
        return ly.bpmNow / 60.0f / (float)lfoCycle(ly, k);
    float v = clampf((float)Q[LFO_FREQ] + extra, 0.0f, 150.0f);
    /* the '08 manual: 0.033 Hz at 0, 8.18 Hz at 90, then a semitone a step to 261.6 Hz at 150 */
    /* estimate: from 20 to 80, Dafonk's recordings of a Rev2 (known through REEVES) */
    static const float R08[7] = {0.0f, 20.0f, 40.0f, 60.0f, 80.0f, 90.0f, 150.0f};
    static const float HZ08[7] = {0.033f, 0.400f, 1.500f, 3.400f, 5.791f, 8.176f, 261.63f};
    if (prog.fromP08)
        return logInterp(R08, HZ08, 7, v);
    /* the Rev2 guide: 0.022 Hz at 0 */
    /* estimate: from 20, Dafonk's recordings (known through REEVES), with the '08's 8.18 Hz at 90 */
    static const float R2[10] = {0.0f, 20.0f, 40.0f, 60.0f, 80.0f, 90.0f, 100.0f, 120.0f, 134.0f, 150.0f};
    static const float HZ2[10] = {0.022f, 0.400f, 1.500f, 3.400f, 5.791f, 8.176f, 14.51f, 46.05f, 102.1f, 250.6f};
    return logInterp(R2, HZ2, 10, v);
}

static inline float lfoShape(int sh, float ph, float held)
{
    switch (sh) {
    case LS_TRI: return ph < 0.25f ? 4.0f * ph : ph < 0.75f ? 2.0f - 4.0f * ph : 4.0f * ph - 4.0f;
    case LS_SAW: return ph;
    case LS_REVSAW: return 1.0f - ph;
    case LS_SQUARE: return ph < 0.5f ? 1.0f : 0.0f;
    default: return held;
    }
}

/* estimate: the matrix, LFO and ENV 3 routes; slow sources go to slowDst while audio-rate LFOs, Audio Out and
 * Noise record into fast[] for per-sample updates in voiceChunk */
static int buildRoutes(const int16_t *P, const float *gVal, const float *old, float vel,
                       const float *slowSrc, float *slowDst, FastRoute *fast)
{
    int nFast = 0;
    std::memset(slowDst, 0, sizeof(float) * NMODDST);
    auto add = [&](int src, int dst, float w) {
        if (src == MS_OFF || dst == MD_OFF || dst >= NMODDST || w == 0.0f)
            return;
        if (src == MS_AUDIO || src == MS_NOISE || (src >= MS_LFO1 && src <= MS_LFO4)) {
            fast[nFast++] = {(uint8_t)src, (uint8_t)dst, w};
            return;
        }
        slowDst[dst] += slowSrc[src] * w;
    };
    auto pScale = [](int dst, float w) {
        return dst >= MD_OSC1_FREQ && dst <= MD_OSC_FREQ ? 0.5f * w : w;
    };
    /* the LFOs: scaled down (0.5x) so LFO depth is less sensitive across patches */
    for (int k = 0; k < 4; k++) {
        const int16_t *Q = P + L_LFO1 + k * LFO_N;
        float amt = clampf((float)Q[LFO_AMT] + old[MD_LFO1_AMT + k] + old[MD_LFO_AMT], 0.0f, 127.0f);
        const bool pitch = Q[LFO_DEST] >= MD_OSC1_FREQ && Q[LFO_DEST] <= MD_OSC_FREQ;
        add(MS_LFO1 + k, Q[LFO_DEST], amt * (pitch ? 0.0625f : 0.5f));
    }
    /* ENV 3 */
    {
        float amt = velAmt((float)(P[L_E3_AMT] - 127) + old[MD_ENV3_AMT] + old[MD_ENV_AMT], P[L_E3_VEL], vel);
        add(MS_ENV3, P[L_E3_DEST], pScale(P[L_E3_DEST], amt));
    }
    /* the eight slots */
    for (int k = 0; k < 8; k++) {
        const int16_t *Q = P + L_MOD1 + k * MOD_N;
        if (Q[MOD_SRC] == MS_OFF || Q[MOD_DST] == MD_OFF)
            continue;
        float amt = clampf((float)(Q[MOD_AMT] - 127) + old[MD_MOD1_AMT + k], -127.0f, 127.0f);
        add(Q[MOD_SRC], Q[MOD_DST], pScale(Q[MOD_DST], amt));
    }
    /* the dedicated routes */
    add(MS_MODWHEEL, P[L_MW_DST], pScale(P[L_MW_DST], (float)(P[L_MW_AMT] - 127)));
    add(MS_PRESSURE, P[L_AT_DST], pScale(P[L_AT_DST], (float)(P[L_AT_AMT] - 127)));
    add(MS_BREATH, P[L_BR_DST], pScale(P[L_BR_DST], (float)(P[L_BR_AMT] - 127)));
    add(MS_VELOCITY, P[L_VEL_DST], pScale(P[L_VEL_DST], (float)(P[L_VEL_AMT] - 127)));
    add(MS_FOOT, P[L_FT_DST], pScale(P[L_FT_DST], (float)(P[L_FT_AMT] - 127)));
    /* the gated sequencer's tracks */
    if (P[L_SEQ_ON] && P[L_SEQ_TYPE] == ST_GATED)
        for (int t = 0; t < 4; t++) {
            int dd = P[L_SEQ_D1 + t];
            if (dd == MD_OFF || dd >= NMODDST)
                continue;
            slowDst[dd] += pScale(dd, gVal[t]);
        }
    slowDst[MD_OFF] = 0.0f;
    return nFast;
}

void Engine::modulate(Voice &v, Layer &ly, float *src)
{
    FastRoute fast[16];
    float slowDst[NMODDST];
    int nFast = buildRoutes(ly.P, ly.gVal, v.dst, v.vel, src, slowDst, fast);
    for (int i = 0; i < NMODDST; i++)
        v.dst[i] = slowDst[i];
    for (int i = 0; i < nFast; i++)
        v.dst[fast[i].dst] += src[fast[i].src] * fast[i].w;
    v.dst[MD_OFF] = 0.0f;
}

void Engine::envChunk(Env &e, int ei, const Voice &v, const int16_t *P, float *tgt, double *k)
{
    static const int BASE[3] = {L_FDEL, L_ADEL, L_E3DEL};
    const int16_t *Q = P + BASE[ei];
    const bool analog = unison.model && v.uniCount >= 2 && !(P[L_O1_RESET] && P[L_O2_RESET]);
    const float calEnv = 1.0f + (v.calEnv - 1.0f) * (analog ? vintageDriftScale * unison.vintage : vintageDriftScale);
    // Aim attack ~9 % past full so the one-pole exponential reaches 1.0 on time.
    switch (e.st) {
    case ES_ATT: {
        constexpr float c = 2.5f;
        constexpr float over = 0.08942549f;
        float T = attSec((float)Q[1] + v.dst[MD_FENV_ATT + ei] + v.dst[MD_ENV_ATT]) * calEnv;
        *tgt = 1.0f + over;
        *k = 1.0 - std::exp(-c / ((double)T * sr));
        break;
    }
    case ES_DEC:
        *tgt = (float)Q[3] / 127.0f;
        *k = 1.0 - std::exp(-4.6 / ((double)attSec((float)Q[2] + v.dst[MD_FENV_DEC + ei] + v.dst[MD_ENV_DEC]) * calEnv * sr));
        break;
    case ES_REL:
        *tgt = 0.0f;
        *k = 1.0 - std::exp(-4.6 / ((double)relSec((float)Q[4] + v.dst[MD_FENV_REL + ei] + v.dst[MD_ENV_REL]) * calEnv * sr));
        break;
    default:
        *tgt = e.st == ES_DELAY ? (float)e.v : 0.0f;
        *k = e.st == ES_DELAY ? 0.0 : 1.0;
    }
}

void Engine::envStepSample(Env &e, int ei, const Voice &v, const int16_t *P, float &tgt, double &k)
{
    static const int BASE[3] = {L_FDEL, L_ADEL, L_E3DEL};
    const int16_t *Q = P + BASE[ei];
    if (e.st == ES_DELAY) {
        e.dly -= 1.0f / sr;
        if (e.dly <= 0.0f) {
            e.dly = 0.0f;
            e.st = ES_ATT;
            envChunk(e, ei, v, P, &tgt, &k);
        }
        return;
    }
    if (e.st == ES_IDLE)
        return;
    e.v = std::clamp(e.v + (tgt - e.v) * k, 0.0, 1.0);
    if (e.st == ES_REL && e.v < 1.5e-5f)
        e.v = std::max(0.0, e.v - 1.5e-5f * k);
    if (e.st == ES_ATT && e.v >= 0.9999f) {
        e.st = ES_DEC;
        envChunk(e, ei, v, P, &tgt, &k);
    }
    float sus = (float)Q[3] / 127.0f;
    if (ei == 2 && P[L_E3_REPEAT] && e.st == ES_DEC && std::fabs(e.v - sus) < 0.004f) {
        e.dly = delaySec((float)Q[0]);
        e.st = e.dly > 0.0f ? ES_DELAY : ES_ATT;
        envChunk(e, ei, v, P, &tgt, &k);
    }
}

/* --------------------------------------------------------------- the voice --- */
void Engine::voiceChunk(Voice &v, float *Lo, float *Ro)
{
    Layer &ly = L_[v.layer];
    const int16_t *P = ly.P;
    const float dt = (float)CH / sr, isr = 1.0f / sr;
    /* keeps the Noise source level per hertz the same at any sample rate */
    const float noiseModScale = std::sqrt(sr / 44100.0f);
    /* slow and chunk-start modulation sources */
    float src[NMODSRC];
    src[MS_OFF] = 0.0f;
    for (int t = 0; t < 4; t++)   /* estimate: a track as a source is its value / 125 */
        src[MS_SEQ1 + t] = (P[L_SEQ_ON] && P[L_SEQ_TYPE] == ST_GATED) ? ly.gVal[t] / 125.0f : 0.0f;
    float lfoInc[4];
    int lfoShp[4];
    for (int k = 0; k < 4; k++) {
        const int16_t *Q = P + L_LFO1 + k * LFO_N;
        lfoInc[k] = lfoHz(ly, k, v.dst[MD_LFO1_FREQ + k] + v.dst[MD_LFO_FREQ]) * isr;
        lfoShp[k] = Q[LFO_SHAPE];
        src[MS_LFO1 + k] = lfoShape(lfoShp[k], v.lph[k], v.lsh[k]);
    }
    /* estimate: an envelope gives its level, without its ENV AMOUNT */
    src[MS_ENV_LPF] = (float)v.e[0].v;
    src[MS_ENV_VCA] = (float)v.e[1].v;
    src[MS_ENV3] = (float)v.e[2].v;
    src[MS_PITCHBEND] = ctl[0];
    src[MS_MODWHEEL] = ctl[1];
    v.press = flushDn(v.press + (v.pressTo - v.press) * ctlK);
    src[MS_PRESSURE] = std::max(ctl[2], v.press);   /* estimate: the larger of the channel's and the key's pressure */
    src[MS_BREATH] = ctl[3];
    src[MS_FOOT] = ctl[4];
    src[MS_EXPRESSION] = ctl[5];
    src[MS_VELOCITY] = v.vel;
    src[MS_NOTE] = (float)v.note / 127.0f;     /* estimate: / 127 (the research reads / 128) */
    src[MS_NOISE] = v.noiseLp * noiseModScale;
    src[MS_DC] = 1.0f;
    src[MS_AUDIO] = v.lastOut;                 /* after its VCA (Rev2 guide p.72); estimate: with PROGRAM VOLUME */
    FastRoute fast[16];
    float slowDst[NMODDST];
    int nFast = buildRoutes(P, ly.gVal, v.dst, v.vel, src, slowDst, fast);
    bool lfoFast[4] = {};
    for (int fi = 0; fi < nFast; fi++) {
        if (fast[fi].src >= MS_LFO1 && fast[fi].src <= MS_LFO4)
            lfoFast[fast[fi].src - MS_LFO1] = true;
    }
    /* advance free LFOs that have no audio-rate route in one chunk step; active ones step per sample below */
    for (int k = 0; k < 4; k++) {
        if (lfoFast[k])
            continue;
        float ph = v.lph[k] + lfoInc[k] * (float)CH;
        if (ph >= 1.0f) {
            ph = ph < 2.0f ? ph - 1.0f : ph - fastFloorF(ph);
            v.lsh[k] = rndF(v.seed);
        }
        v.lph[k] = ph;
    }
    for (int i = 0; i < NMODDST; i++)
        v.dst[i] = slowDst[i];
    for (int fi = 0; fi < nFast; fi++)
        v.dst[fast[fi].dst] += src[fast[fi].src] * fast[fi].w;
    v.dst[MD_OFF] = 0.0f;
    const float *d = v.dst;

    // OSC SLOP: static per-note voice-card dispersion plus slow thermal wander ('08 SLOP 0..5 spans up to 10 cents).
    float slopRawBase = (float)P[L_SLOP];
    float slopRate = clampf(slopRawBase + d[MD_SLOP], 0.0f, 127.0f);
    float slopInitCents = prog.fromP08 ? minf(slopRate, 14.0f) : slopRate * (14.0f / 127.0f);
    if (slopInitCents > 0.0f) {
        if (--v.drn <= 0) {
            v.dt1 = rndF(v.seed) * 0.50f * slopInitCents;
            v.dt2 = rndF(v.seed) * 0.50f * slopInitCents;
            v.drn = (int)((0.40f + 0.85f * (float)(rndU(v.seed) & 1023u) / 1023.0f) / dt);
        }
        float kd = 1.0f - std::exp(-dt / 0.65f);
        v.dr1 += (v.dt1 - v.dr1) * kd;
        v.dr2 += (v.dt2 - v.dr2) * kd;
    } else {
        v.dr1 = v.dr2 = 0.0f;
    }
    /* glide */
    if (v.gr1 > 0.0f) {
        float st = v.gr1 * dt;
        v.p1 = v.p1 < v.t1 ? minf(v.p1 + st, v.t1) : maxf(v.p1 - st, v.t1);
    } else
        v.p1 = v.t1;
    if (v.gr2 > 0.0f) {
        float st = v.gr2 * dt;
        v.p2 = v.p2 < v.t2 ? minf(v.p2 + st, v.t2) : maxf(v.p2 - st, v.t2);
    } else
        v.p2 = v.t2;
    float bendS = ctl[0] * (float)(bendRangeOverride > 0 ? bendRangeOverride : P[L_PB_RANGE]);
    /* estimate: FREQ 24 plays the key's pitch; with KEY off the key counts as note 24, so FREQ 60 plays 261.6 Hz */
    float k1 = P[L_O1_KEY] ? v.p1 + tuneOffsetSemis(v.p1) : 24.0f + masterTuneCents * 0.01f;
    float k2 = P[L_O2_KEY] ? v.p2 + tuneOffsetSemis(v.p2) : 24.0f + masterTuneCents * 0.01f;

    float et[3];
    double ek[3];
    for (int i = 0; i < 3; i++)
        envChunk(v.e[i], i, v, P, &et[i], &ek[i]);
    /* the filter: ZDF cutoff in its units (0..164 over ten octaves from 20 Hz) */
    const float cut20 = 23.758f + 15.4868f;
    /* analog DAC/RC knob smoothing over ~2.5 ms: keeps sweeps instantaneous without stepping/crackle */
    {
        float ka = v.smOk ? 1.0f - std::exp(-dt / 0.0025f) : 1.0f;
        v.kCut += (((float)P[L_CUTOFF] - cut20) * (164.0f / 120.0f) - v.kCut) * ka;
        v.kRes += ((float)P[L_RESO] - v.kRes) * ka;
    }
    bool pole4 = P[L_POLE4] != 0;
    const bool analog = unison.model && v.uniCount >= 2 && !(P[L_O1_RESET] && P[L_O2_RESET]);
    const float dispersion = analog ? vintageDriftScale * unison.vintage : vintageDriftScale;
    const float uniGain = v.uniCount > 1 ? 1.0f / std::sqrt((float)v.uniCount) : 1.0f;
    const float calGainScaled = 1.0f + (v.calGain - 1.0f) * dispersion;
    const float calResScaled = 1.0f + (v.calRes - 1.0f) * dispersion;
    float pgmConst = (float)P[L_PGM_VOL] / 100.0f * VOICE_GAIN * calGainScaled * uniGain;
    const float pos = analog ? unison.detune(v.uniIdx, v.uniCount) : uniNorm(v.uniIdx, v.uniCount);
    const float uniDet = pos * (float)P[L_UNI_DETUNE] * 2.5f;
    const float panSlot = analog ? openam_unison::pan(v.uniIdx, v.uniCount) : v.panSlot;
    const float uniPanOff = v.uniCount > 1 ? (analog ? panSlot : uniPan(v.uniIdx, v.uniCount)) * ((float)P[L_UNI_WIDTH] * 0.01f) : 0.0f;
    bool sync = P[L_SYNC] != 0;
    float keyTrack = ((float)P[L_KEYAMT] / 64.0f) * v.p1 / 12.0f + v.calCut * dispersion;

    auto shapeOf = [this](int sh, float &modW) {
        if (!prog.fromP08)
            return sh;
        if (sh != SH_PULSE)
            modW = 0.0f;
        /* estimate: a modulated width is off below 0.5 and from 98.5 */
        return sh == SH_PULSE && (modW < 0.5f || modW >= 98.5f) ? (int)SH_OFF : sh;
    };
    const float noiseSrScale = std::sqrt(sr / 44100.0f) * (prog.fromP08 ? 2.0f : 1.0f);
    float cacheN1 = -1e9f, cacheN2 = -1e9f, cacheRes = -1e9f;
    float cacheInc1 = 0.0f, cacheInc2 = 0.0f, cacheResOut = 0.0f;
    auto evalTargets = [&](const float *dm, float *outTgt, Wave &ow1, Wave &ow2, float *outN1 = nullptr) {
        float srRaw = clampf(slopRawBase + dm[MD_SLOP], 0.0f, 127.0f);
        float srCents = prog.fromP08 ? minf(srRaw, 14.0f) : srRaw * (14.0f / 127.0f);
        float sl1 = srCents > 0.0f ? (v.dr1 + 0.62f * v.ds1 * srCents) * vintageDriftScale : 0.0f;
        float sl2 = srCents > 0.0f ? (v.dr2 + 0.62f * v.ds2 * srCents) * vintageDriftScale : 0.0f;
        float n1Val = k1 + (float)(P[L_O1_FREQ] - 24) + (P[L_O1_FINE] - 50) * 0.01f + (sl1 + uniDet) * 0.01f
                      + bendS + dm[MD_OSC1_FREQ] + dm[MD_OSC_FREQ];
        if (outN1 != nullptr)
            *outN1 = n1Val;
        float n2Val = k2 + (float)(P[L_O2_FREQ] - 24) + (P[L_O2_FINE] - 50) * 0.01f + (sl2 + uniDet) * 0.01f
                      + bendS + dm[MD_OSC2_FREQ] + dm[MD_OSC_FREQ];
        if (n1Val != cacheN1) {
            cacheN1 = n1Val;
            cacheInc1 = minf(440.0f * fexp2((clampf(n1Val, 0.0f, 120.0f) - 69.0f) * (1.0f / 12.0f)) * isr, 0.45f);
        }
        if (n2Val != cacheN2) {
            cacheN2 = n2Val;
            cacheInc2 = minf(440.0f * fexp2((clampf(n2Val, 0.0f, 120.0f) - 69.0f) * (1.0f / 12.0f)) * isr, 0.45f);
        }
        outTgt[SM_INC1] = cacheInc1;
        outTgt[SM_INC2] = cacheInc2;
        float mw1 = (float)P[L_O1_SHMOD] + 0.25f * (dm[MD_OSC1_SHAPE] + dm[MD_OSC_SHAPE]);
        float mw2 = (float)P[L_O2_SHMOD] + 0.25f * (dm[MD_OSC2_SHAPE] + dm[MD_OSC_SHAPE]);
        int sh1 = shapeOf(P[L_O1_SHAPE], mw1);
        int sh2 = shapeOf(P[L_O2_SHAPE], mw2);
        ow1.set(sh1, mw1 * (1.0f / 99.0f));
        ow2.set(sh2, mw2 * (1.0f / 99.0f));
        float famt = velAmt((float)(P[L_FENV_AMT] - 127) + dm[MD_FENV_AMT] + dm[MD_ENV_AMT], P[L_FVEL], v.vel);
        float cutU = v.kCut + (dm[MD_CUTOFF] + 127.0f * ctl[6]) * (164.0f / 120.0f);
        float resNorm = clampf(v.kRes + dm[MD_RESO], 0.0f, 127.0f) * (1.0f / 127.0f);
        float mix = clampf((float)P[L_OSC_MIX] + dm[MD_OSC_MIX], 0.0f, 127.0f) * (1.0f / 127.0f);
        float pan;
        if (P[L_PAN_MODE] == 0)
            pan = panSlot * clampf((float)P[L_PAN_SPREAD] + dm[MD_PAN], 0.0f, 127.0f) * (1.0f / 127.0f);
        else
            pan = panSlot * (float)P[L_PAN_SPREAD] * (1.0f / 127.0f) + dm[MD_PAN] * (1.0f / 127.0f);
        pan += uniPanOff + panSlot * stereoVoiceSpread;
        outTgt[SM_G1] = 0.5f * (1.0f - mix);
        outTgt[SM_G2] = 0.5f * mix;
        outTgt[SM_GS] = 0.168f * clampf((float)P[L_SUB] + dm[MD_SUB], 0.0f, 127.0f) * (1.0f / 127.0f);
        outTgt[SM_GN] = 0.6f * clampf((float)P[L_NOISE] + dm[MD_NOISE], 0.0f, 127.0f) * (1.0f / 127.0f) * noiseSrScale;
        outTgt[SM_CUT] = cutU * (10.0f / 164.0f) + keyTrack;
        outTgt[SM_ENV] = famt * (0.96f / 12.0f);
        if (resNorm != cacheRes) {
            cacheRes = resNorm;
            cacheResOut = pole4 ? clampf(reso4(resNorm) * calResScaled, 0.0f, 1.22f)
                                : reso2(clampf(resNorm * calResScaled, 0.0f, 1.0f));
        }
        outTgt[SM_RES] = cacheResOut;
        outTgt[SM_AM] = clampf((float)P[L_AUDIOMOD] + dm[MD_AUDIOMOD], 0.0f, 127.0f) / 127.0f;
        outTgt[SM_AMT] =
            clampf((float)P[L_AENV_AMT] + dm[MD_AENV_AMT] + dm[MD_ENV_AMT] + (float)P[L_AVEL] * v.vel, 0.0f, 127.0f) / 127.0f;
        outTgt[SM_BASE] = clampf((float)P[L_VCA_LEVEL] / 127.0f + dm[MD_VCA] / 127.0f, 0.0f, 1.0f);
        outTgt[SM_PGM] = pgmConst;
        outTgt[SM_PAN] = clampf(pan, -1.0f, 1.0f);
    };

    Wave w1, w2;
    float tgt[NSM], cur[NSM], slowCur[NSM], stp[NSM] = {};
    evalTargets(slowDst, tgt, w1, w2, &v.n1);
    const float ramp = v.transition.advance(analog ? v.uniCount : 0, dt, !v.smOk);
    if (ramp < 1.0f) {
        for (int i : {SM_PAN, SM_PGM})
            tgt[i] = v.sm[i] + ramp * (tgt[i] - v.sm[i]);
    }
    if (!v.smOk) {
        for (int i = 0; i < NSM; i++)
            v.sm[i] = tgt[i];
        v.smOk = true;
    }
    const float inv = 1.0f / (float)CH;
    for (int i = 0; i < NSM; i++) {
        cur[i] = slowCur[i] = v.sm[i];
        stp[i] = (tgt[i] - v.sm[i]) * inv;
        v.sm[i] = tgt[i];
    }
    uint32_t fastSmMask = 0;
    bool fastW1 = false, fastW2 = false, fastPitch1 = false;
    for (int fi = 0; fi < nFast; fi++) {
        switch (fast[fi].dst) {
        case MD_OSC1_FREQ: fastSmMask |= 1u << SM_INC1; fastPitch1 = true; break;
        case MD_OSC2_FREQ: fastSmMask |= 1u << SM_INC2; break;
        case MD_OSC_FREQ:
        case MD_SLOP:
            fastSmMask |= (1u << SM_INC1) | (1u << SM_INC2);
            fastPitch1 = true;
            break;
        case MD_OSC1_SHAPE: fastW1 = true; break;
        case MD_OSC2_SHAPE: fastW2 = true; break;
        case MD_OSC_SHAPE: fastW1 = fastW2 = true; break;
        case MD_OSC_MIX: fastSmMask |= (1u << SM_G1) | (1u << SM_G2); break;
        case MD_SUB: fastSmMask |= 1u << SM_GS; break;
        case MD_NOISE: fastSmMask |= 1u << SM_GN; break;
        case MD_CUTOFF: fastSmMask |= 1u << SM_CUT; break;
        case MD_FENV_AMT: fastSmMask |= 1u << SM_ENV; break;
        case MD_AENV_AMT: fastSmMask |= 1u << SM_AMT; break;
        case MD_ENV_AMT: fastSmMask |= (1u << SM_ENV) | (1u << SM_AMT); break;
        case MD_RESO: fastSmMask |= 1u << SM_RES; break;
        case MD_AUDIOMOD: fastSmMask |= 1u << SM_AM; break;
        case MD_VCA: fastSmMask |= 1u << SM_BASE; break;
        case MD_PAN: fastSmMask |= 1u << SM_PAN; break;
        default: break;
        }
    }
    const bool mayFocus = analog && !sync && !P[L_O1_RESET] && !P[L_O2_RESET] && tgt[SM_AM] == 0.0f
                          && !(fastSmMask & ((1u << SM_INC1) | (1u << SM_INC2) | (1u << SM_AM)));
    const bool filterBody = (mayFocus && unison.body > 0.0f) || std::fabs(v.body.gain) > 1e-5f;
    if (filterBody) {
        const float a1 = w1.shape == SH_OFF ? 0.0f : tgt[SM_G1];
        const float a2 = w2.shape == SH_OFF ? 0.0f : tgt[SM_G2];
        const float amount = mayFocus ? unison.body : 0.0f;
        const auto focus = openam_unison::Focus::forPair(cacheN1, cacheN2, a1, a2, amount);
        const bool sub = tgt[SM_GS] > 1e-4f;
        const bool anchorSub = sub && (a1 + a2 < 1e-5f || focus.amount == 0.0f || focus.useSecond);
        const float root = anchorSub ? 0.5f * tgt[SM_INC1] : (focus.useSecond ? tgt[SM_INC2] : tgt[SM_INC1]);
        v.body.tune(root, sub && !anchorSub ? 2 : 0, v.uniIdx, v.uniCount, anchorSub ? amount : focus.amount,
                    v.body.step == 0.0f ? 1.0f : 125.0f * isr);
    }
    const float maxGn = 0.6f * noiseSrScale;
    const float minRes = pole4 ? 0.0f : reso2(0.0f);
    const float maxRes = pole4 ? 1.22f : reso2(1.0f);
    const float steal = 1.0f / (0.0045f * sr);
    /* the filter's rate: HIGH 4x, ECO 2x, or qualityOverride 0=1x / 1=2x / 2=4x */
    int os = qualityOverride == 0 ? 1 : (qualityOverride == 1 ? 2 : (qualityOverride == 2 ? 4 : (quality ? 4 : 2)));
    if (sr > 80000.0f && os > 1)
        os /= 2;
    if (sr > 160000.0f)
        os = 1;
    const float fos = sr * (float)os, piInvFos = PI / fos, wmax = 0.42f * fos;
    const float octTop = (164.0f - cut20) / 12.0f, hzTop = minf(20.0f * fexp2(octTop), wmax);

    /* unified ZDF PA397 OTA filter: 4-pole ladder or 2-pole tapped from stages 1..2 with bandpass feedback */
    auto fOta = [&v, pole4](float xIn, float g, float k) {
        float xi = satOta(xIn);
        float g1 = 1.0f / (1.0f + g), G = g * g1;
        if (!pole4) {
            float b = k;
            float q0 = g1 * v.f[0], q1 = g1 * v.f[1];
            float u0 = (xi + b * (g1 * q0 - q1)) / maxf(1.0f - b * G * g1, 1e-4f);
            float d0 = g1 * (u0 - v.f[0]), y0p = G * u0 + q0;
            float d1 = g1 * (y0p - v.f[1]);
            float g0 = g * otaGain(d0), g1s = g * otaGain(d1);
            float G0 = g0 / (1.0f + g0), G1 = g1s / (1.0f + g1s);
            q0 = (1.0f - G0) * v.f[0];
            q1 = (1.0f - G1) * v.f[1];
            float u = (xi + b * ((1.0f - G1) * q0 - q1)) / maxf(1.0f - b * G0 * (1.0f - G1), 1e-4f);
            float v0 = G0 * (u - v.f[0]), y0 = v0 + v.f[0];
            v.f[0] = y0 + v0;
            float v1 = G1 * (y0 - v.f[1]), y1 = v1 + v.f[1];
            v.f[1] = y1 + v1;
            return y1;
        }
        const float wRes = k > 0.65f ? minf((k - 0.65f) * (1.0f / 0.55f), 1.0f) : 0.0f;
        const float fbComp = 4.5f - 3.15f * wRes;
        const float poleRail = 2.8f + 0.8f * wRes;
        float S = g1 * (G * (G * (G * v.f[0] + v.f[1]) + v.f[2]) + v.f[3]);
        float G2 = G * G, G4 = G2 * G2;
        float y3Lin = (G4 * xi + S) / (1.0f + 4.0f * k * G4);
        float kEff = k / (1.0f + fbComp * y3Lin * y3Lin);
        float u0 = (xi - 4.0f * kEff * S) / (1.0f + 4.0f * kEff * G4);
        float d0 = g1 * (u0 - v.f[0]), y0p = G * u0 + g1 * v.f[0];
        float d1 = g1 * (y0p - v.f[1]), y1p = G * y0p + g1 * v.f[1];
        float d2 = g1 * (y1p - v.f[2]), y2p = G * y1p + g1 * v.f[2];
        float d3 = g1 * (y2p - v.f[3]);
        float g0 = g * otaGain(d0, poleRail), g1s = g * otaGain(d1, poleRail);
        float g2s = g * otaGain(d2, poleRail), g3 = g * otaGain(d3, poleRail);
        float G0 = g0 / (1.0f + g0), G1 = g1s / (1.0f + g1s);
        float G2s = g2s / (1.0f + g2s), G3 = g3 / (1.0f + g3);
        float q0 = (1.0f - G0) * v.f[0], q1 = (1.0f - G1) * v.f[1];
        float q2 = (1.0f - G2s) * v.f[2], q3 = (1.0f - G3) * v.f[3];
        float Q = G3 * (G2s * (G1 * q0 + q1) + q2) + q3;
        float u = (xi - 4.0f * kEff * Q) / (1.0f + 4.0f * kEff * G0 * G1 * G2s * G3);
        float v0 = G0 * (u - v.f[0]), y0 = v0 + v.f[0];
        v.f[0] = y0 + v0;
        float v1 = G1 * (y0 - v.f[1]), y1 = v1 + v.f[1];
        v.f[1] = y1 + v1;
        float v2 = G2s * (y1 - v.f[2]), y2 = v2 + v.f[2];
        v.f[2] = y2 + v2;
        float v3 = G3 * (y2 - v.f[3]), y3 = v3 + v.f[3];
        v.f[3] = y3 + v3;
        if (wRes <= 0.0f)
            return y3;
        // High-Q output buffer OTA asymmetry and soft saturation (~-29 dBc H2, ~-31 dBc H3 at full resonance)
        // applied outside the 4-pole phase loop so self-oscillation pitch stays exact across octaves.
        const float y3Sq = y3 * y3;
        const float yOdd = 0.73f * softT(y3 * (1.0f / 0.73f)) - y3;
        const float yEven = 0.155f * y3Sq / (1.0f + 0.6f * y3Sq);
        return y3 + wRes * (yOdd + yEven);
    };

    float cachedPan = 99.0f, gl = 1.0f, gr = 1.0f;
    float cachedOct = -1e9f, cachedHz0 = 20.0f, cachedGBase = 0.0f;
    float sd[NMODDST];
    bool handedOff = false;
    if (nFast > 0)
        std::memcpy(sd, slowDst, sizeof sd);
    for (int s = 0; s < CH; s++) {
        /* Gaussian-shaped noise smoothed mildly above 14 kHz so it serves both signal and MS_NOISE cleanly */
        float nSample = gaussNoise(v.seed);
        v.noiseLp += (nSample - v.noiseLp) * noiseLpK;

        if (nFast == 0) {
            for (int i = 0; i < NSM; i++)
                cur[i] += stp[i];
        } else {
            for (int i = 0; i < NSM; i++) {
                slowCur[i] += stp[i];
                cur[i] = slowCur[i];
            }
            for (int lfk = 0; lfk < 4; lfk++) {
                if (!lfoFast[lfk])
                    continue;
                v.lph[lfk] += lfoInc[lfk];
                if (v.lph[lfk] >= 1.0f) {
                    v.lph[lfk] = v.lph[lfk] < 2.0f ? v.lph[lfk] - 1.0f : v.lph[lfk] - fastFloorF(v.lph[lfk]);
                    v.lsh[lfk] = rndF(v.seed);
                }
                src[MS_LFO1 + lfk] = lfoShape(lfoShp[lfk], v.lph[lfk], v.lsh[lfk]);
            }
            src[MS_NOISE] = v.noiseLp * noiseModScale;
            src[MS_AUDIO] = v.lastOut;
            for (int fi = 0; fi < nFast; fi++)
                sd[fast[fi].dst] += src[fast[fi].src] * fast[fi].w;
            sd[MD_OFF] = 0.0f;
            if (fastSmMask != 0 || fastW1 || fastW2) {
                float fastTgt[NSM];
                Wave fw1, fw2;
                evalTargets(sd, fastTgt, fw1, fw2, fastPitch1 ? &v.n1 : nullptr);
                if (fastW1)
                    w1 = fw1;
                if (fastW2)
                    w2 = fw2;
                if (fastSmMask & (1u << SM_INC1))
                    cur[SM_INC1] = tgt[SM_INC1] > 0.0f ? minf(slowCur[SM_INC1] * (fastTgt[SM_INC1] / tgt[SM_INC1]), 0.45f)
                                                       : fastTgt[SM_INC1];
                if (fastSmMask & (1u << SM_INC2))
                    cur[SM_INC2] = tgt[SM_INC2] > 0.0f ? minf(slowCur[SM_INC2] * (fastTgt[SM_INC2] / tgt[SM_INC2]), 0.45f)
                                                       : fastTgt[SM_INC2];
                if (fastSmMask & (1u << SM_G1))
                    cur[SM_G1] = clampf(slowCur[SM_G1] + (fastTgt[SM_G1] - tgt[SM_G1]), 0.0f, 0.5f);
                if (fastSmMask & (1u << SM_G2))
                    cur[SM_G2] = clampf(slowCur[SM_G2] + (fastTgt[SM_G2] - tgt[SM_G2]), 0.0f, 0.5f);
                if (fastSmMask & (1u << SM_GS))
                    cur[SM_GS] = clampf(slowCur[SM_GS] + (fastTgt[SM_GS] - tgt[SM_GS]), 0.0f, 0.168f);
                if (fastSmMask & (1u << SM_GN))
                    cur[SM_GN] = clampf(slowCur[SM_GN] + (fastTgt[SM_GN] - tgt[SM_GN]), 0.0f, maxGn);
                if (fastSmMask & (1u << SM_CUT))
                    cur[SM_CUT] = slowCur[SM_CUT] + (fastTgt[SM_CUT] - tgt[SM_CUT]);
                if (fastSmMask & (1u << SM_ENV))
                    cur[SM_ENV] = slowCur[SM_ENV] + (fastTgt[SM_ENV] - tgt[SM_ENV]);
                if (fastSmMask & (1u << SM_RES))
                    cur[SM_RES] = clampf(slowCur[SM_RES] + (fastTgt[SM_RES] - tgt[SM_RES]), minRes, maxRes);
                if (fastSmMask & (1u << SM_AM))
                    cur[SM_AM] = clampf(slowCur[SM_AM] + (fastTgt[SM_AM] - tgt[SM_AM]), 0.0f, 1.0f);
                if (fastSmMask & (1u << SM_AMT))
                    cur[SM_AMT] = clampf(slowCur[SM_AMT] + (fastTgt[SM_AMT] - tgt[SM_AMT]), 0.0f, 1.0f);
                if (fastSmMask & (1u << SM_BASE))
                    cur[SM_BASE] = clampf(slowCur[SM_BASE] + (fastTgt[SM_BASE] - tgt[SM_BASE]), 0.0f, 1.0f);
                if (fastSmMask & (1u << SM_PAN))
                    cur[SM_PAN] = clampf(slowCur[SM_PAN] + (fastTgt[SM_PAN] - tgt[SM_PAN]), -1.0f, 1.0f);
            }
            for (int fi = 0; fi < nFast; fi++)
                sd[fast[fi].dst] = slowDst[fast[fi].dst];
        }

        for (int i = 0; i < 3; i++)
            envStepSample(v.e[i], i, v, P, et[i], ek[i]);
        float ae = (float)v.e[1].v;
        if (v.fade < 1.0f) {                     /* taken: out on a smooth curve, then the note it was taken for */
            v.fade -= steal;
            if (v.fade <= 0.0f) {
                v.fade = 1.0f;
                for (auto &e : v.e) {
                    e.v = 0.0f;
                    e.st = ES_IDLE;
                }
                ae = 0.0f;
                if (v.pend) {
                    v.pend = false;
                    int nextLayer = v.player >= 0 ? v.player : v.layer;
                    v.player = -1;
                    startVoice(v, nextLayer, v.pkey, v.pnote, v.pvel, true, v.pUniIdx, v.pUniCount, v.pendGroupId);
                    handedOff = true;
                } else {
                    v.layer = -1;
                    v.key = -1;
                    v.groupId = 0;
                    v.uniIdx = 0;
                    v.uniCount = 1;
                }
                break;
            }
            float f = v.fade;
            ae *= f * f * (3.0f - 2.0f * f);
        }

        int wr1 = 0, wr2 = 0;
        float wd1 = 0.0f, wd2 = 0.0f;
        float o2 = v.o2.tick(tab, w2, cur[SM_INC2], -1.0f, wr2, wd2);
        float o1 = v.o1.tick(tab, w1, cur[SM_INC1], sync && wr2 ? wd2 : -1.0f, wr1, wd1);
        /* the sub: a square an octave under oscillator 1, its edges band-limited as the oscillators' */
        if (wr1) {
            v.flip = -v.flip;
            v.subR.add(tab, 2.0f * v.flip, minf(wd1, 0.999f), 0);
        }
        float sub = v.subR.out(v.flip);
        float rawOsc = cur[SM_G1] * o1 + cur[SM_G2] * o2 + cur[SM_GS] * sub;
        float x = rawOsc + (cur[SM_GN] + 2e-5f) * v.noiseLp;

        /* the low-pass, 2x/4x oversampled with exponential AUDIO MOD interpolated per substep */
        float oct = cur[SM_CUT] + cur[SM_ENV] * (float)v.e[0].v;
        if (oct != cachedOct) {
            cachedOct = oct;
            cachedHz0 = minf(20.0f * fexp2(clampf(oct, -1.5f, octTop)), hzTop);
            cachedGBase = tanW(minf(cachedHz0 * piInvFos, 1.35f));
        }
        float hz0 = cachedHz0;
        float am = cur[SM_AM];
        bool hasAm = am > 1e-6f;
        float res = cur[SM_RES];
        float gBase = cachedGBase;
        auto stepSub = [&](float xs, float sVal) {
            float gs = gBase;
            if (hasAm) {
                float fm = fexp2(am * (w1.shape != SH_OFF ? 0.5f * (sVal + 1.0f) : 1.0f));
                gs = tanW(minf(minf(hz0 * fm, hzTop) * piInvFos, 1.35f));
            }
            return fOta(xs * 1.35f, gs, res) * (1.0f / 1.35f);
        };
        float prev1 = v.prevO1;
        v.prevO1 = o1;
        float y;
        if (os == 4) {
            float a, b, a0, a1, b0, b1;
            v.os1.up(x, a, b);
            v.os2.up(a, a0, a1);
            v.os2.up(b, b0, b1);
            a0 = stepSub(a0, prev1 + 0.25f * (o1 - prev1));
            a1 = stepSub(a1, prev1 + 0.50f * (o1 - prev1));
            b0 = stepSub(b0, prev1 + 0.75f * (o1 - prev1));
            b1 = stepSub(b1, o1);
            float da = v.os2.down(a0, a1);
            float db = v.os2.down(b0, b1);
            y = v.os1.down(da, db);
        } else if (os == 2) {
            float a, b;
            v.os1.up(x, a, b);
            float fa = stepSub(a, 0.5f * (prev1 + o1));
            float fb = stepSub(b, o1);
            y = v.os1.down(fa, fb);
        } else {
            y = stepSub(x, o1);
        }
        y *= pole4 ? (1.0f + 0.45f * res) : (1.0f / (1.0f + 0.16f * maxf(res - 0.5858f, 0.0f)));
        /* PA397 on-chip DCO-to-VCA oscillator bleed (~-90 dB, preserving 24 dB/oct filter stopband) */
        y += 3e-5f * rawOsc;

        float yLow = 0.0f;
        const bool splitLow = filterBody && v.uniCount == 2 && std::fabs(uniPanOff) > 1e-6f;
        if (splitLow)
            y = v.body.processSplit(y, yLow);
        else if (filterBody)
            y = v.body.process(y);
        float amp = clampf(cur[SM_BASE] + cur[SM_AMT] * ae, 0.0f, 1.0f);
        if (cur[SM_BASE] > 0.0f && v.fade < 1.0f)
            amp *= v.fade;
        const float gainScale = amp * (cur[SM_PGM] * (1.0f / VOICE_GAIN));
        if (splitLow) {
            const float outHi = vcaSat(y * gainScale) * (VOICE_GAIN * 0.9f);
            const float outLo = vcaSat(yLow * gainScale) * (VOICE_GAIN * 0.9f);
            v.lastOut = outHi + outLo;
            const float p0 = cur[SM_PAN];
            if (std::fabs(p0 - cachedPan) > 1e-6f) {
                const float th = (p0 + 1.0f) * (PI * 0.25f);
                gl = std::cos(th) * 1.41421356f;
                gr = std::sin(th) * 1.41421356f;
                cachedPan = p0;
            }
            const float pLo = clampf(p0 - uniPanOff, -1.0f, 1.0f);
            const float thLo = (pLo + 1.0f) * (PI * 0.25f);
            Lo[s] += outHi * gl + outLo * (std::cos(thLo) * 1.41421356f);
            Ro[s] += outHi * gr + outLo * (std::sin(thLo) * 1.41421356f);
            continue;
        }
        float out = vcaSat(y * gainScale) * (VOICE_GAIN * 0.9f);
        v.lastOut = out;
        float p0 = cur[SM_PAN];
        if (std::fabs(p0 - cachedPan) > 1e-6f) {
            float th = (p0 + 1.0f) * (PI * 0.25f);
            gl = std::cos(th) * 1.41421356f;
            gr = std::sin(th) * 1.41421356f;
            cachedPan = p0;
        }
        Lo[s] += out * gl;
        Ro[s] += out * gr;
    }
    if (nFast > 0 && !handedOff)
        std::memcpy(v.dst, slowDst, sizeof v.dst);
    /* finished: its amp envelope at its end, its key let go; with VCA LEVEL above 0 it drones on (Rev2 guide p.66) */
    if (v.e[1].st == ES_REL && v.e[1].v <= 0.0f && !v.pend && P[L_VCA_LEVEL] == 0) {
        for (auto &e : v.e) {
            e.v = 0.0f;
            e.st = ES_IDLE;
        }
        if (!v.gate)
            v.layer = -1;
    }
    for (float &fs : v.f)
        fs = flushDn(fs);
    v.noiseLp = flushDn(v.noiseLp);
    v.os1.flush();
    v.os2.flush();
}

/* ------------------------------------------------------------------ render --- */
void Engine::chunk()
{
    const float dt = (float)CH / sr;
    /* estimate: the wheels, the pressure and the pedals glide (5 ms): no steps in the pitch, no crackle in a filter */
    {
        const float in[7] = {bendV, mwV, prV, brV, ftV, exV, brightV};
        ctlK = 1.0f - std::exp(-dt / 0.005f);
        for (int i = 0; i < 7; i++)
            ctl[i] = flushDn(ctl[i] + (in[i] - ctl[i]) * ctlK);
    }
    for (int l = 0; l < 2; l++) {
        Layer &ly = L_[l];
        std::memset(bufL[l], 0, sizeof bufL[l]);
        std::memset(bufR[l], 0, sizeof bufR[l]);
        if (!layerActive(l) && l == 1) {
            /* (layer B off: its effect's tail still out) */
        }
        clockChunk(l);
        /* estimate: the layer's free-running LFOs; a voice from silence without KEY SYNC takes their phase, then runs
         * on its own. Synced, the phase follows the clock's position */
        for (int k = 0; k < 4; k++) {
            const int16_t *Q = ly.P + L_LFO1 + k * LFO_N;
            if (Q[LFO_CLK]) {
                double ph = ly.pos / lfoCycle(ly, k);
                float nph = (float)(ph - std::floor(ph));
                if (nph < ly.lfoPh[k])
                    ly.lfoSh[k] = rndF(ly.lfoSeed);
                ly.lfoPh[k] = nph;
            } else {
                ly.lfoPh[k] += lfoHz(ly, k, 0.0f) * dt;
                if (ly.lfoPh[k] >= 1.0f) {
                    ly.lfoPh[k] -= std::floor(ly.lfoPh[k]);
                    ly.lfoSh[k] = rndF(ly.lfoSeed);
                }
            }
            ly.lfoShow[k] = lfoShape(Q[LFO_SHAPE], ly.lfoPh[k], ly.lfoSh[k]);
        }
        /* the gated sequencer's slew (estimate: a time constant of 2 ms x 2^(value / 12.5)) */
        for (int t = 0; t < 4; t++) {
            if (ly.gSlew[t] > 0.0f) {
                float T = 0.002f * std::exp2(ly.gSlew[t] * (10.0f / 125.0f));
                ly.gVal[t] += (ly.gTarget[t] - ly.gVal[t]) * (1.0f - std::exp(-dt / T));
            }
        }
    }
    /* the voices */
    renderedSamples += CH;
    int newest[2] = {-1, -1}, lowest[2] = {-1, -1};
    uint32_t na[2] = {0, 0};
    for (int i = 0; i < VOICE_POOL; i++) {
        Voice &v = V[i];
        if (v.layer < 0)
            continue;
        if (v.e[1].st == ES_IDLE && !v.pend && v.fade >= 1.0f) {
            if (!v.gate) {
                v.layer = -1;
                v.key = -1;
                v.groupId = 0;
                v.uniIdx = 0;
                v.uniCount = 1;
            }
            continue;
        }
        int l = v.layer;
        voiceChunk(v, bufL[l], bufR[l]);
        v.lastActive = renderedSamples;
        if (v.layer == l && v.age >= na[l]) {
            na[l] = v.age;
            newest[l] = i;
        }
        /* RING MOD tracks the lowest key held (the guide); estimate: that voice's OSC 1 pitch (maxter) */
        if (v.layer == l && v.gate && (lowest[l] < 0 || v.note < V[lowest[l]].note))
            lowest[l] = i;
    }
    /* the effects, each layer */
    for (int l = 0; l < 2; l++) {
        Layer &ly = L_[l];
        const int16_t *P = ly.P;
        if (newest[l] >= 0) {   /* estimate: the newest voice's modulation, held when none sounds */
            const float *d = V[newest[l]].dst;
            ly.fxDst[0] = d[MD_FX_MIX];
            ly.fxDst[1] = d[MD_FX_P1];
            ly.fxDst[2] = d[MD_FX_P2];
        }
        /* estimate: type 0 plays dry with the switch on, and P1 takes twice the modulation */
        ly.fx.set(P[L_FX_ON] != 0 && P[L_FX_TYPE] != FX_OFF, P[L_FX_TYPE], (float)P[L_FX_MIX] + ly.fxDst[0], (float)P[L_FX_P1] + ly.fxDst[1] * 2.0f,
                  (float)P[L_FX_P2] + ly.fxDst[2], P[L_FX_CLK] != 0, P[L_FX_SYNC], ly.bpmNow,
                  lowest[l] >= 0 ? hzOf(V[lowest[l]].n1) : 0.0f);
        /* the layer's DC let go (8 Hz: a hard-driven filter or the sub never pushes the sum off the middle) */
        for (int i = 0; i < CH; i++) {
            float xl = bufL[l][i], xr = bufR[l][i];
            ly.dcL = xl - ly.dcxL + dcR * ly.dcL;
            ly.dcR = xr - ly.dcxR + dcR * ly.dcR;
            ly.dcxL = xl;
            ly.dcxR = xr;
            ly.lpL += (ly.dcL - ly.lpL) * lpK;
            ly.lpR += (ly.dcR - ly.lpR) * lpK;
            bufL[l][i] = ly.lpL;
            bufR[l][i] = ly.lpR;
        }
        ly.dcL = flushDn(ly.dcL);
        ly.dcR = flushDn(ly.dcR);
        ly.lpL = flushDn(ly.lpL);
        ly.lpR = flushDn(ly.lpR);
        ly.fx.process(bufL[l], bufR[l], CH);
    }
    /* a soft limit from -2 dB to -0.2 dB after MASTER VOLUME, so no volume setting clips */
    auto safe = [](float x) {
        float a = std::fabs(x);
        if (a <= 0.8f)
            return x;
        float y = 0.8f + 0.18f * std::tanh((a - 0.8f) * (1.0f / 0.18f));
        return x < 0.0f ? -y : y;
    };
    for (int s = 0; s < CH; s++) {
        float g = volNow + (vol - volNow) * (float)(s + 1) / (float)CH;
        layerOutL[0][s] = safe(busSat(g * bufL[0][s]));
        layerOutR[0][s] = safe(busSat(g * bufR[0][s]));
        layerOutL[1][s] = safe(busSat(g * bufL[1][s]));
        layerOutR[1][s] = safe(busSat(g * bufR[1][s]));
        outL[s] = safe(busSat(g * (bufL[0][s] + bufL[1][s])));
        outR[s] = safe(busSat(g * (bufR[0][s] + bufR[1][s])));
    }
    volNow = vol;
}

void Engine::render(float *L, float *R, int n)
{
    renderMulti(L, R, nullptr, nullptr, nullptr, nullptr, n);
}

void Engine::renderMulti(float *L, float *R, float *lAL, float *lAR, float *lBL, float *lBR, int n)
{
    /* Keep the next MIDI event's position exact across partial 16-sample chunks. */
    if (hostSync && hostPlaying)
        hostPpq += n * hostBpm / (60.0 * sr);
    renderSampleCursor = 0;
    while (n > 0) {
        if (gpos >= CH) {
            chunk();
            gpos = 0;
        }
        int k = std::min(CH - gpos, n);
        std::memcpy(L, outL + gpos, sizeof(float) * (size_t)k);
        std::memcpy(R, outR + gpos, sizeof(float) * (size_t)k);
        if (lAL)
            std::memcpy(lAL, layerOutL[0] + gpos, sizeof(float) * (size_t)k);
        if (lAR)
            std::memcpy(lAR, layerOutR[0] + gpos, sizeof(float) * (size_t)k);
        if (lBL)
            std::memcpy(lBL, layerOutL[1] + gpos, sizeof(float) * (size_t)k);
        if (lBR)
            std::memcpy(lBR, layerOutR[1] + gpos, sizeof(float) * (size_t)k);
        gpos += k;
        renderSampleCursor += k;
        L += k;
        R += k;
        if (lAL) lAL += k;
        if (lAR) lAR += k;
        if (lBL) lBL += k;
        if (lBR) lBR += k;
        n -= k;
    }
}

int Engine::voicesSounding() const
{
    int n = 0;
    for (const auto &v : V)
        n += v.layer >= 0 && v.e[1].st != ES_IDLE;
    return n;
}
} // namespace rv
