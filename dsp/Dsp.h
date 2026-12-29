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

#ifndef RV_HAS_SSE2
#if defined(__SSE2__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 2)
#define RV_HAS_SSE2 1
#else
#define RV_HAS_SSE2 0
#endif
#endif
#if RV_HAS_SSE2
#include <emmintrin.h>
#endif

namespace rv
{
constexpr float PI = 3.14159265358979f;

inline float clampf(float x, float lo, float hi) { return x < lo ? lo : x > hi ? hi : x; }
inline float minf(float a, float b) { return a < b ? a : b; }
inline float maxf(float a, float b) { return a > b ? a : b; }
inline float ex2(float x) { return std::exp2(x); }

/* Fast reciprocal (~23-bit accuracy via rcp + 1 Newton-Raphson step) for positive non-zero denominators */
inline float fastRcp(float x)
{
#if RV_HAS_SSE2
    const __m128 vx = _mm_set_ss(x);
    __m128 r = _mm_rcp_ss(vx);
    r = _mm_mul_ss(r, _mm_sub_ss(_mm_set_ss(2.0f), _mm_mul_ss(vx, r)));
    return _mm_cvtss_f32(r);
#else
    return 1.0f / x;
#endif
}

/* [7/6] Pade tanh approximation, smooth and monotonic to +-1 at +-4.97 */
inline float fastTanh(float x)
{
    if (x >= 4.97f)
        return 1.0f;
    if (x <= -4.97f)
        return -1.0f;
    const float x2 = x * x;
    const float num = x * (135135.0f + x2 * (17325.0f + x2 * (378.0f + x2)));
    const float den = 135135.0f + x2 * (62370.0f + x2 * (3150.0f + 28.0f * x2));
    return clampf(num * fastRcp(den), -1.0f, 1.0f);
}

/* Fast sine on [0, 2*PI] via range folding to [-PI/2, PI/2] and degree-9 polynomial (< 3.6e-6 max error) */
inline float fastSin0To2Pi(float rad)
{
    float x = rad > PI ? rad - 2.0f * PI : rad;
    if (x > 0.5f * PI)
        x = PI - x;
    else if (x < -0.5f * PI)
        x = -PI - x;
    const float x2 = x * x;
    return x * (1.0f + x2 * (-1.66666667e-1f + x2 * (8.33333333e-3f + x2 * (-1.98412698e-4f + 2.75573192e-6f * x2))));
}

/* Constant-power stereo pan for pan in [-1, 1] with exact mirror symmetry (gl == gr == 1 at pan == 0) */
inline void panGains(float pan, float &gl, float &gr)
{
    const float x = pan * (PI * 0.25f);
    const float x2 = x * x;
    const float c = 1.0f + x2 * (-0.5f + x2 * (4.16666667e-2f - 1.38888889e-3f * x2));
    const float s = x * (1.0f + x2 * (-1.66666667e-1f + x2 * (8.33333333e-3f - 1.98412698e-4f * x2)));
    gl = c - s;
    gr = c + s;
}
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
    const float L = 1.20f;   /* estimate: no published level; warmer PA397 saturation */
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
/* Fused 4-stage ZDF TPT OTA gain G_i = g_i / (1 + g_i) = (g * N_i) / (D_i + g * N_i) across 4 SIMD lanes */
inline void otaStageG4(const float d[4], float g, float invL, float Gout[4])
{
#if RV_HAS_SSE2
    const __m128 vd = _mm_loadu_ps(d);
    const __m128 vraw = _mm_mul_ps(vd, _mm_set1_ps(invL));
    const __m128 va = _mm_andnot_ps(_mm_set1_ps(-0.0f), vraw);
    const __m128 v3 = _mm_set1_ps(3.0f);
    const __m128 vt = _mm_min_ps(_mm_max_ps(vraw, _mm_set1_ps(-3.0f)), v3);
    const __m128 vt2 = _mm_mul_ps(vt, vt);
    const __m128 vasymDen = _mm_add_ps(_mm_set1_ps(1.0f), _mm_mul_ps(_mm_set1_ps(0.35f), vt2));
    const __m128 vasymNum = _mm_add_ps(vasymDen, _mm_mul_ps(_mm_set1_ps(0.025f), vt));

    const __m128 v27 = _mm_set1_ps(27.0f);
    const __m128 nIn = _mm_mul_ps(vasymNum, _mm_add_ps(v27, vt2));
    const __m128 dIn = _mm_mul_ps(vasymDen, _mm_add_ps(v27, _mm_mul_ps(_mm_set1_ps(9.0f), vt2)));
    const __m128 dSat = _mm_mul_ps(vasymDen, va);

    const __m128 satMask = _mm_cmpge_ps(va, v3);
    const __m128 vN = _mm_or_ps(_mm_and_ps(satMask, vasymNum), _mm_andnot_ps(satMask, nIn));
    const __m128 vD = _mm_or_ps(_mm_and_ps(satMask, dSat), _mm_andnot_ps(satMask, dIn));

    const __m128 vgN = _mm_mul_ps(_mm_set1_ps(g), vN);
    const __m128 vDen = _mm_add_ps(vD, vgN);
    __m128 vr = _mm_rcp_ps(vDen);
    vr = _mm_mul_ps(vr, _mm_sub_ps(_mm_set1_ps(2.0f), _mm_mul_ps(vDen, vr)));
    _mm_storeu_ps(Gout, _mm_mul_ps(vgN, vr));
#else
    for (int i = 0; i < 4; ++i) {
        const float raw = d[i] * invL;
        const float a = std::fabs(raw);
        const float t = clampf(raw, -3.0f, 3.0f);
        const float t2 = t * t;
        const float asymDen = 1.0f + 0.35f * t2;
        const float asymNum = asymDen + 0.025f * t;
        const float N = (a >= 3.0f) ? asymNum : (asymNum * (27.0f + t2));
        const float D = (a >= 3.0f) ? (asymDen * a) : (asymDen * (27.0f + 9.0f * t2));
        const float gN = g * N;
        Gout[i] = gN / (D + gN);
    }
#endif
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
    return x * (27.0f + x2) * fastRcp(27.0f + 9.0f * x2);
}
// The PA397 filter's input stage: wide linear OTA headroom with subtle quadratic pair asymmetry.
inline float satOta(float x)
{
    constexpr float L = 3.45f, invL = 1.0f / L;
    const float x2 = x * x;
    return L * softT(x * invL) + 0.0085f * x2 * fastRcp(1.0f + 0.25f * x2);
}
/* the PA397 VCA's mild overdrive: linear through normal levels, gently asymmetric soft clip when pushed hot */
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
constexpr int BL_H = 8, BL_TAPS = 2 * BL_H, BL_OS = 1024, BL_N = BL_TAPS * BL_OS + 2;
constexpr int BL_STRIDE = (BL_OS + 1) * BL_TAPS;
constexpr uint32_t ORING = 32u;
const float *blepTables();                           /* polyphase transposed step and ramp tables */

/* A band-limited output line: corrections land in a ring around where they happen, the output is BL_H samples late */
struct BlRing {
    float ring[ORING + BL_TAPS] = {};
    uint32_t rp = 0;
    bool active = false;
    void clear()
    {
        std::memset(ring, 0, sizeof(ring));
        rp = 0;
        active = false;
    }
    /* a step of height J (ramp 0) or a change of slope J per sample (ramp 1), d samples before this one */
    inline void add(const float *tab, float J, float d, int ramp)
    {
        if (J == 0.0f)
            return;
        active = true;
        const float *tb = tab + (ramp ? BL_STRIDE : 0);
        float di = d * (float)BL_OS;
        int i0 = (int)di;
        if (i0 >= BL_OS)
            i0 = BL_OS - 1;
        if (i0 < 0)
            i0 = 0;
        float fr = di - (float)i0;
        const float *p0 = tb + i0 * BL_TAPS;
        const float *p1 = p0 + BL_TAPS;
        float *dst = ring + ((rp - (uint32_t)BL_H) & (ORING - 1u));
#if RV_HAS_SSE2
        const __m128 vfr = _mm_set1_ps(fr);
        const __m128 vJ = _mm_set1_ps(J);
        for (int k = 0; k < BL_TAPS; k += 4) {
            const __m128 a0 = _mm_loadu_ps(p0 + k);
            const __m128 a1 = _mm_loadu_ps(p1 + k);
            const __m128 b = _mm_add_ps(a0, _mm_mul_ps(vfr, _mm_sub_ps(a1, a0)));
            const __m128 r0 = _mm_loadu_ps(dst + k);
            _mm_storeu_ps(dst + k, _mm_add_ps(r0, _mm_mul_ps(vJ, b)));
        }
#else
        for (int k = 0; k < BL_TAPS; ++k)
            dst[k] += J * (p0[k] + fr * (p1[k] - p0[k]));
#endif
    }
    /* this sample's naive value in, the corrected one (BL_H late) out */
    inline float out(float naive)
    {
        if (naive != 0.0f)
            active = true;
        ring[rp & (ORING - 1u)] += naive;
        uint32_t r = (rp - (uint32_t)BL_H) & (ORING - 1u);
        float o = ring[r];
        ring[r] = 0.0f;
        if (r < (uint32_t)BL_TAPS) {
            o += ring[r + ORING];
            ring[r + ORING] = 0.0f;
        }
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
    bool hasCorners = false;
    float pk = 0.5f;                  /* the triangle's peak */
    float invPk2 = 4.0f, invOneMinusPk2 = 4.0f, triSlopeJump = 0.0f;
    float sw = 0.0f, spos = 0.5f;     /* the added pulse: its step (down) and where */
    float pw = 0.5f;
    float wSaw = 0, wTri = 0, wPul = 0, dc = 0;
    void set(int shp, float m)
    {
        shape = shp;
        m = clampf(m, 0.0f, 1.0f);
        wSaw = wTri = wPul = dc = sw = triSlopeJump = 0.0f;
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
            invPk2 = 2.0f / 0.675f;
            invOneMinusPk2 = 2.0f / (1.0f - 0.675f);
            triSlopeJump = -0.697f * (2.0f / (1.0f - 0.675f)) - 0.697f * (2.0f / 0.675f);
            if (w > 0.003f) {
                sw = 1.2f;
                spos = w;
            }
            break;
        case 3:                               /* TRIANGLE: + 0.55 x the pulse at w */
            wTri = 1.0f;
            pk = 0.5f;
            invPk2 = 4.0f;
            invOneMinusPk2 = 4.0f;
            triSlopeJump = -8.0f;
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
        hasCorners = (wPul > 0.0f || sw > 0.0f || wTri > 0.0f);
    }
    inline float at(float ph) const          /* the value at a phase */
    {
        float y = 0.0f;
        if (wSaw > 0.0f)
            // Deconvolved RC charging curvature of the PA397 integrator capacitor.
            y += wSaw * ((2.0f * ph - 1.0f) + 0.012f * (ph * (1.0f - ph) - 1.0f / 6.0f));
        if (sw > 0.0f)
            y += sw * ((ph < spos ? 0.5f : -0.5f) - (spos - 0.5f));
        if (wTri > 0.0f)
            y += wTri * (ph < pk ? -1.0f + ph * invPk2 : 1.0f - (ph - pk) * invOneMinusPk2);
        if (wPul > 0.0f)
            y += (ph < pw ? 1.0f : -1.0f) - dc;
        return y;
    }
    /* the triangle's slope (per unit of phase) at ph (the saw's is the same everywhere) */
    inline float triSlope(float ph) const { return wTri * (ph < pk ? invPk2 : -invOneMinusPk2); }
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
        if (!w.hasCorners || inc <= 1e-12f)
            return;
        float invInc = -1.0f;
        auto cross = [&](float c, float J, float S) {
            if (a < c && b >= c) {
                if (invInc < 0.0f)
                    invInc = fastRcp(inc);
                float d = clampf((b - c) * invInc + ago, 0.0f, 0.999f);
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
            cross(w.pk, 0.0f, w.triSlopeJump);
    }
    // Band-limited step and slope jump when phase resets from 'from' to 'to' (0 on wrap, -0.145 on hard sync).
    inline void edge(const float *tab, const Wave &w, float from, float inc, float d, float to = 0.0f)
    {
        r.add(tab, w.at(to) - w.at(from), d, 0);
        if (w.wTri > 0.0f)
            r.add(tab, (w.triSlope(to) - w.triSlope(from)) * inc, d, 1);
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
                    float wAgo = inc > 1e-12f ? clampf(pr * fastRcp(inc) + reset, 0.0f, 0.999f) : reset;
                    corners(tab, w, old, 1.0f, inc, wAgo);
                    edge(tab, w, 0.999999f, inc, wAgo);
                    corners(tab, w, -1.0f, pr, inc, reset);
                }
            } else if (on) {
                corners(tab, w, old, pr, inc, reset);
            }
            // Pin-6 capacitive sync pulse over-discharges continuous ramp/folder shapes ~14.5 % below the reset rail.
            const float syncPh = w.wPul > 0.0f ? 0.0f : -0.145f;
            if (on)
                edge(tab, w, pr, inc, clampf(reset, 0.0f, 0.999f), syncPh);
            p = syncPh + inc * reset;
            if (on)
                corners(tab, w, syncPh - 1e-5f, p, inc, 0.0f);
            wrapped = 1;
            wd = reset;
        } else if (p >= 1.0f) {
            p -= 1.0f;
            wrapped = 1;
            wd = inc > 1e-12f ? clampf(p * fastRcp(inc), 0.0f, 0.999f) : 0.0f;
            if (on) {
                corners(tab, w, old, 1.0f, inc, wd);
                edge(tab, w, 0.999999f, inc, wd);
                corners(tab, w, -1.0f, p, inc, 0.0f);
            }
        } else if (on && w.hasCorners) {
            corners(tab, w, old, p, inc, 0.0f);
        }
        ph = p;
        float out = r.out(on ? w.at(p) : 0.0f);
        if (!on || w.wPul > 0.0f)
            return out;
        if (w.wTri > 0.0f && w.wSaw == 0.0f && w.sw == 0.0f) {
            // PA397 diode-folder turnaround rounding (-0.65 dB odd harmonics), -42.5 dBc H2 asymmetry,
            // and soft lower-rail clamping when hard-sync over-discharge pulls phase below 0.
            if (out < -1.05f)
                out = -1.05f - 0.14f * softT((-1.05f - out) * (1.0f / 0.35f));
            const float y2 = out * out, y4 = y2 * y2;
            return 1.007f * (out - 0.013f * out * y2 - 0.009f * out * y4)
                   + 0.0065f * (y2 - 0.33333334f) + 0.003f * (y4 - 0.2f);
        }
        return out - 0.015f * out * out * out;
    }
};

/* ----------------------------------------------------------- the half-band --- */
/* a polyphase IIR half-band (two paths of four first-order allpasses; de Soras' elliptic design: -91 dB from 24.7 kHz
 * at 88.2, flat to 19.4 kHz) */
static const float HB_A0[4] = {0.0472898531f, 0.3385179585f, 0.6552730688f, 0.8745126132f};
static const float HB_A1[4] = {0.1727806110f, 0.5069776792f, 0.7764899192f, 0.9589457184f};
inline void hbAp4x2(float x0, float x1, float (&t)[5][2], float &out0, float &out1)
{
#if RV_HAS_SSE2
    auto load2 = [](const float p[2]) -> __m128 {
        double tmp;
        std::memcpy(&tmp, p, sizeof(double));
        return _mm_castpd_ps(_mm_set_sd(tmp));
    };
    auto store2 = [](float p[2], __m128 v) {
        double tmp = _mm_cvtsd_f64(_mm_castps_pd(v));
        std::memcpy(p, &tmp, sizeof(double));
    };
    const __m128 vx = _mm_setr_ps(x0, x1, 0.0f, 0.0f);
    const __m128 vt0 = load2(t[0]);
    const __m128 vt1 = load2(t[1]);
    const __m128 vt2 = load2(t[2]);
    const __m128 vt3 = load2(t[3]);
    const __m128 vt4 = load2(t[4]);
    const __m128 va0 = _mm_setr_ps(HB_A0[0], HB_A1[0], 0.0f, 0.0f);
    const __m128 va1 = _mm_setr_ps(HB_A0[1], HB_A1[1], 0.0f, 0.0f);
    const __m128 va2 = _mm_setr_ps(HB_A0[2], HB_A1[2], 0.0f, 0.0f);
    const __m128 va3 = _mm_setr_ps(HB_A0[3], HB_A1[3], 0.0f, 0.0f);
    const __m128 vy0 = _mm_add_ps(_mm_mul_ps(va0, _mm_sub_ps(vx, vt1)), vt0);
    const __m128 vy1 = _mm_add_ps(_mm_mul_ps(va1, _mm_sub_ps(vy0, vt2)), vt1);
    const __m128 vy2 = _mm_add_ps(_mm_mul_ps(va2, _mm_sub_ps(vy1, vt3)), vt2);
    const __m128 vy3 = _mm_add_ps(_mm_mul_ps(va3, _mm_sub_ps(vy2, vt4)), vt3);
    store2(t[0], vx);
    store2(t[1], vy0);
    store2(t[2], vy1);
    store2(t[3], vy2);
    store2(t[4], vy3);
    out0 = _mm_cvtss_f32(vy3);
    out1 = _mm_cvtss_f32(_mm_shuffle_ps(vy3, vy3, 1));
#else
    auto step1 = [](float x, float (&s)[5][2], int lane, const float a[4]) -> float {
        float y0 = a[0] * (x - s[1][lane]) + s[0][lane];
        float y1 = a[1] * (y0 - s[2][lane]) + s[1][lane];
        float y2 = a[2] * (y1 - s[3][lane]) + s[2][lane];
        float y3 = a[3] * (y2 - s[4][lane]) + s[3][lane];
        s[0][lane] = x;
        s[1][lane] = y0;
        s[2][lane] = y1;
        s[3][lane] = y2;
        s[4][lane] = y3;
        return y3;
    };
    out0 = step1(x0, t, 0, HB_A0);
    out1 = step1(x1, t, 1, HB_A1);
#endif
}
/* a 2x stage: up (one sample in, two out) and down (two in, one out), each through the half-band */
struct HalfBand {
    float u[5][2] = {}, d[5][2] = {}, dp = 0.0f;
    inline void up(float x, float &a, float &b)
    {
        hbAp4x2(x, x, u, a, b);
    }
    inline float down(float a, float b)
    {
        float y0, y1;
        hbAp4x2(a, dp, d, y0, y1);
        dp = b;
        return 0.5f * (y0 + y1);
    }
    void flush()
    {
        for (int i = 0; i < 5; i++) {
            u[i][0] = flushDn(u[i][0]);
            u[i][1] = flushDn(u[i][1]);
            d[i][0] = flushDn(d[i][0]);
            d[i][1] = flushDn(d[i][1]);
        }
        dp = flushDn(dp);
    }
};

#if RV_HAS_SSE2
/* 4-voice parallel SSE2 building blocks (stack/register-only; never stored in heap structs) */
inline __m128 fastRcp4(__m128 vx)
{
    __m128 r = _mm_rcp_ps(vx);
    return _mm_mul_ps(r, _mm_sub_ps(_mm_set1_ps(2.0f), _mm_mul_ps(vx, r)));
}

inline __m128 flushDn4(__m128 vx)
{
    const __m128 va = _mm_andnot_ps(_mm_set1_ps(-0.0f), vx);
    return _mm_and_ps(vx, _mm_cmpge_ps(va, _mm_set1_ps(1e-15f)));
}

inline __m128 fexp2_4(__m128 vx)
{
    const __m128 under = _mm_cmpge_ps(vx, _mm_set1_ps(-126.0f));
    vx = _mm_max_ps(_mm_min_ps(vx, _mm_set1_ps(127.0f)), _mm_set1_ps(-126.0f));
    __m128i fi = _mm_cvttps_epi32(vx);
    const __m128 fif = _mm_cvtepi32_ps(fi);
    fi = _mm_add_epi32(fi, _mm_castps_si128(_mm_cmpgt_ps(fif, vx)));
    const __m128 f = _mm_sub_ps(vx, _mm_cvtepi32_ps(fi));
    __m128 p = _mm_set1_ps(1.534580891e-04f);
    p = _mm_add_ps(_mm_mul_ps(p, f), _mm_set1_ps(1.339993158e-03f));
    p = _mm_add_ps(_mm_mul_ps(p, f), _mm_set1_ps(9.618488972e-03f));
    p = _mm_add_ps(_mm_mul_ps(p, f), _mm_set1_ps(5.550328776e-02f));
    p = _mm_add_ps(_mm_mul_ps(p, f), _mm_set1_ps(2.402264689e-01f));
    p = _mm_add_ps(_mm_mul_ps(p, f), _mm_set1_ps(6.931472057e-01f));
    p = _mm_add_ps(_mm_mul_ps(p, f), _mm_set1_ps(1.0f));
    const __m128i bits = _mm_slli_epi32(_mm_add_epi32(fi, _mm_set1_epi32(127)), 23);
    return _mm_and_ps(under, _mm_mul_ps(p, _mm_castsi128_ps(bits)));
}

inline __m128 tanW4(__m128 vw)
{
    const __m128 vw2 = _mm_mul_ps(vw, vw);
    const __m128 vw4 = _mm_mul_ps(vw2, vw2);
    const __m128 num = _mm_mul_ps(vw, _mm_add_ps(_mm_sub_ps(_mm_set1_ps(945.0f), _mm_mul_ps(_mm_set1_ps(105.0f), vw2)), vw4));
    const __m128 den = _mm_add_ps(_mm_sub_ps(_mm_set1_ps(945.0f), _mm_mul_ps(_mm_set1_ps(420.0f), vw2)),
                                  _mm_mul_ps(_mm_set1_ps(15.0f), vw4));
    return _mm_div_ps(num, den);
}

inline __m128 softT4(__m128 vx)
{
    const __m128 v3 = _mm_set1_ps(3.0f);
    const __m128 vn3 = _mm_set1_ps(-3.0f);
    const __m128 vt = _mm_min_ps(_mm_max_ps(vx, vn3), v3);
    const __m128 vt2 = _mm_mul_ps(vt, vt);
    const __m128 v27 = _mm_set1_ps(27.0f);
    const __m128 pade = _mm_mul_ps(_mm_mul_ps(vt, _mm_add_ps(v27, vt2)),
                                   fastRcp4(_mm_add_ps(v27, _mm_mul_ps(_mm_set1_ps(9.0f), vt2))));
    const __m128 hi = _mm_cmpgt_ps(vx, v3);
    const __m128 lo = _mm_cmplt_ps(vx, vn3);
    __m128 res = _mm_or_ps(_mm_and_ps(hi, _mm_set1_ps(1.0f)), _mm_andnot_ps(hi, pade));
    return _mm_or_ps(_mm_and_ps(lo, _mm_set1_ps(-1.0f)), _mm_andnot_ps(lo, res));
}

inline __m128 satOta4(__m128 vx)
{
    const __m128 vx2 = _mm_mul_ps(vx, vx);
    const __m128 even = _mm_mul_ps(_mm_mul_ps(_mm_set1_ps(0.0085f), vx2),
                                   fastRcp4(_mm_add_ps(_mm_set1_ps(1.0f), _mm_mul_ps(_mm_set1_ps(0.25f), vx2))));
    const __m128 odd = _mm_mul_ps(_mm_set1_ps(3.45f),
                                  softT4(_mm_mul_ps(vx, _mm_set1_ps(1.0f / 3.45f))));
    return _mm_add_ps(odd, even);
}

inline __m128 otaStageG_4v(__m128 vd, __m128 vg, __m128 vInvL)
{
    const __m128 vraw = _mm_mul_ps(vd, vInvL);
    const __m128 va = _mm_andnot_ps(_mm_set1_ps(-0.0f), vraw);
    const __m128 v3 = _mm_set1_ps(3.0f);
    const __m128 vt = _mm_min_ps(_mm_max_ps(vraw, _mm_set1_ps(-3.0f)), v3);
    const __m128 vt2 = _mm_mul_ps(vt, vt);
    const __m128 vasymDen = _mm_add_ps(_mm_set1_ps(1.0f), _mm_mul_ps(_mm_set1_ps(0.35f), vt2));
    const __m128 vasymNum = _mm_add_ps(vasymDen, _mm_mul_ps(_mm_set1_ps(0.025f), vt));
    const __m128 v27 = _mm_set1_ps(27.0f);
    const __m128 nIn = _mm_mul_ps(vasymNum, _mm_add_ps(v27, vt2));
    const __m128 dIn = _mm_mul_ps(vasymDen, _mm_add_ps(v27, _mm_mul_ps(_mm_set1_ps(9.0f), vt2)));
    const __m128 dSat = _mm_mul_ps(vasymDen, va);
    const __m128 satMask = _mm_cmpge_ps(va, v3);
    const __m128 vN = _mm_or_ps(_mm_and_ps(satMask, vasymNum), _mm_andnot_ps(satMask, nIn));
    const __m128 vD = _mm_or_ps(_mm_and_ps(satMask, dSat), _mm_andnot_ps(satMask, dIn));
    const __m128 vgN = _mm_mul_ps(vg, vN);
    return _mm_mul_ps(vgN, fastRcp4(_mm_add_ps(vD, vgN)));
}

inline __m128 vcaSat4(__m128 vx)
{
    const __m128 signBit = _mm_set1_ps(-0.0f);
    const __m128 va = _mm_andnot_ps(signBit, vx);
    const __m128 vknee = _mm_set1_ps(0.65f);
    const __m128 over = _mm_cmpgt_ps(va, vknee);
    if (_mm_movemask_ps(over) == 0)
        return vx;
    const __m128 pos = _mm_cmpgt_ps(vx, _mm_setzero_ps());
    const __m128 room = _mm_or_ps(_mm_and_ps(pos, _mm_set1_ps(0.73f)),
                                  _mm_andnot_ps(pos, _mm_set1_ps(0.67f)));
    const __m128 invRoom = _mm_or_ps(_mm_and_ps(pos, _mm_set1_ps(1.0f / 0.73f)),
                                     _mm_andnot_ps(pos, _mm_set1_ps(1.0f / 0.67f)));
    const __m128 y = _mm_add_ps(vknee, _mm_mul_ps(room, softT4(_mm_mul_ps(_mm_sub_ps(va, vknee), invRoom))));
    const __m128 signedY = _mm_or_ps(y, _mm_and_ps(vx, signBit));
    return _mm_or_ps(_mm_and_ps(over, signedY), _mm_andnot_ps(over, vx));
}

struct HalfBandBatch4 {
    __m128 u0[5], u1[5], d0[5], d1[5], dp;
    void load(HalfBand *const hb[4], int count)
    {
        for (int i = 0; i < 5; ++i) {
            u0[i] = _mm_setr_ps(hb[0]->u[i][0], count > 1 ? hb[1]->u[i][0] : 0.0f,
                                count > 2 ? hb[2]->u[i][0] : 0.0f, count > 3 ? hb[3]->u[i][0] : 0.0f);
            u1[i] = _mm_setr_ps(hb[0]->u[i][1], count > 1 ? hb[1]->u[i][1] : 0.0f,
                                count > 2 ? hb[2]->u[i][1] : 0.0f, count > 3 ? hb[3]->u[i][1] : 0.0f);
            d0[i] = _mm_setr_ps(hb[0]->d[i][0], count > 1 ? hb[1]->d[i][0] : 0.0f,
                                count > 2 ? hb[2]->d[i][0] : 0.0f, count > 3 ? hb[3]->d[i][0] : 0.0f);
            d1[i] = _mm_setr_ps(hb[0]->d[i][1], count > 1 ? hb[1]->d[i][1] : 0.0f,
                                count > 2 ? hb[2]->d[i][1] : 0.0f, count > 3 ? hb[3]->d[i][1] : 0.0f);
        }
        dp = _mm_setr_ps(hb[0]->dp, count > 1 ? hb[1]->dp : 0.0f,
                         count > 2 ? hb[2]->dp : 0.0f, count > 3 ? hb[3]->dp : 0.0f);
    }
    void flushAndStore(HalfBand *const hb[4], int count)
    {
        float t0[4], t1[4], t2[4], t3[4];
        for (int i = 0; i < 5; ++i) {
            _mm_storeu_ps(t0, flushDn4(u0[i]));
            _mm_storeu_ps(t1, flushDn4(u1[i]));
            _mm_storeu_ps(t2, flushDn4(d0[i]));
            _mm_storeu_ps(t3, flushDn4(d1[i]));
            for (int c = 0; c < count; ++c) {
                hb[c]->u[i][0] = t0[c];
                hb[c]->u[i][1] = t1[c];
                hb[c]->d[i][0] = t2[c];
                hb[c]->d[i][1] = t3[c];
            }
        }
        _mm_storeu_ps(t0, flushDn4(dp));
        for (int c = 0; c < count; ++c)
            hb[c]->dp = t0[c];
    }
    inline void up(__m128 vx, __m128 &va, __m128 &vb)
    {
        const __m128 y0 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A0[0]), _mm_sub_ps(vx, u0[1])), u0[0]);
        const __m128 y1 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A0[1]), _mm_sub_ps(y0, u0[2])), u0[1]);
        const __m128 y2 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A0[2]), _mm_sub_ps(y1, u0[3])), u0[2]);
        const __m128 y3 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A0[3]), _mm_sub_ps(y2, u0[4])), u0[3]);
        u0[0] = vx; u0[1] = y0; u0[2] = y1; u0[3] = y2; u0[4] = y3;

        const __m128 z0 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A1[0]), _mm_sub_ps(vx, u1[1])), u1[0]);
        const __m128 z1 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A1[1]), _mm_sub_ps(z0, u1[2])), u1[1]);
        const __m128 z2 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A1[2]), _mm_sub_ps(z1, u1[3])), u1[2]);
        const __m128 z3 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A1[3]), _mm_sub_ps(z2, u1[4])), u1[3]);
        u1[0] = vx; u1[1] = z0; u1[2] = z1; u1[3] = z2; u1[4] = z3;

        va = y3;
        vb = z3;
    }
    inline __m128 down(__m128 va, __m128 vb)
    {
        const __m128 y0 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A0[0]), _mm_sub_ps(va, d0[1])), d0[0]);
        const __m128 y1 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A0[1]), _mm_sub_ps(y0, d0[2])), d0[1]);
        const __m128 y2 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A0[2]), _mm_sub_ps(y1, d0[3])), d0[2]);
        const __m128 y3 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A0[3]), _mm_sub_ps(y2, d0[4])), d0[3]);
        d0[0] = va; d0[1] = y0; d0[2] = y1; d0[3] = y2; d0[4] = y3;

        const __m128 z0 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A1[0]), _mm_sub_ps(dp, d1[1])), d1[0]);
        const __m128 z1 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A1[1]), _mm_sub_ps(z0, d1[2])), d1[1]);
        const __m128 z2 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A1[2]), _mm_sub_ps(z1, d1[3])), d1[2]);
        const __m128 z3 = _mm_add_ps(_mm_mul_ps(_mm_set1_ps(HB_A1[3]), _mm_sub_ps(z2, d1[4])), d1[3]);
        d1[0] = dp; d1[1] = z0; d1[2] = z1; d1[3] = z2; d1[4] = z3;

        dp = vb;
        return _mm_mul_ps(_mm_set1_ps(0.5f), _mm_add_ps(y3, z3));
    }
};
#endif
} // namespace rv
