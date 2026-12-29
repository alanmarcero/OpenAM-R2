/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
#include "Engine.h"
#include <algorithm>
#include <array>
#include <vector>
#if defined(_MSC_VER) && !defined(__clang__)
#include <intrin.h>
#endif

namespace rv
{
/* ------------------------------------------------------------------ tables --- */
const float *blepTables()
{
    /* Windowed sinc (cutoff 0.9 of Nyquist, beta 8) over 16 samples, integrated once (the band-limited step, with 1.0
     * pre-subtracted for taps >= BL_H) and its residual once more (the ramp's), 1024 points a sample, transposed into
     * contiguous 16-tap polyphase rows so each BLEP addition reads 2 adjacent 64-byte cache lines. */
    struct alignas(64) BlepPoly {
        float data[2][BL_OS + 1][BL_TAPS];
    };
    static BlepPoly poly;
    static const bool ready = [] {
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
        for (int ph = 0; ph <= OS; ph++) {
            for (int t = 0; t < BL_TAPS; t++) {
                const int idx = t * OS + ph;
                poly.data[0][ph][t] = (float)(B[idx] - (t >= H ? 1.0 : 0.0));
                poly.data[1][ph][t] = (float)(R[idx] - drift * std::min(1.0, (double)idx / (2 * H * OS)));
            }
        }
        return true;
    }();
    (void)ready;
    return &poly.data[0][0][0];
}

namespace
{
inline int ctz64(uint64_t m) noexcept
{
#if defined(__clang__) || defined(__GNUC__)
    return __builtin_ctzll(m);
#elif defined(_MSC_VER)
    unsigned long idx = 0;
    _BitScanForward64(&idx, m);
    return static_cast<int>(idx);
#else
    int n = 0;
    while ((m & 1ull) == 0ull) {
        m >>= 1;
        ++n;
    }
    return n;
#endif
}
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
template <size_t N>
std::array<float, N - 1> makeLogSlopes(const float (&x)[N], const float (&y)[N])
{
    std::array<float, N - 1> s{};
    for (size_t i = 0; i < N - 1; ++i)
        s[i] = std::log2(y[i + 1] / y[i]) / (x[i + 1] - x[i]);
    return s;
}
inline float logInterp(const float *x, const float *y, const float *slope, int n, float v)
{
    v = clampf(v, x[0], x[n - 1]);
    int i = 0;
    while (i < n - 2 && v > x[i + 1])
        i++;
    return y[i] * fexp2(slope[i] * (v - x[i]));
}
/* ATTACK: the time to full level (measured on a Rev2) */
/* estimate: DECAY uses these times to fall 40 dB; an '08 uses the same times */
static const float ATT_V[17] = {0, 7, 15, 23, 31, 39, 47, 55, 63, 71, 79, 87, 95, 103, 111, 119, 127};
static const float ATT_SEC[17] = {0.003f, 0.010f, 0.031f, 0.075f, 0.135f, 0.195f, 0.260f, 0.390f, 0.605f,
                                  0.735f, 0.950f, 1.260f, 1.830f, 3.060f, 6.080f, 14.22f, 24.66f};
static const auto ATT_SLOPE = makeLogSlopes(ATT_V, ATT_SEC);
inline float attSec(float v) { return logInterp(ATT_V, ATT_SEC, ATT_SLOPE.data(), 17, v); }
/* estimate: RELEASE, the time to -40 dB (ATTACK * 1.6 at 0 -> 4.8 ms, scaling smoothly through Dafonk's curve to 37 s) */
static const float AREL_V[6] = {0.0f, 23.0f, 40.0f, 64.0f, 96.0f, 127.0f};
static const float AREL_SEC[6] = {0.0048f, 0.095f, 0.249f, 0.758f, 2.469f, 37.0f};
static const auto AREL_SLOPE = makeLogSlopes(AREL_V, AREL_SEC);
inline float relSec(float v) { return logInterp(AREL_V, AREL_SEC, AREL_SLOPE.data(), 6, v); }
/* Gaussian-like white noise via 4-sample Irwin-Hall sum (unit-uniform RMS = 1/sqrt(3) preserved) */
inline float gaussNoise(uint32_t &s) { return 0.5f * (rndF(s) + rndF(s) + rndF(s) + rndF(s)); }
/* estimate: VELOCITY x velocity adds to an envelope amount, away from zero */
inline float velAmt(float amt, int velocity, float vel)
{
    return clampf(amt + (amt < 0.0f ? -1.0f : 1.0f) * (float)velocity * vel, -127.0f, 127.0f);
}
// 4-pole resonance (0..1) -> feedback k: PA397 4-pole Q curve up to 78 % (0.88 at 20 %, 1.42 at 40 %,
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
            // Post-autotune 8-voice PA397 voice-card component tolerances (voice 0 centered).
            V[i].calCut = rndF(calSeed) * 0.0135f;
            V[i].calRes = 1.0f + rndF(calSeed) * 0.022f;
            V[i].calEnv = 1.0f + rndF(calSeed) * 0.038f;
            V[i].calGain = 1.0f + rndF(calSeed) * 0.025f;
        }
    }
    const float dt = (float)CH * isr;
    ctlK = 1.0f - std::exp(-dt / 0.005f);
    slopKd = 1.0f - std::exp(-dt / 0.65f);
    cutSmoothKa = 1.0f - std::exp(-dt / 0.0025f);
}

void Engine::prepare(double sampleRate)
{
    renderedSamples = 0;
    sr = sampleRate > 1.0 ? (float)sampleRate : 44100.0f;
    isr = 1.0f / sr;
    sqrtSrRatio = std::sqrt(sr * (1.0f / 44100.0f));
    const float dt = (float)CH * isr;
    ctlK = 1.0f - std::exp(-dt / 0.005f);
    slopKd = 1.0f - std::exp(-dt / 0.65f);
    cutSmoothKa = 1.0f - std::exp(-dt / 0.0025f);
    std::memset(activeVoiceMask, 0, sizeof(activeVoiceMask));
    layerOutsValid = false;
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
    seqChordDirty = true;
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
    for (int w = 0; w < VOICE_WORDS; ++w) {
        uint64_t bits = activeVoiceMask[w];
        while (bits != 0ull) {
            const int b = ctz64(bits);
            bits &= bits - 1ull;
            const int i = (w << 6) + b;
            if (i >= n && V[i].layer >= 0 && V[i].e[1].st != ES_IDLE)
                voiceKill(V[i]);
        }
    }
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
            seqChordDirty = true;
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
            seqChordDirty = true;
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
            clearVoiceActive(i);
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
    for (int w = 0; w < VOICE_WORDS; ++w) {
        uint64_t bits = activeVoiceMask[w];
        while (bits != 0ull) {
            const int b = ctz64(bits);
            bits &= bits - 1ull;
            const int i = (w << 6) + b;
            Voice &v = V[i];
            if (v.pend && v.player == l && v.pkey == key) {
                v.pend = false;                  /* (the note it was taken for, let go before it began) */
                v.pendGroupId = 0;
                v.player = -1;
                if (v.layer < 0)
                    clearVoiceActive(i);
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
    markVoiceActive(static_cast<int>(&v - V.data()));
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
        if (P[L_POLE4]) {
            // An analog 4-pole ladder stays powered behind the closed VCA; seed its steady limit-cycle eigenvector
            // above the Hopf threshold so self-oscillating kicks, zaps, and leads speak within the 2.5 ms VCA attack.
            const bool analog = unison.model && uniCount >= 2 && !(P[L_O1_RESET] && P[L_O2_RESET]);
            const float disp = analog ? vintageDriftScale * unison.vintage : vintageDriftScale;
            const float calResScaled = 1.0f + (v.calRes - 1.0f) * disp;
            const float kBaseInit = clampf(reso4(clampf((float)P[L_RESO], 0.0f, 127.0f) * (1.0f / 127.0f)) * calResScaled, 0.0f, 1.22f);
            const float cut20Init = 23.758f + 15.4868f;
            const float octInit = ((float)P[L_CUTOFF] - cut20Init) * (10.0f / 120.0f)
                                + ((float)P[L_KEYAMT] * (1.0f / 64.0f)) * v.p1 * (1.0f / 12.0f) + v.calCut * disp;
            const float hzInit = minf(20.0f * fexp2(clampf(octInit, -1.5f, 10.4f)), 20000.0f);
            const float hfUInit = maxf(hzInit - 950.0f, 0.0f) * (1.0f / 2700.0f);
            const float hfInit = hfUInit * fastRcp(1.0f + hfUInit * (0.75f + 0.35f * hfUInit));
            const float wGbwInit = clampf((kBaseInit - 0.74f) * (1.0f / 0.20f), 0.0f, 1.0f)
                                 * clampf((1.20f - kBaseInit) * (1.0f / 0.14f), 0.0f, 1.0f);
            const float gbwTermInit = hfInit * wGbwInit;
            const float kInit = kBaseInit + 0.165f * gbwTermInit;
            if (kInit > 1.002f) {
                const float wResInit = clampf((kBaseInit - 0.65f) * (1.0f / 0.55f), 0.0f, 1.0f);
                const float hopfRailInit = 1.0f - 0.52f * clampf((kInit - 0.99f) * (1.0f / 0.06f), 0.0f, 1.0f)
                                                * clampf((1.20f - kBaseInit) * (1.0f / 0.10f), 0.0f, 1.0f);
                const float fbCompInit = (1.85f - 1.3542f * wResInit) * (1.0f - 0.32f * gbwTermInit) * hopfRailInit;
                const float amp3 = 0.85f * std::sqrt(2.0f * (kInit - 1.002f) / maxf(fbCompInit, 0.1f));
                const float th = PI * (rndF(v.seed) + 1.0f);
                v.f[3] = amp3 * std::cos(th - 0.75f * PI);
                v.f[2] = amp3 * 1.41421356f * std::cos(th - 0.50f * PI);
                v.f[1] = amp3 * 2.0f * std::cos(th - 0.25f * PI);
                v.f[0] = amp3 * 2.82842712f * std::cos(th);
            }
        }
        v.prevO1 = 0.0f;
        v.prevG = -1.0f;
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
    if (!on && !holdOn) {
        for (int w = 0; w < VOICE_WORDS; ++w) {
            uint64_t bits = activeVoiceMask[w];
            while (bits != 0ull) {
                const int b = ctz64(bits);
                bits &= bits - 1ull;
                Voice &v = V[(w << 6) + b];
                if (v.sus) {
                    releaseVoice(v);
                    v.sus = false;
                }
            }
        }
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
    const float pv = clampf(v, 0.0f, 1.0f);
    for (int w = 0; w < VOICE_WORDS; ++w) {
        uint64_t bits = activeVoiceMask[w];
        while (bits != 0ull) {
            const int b = ctz64(bits);
            bits &= bits - 1ull;
            Voice &vo = V[(w << 6) + b];
            if (vo.layer >= 0 && (vo.key == key || (vo.key == K_UNI && L_[vo.layer].uniKey == key)))
                vo.pressTo = pv;
        }
    }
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
    for (int w = 0; w < VOICE_WORDS; ++w) {
        uint64_t bits = activeVoiceMask[w];
        while (bits != 0ull) {
            const int b = ctz64(bits);
            bits &= bits - 1ull;
            const int i = (w << 6) + b;
            Voice &v = V[i];
            v.gate = v.sus = false;
            v.pend = false;
            v.pendGroupId = 0;
            v.player = -1;
            v.groupId = 0;
            releaseVoice(v);
            if (v.layer < 0)
                clearVoiceActive(i);
        }
    }
}
void Engine::panic()
{
    allOff();
    for (int w = 0; w < VOICE_WORDS; ++w) {
        uint64_t bits = activeVoiceMask[w];
        while (bits != 0ull) {
            const int b = ctz64(bits);
            bits &= bits - 1ull;
            Voice &v = V[(w << 6) + b];
            for (auto &e : v.e) {
                e.v = 0.0;
                e.st = ES_IDLE;
            }
            v.layer = -1;
            v.key = -1;
            v.groupId = 0;
            v.uniIdx = 0;
            v.uniCount = 1;
            v.fade = 1.0f;
        }
    }
    std::memset(activeVoiceMask, 0, sizeof(activeVoiceMask));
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
    layerOutsValid = false;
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
    seqChordDirty = true;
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
    seqChordDirty = true;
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
    seqChordDirty = true;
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
    seqChordDirty = true;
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
        if (envelopeGate) {
            for (int w = 0; w < VOICE_WORDS; ++w) {
                uint64_t bits = activeVoiceMask[w];
                while (bits != 0ull) {
                    const int b = ctz64(bits);
                    bits &= bits - 1ull;
                    Voice &v = V[(w << 6) + b];
                    if (v.layer == l && v.gate) {
                        v.stepGate = false;
                        for (auto &e : v.e)
                            if (e.st != ES_IDLE)
                                e.st = ES_REL;
                    }
                }
            }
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
    if (!rest && (gatesEnvelopes(mode) || mode == GS_KEYSTEP)) {
        for (int w = 0; w < VOICE_WORDS; ++w) {
            uint64_t bits = activeVoiceMask[w];
            while (bits != 0ull) {
                const int b = ctz64(bits);
                bits &= bits - 1ull;
                Voice &v = V[(w << 6) + b];
                if (v.layer == l && v.gate) {
                    v.stepGate = true;
                    envGate(v.e[0], P, L_FDEL, v, 0);
                    envGate(v.e[1], P, L_ADEL, v, 1);
                    envGate(v.e[2], P, L_E3DEL, v, 2);
                }
            }
        }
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
    static const auto HZ08_SLOPE = makeLogSlopes(R08, HZ08);
    if (prog.fromP08)
        return logInterp(R08, HZ08, HZ08_SLOPE.data(), 7, v);
    /* the Rev2 guide: 0.022 Hz at 0 */
    /* estimate: from 20, Dafonk's recordings (known through REEVES), with the '08's 8.18 Hz at 90 */
    static const float R2[10] = {0.0f, 20.0f, 40.0f, 60.0f, 80.0f, 90.0f, 100.0f, 120.0f, 134.0f, 150.0f};
    static const float HZ2[10] = {0.022f, 0.400f, 1.500f, 3.400f, 5.791f, 8.176f, 14.51f, 46.05f, 102.1f, 250.6f};
    static const auto HZ2_SLOPE = makeLogSlopes(R2, HZ2);
    return logInterp(R2, HZ2, HZ2_SLOPE.data(), 10, v);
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
        const float p = (float)Q[1] + v.dst[MD_FENV_ATT + ei] + v.dst[MD_ENV_ATT];
        if (e.cachedSt != ES_ATT || p != e.cachedParam || calEnv != e.cachedCal) {
            float T = attSec(p) * calEnv;
            e.cachedTgt = 1.0f + over;
            e.cachedK = 1.0 - std::exp(-c / ((double)T * sr));
            e.cachedParam = p;
            e.cachedCal = calEnv;
            e.cachedSt = ES_ATT;
        }
        *tgt = e.cachedTgt;
        *k = e.cachedK;
        break;
    }
    case ES_DEC: {
        const float p = (float)Q[2] + v.dst[MD_FENV_DEC + ei] + v.dst[MD_ENV_DEC];
        if (e.cachedSt != ES_DEC || p != e.cachedParam || Q[3] != e.cachedSus || calEnv != e.cachedCal) {
            e.cachedTgt = (float)Q[3] * (1.0f / 127.0f);
            e.cachedK = 1.0 - std::exp(-4.6 / ((double)attSec(p) * calEnv * sr));
            e.cachedParam = p;
            e.cachedSus = Q[3];
            e.cachedCal = calEnv;
            e.cachedSt = ES_DEC;
        }
        *tgt = e.cachedTgt;
        *k = e.cachedK;
        break;
    }
    case ES_REL: {
        const float p = (float)Q[4] + v.dst[MD_FENV_REL + ei] + v.dst[MD_ENV_REL];
        if (e.cachedSt != ES_REL || p != e.cachedParam || calEnv != e.cachedCal) {
            e.cachedTgt = 0.0f;
            e.cachedK = 1.0 - std::exp(-4.6 / ((double)relSec(p) * calEnv * sr));
            e.cachedParam = p;
            e.cachedCal = calEnv;
            e.cachedSt = ES_REL;
        }
        *tgt = e.cachedTgt;
        *k = e.cachedK;
        break;
    }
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

struct Engine::VoiceBatchSlot {
    Voice *v = nullptr;
    int voiceIdx = -1;
    float rawOsc[CH];
    float xIn[CH];
    float oct[CH];
    float res[CH];
    float am[CH];
    float amO1[CH];
    uint8_t w1On[CH];
    float gainScale[CH];
    float gl[CH], gr[CH];
    float glLo[CH], grLo[CH];
    float prevO1 = 0.0f;
    float prevG = -1.0f;
    float vcaPed = 0.0f;
    bool hasAm = false;
    bool filterBody = false;
    bool splitLow = false;
    bool retireAfter = false;
};

/* --------------------------------------------------------------- the voice --- */
bool Engine::prepareVoiceBatchSlot(Voice &v, VoiceBatchSlot &slot)
{
    Layer &ly = L_[v.layer];
    const int16_t *P = ly.P;
    const float dt = (float)CH * isr;
    const float noiseModScale = sqrtSrRatio;
    float src[NMODSRC];
    src[MS_OFF] = 0.0f;
    for (int t = 0; t < 4; t++)
        src[MS_SEQ1 + t] = (P[L_SEQ_ON] && P[L_SEQ_TYPE] == ST_GATED) ? ly.gVal[t] * (1.0f / 125.0f) : 0.0f;
    float lfoInc[4];
    int lfoShp[4];
    for (int k = 0; k < 4; k++) {
        const int16_t *Q = P + L_LFO1 + k * LFO_N;
        lfoInc[k] = lfoHz(ly, k, v.dst[MD_LFO1_FREQ + k] + v.dst[MD_LFO_FREQ]) * isr;
        lfoShp[k] = Q[LFO_SHAPE];
        src[MS_LFO1 + k] = lfoShape(lfoShp[k], v.lph[k], v.lsh[k]);
    }
    src[MS_ENV_LPF] = (float)v.e[0].v;
    src[MS_ENV_VCA] = (float)v.e[1].v;
    src[MS_ENV3] = (float)v.e[2].v;
    src[MS_PITCHBEND] = ctl[0];
    src[MS_MODWHEEL] = ctl[1];
    v.press = flushDn(v.press + (v.pressTo - v.press) * ctlK);
    src[MS_PRESSURE] = std::max(ctl[2], v.press);
    src[MS_BREATH] = ctl[3];
    src[MS_FOOT] = ctl[4];
    src[MS_EXPRESSION] = ctl[5];
    src[MS_VELOCITY] = v.vel;
    src[MS_NOTE] = (float)v.note * (1.0f / 127.0f);
    src[MS_NOISE] = v.noiseLp * noiseModScale;
    src[MS_DC] = 1.0f;
    src[MS_AUDIO] = v.lastOut;
    FastRoute fast[16];
    float slowDst[NMODDST];
    int nFast = buildRoutes(P, ly.gVal, v.dst, v.vel, src, slowDst, fast);
    bool lfoFast[4] = {};
    bool fastUsesNoise = false;
    for (int fi = 0; fi < nFast; fi++) {
        if (fast[fi].src >= MS_LFO1 && fast[fi].src <= MS_LFO4)
            lfoFast[fast[fi].src - MS_LFO1] = true;
        else if (fast[fi].src == MS_NOISE)
            fastUsesNoise = true;
    }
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

    float slopRawBase = (float)P[L_SLOP];
    float slopRate = clampf(slopRawBase + d[MD_SLOP], 0.0f, 127.0f);
    float slopInitCents = prog.fromP08 ? minf(slopRate, 14.0f) : slopRate * (14.0f / 127.0f);
    if (slopInitCents > 0.0f) {
        if (--v.drn <= 0) {
            v.dt1 = rndF(v.seed) * 0.50f * slopInitCents;
            v.dt2 = rndF(v.seed) * 0.50f * slopInitCents;
            v.drn = (int)((0.40f + 0.85f * (float)(rndU(v.seed) & 1023u) / 1023.0f) / dt);
        }
        v.dr1 += (v.dt1 - v.dr1) * slopKd;
        v.dr2 += (v.dt2 - v.dr2) * slopKd;
    } else {
        v.dr1 = v.dr2 = 0.0f;
    }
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
    float k1 = P[L_O1_KEY] ? v.p1 + tuneOffsetSemis(v.p1) : 24.0f + masterTuneCents * 0.01f;
    float k2 = P[L_O2_KEY] ? v.p2 + tuneOffsetSemis(v.p2) : 24.0f + masterTuneCents * 0.01f;

    float et[3];
    double ek[3];
    for (int i = 0; i < 3; i++)
        envChunk(v.e[i], i, v, P, &et[i], &ek[i]);
    const float cut20 = 23.758f + 15.4868f;
    {
        float ka = v.smOk ? cutSmoothKa : 1.0f;
        v.kCut += (((float)P[L_CUTOFF] - cut20) * (164.0f / 120.0f) - v.kCut) * ka;
        v.kRes += ((float)P[L_RESO] - v.kRes) * ka;
    }
    bool pole4 = P[L_POLE4] != 0;
    const bool analog = unison.model && v.uniCount >= 2 && !(P[L_O1_RESET] && P[L_O2_RESET]);
    const float dispersion = analog ? vintageDriftScale * unison.vintage : vintageDriftScale;
    const float uniGain = v.uniCount > 1 ? 1.0f / std::sqrt((float)v.uniCount) : 1.0f;
    const float calGainScaled = 1.0f + (v.calGain - 1.0f) * dispersion;
    const float calResScaled = 1.0f + (v.calRes - 1.0f) * dispersion;
    float pgmConst = (float)P[L_PGM_VOL] * 0.01f * VOICE_GAIN * calGainScaled * uniGain;
    const float pos = analog ? unison.detune(v.uniIdx, v.uniCount) : uniNorm(v.uniIdx, v.uniCount);
    const float uniDet = pos * (float)P[L_UNI_DETUNE] * 2.5f;
    const float panSlot = analog ? openam_unison::pan(v.uniIdx, v.uniCount) : v.panSlot;
    const float uniPanOff = v.uniCount > 1 ? (analog ? panSlot : uniPan(v.uniIdx, v.uniCount)) * ((float)P[L_UNI_WIDTH] * 0.01f) : 0.0f;
    bool sync = P[L_SYNC] != 0;
    float keyTrack = ((float)P[L_KEYAMT] * (1.0f / 64.0f)) * v.p1 * (1.0f / 12.0f) + v.calCut * dispersion;

    auto shapeOf = [this](int sh, float &modW) {
        if (!prog.fromP08)
            return sh;
        if (sh != SH_PULSE)
            modW = 0.0f;
        return sh == SH_PULSE && (modW < 0.5f || modW >= 98.5f) ? (int)SH_OFF : sh;
    };
    const float noiseSrScale = sqrtSrRatio * (prog.fromP08 ? 2.0f : 1.0f);
    const float baseO1Pitch = k1 + (float)(P[L_O1_FREQ] - 24) + (P[L_O1_FINE] - 50) * 0.01f + uniDet * 0.01f + bendS;
    const float baseO2Pitch = k2 + (float)(P[L_O2_FREQ] - 24) + (P[L_O2_FINE] - 50) * 0.01f + uniDet * 0.01f + bendS;
    float cacheN1 = -1e9f, cacheN2 = -1e9f, cacheRes = -1e9f;
    float cacheInc1 = 0.0f, cacheInc2 = 0.0f, cacheResOut = 0.0f;
    float slowSl1 = 0.0f, slowSl2 = 0.0f;
    auto evalTargets = [&](const float *dm, float *outTgt, Wave &ow1, Wave &ow2, float *outN1 = nullptr) {
        float srRaw = clampf(slopRawBase + dm[MD_SLOP], 0.0f, 127.0f);
        float srCents = prog.fromP08 ? minf(srRaw, 14.0f) : srRaw * (14.0f / 127.0f);
        float sl1 = srCents > 0.0f ? (v.dr1 + 0.62f * v.ds1 * srCents) * vintageDriftScale : 0.0f;
        float sl2 = srCents > 0.0f ? (v.dr2 + 0.62f * v.ds2 * srCents) * vintageDriftScale : 0.0f;
        slowSl1 = sl1;
        slowSl2 = sl2;
        float n1Val = baseO1Pitch + sl1 * 0.01f + dm[MD_OSC1_FREQ] + dm[MD_OSC_FREQ];
        if (outN1 != nullptr)
            *outN1 = n1Val;
        float n2Val = baseO2Pitch + sl2 * 0.01f + dm[MD_OSC2_FREQ] + dm[MD_OSC_FREQ];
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
        outTgt[SM_AM] = clampf((float)P[L_AUDIOMOD] + dm[MD_AUDIOMOD], 0.0f, 127.0f) * (1.0f / 127.0f);
        outTgt[SM_AMT] =
            clampf((float)P[L_AENV_AMT] + dm[MD_AENV_AMT] + dm[MD_ENV_AMT] + (float)P[L_AVEL] * v.vel, 0.0f, 127.0f) * (1.0f / 127.0f);
        outTgt[SM_BASE] = clampf(((float)P[L_VCA_LEVEL] + dm[MD_VCA]) * (1.0f / 127.0f), 0.0f, 1.0f);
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
    bool fastW1 = false, fastW2 = false, fastPitch1 = false, fastSlop = false;
    for (int fi = 0; fi < nFast; fi++) {
        switch (fast[fi].dst) {
        case MD_OSC1_FREQ: fastSmMask |= 1u << SM_INC1; fastPitch1 = true; break;
        case MD_OSC2_FREQ: fastSmMask |= 1u << SM_INC2; break;
        case MD_OSC_FREQ:
            fastSmMask |= (1u << SM_INC1) | (1u << SM_INC2);
            fastPitch1 = true;
            break;
        case MD_SLOP:
            fastSmMask |= (1u << SM_INC1) | (1u << SM_INC2);
            fastPitch1 = true;
            fastSlop = true;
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

    const bool splitLow = filterBody && v.uniCount == 2 && std::fabs(uniPanOff) > 1e-6f;
    const bool g1Silent = cur[SM_G1] == 0.0f && stp[SM_G1] == 0.0f && !(fastSmMask & (1u << SM_G1));
    const bool subSilent = cur[SM_GS] == 0.0f && stp[SM_GS] == 0.0f && !(fastSmMask & (1u << SM_GS));
    const bool g2Silent = cur[SM_G2] == 0.0f && stp[SM_G2] == 0.0f && !(fastSmMask & (1u << SM_G2));
    const bool o1ShapeOff = w1.shape == SH_OFF && !fastW1;
    const bool o2ShapeOff = w2.shape == SH_OFF && !fastW2;
    const bool noiseSilent = cur[SM_GN] == 0.0f && stp[SM_GN] == 0.0f && !(fastSmMask & (1u << SM_GN)) && !fastUsesNoise;
    const bool cannotSelfOsc = cur[SM_RES] < 0.60f && tgt[SM_RES] < 0.60f && !(fastSmMask & (1u << SM_RES));
    const bool hasOscOrNoise = (!o1ShapeOff && !g1Silent) || (!o2ShapeOff && !g2Silent) || !subSilent || !noiseSilent;
    const bool maySelfOsc = pole4 && (cur[SM_RES] > 0.91f || tgt[SM_RES] > 0.91f || (fastSmMask & (1u << SM_RES)));
    // PA397 VCA control-voltage bias pedestal (~-28 dB vs saw peak), differentiated by the 8.8 Hz coupling HPF into fast-attack thump.
    const float vcaPed = (hasOscOrNoise || maySelfOsc) ? 0.0175f : 0.0f;

    /* Silent zero-source voice fast path: zero sound sources, non-self-oscillating filter, decayed filter/body state */
    if (o1ShapeOff && !v.o1.r.active && ((o2ShapeOff && !v.o2.r.active) || g2Silent) && subSilent && noiseSilent && cannotSelfOsc
        && (std::fabs(v.f[0]) + std::fabs(v.f[1]) + std::fabs(v.f[2]) + std::fabs(v.f[3]) < 1e-8f)
        && (!filterBody || (std::fabs(v.body.band) + std::fabs(v.body.low)
                            + std::fabs(v.body.subBand) + std::fabs(v.body.subLow) < 1e-8f))) {
        if (v.subR.active)
            v.subR.clear();
        if (v.o2.r.active)
            v.o2.r.clear();
        for (int s = 0; s < CH; s++) {
            for (int lfk = 0; lfk < 4; lfk++) {
                if (!lfoFast[lfk])
                    continue;
                v.lph[lfk] += lfoInc[lfk];
                if (v.lph[lfk] >= 1.0f) {
                    v.lph[lfk] = v.lph[lfk] < 2.0f ? v.lph[lfk] - 1.0f : v.lph[lfk] - fastFloorF(v.lph[lfk]);
                    v.lsh[lfk] = rndF(v.seed);
                }
            }
            for (int i = 0; i < 3; i++)
                envStepSample(v.e[i], i, v, P, et[i], ek[i]);
        }
        const float ph1 = v.o1.ph + ((float)CH * cur[SM_INC1] + (0.5f * (float)(CH * (CH + 1))) * stp[SM_INC1]);
        const int wraps1 = (int)fastFloorF(ph1);
        v.o1.ph = ph1 - (float)wraps1;
        if (wraps1 & 1)
            v.flip = -v.flip;
        const float ph2 = v.o2.ph + ((float)CH * cur[SM_INC2] + (0.5f * (float)(CH * (CH + 1))) * stp[SM_INC2]);
        v.o2.ph = ph2 - fastFloorF(ph2);
        v.f[0] = v.f[1] = v.f[2] = v.f[3] = 0.0f;
        v.prevO1 = 0.0f;
        v.prevG = -1.0f;
        v.lastOut = 0.0f;
        v.noiseLp = 0.0f;
        if (v.os1.dp != 0.0f || v.os1.u[0][0] != 0.0f || v.os1.d[0][0] != 0.0f) {
            v.os1 = {};
            v.os2 = {};
        }
        if (filterBody)
            v.body.band = v.body.low = v.body.subBand = v.body.subLow = 0.0f;
        if (nFast > 0)
            std::memcpy(v.dst, slowDst, sizeof v.dst);
        if (v.e[1].st == ES_REL && v.e[1].v <= 0.0 && !v.pend && P[L_VCA_LEVEL] == 0) {
            for (auto &e : v.e) {
                e.v = 0.0;
                e.st = ES_IDLE;
            }
            if (!v.gate)
                v.layer = -1;
        }
        return false;
    }

    if (subSilent && v.subR.active)
        v.subR.clear();
    const bool skipO2 = !sync && (g2Silent || (o2ShapeOff && !v.o2.r.active));
    if (skipO2) {
        if (v.o2.r.active)
            v.o2.r.clear();
        const float ph2 = v.o2.ph + ((float)CH * cur[SM_INC2] + (0.5f * (float)(CH * (CH + 1))) * stp[SM_INC2]);
        v.o2.ph = ph2 - fastFloorF(ph2);
    }
    const bool skipO1 = !sync && subSilent && o1ShapeOff && !v.o1.r.active;
    if (skipO1) {
        const float ph1 = v.o1.ph + ((float)CH * cur[SM_INC1] + (0.5f * (float)(CH * (CH + 1))) * stp[SM_INC1]);
        const int wraps1 = (int)fastFloorF(ph1);
        v.o1.ph = ph1 - (float)wraps1;
        if (wraps1 & 1)
            v.flip = -v.flip;
    }

    const float invTgtInc1 = ((fastSmMask & (1u << SM_INC1)) && !skipO1 && tgt[SM_INC1] > 0.0f) ? (1.0f / tgt[SM_INC1]) : 0.0f;
    const float invTgtInc2 = ((fastSmMask & (1u << SM_INC2)) && !skipO2 && tgt[SM_INC2] > 0.0f) ? (1.0f / tgt[SM_INC2]) : 0.0f;
    const float maxGn = 0.6f * noiseSrScale;
    const float minRes = pole4 ? 0.0f : reso2(0.0f);
    const float maxRes = pole4 ? 1.22f : reso2(1.0f);

    slot.v = &v;
    slot.prevO1 = v.prevO1;
    slot.prevG = v.prevG;
    slot.vcaPed = vcaPed;
    slot.hasAm = false;
    slot.filterBody = filterBody;
    slot.splitLow = splitLow;

    float cachedPan = 99.0f, gl = 1.0f, gr = 1.0f, glLo = 1.0f, grLo = 1.0f;
    float lastO1 = 0.0f;
    float sd[NMODDST];
    if (nFast > 0)
        std::memcpy(sd, slowDst, sizeof sd);

    for (int s = 0; s < CH; s++) {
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
            for (int fi = 0; fi < nFast; fi++)
                sd[fast[fi].dst] += src[fast[fi].src] * fast[fi].w;
            sd[MD_OFF] = 0.0f;
            if (fastSmMask != 0 || fastW1 || fastW2) {
                float sl1 = slowSl1, sl2 = slowSl2;
                if (fastSlop) {
                    const float srRaw = clampf(slopRawBase + sd[MD_SLOP], 0.0f, 127.0f);
                    const float srCents = prog.fromP08 ? minf(srRaw, 14.0f) : srRaw * (14.0f / 127.0f);
                    sl1 = srCents > 0.0f ? (v.dr1 + 0.62f * v.ds1 * srCents) * vintageDriftScale : 0.0f;
                    sl2 = srCents > 0.0f ? (v.dr2 + 0.62f * v.ds2 * srCents) * vintageDriftScale : 0.0f;
                }
                if (fastSmMask & (1u << SM_INC1)) {
                    const float n1Val = baseO1Pitch + sl1 * 0.01f + sd[MD_OSC1_FREQ] + sd[MD_OSC_FREQ];
                    if (fastPitch1)
                        v.n1 = n1Val;
                    if (!skipO1) {
                        if (n1Val != cacheN1) {
                            cacheN1 = n1Val;
                            cacheInc1 = minf(440.0f * fexp2((clampf(n1Val, 0.0f, 120.0f) - 69.0f) * (1.0f / 12.0f)) * isr, 0.45f);
                        }
                        cur[SM_INC1] = invTgtInc1 > 0.0f ? minf(slowCur[SM_INC1] * (cacheInc1 * invTgtInc1), 0.45f) : cacheInc1;
                    }
                }
                if ((fastSmMask & (1u << SM_INC2)) && !skipO2) {
                    const float n2Val = baseO2Pitch + sl2 * 0.01f + sd[MD_OSC2_FREQ] + sd[MD_OSC_FREQ];
                    if (n2Val != cacheN2) {
                        cacheN2 = n2Val;
                        cacheInc2 = minf(440.0f * fexp2((clampf(n2Val, 0.0f, 120.0f) - 69.0f) * (1.0f / 12.0f)) * isr, 0.45f);
                    }
                    cur[SM_INC2] = invTgtInc2 > 0.0f ? minf(slowCur[SM_INC2] * (cacheInc2 * invTgtInc2), 0.45f) : cacheInc2;
                }
                if (fastW1) {
                    float mw1 = (float)P[L_O1_SHMOD] + 0.25f * (sd[MD_OSC1_SHAPE] + sd[MD_OSC_SHAPE]);
                    const int sh1 = shapeOf(P[L_O1_SHAPE], mw1);
                    w1.set(sh1, mw1 * (1.0f / 99.0f));
                }
                if (fastW2 && !skipO2) {
                    float mw2 = (float)P[L_O2_SHMOD] + 0.25f * (sd[MD_OSC2_SHAPE] + sd[MD_OSC_SHAPE]);
                    const int sh2 = shapeOf(P[L_O2_SHAPE], mw2);
                    w2.set(sh2, mw2 * (1.0f / 99.0f));
                }
                if (fastSmMask & (1u << SM_G1)) {
                    const float mix = clampf((float)P[L_OSC_MIX] + sd[MD_OSC_MIX], 0.0f, 127.0f) * (1.0f / 127.0f);
                    cur[SM_G1] = clampf(slowCur[SM_G1] + (0.5f * (1.0f - mix) - tgt[SM_G1]), 0.0f, 0.5f);
                    cur[SM_G2] = clampf(slowCur[SM_G2] + (0.5f * mix - tgt[SM_G2]), 0.0f, 0.5f);
                }
                if (fastSmMask & (1u << SM_GS)) {
                    const float fgs = 0.168f * clampf((float)P[L_SUB] + sd[MD_SUB], 0.0f, 127.0f) * (1.0f / 127.0f);
                    cur[SM_GS] = clampf(slowCur[SM_GS] + (fgs - tgt[SM_GS]), 0.0f, 0.168f);
                }
                if (fastSmMask & (1u << SM_GN)) {
                    const float fgn = 0.6f * clampf((float)P[L_NOISE] + sd[MD_NOISE], 0.0f, 127.0f) * (1.0f / 127.0f) * noiseSrScale;
                    cur[SM_GN] = clampf(slowCur[SM_GN] + (fgn - tgt[SM_GN]), 0.0f, maxGn);
                }
                if (fastSmMask & (1u << SM_CUT)) {
                    const float cutU = v.kCut + (sd[MD_CUTOFF] + 127.0f * ctl[6]) * (164.0f / 120.0f);
                    cur[SM_CUT] = slowCur[SM_CUT] + (cutU * (10.0f / 164.0f) + keyTrack - tgt[SM_CUT]);
                }
                if (fastSmMask & (1u << SM_ENV)) {
                    const float famt = velAmt((float)(P[L_FENV_AMT] - 127) + sd[MD_FENV_AMT] + sd[MD_ENV_AMT], P[L_FVEL], v.vel);
                    cur[SM_ENV] = slowCur[SM_ENV] + (famt * (0.96f / 12.0f) - tgt[SM_ENV]);
                }
                if (fastSmMask & (1u << SM_RES)) {
                    const float resNorm = clampf(v.kRes + sd[MD_RESO], 0.0f, 127.0f) * (1.0f / 127.0f);
                    if (resNorm != cacheRes) {
                        cacheRes = resNorm;
                        cacheResOut = pole4 ? clampf(reso4(resNorm) * calResScaled, 0.0f, 1.22f)
                                            : reso2(clampf(resNorm * calResScaled, 0.0f, 1.0f));
                    }
                    cur[SM_RES] = clampf(slowCur[SM_RES] + (cacheResOut - tgt[SM_RES]), minRes, maxRes);
                }
                if (fastSmMask & (1u << SM_AM)) {
                    const float fam = clampf((float)P[L_AUDIOMOD] + sd[MD_AUDIOMOD], 0.0f, 127.0f) * (1.0f / 127.0f);
                    cur[SM_AM] = clampf(slowCur[SM_AM] + (fam - tgt[SM_AM]), 0.0f, 1.0f);
                }
                if (fastSmMask & (1u << SM_AMT)) {
                    const float famtA = clampf((float)P[L_AENV_AMT] + sd[MD_AENV_AMT] + sd[MD_ENV_AMT] + (float)P[L_AVEL] * v.vel, 0.0f, 127.0f) * (1.0f / 127.0f);
                    cur[SM_AMT] = clampf(slowCur[SM_AMT] + (famtA - tgt[SM_AMT]), 0.0f, 1.0f);
                }
                if (fastSmMask & (1u << SM_BASE)) {
                    const float fbase = clampf(((float)P[L_VCA_LEVEL] + sd[MD_VCA]) * (1.0f / 127.0f), 0.0f, 1.0f);
                    cur[SM_BASE] = clampf(slowCur[SM_BASE] + (fbase - tgt[SM_BASE]), 0.0f, 1.0f);
                }
                if (fastSmMask & (1u << SM_PAN)) {
                    const float pan = (P[L_PAN_MODE] == 0)
                                          ? panSlot * clampf((float)P[L_PAN_SPREAD] + sd[MD_PAN], 0.0f, 127.0f) * (1.0f / 127.0f)
                                          : panSlot * (float)P[L_PAN_SPREAD] * (1.0f / 127.0f) + sd[MD_PAN] * (1.0f / 127.0f);
                    const float fpan = clampf(pan + uniPanOff + panSlot * stereoVoiceSpread, -1.0f, 1.0f);
                    cur[SM_PAN] = clampf(slowCur[SM_PAN] + (fpan - tgt[SM_PAN]), -1.0f, 1.0f);
                }
            }
            for (int fi = 0; fi < nFast; fi++)
                sd[fast[fi].dst] = slowDst[fast[fi].dst];
        }

        for (int i = 0; i < 3; i++)
            envStepSample(v.e[i], i, v, P, et[i], ek[i]);
        const float ae = (float)v.e[1].v;

        int wr1 = 0, wr2 = 0;
        float wd1 = 0.0f, wd2 = 0.0f;
        const float o2 = skipO2 ? 0.0f : v.o2.tick(tab, w2, cur[SM_INC2], -1.0f, wr2, wd2);
        const float o1 = skipO1 ? 0.0f : v.o1.tick(tab, w1, cur[SM_INC1], sync && wr2 ? wd2 : -1.0f, wr1, wd1);
        lastO1 = o1;
        if (wr1) {
            v.flip = -v.flip;
            if (!subSilent)
                v.subR.add(tab, 2.0f * v.flip, minf(wd1, 0.999f), 0);
        }
        const float sub = subSilent ? 0.0f : v.subR.out(v.flip);
        const float rawOsc = cur[SM_G1] * o1 + cur[SM_G2] * o2 + cur[SM_GS] * sub;
        slot.rawOsc[s] = rawOsc;
        slot.xIn[s] = rawOsc + (cur[SM_GN] * 0.872f + 2e-5f) * nSample;
        slot.oct[s] = cur[SM_CUT] + cur[SM_ENV] * (float)v.e[0].v;
        slot.res[s] = cur[SM_RES];
        const float am = cur[SM_AM];
        slot.am[s] = am;
        slot.amO1[s] = o1;
        slot.w1On[s] = (w1.shape != SH_OFF) ? 1u : 0u;
        if (am > 1e-6f)
            slot.hasAm = true;

        const float amp = clampf(cur[SM_BASE] + cur[SM_AMT] * ae, 0.0f, 1.0f);
        slot.gainScale[s] = amp * (cur[SM_PGM] * (1.0f / VOICE_GAIN));
        const float p0 = cur[SM_PAN];
        if (std::fabs(p0 - cachedPan) > 1e-6f) {
            panGains(p0, gl, gr);
            if (splitLow)
                panGains(clampf(p0 - uniPanOff, -1.0f, 1.0f), glLo, grLo);
            cachedPan = p0;
        }
        slot.gl[s] = gl;
        slot.gr[s] = gr;
        if (splitLow) {
            slot.glLo[s] = glLo;
            slot.grLo[s] = grLo;
        }
    }

    v.prevO1 = lastO1;
    if (o1ShapeOff && !skipO1)
        v.o1.r.active = false;
    if (o2ShapeOff && !skipO2)
        v.o2.r.active = false;
    if (nFast > 0)
        std::memcpy(v.dst, slowDst, sizeof v.dst);
    v.noiseLp = flushDn(v.noiseLp);
    slot.retireAfter = (v.e[1].st == ES_REL && v.e[1].v <= 0.0 && !v.pend && P[L_VCA_LEVEL] == 0);
    return true;
}

void Engine::runVoiceBatch4(int layer, VoiceBatchSlot *slots, int count, float *Lo, float *Ro)
{
#if RV_HAS_SSE2
    const int16_t *P = L_[layer].P;
    const bool pole4 = P[L_POLE4] != 0;
    int os = qualityOverride == 0 ? 1 : (qualityOverride == 1 ? 2 : (qualityOverride == 2 ? 4 : (quality ? 4 : 2)));
    if (sr > 80000.0f && os > 1)
        os /= 2;
    if (sr > 160000.0f)
        os = 1;
    const float cut20 = 23.758f + 15.4868f;
    const float fos = sr * (float)os, piInvFos = PI / fos, wmax = 0.42f * fos;
    const float octTop = (164.0f - cut20) / 12.0f, hzTop = minf(20.0f * fexp2(octTop), wmax);

    if (count < 4) {
        for (int c = count; c < 4; ++c) {
            slots[c].hasAm = false;
            slots[c].filterBody = false;
            slots[c].splitLow = false;
            slots[c].prevO1 = 0.0f;
            slots[c].prevG = -1.0f;
            slots[c].vcaPed = 0.0f;
            for (int s = 0; s < CH; ++s) {
                slots[c].rawOsc[s] = 0.0f;
                slots[c].xIn[s] = 0.0f;
                slots[c].oct[s] = -1.5f;
                slots[c].res[s] = 0.0f;
                slots[c].am[s] = 0.0f;
                slots[c].amO1[s] = 0.0f;
                slots[c].w1On[s] = 0u;
                slots[c].gainScale[s] = 0.0f;
                slots[c].gl[s] = 0.0f;
                slots[c].gr[s] = 0.0f;
                slots[c].glLo[s] = 0.0f;
                slots[c].grLo[s] = 0.0f;
            }
        }
    }

    bool batchHasAm = false;
    bool anyFilterBody = false;
    bool anySplitLow = false;
    for (int c = 0; c < count; ++c) {
        batchHasAm = batchHasAm || slots[c].hasAm;
        anyFilterBody = anyFilterBody || slots[c].filterBody;
        anySplitLow = anySplitLow || slots[c].splitLow;
    }

    __m128 vf0 = _mm_setr_ps(slots[0].v->f[0], count > 1 ? slots[1].v->f[0] : 0.0f,
                             count > 2 ? slots[2].v->f[0] : 0.0f, count > 3 ? slots[3].v->f[0] : 0.0f);
    __m128 vf1 = _mm_setr_ps(slots[0].v->f[1], count > 1 ? slots[1].v->f[1] : 0.0f,
                             count > 2 ? slots[2].v->f[1] : 0.0f, count > 3 ? slots[3].v->f[1] : 0.0f);
    __m128 vf2 = _mm_setr_ps(slots[0].v->f[2], count > 1 ? slots[1].v->f[2] : 0.0f,
                             count > 2 ? slots[2].v->f[2] : 0.0f, count > 3 ? slots[3].v->f[2] : 0.0f);
    __m128 vf3 = _mm_setr_ps(slots[0].v->f[3], count > 1 ? slots[1].v->f[3] : 0.0f,
                             count > 2 ? slots[2].v->f[3] : 0.0f, count > 3 ? slots[3].v->f[3] : 0.0f);

    HalfBand dummyHb1{}, dummyHb2{};
    HalfBand *hb1Ptrs[4] = {
        &slots[0].v->os1,
        count > 1 ? &slots[1].v->os1 : &dummyHb1,
        count > 2 ? &slots[2].v->os1 : &dummyHb1,
        count > 3 ? &slots[3].v->os1 : &dummyHb1
    };
    HalfBand *hb2Ptrs[4] = {
        &slots[0].v->os2,
        count > 1 ? &slots[1].v->os2 : &dummyHb2,
        count > 2 ? &slots[2].v->os2 : &dummyHb2,
        count > 3 ? &slots[3].v->os2 : &dummyHb2
    };
    HalfBandBatch4 hb1, hb2;
    if (os >= 2)
        hb1.load(hb1Ptrs, count);
    if (os == 4)
        hb2.load(hb2Ptrs, count);

    __m128 prevVoct = _mm_set1_ps(-1e9f);
    __m128 prevVres = _mm_set1_ps(-1e9f);
    __m128 vPrevG = _mm_setr_ps(slots[0].prevG,
                                count > 1 ? slots[1].prevG : -1.0f,
                                count > 2 ? slots[2].prevG : -1.0f,
                                count > 3 ? slots[3].prevG : -1.0f);
    __m128 vHz0 = _mm_set1_ps(20.0f), vgBase = _mm_setzero_ps(), vHfShape = _mm_setzero_ps();
    __m128 vg1Base = _mm_set1_ps(1.0f), vGBase = _mm_setzero_ps(), vG4Base = _mm_setzero_ps();
    __m128 vwRes = _mm_setzero_ps(), vWGbw = _mm_setzero_ps(), vHopfW = _mm_setzero_ps();
    __m128 vFbCompBase = _mm_set1_ps(1.85f), vFbCompBaseEff = _mm_set1_ps(1.85f), vFbComp = _mm_set1_ps(1.85f);
    __m128 vKUse = _mm_setzero_ps(), vInvPoleRail = _mm_set1_ps(1.0f / 4.6f);
    __m128 vOutComp = _mm_set1_ps(1.0f), vInvLinDen = _mm_set1_ps(1.0f);
    bool anyHighQ = false;

    const __m128 vOctMin = _mm_set1_ps(-1.5f);
    const __m128 vOctTop = _mm_set1_ps(octTop);
    const __m128 vHzTop = _mm_set1_ps(hzTop);
    const __m128 vPiInvFos = _mm_set1_ps(piInvFos);
    const __m128 v1p35 = _mm_set1_ps(1.35f);
    const __m128 vInv1p35 = _mm_set1_ps(1.0f / 1.35f);
    const __m128 vOne = _mm_set1_ps(1.0f);
    const __m128 vFour = _mm_set1_ps(4.0f);

    auto fOta4 = [&](__m128 vxIn, __m128 vg, __m128 vg1, __m128 vG, __m128 vG4, __m128 vInvLD, __m128 vk) -> __m128 {
        const __m128 vxi = satOta4(vxIn);
        __m128 vS = _mm_add_ps(_mm_mul_ps(vG, vf0), vf1);
        vS = _mm_add_ps(_mm_mul_ps(vG, vS), vf2);
        vS = _mm_add_ps(_mm_mul_ps(vG, vS), vf3);
        vS = _mm_mul_ps(vg1, vS);

        const __m128 vy3Lin = _mm_mul_ps(_mm_add_ps(_mm_mul_ps(vG4, vxi), vS), vInvLD);
        const __m128 vkEff = _mm_mul_ps(vk, fastRcp4(_mm_add_ps(vOne, _mm_mul_ps(vFbComp, _mm_mul_ps(vy3Lin, vy3Lin)))));
        const __m128 v4kEff = _mm_mul_ps(vFour, vkEff);
        const __m128 vu0 = _mm_mul_ps(_mm_sub_ps(vxi, _mm_mul_ps(v4kEff, vS)),
                                      fastRcp4(_mm_add_ps(vOne, _mm_mul_ps(v4kEff, vG4))));

        const __m128 vy0p = _mm_add_ps(_mm_mul_ps(vG, vu0), _mm_mul_ps(vg1, vf0));
        const __m128 vy1p = _mm_add_ps(_mm_mul_ps(vG, vy0p), _mm_mul_ps(vg1, vf1));
        const __m128 vy2p = _mm_add_ps(_mm_mul_ps(vG, vy1p), _mm_mul_ps(vg1, vf2));

        const __m128 vd0 = _mm_mul_ps(vg1, _mm_sub_ps(vu0, vf0));
        const __m128 vd1 = _mm_mul_ps(vg1, _mm_sub_ps(vy0p, vf1));
        const __m128 vd2 = _mm_mul_ps(vg1, _mm_sub_ps(vy1p, vf2));
        const __m128 vd3 = _mm_mul_ps(vg1, _mm_sub_ps(vy2p, vf3));

        const __m128 vG0 = otaStageG_4v(vd0, vg, vInvPoleRail);
        const __m128 vG1 = otaStageG_4v(vd1, vg, vInvPoleRail);
        const __m128 vG2s = otaStageG_4v(vd2, vg, vInvPoleRail);
        const __m128 vG3 = otaStageG_4v(vd3, vg, vInvPoleRail);

        const __m128 vq0 = _mm_mul_ps(_mm_sub_ps(vOne, vG0), vf0);
        const __m128 vq1 = _mm_mul_ps(_mm_sub_ps(vOne, vG1), vf1);
        const __m128 vq2 = _mm_mul_ps(_mm_sub_ps(vOne, vG2s), vf2);
        const __m128 vq3 = _mm_mul_ps(_mm_sub_ps(vOne, vG3), vf3);

        __m128 vQ = _mm_add_ps(_mm_mul_ps(vG1, vq0), vq1);
        vQ = _mm_add_ps(_mm_mul_ps(vG2s, vQ), vq2);
        vQ = _mm_add_ps(_mm_mul_ps(vG3, vQ), vq3);

        const __m128 vG0123 = _mm_mul_ps(_mm_mul_ps(vG0, vG1), _mm_mul_ps(vG2s, vG3));
        const __m128 vu = _mm_mul_ps(_mm_sub_ps(vxi, _mm_mul_ps(v4kEff, vQ)),
                                     fastRcp4(_mm_add_ps(vOne, _mm_mul_ps(v4kEff, vG0123))));

        const __m128 vv0 = _mm_mul_ps(vG0, _mm_sub_ps(vu, vf0)), vy0 = _mm_add_ps(vv0, vf0);
        vf0 = _mm_add_ps(vy0, vv0);
        const __m128 vv1 = _mm_mul_ps(vG1, _mm_sub_ps(vy0, vf1)), vy1 = _mm_add_ps(vv1, vf1);
        vf1 = _mm_add_ps(vy1, vv1);
        const __m128 vv2 = _mm_mul_ps(vG2s, _mm_sub_ps(vy1, vf2)), vy2 = _mm_add_ps(vv2, vf2);
        vf2 = _mm_add_ps(vy2, vv2);
        const __m128 vv3 = _mm_mul_ps(vG3, _mm_sub_ps(vy2, vf3));
        __m128 vy3 = _mm_add_ps(vv3, vf3);
        vf3 = _mm_add_ps(vy3, vv3);

        if (anyHighQ) {
            const __m128 vy3Sq = _mm_mul_ps(vy3, vy3);
            const __m128 vyOdd = _mm_sub_ps(_mm_mul_ps(_mm_set1_ps(1.205f),
                                                       softT4(_mm_mul_ps(vy3, _mm_set1_ps(1.0f / 1.205f)))), vy3);
            const __m128 vyEven = _mm_mul_ps(_mm_mul_ps(_mm_set1_ps(0.0939f), vy3Sq),
                                             fastRcp4(_mm_add_ps(vOne, _mm_mul_ps(_mm_set1_ps(0.2202f), vy3Sq))));
            vy3 = _mm_add_ps(vy3, _mm_mul_ps(vwRes, _mm_add_ps(vyOdd, vyEven)));
        }
        return vy3;
    };

    auto fOta2 = [&](__m128 vxIn, __m128 vg, __m128 vg1, __m128 vG, __m128 vInvLD, __m128 vb) -> __m128 {
        const __m128 vxi = satOta4(vxIn);
        __m128 vq0 = _mm_mul_ps(vg1, vf0), vq1 = _mm_mul_ps(vg1, vf1);
        const __m128 vu0 = _mm_mul_ps(_mm_add_ps(vxi, _mm_mul_ps(vb, _mm_sub_ps(_mm_mul_ps(vg1, vq0), vq1))), vInvLD);
        const __m128 vy0p = _mm_add_ps(_mm_mul_ps(vG, vu0), vq0);
        const __m128 vd0 = _mm_mul_ps(vg1, _mm_sub_ps(vu0, vf0));
        const __m128 vd1 = _mm_mul_ps(vg1, _mm_sub_ps(vy0p, vf1));
        const __m128 vInvRail2 = _mm_set1_ps(1.0f / 4.6f);
        const __m128 vG0 = otaStageG_4v(vd0, vg, vInvRail2);
        const __m128 vG1 = otaStageG_4v(vd1, vg, vInvRail2);
        const __m128 v1mG1 = _mm_sub_ps(vOne, vG1);
        vq0 = _mm_mul_ps(_mm_sub_ps(vOne, vG0), vf0);
        vq1 = _mm_mul_ps(v1mG1, vf1);
        const __m128 vDen = _mm_max_ps(_mm_sub_ps(vOne, _mm_mul_ps(vb, _mm_mul_ps(vG0, v1mG1))), _mm_set1_ps(1e-4f));
        const __m128 vu = _mm_mul_ps(_mm_add_ps(vxi, _mm_mul_ps(vb, _mm_sub_ps(_mm_mul_ps(v1mG1, vq0), vq1))), fastRcp4(vDen));
        const __m128 vv0 = _mm_mul_ps(vG0, _mm_sub_ps(vu, vf0)), vy0 = _mm_add_ps(vv0, vf0);
        vf0 = _mm_add_ps(vy0, vv0);
        const __m128 vv1 = _mm_mul_ps(vG1, _mm_sub_ps(vy0, vf1)), vy1 = _mm_add_ps(vv1, vf1);
        vf1 = _mm_add_ps(vy1, vv1);
        return vy1;
    };

    float yOut[CH][4];
    for (int s = 0; s < CH; ++s) {
        const __m128 vx = _mm_setr_ps(slots[0].xIn[s], slots[1].xIn[s], slots[2].xIn[s], slots[3].xIn[s]);
        const __m128 vRaw = _mm_setr_ps(slots[0].rawOsc[s], slots[1].rawOsc[s], slots[2].rawOsc[s], slots[3].rawOsc[s]);
        const __m128 voct = _mm_setr_ps(slots[0].oct[s], slots[1].oct[s], slots[2].oct[s], slots[3].oct[s]);
        const __m128 vres = _mm_setr_ps(slots[0].res[s], slots[1].res[s], slots[2].res[s], slots[3].res[s]);

        bool filterDirty = false;
        if (_mm_movemask_ps(_mm_cmpeq_ps(voct, prevVoct)) != 0xF) {
            prevVoct = voct;
            const __m128 octClamped = _mm_min_ps(_mm_max_ps(voct, vOctMin), vOctTop);
            vHz0 = _mm_min_ps(_mm_mul_ps(_mm_set1_ps(20.0f), fexp2_4(octClamped)), vHzTop);
            vgBase = tanW4(_mm_min_ps(_mm_mul_ps(vHz0, vPiInvFos), v1p35));
            vg1Base = fastRcp4(_mm_add_ps(vOne, vgBase));
            vGBase = _mm_mul_ps(vgBase, vg1Base);
            const __m128 vG2 = _mm_mul_ps(vGBase, vGBase);
            vG4Base = _mm_mul_ps(vG2, vG2);
            const __m128 vHfU = _mm_mul_ps(_mm_max_ps(_mm_sub_ps(vHz0, _mm_set1_ps(950.0f)), _mm_setzero_ps()),
                                           _mm_set1_ps(1.0f / 2700.0f));
            const __m128 vHfDen = _mm_add_ps(vOne, _mm_mul_ps(vHfU, _mm_add_ps(_mm_set1_ps(0.75f),
                                                                               _mm_mul_ps(_mm_set1_ps(0.35f), vHfU))));
            vHfShape = _mm_mul_ps(vHfU, fastRcp4(vHfDen));
            filterDirty = true;
        }
        if (_mm_movemask_ps(_mm_cmpeq_ps(vres, prevVres)) != 0xF) {
            prevVres = vres;
            if (pole4) {
                const __m128 vwFb = _mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_sub_ps(vres, _mm_set1_ps(0.10f)),
                                                                     _mm_set1_ps(1.0f / 0.35f)), _mm_setzero_ps()), vOne);
                vwRes = _mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_sub_ps(vres, _mm_set1_ps(0.65f)),
                                                         _mm_set1_ps(1.0f / 0.55f)), _mm_setzero_ps()), vOne);
                const __m128 vwUp = _mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_sub_ps(vres, _mm_set1_ps(0.74f)),
                                                                     _mm_set1_ps(1.0f / 0.20f)), _mm_setzero_ps()), vOne);
                const __m128 vwDn = _mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_sub_ps(_mm_set1_ps(1.20f), vres),
                                                                     _mm_set1_ps(1.0f / 0.14f)), _mm_setzero_ps()), vOne);
                vWGbw = _mm_mul_ps(vwUp, vwDn);
                vHopfW = _mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_sub_ps(_mm_set1_ps(1.20f), vres),
                                                          _mm_set1_ps(1.0f / 0.10f)), _mm_setzero_ps()), vOne);
                anyHighQ = (_mm_movemask_ps(_mm_cmpgt_ps(vwRes, _mm_setzero_ps())) != 0);
                vFbCompBase = _mm_mul_ps(vwFb, _mm_sub_ps(_mm_set1_ps(1.85f), _mm_mul_ps(_mm_set1_ps(1.3542f), vwRes)));
                vInvPoleRail = fastRcp4(_mm_add_ps(_mm_set1_ps(4.6f), _mm_mul_ps(_mm_set1_ps(1.34f), vwRes)));
                vOutComp = _mm_add_ps(_mm_set1_ps(1.042f), _mm_mul_ps(_mm_set1_ps(0.42f), vres));
            }
            if (!pole4) {
                const __m128 over = _mm_max_ps(_mm_sub_ps(vres, _mm_set1_ps(0.5858f)), _mm_setzero_ps());
                vOutComp = fastRcp4(_mm_add_ps(vOne, _mm_mul_ps(_mm_set1_ps(0.16f), over)));
            }
            filterDirty = true;
        }
        if (filterDirty) {
            if (pole4) {
                const __m128 vGbwTerm = _mm_mul_ps(vHfShape, vWGbw);
                vKUse = _mm_add_ps(vres, _mm_mul_ps(_mm_set1_ps(0.165f), vGbwTerm));
                const __m128 vHopfArg = _mm_min_ps(_mm_max_ps(_mm_mul_ps(_mm_sub_ps(vKUse, _mm_set1_ps(0.99f)),
                                                                         _mm_set1_ps(1.0f / 0.06f)), _mm_setzero_ps()), vOne);
                const __m128 vHopfRail = _mm_sub_ps(vOne, _mm_mul_ps(_mm_set1_ps(0.52f), _mm_mul_ps(vHopfArg, vHopfW)));
                const __m128 vHfRelief = _mm_sub_ps(vOne, _mm_mul_ps(_mm_set1_ps(0.32f), vGbwTerm));
                vFbCompBaseEff = _mm_mul_ps(_mm_mul_ps(vFbCompBase, vHfRelief), vHopfRail);
                vInvLinDen = fastRcp4(_mm_add_ps(vOne, _mm_mul_ps(vFour, _mm_mul_ps(vKUse, vG4Base))));
            }
            if (!pole4) {
                vKUse = vres;
                vInvLinDen = fastRcp4(_mm_max_ps(_mm_sub_ps(vOne, _mm_mul_ps(vres, _mm_mul_ps(vGBase, vg1Base))),
                                                 _mm_set1_ps(1e-4f)));
            }
        }

        // Track sample-to-sample cutoff slew for oversampled g(t) interpolation and swept-cutoff transient energy.
        const __m128 vUninitMask = _mm_cmplt_ps(vPrevG, _mm_setzero_ps());
        const __m128 vgPrevUse = _mm_or_ps(_mm_and_ps(vUninitMask, vgBase), _mm_andnot_ps(vUninitMask, vPrevG));
        vPrevG = vgBase;
        const __m128 vdg = _mm_sub_ps(vgBase, vgPrevUse);
        const __m128 vAbsDg = _mm_andnot_ps(_mm_set1_ps(-0.0f), vdg);
        const bool hasGInterp = (_mm_movemask_ps(_mm_cmpgt_ps(vAbsDg, _mm_set1_ps(1e-6f))) != 0);
        if (pole4) {
            const __m128 vRelSlew = _mm_mul_ps(vAbsDg, fastRcp4(_mm_add_ps(vgBase, _mm_set1_ps(0.002f))));
            vFbComp = _mm_mul_ps(vFbCompBaseEff, fastRcp4(_mm_add_ps(vOne, _mm_mul_ps(_mm_set1_ps(160.0f), vRelSlew))));
        }

        __m128 vy;
        if (!batchHasAm) {
            auto stepNoAm = [&](__m128 vxs, float alpha) -> __m128 {
                const __m128 vxScaled = _mm_mul_ps(vxs, v1p35);
                if (!hasGInterp) {
                    if (pole4)
                        return _mm_mul_ps(fOta4(vxScaled, vgBase, vg1Base, vGBase, vG4Base, vInvLinDen, vKUse), vInv1p35);
                    return _mm_mul_ps(fOta2(vxScaled, vgBase, vg1Base, vGBase, vInvLinDen, vKUse), vInv1p35);
                }
                const __m128 vgs = _mm_add_ps(vgPrevUse, _mm_mul_ps(_mm_set1_ps(alpha), vdg));
                const __m128 vg1 = fastRcp4(_mm_add_ps(vOne, vgs));
                const __m128 vG = _mm_mul_ps(vgs, vg1);
                const __m128 vG2 = _mm_mul_ps(vG, vG), vG4 = _mm_mul_ps(vG2, vG2);
                if (pole4) {
                    const __m128 vInvLD4 = fastRcp4(_mm_add_ps(vOne, _mm_mul_ps(vFour, _mm_mul_ps(vKUse, vG4))));
                    return _mm_mul_ps(fOta4(vxScaled, vgs, vg1, vG, vG4, vInvLD4, vKUse), vInv1p35);
                }
                const __m128 vInvLD2 = fastRcp4(_mm_max_ps(_mm_sub_ps(vOne, _mm_mul_ps(vKUse, _mm_mul_ps(vG, vg1))), _mm_set1_ps(1e-4f)));
                return _mm_mul_ps(fOta2(vxScaled, vgs, vg1, vG, vInvLD2, vKUse), vInv1p35);
            };
            if (os == 4) {
                __m128 a, b, a0, a1, b0, b1;
                hb1.up(vx, a, b);
                hb2.up(a, a0, a1);
                hb2.up(b, b0, b1);
                a0 = stepNoAm(a0, 0.25f);
                a1 = stepNoAm(a1, 0.50f);
                b0 = stepNoAm(b0, 0.75f);
                b1 = stepNoAm(b1, 1.00f);
                const __m128 da = hb2.down(a0, a1);
                const __m128 db = hb2.down(b0, b1);
                vy = hb1.down(da, db);
            } else if (os == 2) {
                __m128 a, b;
                hb1.up(vx, a, b);
                vy = hb1.down(stepNoAm(a, 0.50f), stepNoAm(b, 1.00f));
            } else {
                vy = stepNoAm(vx, 1.00f);
            }
        } else {
            const __m128 vam = _mm_setr_ps(slots[0].am[s], slots[1].am[s], slots[2].am[s], slots[3].am[s]);
            const __m128 hasAmMask = _mm_cmpgt_ps(vam, _mm_set1_ps(1e-6f));
            const __m128 w1Mask = _mm_cmpneq_ps(_mm_setr_ps((float)slots[0].w1On[s], (float)slots[1].w1On[s],
                                                            (float)slots[2].w1On[s], (float)slots[3].w1On[s]),
                                                _mm_setzero_ps());
            const __m128 vo1 = _mm_setr_ps(slots[0].amO1[s], slots[1].amO1[s], slots[2].amO1[s], slots[3].amO1[s]);
            const __m128 vprev1 = (s == 0)
                ? _mm_setr_ps(slots[0].prevO1, slots[1].prevO1, slots[2].prevO1, slots[3].prevO1)
                : _mm_setr_ps(slots[0].amO1[s - 1], slots[1].amO1[s - 1], slots[2].amO1[s - 1], slots[3].amO1[s - 1]);
            const __m128 vdO1 = _mm_sub_ps(vo1, vprev1);

            auto stepWithAm = [&](__m128 vxs, __m128 vsVal, float alpha) -> __m128 {
                const __m128 modUnit = _mm_or_ps(_mm_and_ps(w1Mask, _mm_mul_ps(_mm_set1_ps(0.5f), _mm_add_ps(vsVal, vOne))),
                                                 _mm_andnot_ps(w1Mask, vOne));
                const __m128 vfm = fexp2_4(_mm_mul_ps(vam, modUnit));
                const __m128 vgsAm = tanW4(_mm_min_ps(_mm_mul_ps(_mm_min_ps(_mm_mul_ps(vHz0, vfm), vHzTop), vPiInvFos), v1p35));
                const __m128 vgsNoAm = _mm_add_ps(vgPrevUse, _mm_mul_ps(_mm_set1_ps(alpha), vdg));
                const __m128 vgs = _mm_or_ps(_mm_and_ps(hasAmMask, vgsAm), _mm_andnot_ps(hasAmMask, vgsNoAm));
                const __m128 vg1 = fastRcp4(_mm_add_ps(vOne, vgs));
                const __m128 vG = _mm_mul_ps(vgs, vg1);
                const __m128 vG2 = _mm_mul_ps(vG, vG), vG4 = _mm_mul_ps(vG2, vG2);
                const __m128 vxScaled = _mm_mul_ps(vxs, v1p35);
                if (pole4) {
                    const __m128 vInvLD4 = fastRcp4(_mm_add_ps(vOne, _mm_mul_ps(vFour, _mm_mul_ps(vKUse, vG4))));
                    return _mm_mul_ps(fOta4(vxScaled, vgs, vg1, vG, vG4, vInvLD4, vKUse), vInv1p35);
                }
                const __m128 vInvLD2 = fastRcp4(_mm_max_ps(_mm_sub_ps(vOne, _mm_mul_ps(vKUse, _mm_mul_ps(vG, vg1))), _mm_set1_ps(1e-4f)));
                return _mm_mul_ps(fOta2(vxScaled, vgs, vg1, vG, vInvLD2, vKUse), vInv1p35);
            };
            if (os == 4) {
                __m128 a, b, a0, a1, b0, b1;
                hb1.up(vx, a, b);
                hb2.up(a, a0, a1);
                hb2.up(b, b0, b1);
                a0 = stepWithAm(a0, _mm_add_ps(vprev1, _mm_mul_ps(_mm_set1_ps(0.25f), vdO1)), 0.25f);
                a1 = stepWithAm(a1, _mm_add_ps(vprev1, _mm_mul_ps(_mm_set1_ps(0.50f), vdO1)), 0.50f);
                b0 = stepWithAm(b0, _mm_add_ps(vprev1, _mm_mul_ps(_mm_set1_ps(0.75f), vdO1)), 0.75f);
                b1 = stepWithAm(b1, vo1, 1.00f);
                const __m128 da = hb2.down(a0, a1);
                const __m128 db = hb2.down(b0, b1);
                vy = hb1.down(da, db);
            } else if (os == 2) {
                __m128 a, b;
                hb1.up(vx, a, b);
                const __m128 mid = _mm_mul_ps(_mm_set1_ps(0.5f), _mm_add_ps(vprev1, vo1));
                vy = hb1.down(stepWithAm(a, mid, 0.50f), stepWithAm(b, vo1, 1.00f));
            } else {
                vy = stepWithAm(vx, vo1, 1.00f);
            }
        }

        vy = _mm_add_ps(_mm_mul_ps(vy, vOutComp), _mm_mul_ps(_mm_set1_ps(3e-5f), vRaw));
        _mm_storeu_ps(yOut[s], vy);
    }

    float fOut0[4], fOut1[4], fOut2[4], fOut3[4], prevGOut[4];
    _mm_storeu_ps(fOut0, flushDn4(vf0));
    _mm_storeu_ps(fOut1, flushDn4(vf1));
    _mm_storeu_ps(fOut2, flushDn4(vf2));
    _mm_storeu_ps(fOut3, flushDn4(vf3));
    _mm_storeu_ps(prevGOut, vPrevG);
    for (int c = 0; c < count; ++c) {
        slots[c].v->f[0] = fOut0[c];
        slots[c].v->f[1] = fOut1[c];
        slots[c].v->f[2] = fOut2[c];
        slots[c].v->f[3] = fOut3[c];
        slots[c].v->prevG = prevGOut[c];
    }
    if (os >= 2)
        hb1.flushAndStore(hb1Ptrs, count);
    else {
        for (int c = 0; c < count; ++c)
            slots[c].v->os1.flush();
    }
    if (os == 4)
        hb2.flushAndStore(hb2Ptrs, count);
    else {
        for (int c = 0; c < count; ++c)
            slots[c].v->os2.flush();
    }

    float yLowOut[CH][4] = {};
    if (anyFilterBody) {
        for (int c = 0; c < count; ++c) {
            if (!slots[c].filterBody)
                continue;
            openam_unison::Body &body = slots[c].v->body;
            if (slots[c].splitLow) {
                for (int s = 0; s < CH; ++s)
                    yOut[s][c] = body.processSplit(yOut[s][c], yLowOut[s][c]);
            } else {
                for (int s = 0; s < CH; ++s)
                    yOut[s][c] = body.process(yOut[s][c]);
            }
        }
    }

    const __m128 vVcaOutScale = _mm_set1_ps(VOICE_GAIN * 0.9f);
    const __m128 vVcaPed = _mm_setr_ps(slots[0].vcaPed, slots[1].vcaPed, slots[2].vcaPed, slots[3].vcaPed);
    const __m128 vSplitMask = _mm_cmpneq_ps(_mm_setr_ps((float)slots[0].splitLow, (float)slots[1].splitLow,
                                                        (float)slots[2].splitLow, (float)slots[3].splitLow),
                                            _mm_setzero_ps());
    const __m128 vPedHi = _mm_andnot_ps(vSplitMask, vVcaPed);
    const __m128 vPedLo = _mm_and_ps(vSplitMask, vVcaPed);
    for (int s = 0; s < CH; ++s) {
        const __m128 vy = _mm_add_ps(_mm_loadu_ps(yOut[s]), vPedHi);
        const __m128 vgs = _mm_setr_ps(slots[0].gainScale[s], slots[1].gainScale[s],
                                       slots[2].gainScale[s], slots[3].gainScale[s]);
        const __m128 vout = _mm_mul_ps(vcaSat4(_mm_mul_ps(vy, vgs)), vVcaOutScale);
        const __m128 vgl = _mm_setr_ps(slots[0].gl[s], slots[1].gl[s], slots[2].gl[s], slots[3].gl[s]);
        const __m128 vgr = _mm_setr_ps(slots[0].gr[s], slots[1].gr[s], slots[2].gr[s], slots[3].gr[s]);
        float pL[4], pR[4], outArr[4];
        _mm_storeu_ps(pL, _mm_mul_ps(vout, vgl));
        _mm_storeu_ps(pR, _mm_mul_ps(vout, vgr));
        if (s == CH - 1)
            _mm_storeu_ps(outArr, vout);
        if (!anySplitLow) {
            for (int c = 0; c < count; ++c) {
                Lo[s] += pL[c];
                Ro[s] += pR[c];
            }
            if (s == CH - 1) {
                for (int c = 0; c < count; ++c)
                    slots[c].v->lastOut = outArr[c];
            }
        } else {
            const __m128 vyLo = _mm_add_ps(_mm_loadu_ps(yLowOut[s]), vPedLo);
            const __m128 voutLo = _mm_mul_ps(vcaSat4(_mm_mul_ps(vyLo, vgs)), vVcaOutScale);
            const __m128 vglLo = _mm_setr_ps(slots[0].glLo[s], slots[1].glLo[s], slots[2].glLo[s], slots[3].glLo[s]);
            const __m128 vgrLo = _mm_setr_ps(slots[0].grLo[s], slots[1].grLo[s], slots[2].grLo[s], slots[3].grLo[s]);
            float pLoL[4], pLoR[4], outLoArr[4];
            _mm_storeu_ps(pLoL, _mm_mul_ps(voutLo, vglLo));
            _mm_storeu_ps(pLoR, _mm_mul_ps(voutLo, vgrLo));
            if (s == CH - 1)
                _mm_storeu_ps(outLoArr, voutLo);
            for (int c = 0; c < count; ++c) {
                if (slots[c].splitLow) {
                    Lo[s] += pL[c] + pLoL[c];
                    Ro[s] += pR[c] + pLoR[c];
                } else {
                    Lo[s] += pL[c];
                    Ro[s] += pR[c];
                }
            }
            if (s == CH - 1) {
                for (int c = 0; c < count; ++c)
                    slots[c].v->lastOut = slots[c].splitLow ? (outArr[c] + outLoArr[c]) : outArr[c];
            }
        }
    }

    for (int c = 0; c < count; ++c) {
        if (slots[c].retireAfter) {
            Voice &v = *slots[c].v;
            for (auto &e : v.e) {
                e.v = 0.0;
                e.st = ES_IDLE;
            }
            if (!v.gate)
                v.layer = -1;
        }
    }
#else
    (void)layer;
    (void)slots;
    (void)count;
    (void)Lo;
    (void)Ro;
#endif
}

bool Engine::voiceChunk(Voice &v, float *Lo, float *Ro)
{
    Layer &ly = L_[v.layer];
    const int16_t *P = ly.P;
    const float dt = (float)CH * isr;
    /* keeps the Noise source level per hertz the same at any sample rate */
    const float noiseModScale = sqrtSrRatio;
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
    bool fastUsesNoise = false;
    for (int fi = 0; fi < nFast; fi++) {
        if (fast[fi].src >= MS_LFO1 && fast[fi].src <= MS_LFO4)
            lfoFast[fast[fi].src - MS_LFO1] = true;
        else if (fast[fi].src == MS_NOISE)
            fastUsesNoise = true;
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
        v.dr1 += (v.dt1 - v.dr1) * slopKd;
        v.dr2 += (v.dt2 - v.dr2) * slopKd;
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
        float ka = v.smOk ? cutSmoothKa : 1.0f;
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
    const float noiseSrScale = sqrtSrRatio * (prog.fromP08 ? 2.0f : 1.0f);
    const float baseO1Pitch = k1 + (float)(P[L_O1_FREQ] - 24) + (P[L_O1_FINE] - 50) * 0.01f + uniDet * 0.01f + bendS;
    const float baseO2Pitch = k2 + (float)(P[L_O2_FREQ] - 24) + (P[L_O2_FINE] - 50) * 0.01f + uniDet * 0.01f + bendS;
    float cacheN1 = -1e9f, cacheN2 = -1e9f, cacheRes = -1e9f;
    float cacheInc1 = 0.0f, cacheInc2 = 0.0f, cacheResOut = 0.0f;
    float slowSl1 = 0.0f, slowSl2 = 0.0f;
    auto evalTargets = [&](const float *dm, float *outTgt, Wave &ow1, Wave &ow2, float *outN1 = nullptr) {
        float srRaw = clampf(slopRawBase + dm[MD_SLOP], 0.0f, 127.0f);
        float srCents = prog.fromP08 ? minf(srRaw, 14.0f) : srRaw * (14.0f / 127.0f);
        float sl1 = srCents > 0.0f ? (v.dr1 + 0.62f * v.ds1 * srCents) * vintageDriftScale : 0.0f;
        float sl2 = srCents > 0.0f ? (v.dr2 + 0.62f * v.ds2 * srCents) * vintageDriftScale : 0.0f;
        slowSl1 = sl1;
        slowSl2 = sl2;
        float n1Val = baseO1Pitch + sl1 * 0.01f + dm[MD_OSC1_FREQ] + dm[MD_OSC_FREQ];
        if (outN1 != nullptr)
            *outN1 = n1Val;
        float n2Val = baseO2Pitch + sl2 * 0.01f + dm[MD_OSC2_FREQ] + dm[MD_OSC_FREQ];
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
    bool fastW1 = false, fastW2 = false, fastPitch1 = false, fastSlop = false;
    for (int fi = 0; fi < nFast; fi++) {
        switch (fast[fi].dst) {
        case MD_OSC1_FREQ: fastSmMask |= 1u << SM_INC1; fastPitch1 = true; break;
        case MD_OSC2_FREQ: fastSmMask |= 1u << SM_INC2; break;
        case MD_OSC_FREQ:
            fastSmMask |= (1u << SM_INC1) | (1u << SM_INC2);
            fastPitch1 = true;
            break;
        case MD_SLOP:
            fastSmMask |= (1u << SM_INC1) | (1u << SM_INC2);
            fastPitch1 = true;
            fastSlop = true;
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
    const bool splitLow = filterBody && v.uniCount == 2 && std::fabs(uniPanOff) > 1e-6f;
    const bool g1Silent = cur[SM_G1] == 0.0f && stp[SM_G1] == 0.0f && !(fastSmMask & (1u << SM_G1));
    const bool subSilent = cur[SM_GS] == 0.0f && stp[SM_GS] == 0.0f && !(fastSmMask & (1u << SM_GS));
    const bool g2Silent = cur[SM_G2] == 0.0f && stp[SM_G2] == 0.0f && !(fastSmMask & (1u << SM_G2));
    const bool o1ShapeOff = w1.shape == SH_OFF && !fastW1;
    const bool o2ShapeOff = w2.shape == SH_OFF && !fastW2;
    const bool noiseSilent = cur[SM_GN] == 0.0f && stp[SM_GN] == 0.0f && !(fastSmMask & (1u << SM_GN)) && !fastUsesNoise;
    const bool cannotSelfOsc = cur[SM_RES] < 0.60f && tgt[SM_RES] < 0.60f && !(fastSmMask & (1u << SM_RES));
    const bool hasOscOrNoise = (!o1ShapeOff && !g1Silent) || (!o2ShapeOff && !g2Silent) || !subSilent || !noiseSilent;
    const bool maySelfOsc = pole4 && (cur[SM_RES] > 0.91f || tgt[SM_RES] > 0.91f || (fastSmMask & (1u << SM_RES)));
    // PA397 VCA control-voltage bias pedestal (~-28 dB vs saw peak), differentiated by the 8.8 Hz coupling HPF into fast-attack thump.
    const float vcaPed = (hasOscOrNoise || maySelfOsc) ? 0.0175f : 0.0f;

    if (v.fade >= 1.0f && o1ShapeOff && !v.o1.r.active && ((o2ShapeOff && !v.o2.r.active) || g2Silent)
        && subSilent && noiseSilent && cannotSelfOsc
        && (std::fabs(v.f[0]) + std::fabs(v.f[1]) + std::fabs(v.f[2]) + std::fabs(v.f[3]) < 1e-8f)
        && (!filterBody || (std::fabs(v.body.band) + std::fabs(v.body.low)
                            + std::fabs(v.body.subBand) + std::fabs(v.body.subLow) < 1e-8f))) {
        if (v.subR.active)
            v.subR.clear();
        if (v.o2.r.active)
            v.o2.r.clear();
        for (int s = 0; s < CH; s++) {
            for (int lfk = 0; lfk < 4; lfk++) {
                if (!lfoFast[lfk])
                    continue;
                v.lph[lfk] += lfoInc[lfk];
                if (v.lph[lfk] >= 1.0f) {
                    v.lph[lfk] = v.lph[lfk] < 2.0f ? v.lph[lfk] - 1.0f : v.lph[lfk] - fastFloorF(v.lph[lfk]);
                    v.lsh[lfk] = rndF(v.seed);
                }
            }
            for (int i = 0; i < 3; i++)
                envStepSample(v.e[i], i, v, P, et[i], ek[i]);
        }
        const float ph1 = v.o1.ph + ((float)CH * cur[SM_INC1] + (0.5f * (float)(CH * (CH + 1))) * stp[SM_INC1]);
        const int wraps1 = (int)fastFloorF(ph1);
        v.o1.ph = ph1 - (float)wraps1;
        if (wraps1 & 1)
            v.flip = -v.flip;
        const float ph2 = v.o2.ph + ((float)CH * cur[SM_INC2] + (0.5f * (float)(CH * (CH + 1))) * stp[SM_INC2]);
        v.o2.ph = ph2 - fastFloorF(ph2);
        v.f[0] = v.f[1] = v.f[2] = v.f[3] = 0.0f;
        v.prevO1 = 0.0f;
        v.prevG = -1.0f;
        v.lastOut = 0.0f;
        v.noiseLp = 0.0f;
        if (v.os1.dp != 0.0f || v.os1.u[0][0] != 0.0f || v.os1.d[0][0] != 0.0f) {
            v.os1 = {};
            v.os2 = {};
        }
        if (filterBody)
            v.body.band = v.body.low = v.body.subBand = v.body.subLow = 0.0f;
        if (nFast > 0)
            std::memcpy(v.dst, slowDst, sizeof v.dst);
        if (v.e[1].st == ES_REL && v.e[1].v <= 0.0 && !v.pend && P[L_VCA_LEVEL] == 0) {
            for (auto &e : v.e) {
                e.v = 0.0;
                e.st = ES_IDLE;
            }
            if (!v.gate)
                v.layer = -1;
        }
        return false;
    }

    if (subSilent && v.subR.active)
        v.subR.clear();
    const bool skipO2 = !sync && v.fade >= 1.0f && (g2Silent || (o2ShapeOff && !v.o2.r.active));
    if (skipO2) {
        if (v.o2.r.active)
            v.o2.r.clear();
        const float ph2 = v.o2.ph + ((float)CH * cur[SM_INC2] + (0.5f * (float)(CH * (CH + 1))) * stp[SM_INC2]);
        v.o2.ph = ph2 - fastFloorF(ph2);
    }
    const float invTgtInc1 = ((fastSmMask & (1u << SM_INC1)) && tgt[SM_INC1] > 0.0f) ? (1.0f / tgt[SM_INC1]) : 0.0f;
    const float invTgtInc2 = ((fastSmMask & (1u << SM_INC2)) && !skipO2 && tgt[SM_INC2] > 0.0f) ? (1.0f / tgt[SM_INC2]) : 0.0f;
    const float maxGn = 0.6f * noiseSrScale;
    const float minRes = pole4 ? 0.0f : reso2(0.0f);
    const float maxRes = pole4 ? 1.22f : reso2(1.0f);
    const float steal = isr * (1.0f / 0.0045f);
    /* the filter's rate: HIGH 4x, ECO 2x, or qualityOverride 0=1x / 1=2x / 2=4x */
    int os = qualityOverride == 0 ? 1 : (qualityOverride == 1 ? 2 : (qualityOverride == 2 ? 4 : (quality ? 4 : 2)));
    if (sr > 80000.0f && os > 1)
        os /= 2;
    if (sr > 160000.0f)
        os = 1;
    const float fos = sr * (float)os, piInvFos = PI / fos, wmax = 0.42f * fos;
    const float octTop = (164.0f - cut20) / 12.0f, hzTop = minf(20.0f * fexp2(octTop), wmax);

    float cachedPan = 99.0f, gl = 1.0f, gr = 1.0f, glLo = 1.0f, grLo = 1.0f;
    float cachedOct = -1e9f, cachedHz0 = 20.0f, cachedGBase = 0.0f, cachedHfShape = 0.0f;
    float cachedG1Base = 1.0f, cachedGBigBase = 0.0f, cachedG4Base = 0.0f;
    float cachedFilterRes = -1e9f, cachedWRes = 0.0f, cachedWGbw = 0.0f, cachedHopfW = 0.0f;
    float cachedFbCompBase = 1.85f, cachedFbCompBaseEff = 1.85f, cachedFbComp = 1.85f;
    float cachedKUse = 0.0f, cachedInvPoleRail = 1.0f / 4.6f;
    float cachedOutComp = 1.0f, cachedInvLinDen = 1.0f;

    /* unified ZDF PA397 OTA filter: 4-pole ladder or 2-pole tapped from stages 1..2 with bandpass feedback */
    auto fOta = [&](float xIn, float g, float g1, float G, float G4, float invLinDen, float k) {
        const float xi = satOta(xIn);
        if (!pole4) {
            const float f0 = v.f[0], f1 = v.f[1];
            const float b = k;
            float q0 = g1 * f0, q1 = g1 * f1;
            const float u0 = (xi + b * (g1 * q0 - q1)) * invLinDen;
            const float y0p = G * u0 + q0;
            const float dArr[4] = {g1 * (u0 - f0), g1 * (y0p - f1), 0.0f, 0.0f};
            float GArr[4];
            otaStageG4(dArr, g, 1.0f / 4.6f, GArr);
            const float G0 = GArr[0], G1 = GArr[1];
            q0 = (1.0f - G0) * f0;
            q1 = (1.0f - G1) * f1;
            const float u = (xi + b * ((1.0f - G1) * q0 - q1)) * fastRcp(maxf(1.0f - b * G0 * (1.0f - G1), 1e-4f));
            const float v0 = G0 * (u - f0), y0 = v0 + f0;
            v.f[0] = y0 + v0;
            const float v1 = G1 * (y0 - f1), y1 = v1 + f1;
            v.f[1] = y1 + v1;
            return y1;
        }
        const float f0 = v.f[0], f1 = v.f[1], f2 = v.f[2], f3 = v.f[3];
        const float S = g1 * (G * (G * (G * f0 + f1) + f2) + f3);
        const float y3Lin = (G4 * xi + S) * invLinDen;
        const float kEff = k * fastRcp(1.0f + cachedFbComp * y3Lin * y3Lin);
        const float u0 = (xi - 4.0f * kEff * S) * fastRcp(1.0f + 4.0f * kEff * G4);
        const float y0p = G * u0 + g1 * f0;
        const float y1p = G * y0p + g1 * f1;
        const float y2p = G * y1p + g1 * f2;
        const float dArr[4] = {g1 * (u0 - f0), g1 * (y0p - f1), g1 * (y1p - f2), g1 * (y2p - f3)};
        float GArr[4];
        otaStageG4(dArr, g, cachedInvPoleRail, GArr);
        const float G0 = GArr[0], G1 = GArr[1], G2s = GArr[2], G3 = GArr[3];
        const float q0 = (1.0f - G0) * f0, q1 = (1.0f - G1) * f1;
        const float q2 = (1.0f - G2s) * f2, q3 = (1.0f - G3) * f3;
        const float Q = G3 * (G2s * (G1 * q0 + q1) + q2) + q3;
        const float u = (xi - 4.0f * kEff * Q) * fastRcp(1.0f + 4.0f * kEff * G0 * G1 * G2s * G3);
        const float v0 = G0 * (u - f0), y0 = v0 + f0;
        v.f[0] = y0 + v0;
        const float v1 = G1 * (y0 - f1), y1 = v1 + f1;
        v.f[1] = y1 + v1;
        const float v2 = G2s * (y1 - f2), y2 = v2 + f2;
        v.f[2] = y2 + v2;
        const float v3 = G3 * (y2 - f3);
        float y3 = v3 + f3;
        v.f[3] = y3 + v3;
        if (cachedWRes <= 0.0f)
            return y3;
        // High-Q output buffer OTA asymmetry and soft saturation (~-29 dBc H2, ~-31 dBc H3 at full resonance)
        // applied outside the 4-pole phase loop so self-oscillation pitch stays exact across octaves.
        const float y3Sq = y3 * y3;
        const float yOdd = 1.205f * softT(y3 * (1.0f / 1.205f)) - y3;
        const float yEven = 0.0939f * y3Sq * fastRcp(1.0f + 0.2202f * y3Sq);
        return y3 + cachedWRes * (yOdd + yEven);
    };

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
                float sl1 = slowSl1, sl2 = slowSl2;
                if (fastSlop) {
                    const float srRaw = clampf(slopRawBase + sd[MD_SLOP], 0.0f, 127.0f);
                    const float srCents = prog.fromP08 ? minf(srRaw, 14.0f) : srRaw * (14.0f / 127.0f);
                    sl1 = srCents > 0.0f ? (v.dr1 + 0.62f * v.ds1 * srCents) * vintageDriftScale : 0.0f;
                    sl2 = srCents > 0.0f ? (v.dr2 + 0.62f * v.ds2 * srCents) * vintageDriftScale : 0.0f;
                }
                if (fastSmMask & (1u << SM_INC1)) {
                    const float n1Val = baseO1Pitch + sl1 * 0.01f + sd[MD_OSC1_FREQ] + sd[MD_OSC_FREQ];
                    if (fastPitch1)
                        v.n1 = n1Val;
                    if (n1Val != cacheN1) {
                        cacheN1 = n1Val;
                        cacheInc1 = minf(440.0f * fexp2((clampf(n1Val, 0.0f, 120.0f) - 69.0f) * (1.0f / 12.0f)) * isr, 0.45f);
                    }
                    cur[SM_INC1] = invTgtInc1 > 0.0f ? minf(slowCur[SM_INC1] * (cacheInc1 * invTgtInc1), 0.45f) : cacheInc1;
                }
                if ((fastSmMask & (1u << SM_INC2)) && !skipO2) {
                    const float n2Val = baseO2Pitch + sl2 * 0.01f + sd[MD_OSC2_FREQ] + sd[MD_OSC_FREQ];
                    if (n2Val != cacheN2) {
                        cacheN2 = n2Val;
                        cacheInc2 = minf(440.0f * fexp2((clampf(n2Val, 0.0f, 120.0f) - 69.0f) * (1.0f / 12.0f)) * isr, 0.45f);
                    }
                    cur[SM_INC2] = invTgtInc2 > 0.0f ? minf(slowCur[SM_INC2] * (cacheInc2 * invTgtInc2), 0.45f) : cacheInc2;
                }
                if (fastW1) {
                    float mw1 = (float)P[L_O1_SHMOD] + 0.25f * (sd[MD_OSC1_SHAPE] + sd[MD_OSC_SHAPE]);
                    const int sh1 = shapeOf(P[L_O1_SHAPE], mw1);
                    w1.set(sh1, mw1 * (1.0f / 99.0f));
                }
                if (fastW2 && !skipO2) {
                    float mw2 = (float)P[L_O2_SHMOD] + 0.25f * (sd[MD_OSC2_SHAPE] + sd[MD_OSC_SHAPE]);
                    const int sh2 = shapeOf(P[L_O2_SHAPE], mw2);
                    w2.set(sh2, mw2 * (1.0f / 99.0f));
                }
                if (fastSmMask & (1u << SM_G1)) {
                    const float mix = clampf((float)P[L_OSC_MIX] + sd[MD_OSC_MIX], 0.0f, 127.0f) * (1.0f / 127.0f);
                    cur[SM_G1] = clampf(slowCur[SM_G1] + (0.5f * (1.0f - mix) - tgt[SM_G1]), 0.0f, 0.5f);
                    cur[SM_G2] = clampf(slowCur[SM_G2] + (0.5f * mix - tgt[SM_G2]), 0.0f, 0.5f);
                }
                if (fastSmMask & (1u << SM_GS)) {
                    const float fgs = 0.168f * clampf((float)P[L_SUB] + sd[MD_SUB], 0.0f, 127.0f) * (1.0f / 127.0f);
                    cur[SM_GS] = clampf(slowCur[SM_GS] + (fgs - tgt[SM_GS]), 0.0f, 0.168f);
                }
                if (fastSmMask & (1u << SM_GN)) {
                    const float fgn = 0.6f * clampf((float)P[L_NOISE] + sd[MD_NOISE], 0.0f, 127.0f) * (1.0f / 127.0f) * noiseSrScale;
                    cur[SM_GN] = clampf(slowCur[SM_GN] + (fgn - tgt[SM_GN]), 0.0f, maxGn);
                }
                if (fastSmMask & (1u << SM_CUT)) {
                    const float cutU = v.kCut + (sd[MD_CUTOFF] + 127.0f * ctl[6]) * (164.0f / 120.0f);
                    cur[SM_CUT] = slowCur[SM_CUT] + (cutU * (10.0f / 164.0f) + keyTrack - tgt[SM_CUT]);
                }
                if (fastSmMask & (1u << SM_ENV)) {
                    const float famt = velAmt((float)(P[L_FENV_AMT] - 127) + sd[MD_FENV_AMT] + sd[MD_ENV_AMT], P[L_FVEL], v.vel);
                    cur[SM_ENV] = slowCur[SM_ENV] + (famt * (0.96f / 12.0f) - tgt[SM_ENV]);
                }
                if (fastSmMask & (1u << SM_RES)) {
                    const float resNorm = clampf(v.kRes + sd[MD_RESO], 0.0f, 127.0f) * (1.0f / 127.0f);
                    if (resNorm != cacheRes) {
                        cacheRes = resNorm;
                        cacheResOut = pole4 ? clampf(reso4(resNorm) * calResScaled, 0.0f, 1.22f)
                                            : reso2(clampf(resNorm * calResScaled, 0.0f, 1.0f));
                    }
                    cur[SM_RES] = clampf(slowCur[SM_RES] + (cacheResOut - tgt[SM_RES]), minRes, maxRes);
                }
                if (fastSmMask & (1u << SM_AM)) {
                    const float fam = clampf((float)P[L_AUDIOMOD] + sd[MD_AUDIOMOD], 0.0f, 127.0f) * (1.0f / 127.0f);
                    cur[SM_AM] = clampf(slowCur[SM_AM] + (fam - tgt[SM_AM]), 0.0f, 1.0f);
                }
                if (fastSmMask & (1u << SM_AMT)) {
                    const float famtA = clampf((float)P[L_AENV_AMT] + sd[MD_AENV_AMT] + sd[MD_ENV_AMT] + (float)P[L_AVEL] * v.vel, 0.0f, 127.0f) * (1.0f / 127.0f);
                    cur[SM_AMT] = clampf(slowCur[SM_AMT] + (famtA - tgt[SM_AMT]), 0.0f, 1.0f);
                }
                if (fastSmMask & (1u << SM_BASE)) {
                    const float fbase = clampf(((float)P[L_VCA_LEVEL] + sd[MD_VCA]) * (1.0f / 127.0f), 0.0f, 1.0f);
                    cur[SM_BASE] = clampf(slowCur[SM_BASE] + (fbase - tgt[SM_BASE]), 0.0f, 1.0f);
                }
                if (fastSmMask & (1u << SM_PAN)) {
                    const float pan = (P[L_PAN_MODE] == 0)
                                          ? panSlot * clampf((float)P[L_PAN_SPREAD] + sd[MD_PAN], 0.0f, 127.0f) * (1.0f / 127.0f)
                                          : panSlot * (float)P[L_PAN_SPREAD] * (1.0f / 127.0f) + sd[MD_PAN] * (1.0f / 127.0f);
                    const float fpan = clampf(pan + uniPanOff + panSlot * stereoVoiceSpread, -1.0f, 1.0f);
                    cur[SM_PAN] = clampf(slowCur[SM_PAN] + (fpan - tgt[SM_PAN]), -1.0f, 1.0f);
                }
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
        float o2 = skipO2 ? 0.0f : v.o2.tick(tab, w2, cur[SM_INC2], -1.0f, wr2, wd2);
        float o1 = v.o1.tick(tab, w1, cur[SM_INC1], sync && wr2 ? wd2 : -1.0f, wr1, wd1);
        /* the sub: a square an octave under oscillator 1, its edges band-limited as the oscillators' */
        if (wr1) {
            v.flip = -v.flip;
            if (!subSilent)
                v.subR.add(tab, 2.0f * v.flip, minf(wd1, 0.999f), 0);
        }
        float sub = subSilent ? 0.0f : v.subR.out(v.flip);
        float rawOsc = cur[SM_G1] * o1 + cur[SM_G2] * o2 + cur[SM_GS] * sub;
        float x = rawOsc + (cur[SM_GN] * 0.872f + 2e-5f) * nSample;

        /* the low-pass, 2x/4x oversampled with exponential AUDIO MOD interpolated per substep */
        const float oct = cur[SM_CUT] + cur[SM_ENV] * (float)v.e[0].v;
        const float res = cur[SM_RES];
        bool filterDirty = false;
        if (oct != cachedOct) {
            cachedOct = oct;
            cachedHz0 = minf(20.0f * fexp2(clampf(oct, -1.5f, octTop)), hzTop);
            cachedGBase = tanW(minf(cachedHz0 * piInvFos, 1.35f));
            cachedG1Base = fastRcp(1.0f + cachedGBase);
            cachedGBigBase = cachedGBase * cachedG1Base;
            const float G2 = cachedGBigBase * cachedGBigBase;
            cachedG4Base = G2 * G2;
            const float hfU = maxf(cachedHz0 - 950.0f, 0.0f) * (1.0f / 2700.0f);
            cachedHfShape = hfU * fastRcp(1.0f + hfU * (0.75f + 0.35f * hfU));
            filterDirty = true;
        }
        if (res != cachedFilterRes) {
            cachedFilterRes = res;
            if (pole4) {
                const float wFb = clampf((res - 0.10f) * (1.0f / 0.35f), 0.0f, 1.0f);
                cachedWRes = clampf((res - 0.65f) * (1.0f / 0.55f), 0.0f, 1.0f);
                cachedWGbw = clampf((res - 0.74f) * (1.0f / 0.20f), 0.0f, 1.0f)
                           * clampf((1.20f - res) * (1.0f / 0.14f), 0.0f, 1.0f);
                cachedHopfW = clampf((1.20f - res) * (1.0f / 0.10f), 0.0f, 1.0f);
                cachedFbCompBase = wFb * (1.85f - 1.3542f * cachedWRes);
                cachedInvPoleRail = fastRcp(4.6f + 1.34f * cachedWRes);
                cachedOutComp = 1.042f + 0.42f * res;
            }
            if (!pole4)
                cachedOutComp = fastRcp(1.0f + 0.16f * maxf(res - 0.5858f, 0.0f));
            filterDirty = true;
        }
        if (filterDirty) {
            if (pole4) {
                const float gbwTerm = cachedHfShape * cachedWGbw;
                cachedKUse = res + 0.165f * gbwTerm;
                const float hopfRail = 1.0f - 0.52f * clampf((cachedKUse - 0.99f) * (1.0f / 0.06f), 0.0f, 1.0f) * cachedHopfW;
                cachedFbCompBaseEff = cachedFbCompBase * (1.0f - 0.32f * gbwTerm) * hopfRail;
                cachedInvLinDen = fastRcp(1.0f + 4.0f * cachedKUse * cachedG4Base);
            }
            if (!pole4) {
                cachedKUse = res;
                cachedInvLinDen = fastRcp(maxf(1.0f - res * cachedGBigBase * cachedG1Base, 1e-4f));
            }
        }
        const float gPrev = v.prevG < 0.0f ? cachedGBase : v.prevG;
        v.prevG = cachedGBase;
        const float dg = cachedGBase - gPrev;
        const float absDg = std::fabs(dg);
        const bool hasGInterp = absDg > 1e-6f;
        if (pole4) {
            const float relSlew = absDg * fastRcp(cachedGBase + 0.002f);
            cachedFbComp = cachedFbCompBaseEff * fastRcp(1.0f + 160.0f * relSlew);
        }
        const float hz0 = cachedHz0;
        const float am = cur[SM_AM];
        const bool hasAm = am > 1e-6f;
        auto stepSub = [&](float xs, float sVal, float alpha) {
            float gs = cachedGBase, g1 = cachedG1Base, G = cachedGBigBase, G4 = cachedG4Base, invLinDen = cachedInvLinDen;
            if (hasAm) {
                const float fm = fexp2(am * (w1.shape != SH_OFF ? 0.5f * (sVal + 1.0f) : 1.0f));
                gs = tanW(minf(minf(hz0 * fm, hzTop) * piInvFos, 1.35f));
            }
            if (!hasAm && hasGInterp)
                gs = gPrev + alpha * dg;
            if (hasAm || hasGInterp) {
                g1 = fastRcp(1.0f + gs);
                G = gs * g1;
                if (pole4) {
                    const float G2 = G * G;
                    G4 = G2 * G2;
                    invLinDen = fastRcp(1.0f + 4.0f * cachedKUse * G4);
                }
                if (!pole4)
                    invLinDen = fastRcp(maxf(1.0f - cachedKUse * G * g1, 1e-4f));
            }
            return fOta(xs * 1.35f, gs, g1, G, G4, invLinDen, cachedKUse) * (1.0f / 1.35f);
        };
        float prev1 = v.prevO1;
        v.prevO1 = o1;
        float y;
        if (os == 4) {
            float a, b, a0, a1, b0, b1;
            v.os1.up(x, a, b);
            v.os2.up(a, a0, a1);
            v.os2.up(b, b0, b1);
            a0 = stepSub(a0, prev1 + 0.25f * (o1 - prev1), 0.25f);
            a1 = stepSub(a1, prev1 + 0.50f * (o1 - prev1), 0.50f);
            b0 = stepSub(b0, prev1 + 0.75f * (o1 - prev1), 0.75f);
            b1 = stepSub(b1, o1, 1.00f);
            float da = v.os2.down(a0, a1);
            float db = v.os2.down(b0, b1);
            y = v.os1.down(da, db);
        } else if (os == 2) {
            float a, b;
            v.os1.up(x, a, b);
            float fa = stepSub(a, 0.5f * (prev1 + o1), 0.50f);
            float fb = stepSub(b, o1, 1.00f);
            y = v.os1.down(fa, fb);
        } else {
            y = stepSub(x, o1, 1.00f);
        }
        y *= cachedOutComp;
        /* PA397 on-chip DCO-to-VCA oscillator bleed (~-90 dB, preserving 24 dB/oct filter stopband) */
        y += 3e-5f * rawOsc;

        float yLow = 0.0f;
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
            const float outLo = vcaSat((yLow + vcaPed) * gainScale) * (VOICE_GAIN * 0.9f);
            v.lastOut = outHi + outLo;
            const float p0 = cur[SM_PAN];
            if (std::fabs(p0 - cachedPan) > 1e-6f) {
                panGains(p0, gl, gr);
                panGains(clampf(p0 - uniPanOff, -1.0f, 1.0f), glLo, grLo);
                cachedPan = p0;
            }
            Lo[s] += outHi * gl + outLo * glLo;
            Ro[s] += outHi * gr + outLo * grLo;
            continue;
        }
        float out = vcaSat((y + vcaPed) * gainScale) * (VOICE_GAIN * 0.9f);
        v.lastOut = out;
        float p0 = cur[SM_PAN];
        if (std::fabs(p0 - cachedPan) > 1e-6f) {
            panGains(p0, gl, gr);
            cachedPan = p0;
        }
        Lo[s] += out * gl;
        Ro[s] += out * gr;
    }
    if (o2ShapeOff && !skipO2 && !handedOff && v.fade >= 1.0f)
        v.o2.r.active = false;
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
    return true;
}

/* ------------------------------------------------------------------ render --- */
void Engine::chunk(bool wantLayerOuts)
{
    const float dt = (float)CH * isr;
    /* estimate: the wheels, the pressure and the pedals glide (5 ms): no steps in the pitch, no crackle in a filter */
    {
        const float in[7] = {bendV, mwV, prV, brV, ftV, exV, brightV};
        for (int i = 0; i < 7; i++)
            ctl[i] = flushDn(ctl[i] + (in[i] - ctl[i]) * ctlK);
    }
    for (int l = 0; l < 2; l++) {
        Layer &ly = L_[l];
        std::memset(bufL[l], 0, sizeof bufL[l]);
        std::memset(bufR[l], 0, sizeof bufR[l]);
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
                    ly.lfoPh[k] -= fastFloorF(ly.lfoPh[k]);
                    ly.lfoSh[k] = rndF(ly.lfoSeed);
                }
            }
            ly.lfoShow[k] = lfoShape(Q[LFO_SHAPE], ly.lfoPh[k], ly.lfoSh[k]);
        }
        /* the gated sequencer's slew (estimate: a time constant of 2 ms x 2^(value / 12.5)) */
        for (int t = 0; t < 4; t++) {
            if (ly.gSlew[t] > 0.0f) {
                float T = 0.002f * fexp2(ly.gSlew[t] * (10.0f / 125.0f));
                ly.gVal[t] += (ly.gTarget[t] - ly.gVal[t]) * (1.0f - std::exp(-dt / T));
            }
        }
    }
    /* the voices */
    renderedSamples += CH;
    int newest[2] = {-1, -1}, lowest[2] = {-1, -1}, layerVoices[2] = {0, 0};
    bool layerProducedAudio[2] = {false, false};
    uint32_t na[2] = {0, 0};
    int layerActiveIdx[2][VOICE_POOL];
    for (int w = 0; w < VOICE_WORDS; ++w) {
        uint64_t bits = activeVoiceMask[w];
        while (bits != 0ull) {
            const int b = ctz64(bits);
            bits &= bits - 1ull;
            const int i = (w << 6) + b;
            Voice &v = V[i];
            if (v.layer < 0) {
                if (!v.pend)
                    clearVoiceActive(i);
                continue;
            }
            if (v.e[1].st == ES_IDLE && !v.pend && v.fade >= 1.0f) {
                if (!v.gate) {
                    v.layer = -1;
                    v.key = -1;
                    v.groupId = 0;
                    v.uniIdx = 0;
                    v.uniCount = 1;
                    clearVoiceActive(i);
                }
                continue;
            }
            const int l = v.layer;
            layerActiveIdx[l][layerVoices[l]++] = i;
        }
    }
    auto postVoiceBookkeep = [&](int i, int l) {
        Voice &v = V[i];
        v.lastActive = renderedSamples;
        if (v.layer == l && v.age >= na[l]) {
            na[l] = v.age;
            newest[l] = i;
        }
        /* RING MOD tracks the lowest key held (the guide); estimate: that voice's OSC 1 pitch (maxter) */
        if (v.layer == l && v.gate && (lowest[l] < 0 || v.note < V[lowest[l]].note))
            lowest[l] = i;
        if (v.layer < 0 && !v.pend)
            clearVoiceActive(i);
    };
    for (int l = 0; l < 2; ++l) {
        const int nAct = layerVoices[l];
        if (nAct == 0)
            continue;
#if RV_HAS_SSE2
        const int16_t *P = L_[l].P;
        bool layerUsesAudioModSrc = false;
        for (int k = 0; k < 8; ++k) {
            const int16_t *Q = P + L_MOD1 + k * MOD_N;
            if (Q[MOD_SRC] == MS_AUDIO && Q[MOD_DST] != MD_OFF)
                layerUsesAudioModSrc = true;
        }
        if (layerUsesAudioModSrc || nAct == 1) {
            for (int idx = 0; idx < nAct; ++idx) {
                const int i = layerActiveIdx[l][idx];
                if (voiceChunk(V[i], bufL[l], bufR[l]))
                    layerProducedAudio[l] = true;
                postVoiceBookkeep(i, l);
            }
            continue;
        }
        VoiceBatchSlot batch[4];
        int bCount = 0;
        auto flushBatch = [&]() {
            if (bCount <= 0)
                return;
            layerProducedAudio[l] = true;
            runVoiceBatch4(l, batch, bCount, bufL[l], bufR[l]);
            for (int c = 0; c < bCount; ++c)
                postVoiceBookkeep(batch[c].voiceIdx, l);
            bCount = 0;
        };
        for (int idx = 0; idx < nAct; ++idx) {
            const int i = layerActiveIdx[l][idx];
            Voice &v = V[i];
            if (v.fade < 1.0f) {
                flushBatch();
                if (voiceChunk(v, bufL[l], bufR[l]))
                    layerProducedAudio[l] = true;
                postVoiceBookkeep(i, l);
                continue;
            }
            if (prepareVoiceBatchSlot(v, batch[bCount])) {
                batch[bCount].voiceIdx = i;
                if (++bCount == 4)
                    flushBatch();
            } else {
                postVoiceBookkeep(i, l);
            }
        }
        flushBatch();
#else
        for (int idx = 0; idx < nAct; ++idx) {
            const int i = layerActiveIdx[l][idx];
            if (voiceChunk(V[i], bufL[l], bufR[l]))
                layerProducedAudio[l] = true;
            postVoiceBookkeep(i, l);
        }
#endif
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
        const bool dcLpZero = !layerProducedAudio[l] && ly.dcL == 0.0f && ly.dcR == 0.0f
                              && ly.dcxL == 0.0f && ly.dcxR == 0.0f && ly.lpL == 0.0f && ly.lpR == 0.0f;
        if (!layerActive(l) && dcLpZero && ly.fx.isIdleOff())
            continue;
        if (!dcLpZero) {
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
        }
        ly.fx.process(bufL[l], bufR[l], CH);
    }
    /* a soft limit from -2 dB to -0.2 dB after MASTER VOLUME, so no volume setting clips */
    auto safe = [](float x) {
        float a = std::fabs(x);
        if (a <= 0.8f)
            return x;
        float y = 0.8f + 0.18f * fastTanh((a - 0.8f) * (1.0f / 0.18f));
        return x < 0.0f ? -y : y;
    };
    const float volStep = (vol - volNow) * (1.0f / (float)CH);
    if (wantLayerOuts) {
        for (int s = 0; s < CH; s++) {
            float g = volNow + volStep * (float)(s + 1);
            layerOutL[0][s] = safe(busSat(g * bufL[0][s]));
            layerOutR[0][s] = safe(busSat(g * bufR[0][s]));
            layerOutL[1][s] = safe(busSat(g * bufL[1][s]));
            layerOutR[1][s] = safe(busSat(g * bufR[1][s]));
            outL[s] = safe(busSat(g * (bufL[0][s] + bufL[1][s])));
            outR[s] = safe(busSat(g * (bufR[0][s] + bufR[1][s])));
        }
    } else {
        for (int s = 0; s < CH; s++) {
            float g = volNow + volStep * (float)(s + 1);
            outL[s] = safe(busSat(g * (bufL[0][s] + bufL[1][s])));
            outR[s] = safe(busSat(g * (bufR[0][s] + bufR[1][s])));
        }
    }
    layerOutsValid = wantLayerOuts;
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
    const bool wantLayerOuts = (lAL != nullptr || lAR != nullptr || lBL != nullptr || lBR != nullptr);
    if (wantLayerOuts && !layerOutsValid && gpos < CH) {
        std::memset(layerOutL, 0, sizeof(layerOutL));
        std::memset(layerOutR, 0, sizeof(layerOutR));
        layerOutsValid = true;
    }
    while (n > 0) {
        if (gpos >= CH) {
            chunk(wantLayerOuts);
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
    for (int w = 0; w < VOICE_WORDS; ++w) {
        uint64_t bits = activeVoiceMask[w];
        while (bits != 0ull) {
            const int b = ctz64(bits);
            bits &= bits - 1ull;
            const Voice &v = V[(w << 6) + b];
            n += v.layer >= 0 && v.e[1].st != ES_IDLE;
        }
    }
    return n;
}
} // namespace rv
