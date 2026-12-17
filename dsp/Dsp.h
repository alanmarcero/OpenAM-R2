/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* REEVES' building blocks, from PROPHET 67's engine (the same oscillators, ladder and half-bands, so the two sound
 * alike): band-limited oscillators (a windowed sinc's step and ramp over 16 samples, each corner placed to 1/1024 of
 * a sample, -80 dB of aliasing), the low-pass as four one-poles in a loop solved without a delay with a saturating
 * input, a polyphase half-band for its 2x, and small helpers. */
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

namespace rv
{
constexpr float PI = 3.14159265358979f;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline float ex2(float x) { return std::exp2(x); }
/* Exact SSE2-friendly float floor without CRT call (floats with |x| >= 2^23 are already integers) */
inline float fastFloorF(float x)
{
    if (std::fabs(x) < 8388608.0f) {
        int i = static_cast<int>(x);
        return static_cast<float>(static_cast<float>(i) > x ? i - 1 : i);
    }
    return x;
}
/* 2^x, fast (a polynomial, as PROPHET 67's: 2e-7 off), for what runs per sample */
inline float fexp2(float x)
{
    if (!(x >= -126.0f))
        return 0.0f;
    if (x > 127.0f)
        x = 127.0f;
    int fi = static_cast<int>(x);
    if (static_cast<float>(fi) > x)
        --fi;
    float f = x - static_cast<float>(fi);
    float p = 1.534580891e-04f;
    p = p * f + 1.339993158e-03f;
    p = p * f + 9.618488972e-03f;
    p = p * f + 5.550328776e-02f;
    p = p * f + 2.402264689e-01f;
    p = p * f + 6.931472057e-01f;
    p = p * f + 1.0f;
    const uint32_t bits = static_cast<uint32_t>(fi + 127) << 23;
    float scale = 0.0f;
    std::memcpy(&scale, &bits, sizeof(scale));
    return p * scale;
}
/* a transconductor's curve: L tanh(x / L), L the level it saturates at (Pade, flat at +-3) */
inline float ota(float x)
{
    const float L = 1.20f;   /* estimate: no published level; warmer Curtis PA397 saturation */
    float t = x * (1.0f / L);
    if (t > 3.0f)
        return L;
    if (t < -3.0f)
        return -L;
    float t2 = t * t;
    return L * t * (27.0f + t2) / (27.0f + 9.0f * t2);
}
/* effective OTA transconductance scale ota(d)/d for ZDF TPT stages, with slight even-harmonic pair asymmetry */
inline float otaGain(float d, float L = 1.55f)
{
    float raw = d * (1.0f / L);
    float a = std::fabs(raw);
    float t = clampf(raw, -3.0f, 3.0f);
    float t2 = t * t;
    float asymDen = 1.0f + 0.35f * t2;
    float asymNum = asymDen + 0.025f * t;
    if (a >= 3.0f)
        return asymNum / (asymDen * a);
    return (asymNum * (27.0f + t2)) / (asymDen * (27.0f + 9.0f * t2));
}
inline float hzOf(float midi) { return 440.0f * std::exp2((midi - 69.0f) * (1.0f / 12.0f)); }
inline float flushDn(float x) { return std::fabs(x) < 1e-15f ? 0.0f : x; }
inline float tanW(float w)                          /* tan(w) Pade [5/4]: < 5e-5 err up to w = 1.35 */
{
    float w2 = w * w, w4 = w2 * w2;
    return w * (945.0f - 105.0f * w2 + w4) / (945.0f - 420.0f * w2 + 15.0f * w4);
}
inline uint32_t rndU(uint32_t &s)
{
    s ^= s << 13;
    s ^= s >> 17;
    s ^= s << 5;
    return s;
}
inline float rndF(uint32_t &s) { return (float)(int32_t)rndU(s) * (1.0f / 2147483648.0f); }   /* -1..1 */

/* the filter's input stage: a soft clip without a division (flat at +-1.5, where it reaches 1) */
inline float sat(float x)
{
    x = clampf(x, -1.5f, 1.5f);   /* estimate: no published input level */
    return x - 0.148148f * x * x * x;
}
/* a gentle tanh (Padé, flat at +-3) */
inline float softT(float x)
{
    if (x > 3.0f)
        return 1.0f;
    if (x < -3.0f)
        return -1.0f;
    float x2 = x * x;
    return x * (27.0f + x2) / (27.0f + 9.0f * x2);
}
/* the Curtis filter's input stage: soft clip with subtle even-harmonic warmth as drive rises */
inline float satCurtis(float x)
{
    x = clampf(x, -1.5f, 1.5f);   /* estimate: no published input level */
    float x2 = x * x;
    return x + 0.032f * x2 * softT(x2) - 0.148148f * x2 * x;
}
/* the Curtis VCA's mild overdrive: linear through normal levels, gently asymmetric soft clip when pushed hot */
inline float vcaSat(float x)
{
    const float knee = 0.65f;   /* estimate: a single oscillator at PGM VOL 100 stays below the knee */
    float a = std::fabs(x);
    if (a <= knee)
        return x;
    float room = x > 0.0f ? 0.73f : 0.67f;
    float y = knee + room * softT((a - knee) * (1.0f / room));
    return x < 0.0f ? -y : y;
}
/* analog summing op-amp glue per stereo channel: linear at single-voice levels, gentle compression into rails */
inline float busSat(float x)
{
    const float knee = 0.35f;
    float a = std::fabs(x);
    if (a <= knee)
        return x;
    float room = x > 0.0f ? 0.88f : 0.83f;
    float y = knee + room * softT((a - knee) * (1.0f / room));
    return x < 0.0f ? -y : y;
}

/* ----------------------------------------------------------- the BLEP tables --- */
constexpr int BL_H = 8, BL_OS = 1024, BL_N = 2 * BL_H * BL_OS + 2;
constexpr uint32_t ORING = 32u;
const float *blepTables();                           /* the step's (0..BL_N) and the ramp's residual (BL_N..) */

/* A band-limited output line: corrections land in a ring around where they happen, the output is BL_H samples late */
struct BlRing {
    float ring[ORING];
    uint32_t rp;
    void clear() { std::memset(this, 0, sizeof *this); }
    /* a step of height J (ramp 0) or a change of slope J per sample (ramp 1), d samples before this one */
    inline void add(const float *tab, float J, float d, int ramp)
    {
        if (J == 0.0f)
            return;
        const float *tb = tab + (ramp ? BL_N : 0);
        float di = d * (float)BL_OS;
        int i0 = (int)di;
        if (i0 >= BL_OS)
            i0 = BL_OS - 1;
        if (i0 < 0)
            i0 = 0;
        float fr = di - (float)i0;
        for (int j = -BL_H; j < BL_H; j++) {
            const float *q = tb + (j + BL_H) * BL_OS + i0;
            float b = q[0] + fr * (q[1] - q[0]);
            if (!ramp && j >= 0)
                b -= 1.0f;
            ring[(rp + (uint32_t)j) & (ORING - 1u)] += J * b;
        }
    }
    /* this sample's naive value in, the corrected one (BL_H late) out */
    inline float out(float naive)
    {
        ring[rp & (ORING - 1u)] += naive;
        uint32_t r = (rp - (uint32_t)BL_H) & (ORING - 1u);
        float o = ring[r];
        ring[r] = 0.0f;
        rp++;
        return o;
    }
};

/* ----------------------------------------------------------- the waveforms --- */
/* The Rev2's shapes as piecewise-linear pieces: the value at a phase, and its corners (a jump in value, a change of
 * slope) */
struct Wave {
    /* The Rev2's DCO shapes, fit by REEVES to a user's recordings (each shape at SHAPE MOD 0 / 25 / 50 / 75 / 99, notes
     * E0 to G6): SHAPE MOD is a pulse width for every shape. At 0 the plain wave; turned up, a pulse of that width is
     * added (the saw gets a second drop that moves from the end to the start, the triangle and saw+tri a step that moves
     * from the start to the end); PULSE's width is SHAPE MOD in percent, as both manuals say (the recordings put 50 at
     * 64 %). Measured fits: within 10 to 20 % of the recordings' shape (the old model: 45 to 65 %). */
    int shape = 1;
    float pk = 0.5f;                  /* the triangle's peak */
    float sw = 0.0f, spos = 0.5f;     /* the added pulse: its step (down) and where */
    float pw = 0.5f;
    float wSaw = 0, wTri = 0, wPul = 0, dc = 0;
    void set(int shp, float m)
    {
        shape = shp;
        m = clampf(m, 0.0f, 1.0f);
        wSaw = wTri = wPul = dc = sw = 0.0f;
        /* the added pulse's width (from the recordings: 25 -> 0.27, 50 -> 0.60, 75 -> 0.93, 99 -> 0.965) */
        /* estimate: a straight line through those points, so none below 5 and 0.965 from 78 */
        float w = clampf(-0.06f + 1.31f * m, 0.0f, 0.965f);
        /* estimate: the steps' sizes and saw+tri's mix are REEVES's fits, within 10 to 20 % of the recordings */
        switch (shp) {
        case 1:                               /* SAW: + 0.34 x the pulse, its drop at 1 - w */
            wSaw = 1.0f;
            if (w > 0.003f) {
                sw = 0.68f;
                spos = 1.0f - w;
            }
            break;
        case 2:                               /* SAW + TRI: rises to 0.675, falls to the wrap; + 0.6 x the pulse at w */
            wSaw = 0.45f;
            wTri = 0.697f;
            pk = 0.675f;
            if (w > 0.003f) {
                sw = 1.2f;
                spos = w;
            }
            break;
        case 3:                               /* TRIANGLE: + 0.55 x the pulse at w */
            wTri = 1.0f;
            pk = 0.5f;
            if (w > 0.003f) {
                sw = 1.1f;
                spos = w;
            }
            break;
        case 4:                               /* PULSE: SHAPE MOD / 100 */
            wPul = 1.0f;
            pw = maxf(0.99f * m, 0.01f);      /* estimate: at least 0.01, so 0 plays as 1 */
            dc = 2.0f * pw - 1.0f;
            break;
        default: break;
        }
    }
    inline float at(float ph) const          /* the value at a phase */
    {
        float y = 0.0f;
        if (wSaw > 0.0f)
            /* subtle RC charging curvature + reset bias of the PA397 integrator capacitor */
            y += wSaw * ((2.0f * ph - 1.0f) + 0.045f * (ph * (1.0f - ph) - 1.0f / 6.0f));
        if (sw > 0.0f)
            y += sw * ((ph < spos ? 0.5f : -0.5f) - (spos - 0.5f));
        if (wTri > 0.0f)
            y += wTri * (ph < pk ? -1.0f + 2.0f * ph / pk : 1.0f - 2.0f * (ph - pk) / (1.0f - pk));
        if (wPul > 0.0f)
            y += (ph < pw ? 1.0f : -1.0f) - dc;
        return y;
    }
    /* the triangle's slope (per unit of phase) at ph (the saw's is the same everywhere) */
    inline float triSlope(float ph) const { return wTri * (ph < pk ? 2.0f / pk : -2.0f / (1.0f - pk)); }
};

/* An oscillator: its phase, its ring. tick() steps it a sample, a correction for every corner it passed */
struct Osc {
    float ph = 0.0f;
    BlRing r;
    void clear()
    {
        ph = 0.0f;
        r.clear();
    }
    /* the corners in (a, b] of phase, b reached 'ago' samples before this sample's end */
    inline void corners(const float *tab, const Wave &w, float a, float b, float inc, float ago)
    {
        if (inc <= 1e-12f)
            return;
        auto cross = [&](float c, float J, float S) {
            if (a < c && b >= c) {
                float d = clampf((b - c) / inc + ago, 0.0f, 0.999f);
                if (J != 0.0f)
                    r.add(tab, J, d, 0);
                if (S != 0.0f)
                    r.add(tab, S * inc, d, 1);
            }
        };
        if (w.wPul > 0.0f)
            cross(w.pw, -2.0f, 0.0f);
        if (w.sw > 0.0f)
            cross(w.spos, -w.sw, 0.0f);
        if (w.wTri > 0.0f)
            cross(w.pk, 0.0f, w.triSlope(w.pk) - w.triSlope(w.pk * 0.999f));
    }
    inline void edge(const float *tab, const Wave &w, float from, float inc, float d)   /* from 'from' to 0 */
    {
        r.add(tab, w.at(0.0f) - w.at(from), d, 0);
        if (w.wTri > 0.0f)
            r.add(tab, (w.triSlope(0.0f) - w.triSlope(from)) * inc, d, 1);
    }
    /* reset >= 0: hard sync, that many samples ago. wrapped (and wd, how long ago): the phase came round */
    inline float tick(const float *tab, const Wave &w, float inc, float reset, int &wrapped, float &wd)
    {
        float old = ph, p = old + inc;
        /* estimate: an Off oscillator keeps running, so Osc 2 still syncs and Osc 1 still drives the sub */
        bool on = w.shape != 0;
        wrapped = 0;
        if (reset >= 0.0f) {                  /* synced: from where it got to straight back to the start */
            float pr = old + inc * (1.0f - reset);
            if (pr >= 1.0f) {
                pr -= 1.0f;
                if (on) {
                    float wAgo = inc > 1e-12f ? clampf(pr / inc + reset, 0.0f, 0.999f) : reset;
                    corners(tab, w, old, 1.0f, inc, wAgo);
                    edge(tab, w, 0.999999f, inc, wAgo);
                    corners(tab, w, -1.0f, pr, inc, reset);
                }
            } else if (on) {
                corners(tab, w, old, pr, inc, reset);
            }
            if (on)
                edge(tab, w, pr, inc, clampf(reset, 0.0f, 0.999f));
            p = inc * reset;
            if (on)
                corners(tab, w, -1.0f, p, inc, 0.0f);
            wrapped = 1;
            wd = reset;
        } else if (p >= 1.0f) {
            p -= 1.0f;
            wrapped = 1;
            wd = inc > 1e-12f ? clampf(p / inc, 0.0f, 0.999f) : 0.0f;
            if (on) {
                corners(tab, w, old, 1.0f, inc, wd);
                edge(tab, w, 0.999999f, inc, wd);
                corners(tab, w, -1.0f, p, inc, 0.0f);
            }
        } else if (on) {
            corners(tab, w, old, p, inc, 0.0f);
        }
        ph = p;
        float out = r.out(on ? w.at(p) : 0.0f);
        /* mild analog differential waveshaper compression (preserves 50 % duty symmetry and pulse test levels) */
        return on && w.wPul == 0.0f ? out - 0.015f * out * out * out : out;
    }
};

/* ----------------------------------------------------------- the half-band --- */
/* a polyphase IIR half-band (two paths of four first-order allpasses; de Soras' elliptic design: -91 dB from 24.7 kHz
 * at 88.2, flat to 19.4 kHz) */
static const float HB_A0[4] = {0.0472898531f, 0.3385179585f, 0.6552730688f, 0.8745126132f};
static const float HB_A1[4] = {0.1727806110f, 0.5069776792f, 0.7764899192f, 0.9589457184f};
inline float hbAp4(float x, float *t, const float *a)
{
    float y0 = a[0] * (x - t[1]) + t[0], y1 = a[1] * (y0 - t[2]) + t[1], y2 = a[2] * (y1 - t[3]) + t[2],
          y3 = a[3] * (y2 - t[4]) + t[3];
    t[0] = x;
    t[1] = y0;
    t[2] = y1;
    t[3] = y2;
    t[4] = y3;
    return y3;
}
/* a 2x stage: up (one sample in, two out) and down (two in, one out), each through the half-band */
struct HalfBand {
    float u0[5] = {}, u1[5] = {}, d0[5] = {}, d1[5] = {}, dp = 0.0f;
    inline void up(float x, float &a, float &b)
    {
        a = hbAp4(x, u0, HB_A0);
        b = hbAp4(x, u1, HB_A1);
    }
    inline float down(float a, float b)
    {
        float y = 0.5f * (hbAp4(a, d0, HB_A0) + hbAp4(dp, d1, HB_A1));
        dp = b;
        return y;
    }
    void flush()
    {
        for (int i = 0; i < 5; i++) {
            u0[i] = flushDn(u0[i]);
            u1[i] = flushDn(u1[i]);
            d0[i] = flushDn(d0[i]);
            d1[i] = flushDn(d1[i]);
        }
        dp = flushDn(dp);
    }
};
} // namespace rv
