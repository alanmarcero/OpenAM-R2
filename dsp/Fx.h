/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* A layer's EFFECT: the Rev2's thirteen types, each with MIX and two parameters (the manual's table):
 *   DELAY MONO, DDL STEREO (ping-pong), BBD DELAY (dark, saturating, a little wobble): time, feedback; synced to
 *     the clock: the note values (halved while over a second, as the Rev2 does)
 *   CHORUS, PHASER HIGH / LOW / MST (six stages, in stereo), FLANGER 1 (through zero, high feedback) and
 *     FLANGER 2: rate, depth
 *   REVERB: time, colour
 *   RING MOD: tuning; tracking (the lowest note sets the carrier, as a ratio)
 *   DISTORTION: gain, tone
 *   HP FILTER: cutoff, resonance
 * Everything glides (no zipper, no click), a new type crossfades in. */
#pragma once
#include "Dsp.h"
#include "Params.h"
#include <vector>

namespace rv
{
class Fx
{
public:
    void prepare(float sampleRate)
    {
        sr = sampleRate;
        kp = 1.0f - std::exp(-1.0f / (0.02f * sr));     /* the parameters' glide: 20 ms */
        kx = 1.0f / (0.012f * sr);                      /* a crossfade: 12 ms */
        ktBbd = 1.0f - std::pow(1.0f - 0.00012f, 44100.0f / sr);
        ktDly = 1.0f - std::pow(1.0f - 0.00035f, 44100.0f / sr);
        eckMono = 1.0f - std::exp(-2.0f * PI * 7500.0f / sr);
        eckDdl = 1.0f - std::exp(-2.0f * PI * 5600.0f / sr);
        eckBbd = 1.0f - std::exp(-2.0f * PI * 5900.0f / sr);
        dlN = 1;
        while (dlN < (int)(sr * 1.55f) + 8)
            dlN <<= 1;
        dl[0].assign((size_t)dlN, 0.0f);
        dl[1].assign((size_t)dlN, 0.0f);
        mdN = 1;
        while (mdN < (int)(sr * 0.04f))
            mdN <<= 1;
        md[0].assign((size_t)mdN, 0.0f);
        md[1].assign((size_t)mdN, 0.0f);
        for (int i = 0; i < 8; i++) {
            int len = (int)(RV_LEN[i] * sr / 44100.0f * 1.6f) + 4;
            rvLine[i].assign((size_t)len, 0.0f);
        }
        for (int i = 0; i < 4; i++)
            rvAp[i].assign((size_t)((int)(RV_AP[i] * sr / 44100.0f) + 2), 0.0f);
        clear();
    }
    void clear()
    {
        for (auto &b : dl)
            std::fill(b.begin(), b.end(), 0.0f);
        for (auto &b : md)
            std::fill(b.begin(), b.end(), 0.0f);
        for (auto &b : rvLine)
            std::fill(b.begin(), b.end(), 0.0f);
        for (auto &b : rvAp)
            std::fill(b.begin(), b.end(), 0.0f);
        std::memset(rvW, 0, sizeof rvW);
        std::memset(rvApW, 0, sizeof rvApW);
        std::memset(rvLp, 0, sizeof rvLp);
        std::memset(rvHp, 0, sizeof rvHp);
        std::memset(ph6, 0, sizeof ph6);
        std::memset(bbdLp, 0, sizeof bbdLp);
        std::memset(fbS, 0, sizeof fbS);
        dlW = mdW = 0;
        hpS1[0] = hpS1[1] = hpS2[0] = hpS2[1] = 0.0f;
        dsLp[0] = dsLp[1] = 0.0f;
        tail = 0.0f;
    }
    /* the parameters (each block): on, type, mix 0..127, p1 0..255, p2 0..127, synced (delays), the synced time
     * (0..10, DLYSYNC_NAME), the tempo, the lowest note's pitch (Hz: RING MOD's tracking; 0 none) */
    void set(bool on_, int type_, float mix_, float p1_, float p2_, bool synced_, int syncTime_, float bpm_, float trackHz_)
    {
        wantOn = on_;
        wantType = type_;
        tMix = clampf(mix_, 0.0f, 127.0f) / 127.0f;
        float p1 = clampf(p1_, 0.0f, 255.0f);
        /* estimate: a new P1 restarts these LFOs, so modulation steps (guyaguy) */
        if ((int)p1 != (int)tP1 && (wantType == FX_PHASER_HI || wantType == FX_PHASER_LO || wantType == FX_FLANGER1))
            lfoPh = 0.0f;
        tP1 = p1;
        tP2 = clampf(p2_, 0.0f, 127.0f);
        synced = synced_;
        syncTime = syncTime_ < 0 ? 0 : syncTime_ > 10 ? 10 : syncTime_;
        bpm = bpm_ < 20.0f ? 120.0f : bpm_;
        if (trackHz_ > 0.0f)                    /* estimate: RING MOD holds the last pitch once no key is held */
            trackHz = trackHz_;
        if (!init) {
            type = wantType;
            on = wantOn;
            sMix = tMix;
            sP1 = tP1;
            sP2 = tP2;
            xf = on ? 1.0f : 0.0f;
            init = true;
        }
    }
    float tailLevel() const { return tail; }
    bool isIdleOff() const { return !on && !wantOn && !flushing && xf == 0.0f && wantType == type; }
    void flush() { flushing = init; }       /* fade out, empty the lines, fade back in (a new effect is empty) */

    void process(float *L, float *R, int n)
    {
        if (isIdleOff()) {
            if (sMix != tMix || sP1 != tP1 || sP2 != tP2 || tail > 0.0f) {
                for (int i = 0; i < n; i++) {
                    sMix += (tMix - sMix) * kp;
                    sP1 += (tP1 - sP1) * kp;
                    sP2 += (tP2 - sP2) * kp;
                    tail *= 0.9999f;
                }
                tail = flushDn(tail);
            }
            return;
        }
        for (int i = 0; i < n; i++) {
            /* a new type or off fades out, then the new type fades in; a silent effect changes type at once */
            bool wantRun = wantOn;
            if (wantType != type || flushing || (!wantRun && xf > 0.0f)) {
                xf -= kx;
                if (xf <= 0.0f) {
                    xf = 0.0f;
                    type = wantType;
                    flushing = false;
                    clearState();               /* estimate: off empties the lines too, so no old tail comes back */
                }
            } else if (wantType == type && wantRun && xf < 1.0f) {
                xf = minf(1.0f, xf + kx);
            }
            on = xf > 0.0f;
            sMix += (tMix - sMix) * kp;
            sP1 += (tP1 - sP1) * kp;
            sP2 += (tP2 - sP2) * kp;
            float x0 = L[i], x1 = R[i];
            if (!on) {                       /* off: the dry as it is */
                tail *= 0.9999f;
                continue;
            }
            float wl = x0, wr = x1;
            run(x0, x1, wl, wr);
            float m = sMix * xf, s = 1.0f - m;   /* estimate: a linear mix, the wet in time with the dry */
            L[i] = x0 * s + wl * m;
            R[i] = x1 * s + wr * m;
            float a = std::fabs(wl) + std::fabs(wr);
            tail = a > tail ? a : tail * 0.99995f;
        }
        for (int c = 0; c < 2; c++) {
            bbdLp[c] = flushDn(bbdLp[c]);
            dsLp[c] = flushDn(dsLp[c]);
            hpS1[c] = flushDn(hpS1[c]);
            hpS2[c] = flushDn(hpS2[c]);
            rvHp[c] = flushDn(rvHp[c]);
            for (int k = 0; k < 6; k++)
                ph6[c][k] = flushDn(ph6[c][k]);
        }
        for (float &v : rvLp)
            v = flushDn(v);
    }

private:
    /* estimate: the reverb's line and allpass lengths (samples at 44.1 kHz) */
    static constexpr float RV_LEN[8] = {1557, 1617, 1491, 1422, 1277, 1356, 1188, 1116};
    static constexpr float RV_AP[4] = {142, 107, 379, 277};
    /* estimate: the order (one source, Patch Base); the quarter triplet 2/3 beat, where the guides print 1 1/3 */
    static constexpr float DLY_BEATS[11] = {0.25f, 0.375f, 1.0f / 3.0f, 0.5f, 0.75f, 2.0f / 3.0f, 1.0f, 1.5f, 2.0f, 3.0f, 4.0f};

    float sr = 44100.0f;
    float kp = 1.0f - 0.9988668f, kx = 1.0f / 529.2f;
    float ktBbd = 0.00012f, ktDly = 0.00035f;
    float eckMono = 0.6565f, eckDdl = 0.5497f, eckBbd = 0.5686f;
    bool init = false, wantOn = false, on = false, synced = false, flushing = false;
    int wantType = FX_DDL_STEREO, type = FX_DDL_STEREO, syncTime = 3;
    float tMix = 0, tP1 = 0, tP2 = 0, sMix = 0, sP1 = 0, sP2 = 0, xf = 0, bpm = 120, trackHz = 0, tail = 0;
    float dlTime[2] = {0.25f, 0.25f};     /* the delay's time, gliding (seconds) */

    std::vector<float> dl[2], md[2], rvLine[8], rvAp[4];
    int dlN = 1, dlW = 0, mdN = 1, mdW = 0;
    int rvW[8] = {}, rvApW[4] = {};
    float rvLp[8] = {}, rvHp[2] = {}, rvMph[8] = {};
    float lfoPh = 0.0f, ph6[2][6] = {}, fbS[2] = {}, bbdLp[2] = {}, bbdWob = 0.0f;
    float hpS1[2] = {}, hpS2[2] = {}, dsLp[2] = {}, ringPh = 0.0f;
    uint32_t seed = 0x13579BDFu;

    void clearState()
    {
        float keep = tail;
        clear();
        tail = keep;
    }
    inline float rd(const std::vector<float> &b, int N, int w, float d) const   /* d samples back, interpolated */
    {
        float p = (float)w - d;
        while (p < 0.0f)
            p += (float)N;
        int i0 = (int)p;
        float f = p - (float)i0;
        float a = b[(size_t)(i0 & (N - 1))], c = b[(size_t)((i0 + 1) & (N - 1))];
        return a + (c - a) * f;
    }
    float delaySeconds()
    {
        if (synced) {
            float t = DLY_BEATS[syncTime] * 60.0f / bpm;   /* estimate: P1 and CLOCK DIVIDE do nothing */
            while (t > 1.0f)                               /* estimate: 1 s for DDL Stereo too, past its free 0.727 s */
                t *= 0.5f;
            return t;
        }
        /* estimate: the Rev2's times, from Dafonk's recordings: straight lines over TIME (0..255) */
        float x = sP1 / 255.0f;
        if (type == FX_DDL_STEREO)
            return 0.00287f + 0.72453f * x;
        if (type == FX_BBD)
            return 0.1876f + 1.3003f * x;
        return 0.00287f + 1.45013f * x;
    }

    void run(float x0, float x1, float &yl, float &yr)
    {
        const float isr = 1.0f / sr;
        switch (type) {
        case FX_DELAY_MONO:
        case FX_DDL_STEREO:
        case FX_BBD: {
            float t = delaySeconds();
            const float kt = type == FX_BBD ? ktBbd : ktDly;       /* estimate: the glide (a tape's bend, no click) */
            dlTime[0] += (t - dlTime[0]) * kt;
            float fb = minf(sP2 / 127.0f * 1.02f, 0.98f);          /* estimate: the feedback curve */
            if (type == FX_BBD)                                    /* estimate: P2 127 loops forever (SOS, guyaguy) */
                fb = sP2 / 127.0f / 0.945f;                        /* the loop gain: P2 / 127 */
            float d = dlTime[0] * sr;
            if (type == FX_BBD) {                                  /* estimate: a wobble, as a BBD's clock drifts */
                bbdWob += 2.0f * PI * 0.6f * isr;
                if (bbdWob > 2.0f * PI)
                    bbdWob -= 2.0f * PI;
                d *= 1.0f + 0.0025f * fastSin0To2Pi(bbdWob);
            }
            d = clampf(d, 2.0f, (float)dlN - 4.0f);
            /* estimate: the echoes' tone, from Dafonk's recordings: a low-pass at about 7.5 kHz (mono), 5.6 kHz
             * (DDL), 5.9 kHz (BBD) */
            /* estimate: in the loop, so each repeat is darker */
            const float eck = type == FX_DELAY_MONO ? eckMono : type == FX_DDL_STEREO ? eckDdl : eckBbd;
            if (type != FX_DDL_STEREO) {                           /* estimate: both centred (guyaguy, LPF83) */
                float in = 0.5f * (x0 + x1), y = rd(dl[0], dlN, dlW, d);   /* estimate: a mono input */
                bbdLp[0] += (y - bbdLp[0]) * eck;
                y = bbdLp[0];
                if (type == FX_BBD)                                /* estimate: BBD: dark and darker, saturating */
                    dl[0][(size_t)dlW] = softT((in + y * fb) * 0.9f) * 1.05f + 1e-9f * rndF(seed);
                else
                    dl[0][(size_t)dlW] = in + softT(y * fb);   /* estimate: a soft clip */
                yl = yr = y;
            } else {                                               /* estimate: cross-feedback (Razmo, maxter) */
                float a = rd(dl[0], dlN, dlW, d), b = rd(dl[1], dlN, dlW, d);
                bbdLp[0] += (a - bbdLp[0]) * eck;
                bbdLp[1] += (b - bbdLp[1]) * eck;
                a = bbdLp[0];
                b = bbdLp[1];
                dl[0][(size_t)dlW] = x1 + b * fb;                  /* each side's first repeat on the other side */
                dl[1][(size_t)dlW] = x0 + a * fb;
                yl = a;
                yr = b;
            }
            dlW = (dlW + 1) & (dlN - 1);
            break;
        }
        case FX_CHORUS:
        case FX_FLANGER1:
        case FX_FLANGER2: {
            float rate;
            if (type == FX_CHORUS) {
                /* estimate: Dafonk's recordings, 0.045 / 0.52 / 1.84 / 3.16 / 3.66 Hz at 0 / 25 / 50 / 75 / 100 % */
                static const float HZ[5] = {0.045f, 0.52f, 1.84f, 3.16f, 3.66f};
                static const float LOG2_RATIO[4] = {
                    std::log2(0.52f / 0.045f),
                    std::log2(1.84f / 0.52f),
                    std::log2(3.16f / 1.84f),
                    std::log2(3.66f / 3.16f)
                };
                float x = clampf(sP1 * (1.0f / 255.0f), 0.0f, 1.0f) * 4.0f;
                int i = x >= 3.0f ? 3 : (int)x;
                rate = HZ[i] * fexp2(LOG2_RATIO[i] * (x - (float)i));   /* estimate: a log curve between them */
            } else {
                const float u = sP1 * (1.0f / 255.0f);
                rate = 0.02f + u * u * 6.0f;   /* estimate: the flangers' rate */
            }
            float depth = sP2 / 127.0f;
            lfoPh += rate * isr;
            if (lfoPh >= 1.0f)
                lfoPh -= 1.0f;
            md[0][(size_t)mdW] = x0 + (type != FX_CHORUS ? fbS[0] : 0.0f);   /* estimate: no chorus feedback */
            md[1][(size_t)mdW] = x1 + (type != FX_CHORUS ? fbS[1] : 0.0f);
            if (type == FX_CHORUS) {
                /* estimate: the Rev2's chorus, from Dafonk's recordings: a triangle, left and right 180 degrees
                 * apart, the depth a straight line (8.8 ms peak to peak at full) */
                float tri = lfoPh < 0.5f ? 2.0f * lfoPh : 2.0f - 2.0f * lfoPh;
                float base = 0.008f * sr, sw = 0.0088f * depth * sr;   /* estimate: the base delay */
                yl = rd(md[0], mdN, mdW, base + sw * (tri - 0.5f));
                yr = rd(md[1], mdN, mdW, base + sw * (0.5f - tri));
            } else {
                /* estimate: the flangers' sine, the right side 90 degrees ahead */
                const float phRad = 2.0f * PI * lfoPh;
                float ml = 0.5f + 0.5f * std::sin(phRad), mr = 0.5f + 0.5f * std::cos(phRad);
                bool f1 = type == FX_FLANGER1;
                /* estimate: flanger 1's feedback and both delays (flanger 2: no feedback, as both guides say) */
                float fb = f1 ? 0.86f : 0.0f;
                float base = (f1 ? 0.0002f : 0.0006f) * sr, sw = (0.0002f + 0.0065f * depth) * sr;
                float a = rd(md[0], mdN, mdW, base + sw * ml), b = rd(md[1], mdN, mdW, base + sw * mr);
                fbS[0] = softT(a * fb);   /* estimate: a soft clip */
                fbS[1] = softT(b * fb);
                /* both through zero; estimate: against the dry delayed to mid-sweep, x 0.6 */
                yl = 0.6f * (a - rd(md[0], mdN, mdW, base + sw * 0.5f));
                yr = 0.6f * (b - rd(md[1], mdN, mdW, base + sw * 0.5f));
            }
            mdW = (mdW + 1) & (mdN - 1);
            break;
        }
        case FX_PHASER_HI:
        case FX_PHASER_LO:
        case FX_PHASER_MST: {
            const float u = sP1 * (1.0f / 255.0f);
            float rate = 0.03f + u * u * 7.0f, depth = sP2 * (1.0f / 127.0f); /* estimate: the rate */
            float fb = type == FX_PHASER_HI ? 0.78f : type == FX_PHASER_LO ? 0.35f : 0.6f;  /* estimate: the feedback */
            lfoPh += rate * isr;
            if (lfoPh >= 1.0f)
                lfoPh -= 1.0f;
            for (int c = 0; c < 2; c++) {
                float ph = lfoPh + (c ? 0.25f : 0.0f);   /* estimate: all three in stereo (Razmo) */
                if (ph >= 1.0f)
                    ph -= 1.0f;
                float m = 0.5f + 0.5f * fastSin0To2Pi(2.0f * PI * ph);   /* estimate: a sine */
                float fc = 180.0f * fexp2(depth * 4.5f * m + (1.0f - depth) * 2.0f);   /* estimate: the sweep */
                float t = tanW(clampf(PI * fc * isr, 0.0f, 1.2f)), a = (t - 1.0f) / (t + 1.0f);
                float x = (c ? x1 : x0) + fbS[c] * fb;
                for (int k = 0; k < 6; k++) {                    /* first-order allpasses */
                    float y = a * x + ph6[c][k];
                    ph6[c][k] = x - a * y;
                    x = y;
                }
                fbS[c] = softT(x);   /* estimate: a soft clip */
                (c ? yr : yl) = x;
            }
            /* estimate: half wet, half dry, as the notches need the dry */
            yl = 0.5f * (yl + x0);
            yr = 0.5f * (yr + x1);
            break;
        }
        case FX_REVERB: {
            /* estimate: eight lines with a Householder mix, each damped (COLOUR) and gently moving; TIME: the decay */
            float t60 = 0.3f + std::pow(sP1 / 255.0f, 1.6f) * 14.0f;   /* estimate: 0.3 to 14.3 s */
            /* estimate: COLOUR tilts (Razmo, jurfin): the lines' low-pass opens up to P2 42, a high-pass rises above */
            float tilt = sP2 / 127.0f * 3.0f;
            float damp = 1500.0f * fexp2(minf(tilt, 1.0f) * 3.6f);   /* estimate: 1.5 to 18 kHz */
            float hp = 5.0f * fexp2(maxf(tilt - 1.0f, 0.0f) * 4.3f);  /* estimate: on the output, 5 Hz to 1.9 kHz */
            float kd = 1.0f - std::exp(-2.0f * PI * damp * isr), kh = 1.0f - std::exp(-2.0f * PI * hp * isr);
            float in = 0.35f * (x0 + x1);   /* estimate: a mono input */
            for (int i = 0; i < 4; i++) {                        /* estimate: input diffusion */
                auto &b = rvAp[i];
                int N = (int)b.size(), w = rvApW[i];
                float z = b[(size_t)w], y = -0.6f * in + z;
                b[(size_t)w] = in + 0.6f * y;
                rvApW[i] = (w + 1 < N) ? (w + 1) : 0;
                in = y;
            }
            const float srScale = sr * (1.0f / 44100.0f);
            const float lenScale = srScale * (1.0f + 0.4f * minf(sP1 * (1.5f / 255.0f), 1.0f));
            const float modDepth = 6.0f * srScale;
            const float gScale = -9.96578428f * isr / t60;
            float o[8], sum = 0.0f;
            for (int i = 0; i < 8; i++) {
                auto &b = rvLine[i];
                int N = (int)b.size();
                rvMph[i] += (0.3f + 0.07f * (float)i) * isr;   /* estimate: the motion (6 samples@44.1k at 0.3..0.79 Hz) */
                if (rvMph[i] >= 1.0f)
                    rvMph[i] -= 1.0f;
                /* estimate: TIME lengthens the lines, up to 40 % */
                float d = minf(RV_LEN[i] * lenScale + modDepth * fastSin0To2Pi(2.0f * PI * rvMph[i]), (float)N - 3.0f);
                float p = (float)rvW[i] - d;
                while (p < 0.0f)
                    p += (float)N;
                int i0 = (int)p;
                float f = p - (float)i0;
                if (i0 >= N)
                    i0 -= N;
                int i1 = (i0 + 1 < N) ? (i0 + 1) : 0;
                float a = b[(size_t)i0], c = b[(size_t)i1];
                float y = a + (c - a) * f;
                float g = fexp2(gScale * d);
                rvLp[i] += (y - rvLp[i]) * kd;
                o[i] = rvLp[i] * g;
                sum += o[i];
            }
            sum *= 0.25f;
            for (int i = 0; i < 8; i++) {
                auto &b = rvLine[i];
                int N = (int)b.size(), w = rvW[i];
                float v = o[i] - sum + ((i & 1) ? in : in * 0.9f);
                b[(size_t)w] = v > 3.0f ? 3.0f : v < -3.0f ? -3.0f : v;
                rvW[i] = (w + 1 < N) ? (w + 1) : 0;
            }
            yl = 0.6f * (o[0] + o[2] + o[4] + o[6]);   /* estimate: the even lines left, the odd right */
            yr = 0.6f * (o[1] + o[3] + o[5] + o[7]);
            rvHp[0] += (yl - rvHp[0]) * kh;
            rvHp[1] += (yr - rvHp[1]) * kh;
            yl -= rvHp[0];
            yr -= rvHp[1];
            break;
        }
        case FX_RINGMOD: {
            /* estimate: P1 0 is a tremolo (jurfin): fixed, 4 Hz to 5.12 kHz; tracking, the lowest note times 1/64 at
             * P1 0, 1:1 at 128, then an octave each 32 */
            bool tracking = sP2 >= 0.5f && trackHz > 0.0f;   /* P2 1 and up tracks (Edisyn) */
            float f;
            if (tracking)
                f = trackHz * std::exp2((sP1 - 128.0f) / (sP1 < 128.0f ? 21.33f : 32.0f));
            else
                f = 4.0f * std::exp2(sP1 / 255.0f * 10.32f);
            ringPh += f * isr;
            if (ringPh >= 1.0f)
                ringPh -= static_cast<float>(static_cast<int>(ringPh));
            float c = std::sin(2.0f * PI * ringPh);   /* estimate: a sine */
            yl = x0 * c;
            /* estimate: some width with tracking off (Razmo): the right carrier 90 degrees ahead */
            yr = x1 * (tracking ? c : std::sin(2.0f * PI * (ringPh + 0.25f)));
            break;
        }
        case FX_DISTORTION: {
            /* estimate: a near-clean boost up to about P1 150 to 190, heavy drive above (Montyrivers, jurfin) */
            const float u = sP1 * (1.0f / 255.0f), u2 = u * u, u4 = u2 * u2, u8 = u4 * u4;
            float g = 1.0f + (u8 * u2) * 60.0f;                      /* estimate: up to 35.7 dB */
            float fc = 800.0f * fexp2(sP2 * (4.3f / 127.0f));        /* estimate: 800 Hz to 15.8 kHz */
            float k = 1.0f - std::exp(-2.0f * PI * fc * isr);
            float lvl = 1.0f / (1.0f + 0.35f * std::sqrt(g));        /* estimate: the trim, with the 1.4 below */
            for (int c = 0; c < 2; c++) {
                float x = softT((c ? x1 : x0) * g);   /* estimate: a soft clip, then the tone */
                dsLp[c] += (x - dsLp[c]) * k;
                (c ? yr : yl) = dsLp[c] * lvl * 1.4f;
            }
            break;
        }
        case FX_HPF: {   /* estimate: 2 poles, 12 dB an octave */
            /* estimate: 50 to 120 Hz at P1 6 to 18 (creativespiral), 30 Hz at 0, 9.7 kHz at 255 */
            float fc = 30.0f + sP1 * (2.5f + sP1 * 0.139f);
            float q = 0.5f + sP2 / 127.0f * 9.0f;                /* estimate: Q 0.5 to 9.5 */
            float g = tanW(clampf(PI * fc * isr, 0.0f, 1.2f)), k = 1.0f / q;
            float a1 = 1.0f / (1.0f + g * (g + k)), a2 = g * a1;
            for (int c = 0; c < 2; c++) {
                float x = c ? x1 : x0;
                float v3 = x - hpS2[c], v1 = a1 * hpS1[c] + a2 * v3, v2 = hpS2[c] + g * v1;
                hpS1[c] = 2.0f * v1 - hpS1[c];
                hpS2[c] = 2.0f * v2 - hpS2[c];
                (c ? yr : yl) = softT((x - k * v1 - v2) * 0.8f) * 1.25f;   /* estimate: a soft clip */
            }
            break;
        }
        default: yl = x0; yr = x1;
        }
    }
};
} // namespace rv
