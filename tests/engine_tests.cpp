/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
/* REEVES' engine tests, without JUCE: every factory program at 44.1, 48 and 96 kHz (no NaN, no runaway, sound
 * where there should be, silence after), every effect type, both filters, unison, the arp, both sequencers, any
 * buffer size the same, 8, 16 and 24 voices, the CPU. A failure exits non-zero. */
#include "Engine.h"
#include "UnisonAudio.h"
#include "P08Program.h"
#include "P08Syx.h"
#include "Rev2Syx.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <numeric>
#include <string>
#include <vector>

using namespace rv;
static int fails = 0;
#define CHECK(c, ...)                                                                                                   \
    do {                                                                                                                \
        if (!(c)) {                                                                                                     \
            std::printf("FAIL: " __VA_ARGS__);                                                                          \
            std::printf("\n");                                                                                          \
            fails++;                                                                                                    \
        }                                                                                                               \
    } while (0)

struct Stats {
    float peak = 0, rms = 0;
    bool nan = false;
};
static Stats run(Engine &e, int frames, int block = 256)
{
    std::vector<float> L(block), R(block);
    Stats s;
    double sum = 0;
    int done = 0;
    while (done < frames) {
        int n = std::min(block, frames - done);
        e.render(L.data(), R.data(), n);
        for (int i = 0; i < n; i++) {
            if (!std::isfinite(L[i]) || !std::isfinite(R[i]))
                s.nan = true;
            s.peak = std::max(s.peak, std::max(std::fabs(L[i]), std::fabs(R[i])));
            sum += L[i] * L[i] + R[i] * R[i];
        }
        done += n;
    }
    s.rms = (float)std::sqrt(sum / (2.0 * frames));
    return s;
}

static void chord(Engine &e, bool on)
{
    const int notes[4] = {48, 55, 60, 64};
    for (int n : notes)
        on ? e.noteOn(n, 0.8f) : e.noteOff(n);
}

/* renders one second and returns its pitch */
static float pitchHz(Engine &e, double sr)
{
    int frames = (int)sr, first = 0, last = 0, n = 0;
    std::vector<float> L(frames), R(frames);
    e.render(L.data(), R.data(), frames);
    for (int i = 1; i < frames; i++)
        if (L[i - 1] < 0.0f && L[i] >= 0.0f) {
            first = n++ ? first : i;
            last = i;
        }
    return n > 1 ? (float)(n - 1) * (float)sr / (float)(last - first) : 0.0f;
}

/* Filter Test's filter alone: its pitch is the cutoff */
static Program filterTest()
{
    Program p;
    programInit(p);
    p.layer[0][L_O1_SHAPE] = SH_OFF;
    p.layer[0][L_RESO] = 127;
    p.layer[0][L_CUTOFF] = 24;
    p.layer[0][L_KEYAMT] = 64;
    p.layer[0][L_NOISE] = 2;
    return p;
}

static float noteHz(const Program &p, int note, float vel = 1.0f)
{
    Engine e;
    e.prepare(48000.0);
    e.setProgram(p);
    e.noteOn(note, vel);
    run(e, 24000);
    return pitchHz(e, 48000.0);
}

/* the factory banks that main's arguments name (hardware factory files stay out of the repo): none if missing */
static std::vector<uint8_t> p08Bank, rev2Bank;

static std::vector<uint8_t> fileBytes(const char *path)
{
    std::ifstream f(path, std::ios::binary);
    return std::vector<uint8_t>(std::istreambuf_iterator<char>(f), {});
}

/* one second of a note at 48 kHz, from 0.1 s after the key (the knobs and DC filter settle first) */
static std::vector<float> noteSamples(const Program &p, int note)
{
    Engine e;
    e.prepare(48000.0);
    e.setProgram(p);
    e.noteOn(note, 1.0f);
    run(e, 4800);
    std::vector<float> L(48000), R(48000);
    e.render(L.data(), R.data(), 48000);
    return L;
}

/* the rms of the same second */
static float noteRms(const Program &p, int note)
{
    Engine e;
    e.prepare(48000.0);
    e.setProgram(p);
    e.noteOn(note, 1.0f);
    run(e, 4800);
    return run(e, 48000).rms;
}

/* the amplitude of the sine at hz in one second at 48 kHz (Goertzel; exact at whole hertz) */
static float amplitudeAt(const std::vector<float> &x, double hz)
{
    const double c = 2.0 * std::cos(2.0 * M_PI * hz / 48000.0);
    double s1 = 0.0, s2 = 0.0;
    for (float v : x) {
        const double s = v + c * s1 - s2;
        s2 = s1;
        s1 = s;
    }
    return (float)(2.0 * std::sqrt(s1 * s1 + s2 * s2 - c * s1 * s2) / (double)x.size());
}

/* note 48 for 2 s, then 3 s of `to` from its key; 48 lets go just after `to` (legato) or 1 s before */
static std::vector<float> twoNotes(const Program &p, int to, bool legato)
{
    Engine e;
    e.prepare(48000.0);
    e.setProgram(p);
    e.noteOn(48, 1.0f);
    run(e, 96000);
    if (!legato) {
        e.noteOff(48);
        run(e, 48000);
    }
    e.noteOn(to, 1.0f);
    e.noteOff(48);
    std::vector<float> L(144000), R(144000);
    e.render(L.data(), R.data(), 144000);
    return L;
}

/* seconds into x (48 kHz) to the first cycle at or above note (rising zero crossing to rising zero crossing) */
static float secondsToNote(const std::vector<float> &x, float note)
{
    float last = -1.0f;
    for (size_t i = 1; i < x.size(); i++) {
        if (x[i - 1] >= 0.0f || x[i] < 0.0f)
            continue;
        const float at = (float)i - x[i] / (x[i] - x[i - 1]);
        if (last >= 0.0f && 69.0f + 12.0f * std::log2(48000.0f / (at - last) / 440.0f) >= note)
            return at / 48000.0f;
        last = at;
    }
    return -1.0f;
}

/* each area's tests of documented facts, one function an area */
static void oscillatorFacts()
{
    /* SUB OCTAVE 100: its fundamental 5.5 dB under the saw's (REEVES's recordings of a Rev2) */
    {
        Program saw;
        programInit(saw);
        Program sub = saw;
        sub.layer[0][L_OSC_MIX] = 127;
        sub.layer[0][L_SUB] = 100;
        const float subAmp = amplitudeAt(noteSamples(sub, 69), 220.0);
        const float sawAmp = amplitudeAt(noteSamples(saw, 69), 440.0);
        const float db = 20.0f * std::log10(subAmp / sawAmp);
        std::printf("  SUB OCTAVE 100: %+.2f dB from the saw's fundamental\n", db);
        CHECK(std::fabs(db + 5.5f) < 0.5f, "SUB OCTAVE 100: %+.2f dB from the saw's fundamental, not -5.5", db);
    }
    /* PULSE: SHAPE MOD is the width in percent, 50 a square, '08 mode too (Rev2 UG p.21, P08 manual p.14; Robot
     * Heart, forum topic 1573 #71) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_PULSE;
        auto pulse = [&p](int width, bool p08) {
            p.layer[0][L_O1_SHMOD] = (int16_t)width;
            p.fromP08 = p08;
            return noteSamples(p, 57);
        };
        /* the share of the cycle above 0, the wave's mean */
        auto highPercent = [](const std::vector<float> &x) {
            const auto high = std::count_if(x.begin(), x.end(), [](float v) { return v > 0.0f; });
            return 100.0f * (float)high / (float)x.size();
        };
        const auto square = pulse(50, false);
        const float at50 = highPercent(square), at25 = highPercent(pulse(25, false)),
                    at75 = highPercent(pulse(75, false)), p08At50 = highPercent(pulse(50, true));
        const float second = 20.0f * std::log10(amplitudeAt(square, 440.0) / amplitudeAt(square, 220.0));
        std::printf("  PULSE 25, 50, 75: %.1f, %.1f, %.1f %% high ('08 mode 50: %.1f); 50's 2nd harmonic %.1f dB\n",
                    at25, at50, at75, p08At50, second);
        CHECK(std::fabs(at50 - 50.0f) < 2.0f && second < -30.0f, "PULSE 50: %.1f %% high, 2nd harmonic %.1f dB", at50,
              second);
        CHECK(std::fabs(at25 - 25.0f) < 2.0f && std::fabs(at75 - 75.0f) < 2.0f, "PULSE 25, 75: %.1f, %.1f %% high",
              at25, at75);
        CHECK(std::fabs(p08At50 - 50.0f) < 2.0f, "'08 mode PULSE 50: %.1f %% high", p08At50);
    }
    /* Fixed Time: 12 and 36 semitones take the same time, in poly and as a legato move in UNISON (Rev2 UG p.60) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_TRI;
        p.layer[0][L_AREL] = 0;
        p.layer[0][L_GLIDE] = 1;
        p.layer[0][L_GLIDE_MODE] = GM_TIME;
        p.layer[0][L_O1_GLIDE] = p.layer[0][L_O2_GLIDE] = 90;
        p.layer[0][L_KEY_MODE] = KM_LAST;
        Program u = p;
        u.layer[0][L_UNISON] = 1;
        /* (halfway: 54 and 66) */
        const float poly12 = secondsToNote(twoNotes(p, 60, false), 54.0f);
        const float poly36 = secondsToNote(twoNotes(p, 84, false), 66.0f);
        const float uni12 = secondsToNote(twoNotes(u, 60, true), 54.0f);
        const float uni36 = secondsToNote(twoNotes(u, 84, true), 66.0f);
        std::printf("  Fixed Time 90, halfway through 12 and 36 semitones: %.3f, %.3f s; UNISON legato %.3f, %.3f s\n",
                    poly12, poly36, uni12, uni36);
        CHECK(poly12 > 0.1f && std::fabs(poly36 / poly12 - 1.0f) < 0.1f,
              "Fixed Time: halfway at %.3f s (12 semitones), %.3f s (36)", poly12, poly36);
        CHECK(uni12 > 0.1f && std::fabs(uni36 / uni12 - 1.0f) < 0.1f,
              "Fixed Time, UNISON legato: halfway at %.3f s (12 semitones), %.3f s (36)", uni12, uni36);
    }
    /* FREQ steps in semitones; FINE in cents, 50 the middle (Rev2 UG p.21, P08 manual p.13) */
    {
        auto hz = [](int freq, int fine) {
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = SH_TRI;
            p.layer[0][L_O1_FREQ] = (int16_t)freq;
            p.layer[0][L_O1_FINE] = (int16_t)fine;
            return noteHz(p, 69);
        };
        const float base = hz(24, 50);
        const float octave = 1200.0f * std::log2(hz(36, 50) / base), down = 1200.0f * std::log2(hz(24, 0) / base),
                    up = 1200.0f * std::log2(hz(24, 100) / base);
        CHECK(std::fabs(octave - 1200.0f) < 2.0f, "FREQ 36: %+.1f cents from FREQ 24, not +1200", octave);
        CHECK(std::fabs(down + 50.0f) < 1.0f && std::fabs(up - 50.0f) < 1.0f, "FINE 0, 100: %+.2f, %+.2f cents", down,
              up);
    }
    /* KEY off: the key leaves the pitch, modulation still moves it (Rev2 UG p.64) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_TRI;
        p.layer[0][L_O1_FREQ] = 60;
        p.layer[0][L_O1_KEY] = 0;
        Program up = p;
        up.layer[0][L_MOD1 + MOD_SRC] = MS_DC;
        up.layer[0][L_MOD1 + MOD_AMT] = 127 + 24;
        up.layer[0][L_MOD1 + MOD_DST] = MD_OSC1_FREQ;
        const float low = noteHz(p, 40), high = noteHz(p, 90), raised = noteHz(up, 40);
        CHECK(std::fabs(low - 261.6f) < 1.0f && std::fabs(high - 261.6f) < 1.0f, "KEY off, notes 40, 90: %.1f, %.1f Hz",
              low, high);
        CHECK(std::fabs(raised - 523.3f) < 1.0f, "KEY off, DC 24 to Osc 1 Freq: %.1f Hz, not 523.3", raised);
    }
    /* PITCH BEND RANGE: the same up and down; 0 bends nothing (Rev2 UG p.61, P08 manual p.19) */
    {
        auto bentCents = [](int range, float amount) {
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = SH_TRI;
            p.layer[0][L_PB_RANGE] = (int16_t)range;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(69, 1.0f);
            e.bend(amount);
            run(e, 24000);
            return 1200.0f * std::log2(pitchHz(e, 48000.0) / 440.0f);
        };
        const float up = bentCents(7, 1.0f), down = bentCents(7, -1.0f), none = bentCents(0, 1.0f);
        CHECK(std::fabs(up - 700.0f) < 3.0f && std::fabs(down + 700.0f) < 3.0f,
              "PITCH BEND RANGE 7, up and down: %+.1f, %+.1f cents", up, down);
        CHECK(std::fabs(none) < 1.0f, "PITCH BEND RANGE 0, bent up: %+.2f cents", none);
    }
    /* A4 at 442 Hz: a custom tuning table holds the master tune, so note 69 plays 442 Hz, not 444 */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_TRI;
        const float master = 1200.0f * std::log2(442.0f / 440.0f);
        float cents[128];
        for (int n = 0; n < 128; n++)
            cents[n] = 100.0f * (float)n + master;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.setMicrotuning(cents, master, true);
        e.noteOn(69, 1.0f);
        run(e, 24000);
        const float hz = pitchHz(e, 48000.0);
        CHECK(std::fabs(hz - 442.0f) < 0.5f, "A4 442 Hz as a custom table: note 69 plays %.2f Hz", hz);
    }
    /* SUB OCTAVE: an octave under Osc 1 (Rev2 UG p.22) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_OSC_MIX] = 127;
        p.layer[0][L_SUB] = 127;
        const float hz = noteHz(p, 69);
        CHECK(std::fabs(hz - 220.0f) < 1.0f, "SUB OCTAVE under note 69: %.1f Hz, not 220", hz);
    }
    /* SYNC: Osc 1 restarts at each Osc 2 cycle, so the output repeats at Osc 2's period (Rev2 UG p.22, P08 manual
     * p.14) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_FREQ] = 31;
        p.layer[0][L_O2_SHAPE] = SH_SAW;
        Program synced = p;
        synced.layer[0][L_SYNC] = 1;
        /* the lag of the strongest autocorrelation from 100 to 250 samples (one period: two would tie) */
        auto period = [](const std::vector<float> &x) {
            int best = 0;
            double most = 0.0;
            for (int lag = 100; lag <= 250; lag++) {
                double r = 0.0;
                for (size_t n = 0; n < 40000; n++)
                    r += x[n] * x[n + (size_t)lag];
                best = r > most ? lag : best;
                most = std::max(most, r);
            }
            return best;
        };
        const int free = period(noteSamples(p, 57)), locked = period(noteSamples(synced, 57));
        CHECK(free == 146 && locked == 218, "SYNC off, on: periods %d, %d samples, not 146, 218", free, locked);
    }
    /* SHAPE MOD 0 plays the plain saw and triangle (Paul Dither and andy_seq, forum topic 1573 #8, #19) */
    {
        Program p;
        programInit(p);
        const auto saw = noteSamples(p, 57);
        p.layer[0][L_O1_SHAPE] = SH_TRI;
        const auto tri = noteSamples(p, 57);
        auto harmonicDb = [](const std::vector<float> &x, int n) {
            return 20.0f * std::log10(amplitudeAt(x, 220.0 * n) / amplitudeAt(x, 220.0));
        };
        const float saw2 = harmonicDb(saw, 2), saw3 = harmonicDb(saw, 3), tri2 = harmonicDb(tri, 2);
        CHECK(std::fabs(saw2 + 6.0f) < 0.5f && std::fabs(saw3 + 9.5f) < 0.5f,
              "SHAPE MOD 0: the saw's 2nd and 3rd harmonics at %.1f, %.1f dB", saw2, saw3);
        CHECK(tri2 < -40.0f, "SHAPE MOD 0: the triangle's 2nd harmonic at %.1f dB", tri2);
    }
    /* SHAPE MOD 50 reshapes Saw+Tri and the triangle too (andy_seq, forum topic 1573 #19) */
    {
        auto reshaped = [](int shape) {
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = (int16_t)shape;
            p.layer[0][L_O1_RESET] = 1;
            const auto plain = noteSamples(p, 57);
            p.layer[0][L_O1_SHMOD] = 50;
            const auto shaped = noteSamples(p, 57);
            auto close = [](float a, float b) { return std::fabs(a - b) <= 0.05f; };
            return std::mismatch(plain.begin(), plain.end(), shaped.begin(), close).first != plain.end();
        };
        const bool sawTri = reshaped(SH_SAWTRI), tri = reshaped(SH_TRI);
        CHECK(sawTri && tri, "SHAPE MOD 50 reshapes Saw+Tri: %d, the triangle: %d", sawTri, tri);
    }
    /* REEVES's fit: SHAPE MOD 25, 50 and 75 put the saw's second drop at 73, 40 and 7 % of the cycle (its recordings
     * of a Rev2) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_RESET] = 1;
        const float cycle = 48000.0f / 110.0f;
        auto steepestFall = [](const std::vector<float> &x, size_t from, size_t to) {
            size_t at = from;
            for (size_t i = from; i < to; i++)
                at = x[i] - x[i + 1] > x[at] - x[at + 1] ? i : at;
            return at;
        };
        /* the wrap: the plain saw's only drop */
        const size_t wrap = steepestFall(noteSamples(p, 45), 0, 437);
        auto dropPercent = [&](int shapeMod) {
            p.layer[0][L_O1_SHMOD] = (int16_t)shapeMod;
            return 100.0f * (float)(steepestFall(noteSamples(p, 45), wrap + 20, wrap + 417) - wrap) / cycle;
        };
        const float at25 = dropPercent(25), at50 = dropPercent(50), at75 = dropPercent(75);
        CHECK(std::fabs(at25 - 73.0f) < 2.0f && std::fabs(at50 - 40.0f) < 2.0f && std::fabs(at75 - 7.0f) < 2.0f,
              "SHAPE MOD 25, 50, 75: the saw's second drop at %.1f, %.1f, %.1f %% of the cycle", at25, at50, at75);
    }
    /* '08 SHAPE: 0 Off, 1 Sawtooth, 2 Triangle, 3 Saw/Tri, 4-103 a pulse of width 0-99 (P08 manual p.45) */
    {
        /* osc 1's SHAPE byte in, 100 x SHAPE + SHAPE MOD out */
        auto read = [](uint8_t shape) {
            uint8_t raw[P08_BYTES] = {};
            raw[2] = shape;
            Program p;
            p08ToProgram(raw, p);
            return p.layer[0][L_O1_SHAPE] * 100 + p.layer[0][L_O1_SHMOD];
        };
        const int got[5] = {read(0), read(1), read(2), read(3), read(54)};
        const int want[5] = {SH_OFF * 100, SH_SAW * 100, SH_TRI * 100, SH_SAWTRI * 100, SH_PULSE * 100 + 50};
        CHECK(std::equal(got, got + 5, want), "'08 SHAPE 0, 1, 2, 3, 54 read as %d, %d, %d, %d, %d", got[0], got[1],
              got[2], got[3], got[4]);
    }
    /* '08 mode: modulation past the end turns a pulse off too (P08 manual p.14); the Rev2's narrowest still sounds */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_PULSE;
        p.layer[0][L_O1_SHMOD] = 10;
        p.layer[0][L_MOD1 + MOD_SRC] = MS_DC;
        p.layer[0][L_MOD1 + MOD_AMT] = 127 - 60;
        p.layer[0][L_MOD1 + MOD_DST] = MD_OSC1_SHAPE;
        const float rev2 = noteRms(p, 48);
        p.fromP08 = true;
        const float p08 = noteRms(p, 48);
        CHECK(rev2 > 0.002f && p08 < 0.0002f, "pulse 10, DC -60 to its shape: rms %.4f, '08 mode %.5f", rev2, p08);
    }
    /* OSC MIX: 0 plays only Osc 1, 127 only Osc 2 (Rev2 UG p.22) */
    {
        Program only1;
        programInit(only1);
        Program only2 = only1;
        only2.layer[0][L_O1_SHAPE] = SH_OFF;
        only2.layer[0][L_O2_SHAPE] = SH_SAW;
        auto rmsAt = [](Program p, int mix) {
            p.layer[0][L_OSC_MIX] = (int16_t)mix;
            return noteRms(p, 57);
        };
        const float one0 = rmsAt(only1, 0), one127 = rmsAt(only1, 127), two0 = rmsAt(only2, 0),
                    two127 = rmsAt(only2, 127);
        CHECK(one0 > 0.01f && one127 < 1e-4f && two0 < 1e-4f && two127 > 0.01f,
              "OSC MIX 0, 127: Osc 1 alone at rms %.5f, %.5f; Osc 2 alone at %.5f, %.5f", one0, one127, two0, two127);
    }
    /* OSC MIX 64: a 50-50 mix (Rev2 UG p.22, P08 manual p.14): two saws a fifth apart, their fundamentals level */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O2_SHAPE] = SH_SAW;
        p.layer[0][L_O2_FREQ] = 31;
        p.layer[0][L_OSC_MIX] = 64;
        const auto x = noteSamples(p, 57);
        const float db = 20.0f * std::log10(amplitudeAt(x, 220.0 * std::exp2(7.0 / 12.0)) / amplitudeAt(x, 220.0));
        CHECK(std::fabs(db) < 0.5f, "OSC MIX 64: Osc 2's fundamental %+.2f dB from Osc 1's", db);
    }
    /* NOISE is white: the same power a hertz at 0.5-1 kHz and 2-4 kHz through the open filter (Rev2 UG p.22, P08
     * manual p.14) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_OFF;
        p.layer[0][L_NOISE] = 64;
        const auto x = noteSamples(p, 57);
        auto powerPerHz = [&x](int lo, int hi) {
            double sum = 0.0;
            for (int hz = lo; hz <= hi; hz++)
                sum += std::pow(amplitudeAt(x, hz), 2.0);
            return sum / (double)(hi - lo + 1);
        };
        const float db = 10.0f * (float)std::log10(powerPerHz(2000, 4000) / powerPerHz(500, 1000));
        CHECK(std::fabs(db) < 1.0f, "NOISE: 2-4 kHz %+.2f dB a hertz from 0.5-1 kHz", db);
    }
    /* NOISE in each voice (Rev2 UG p.20): two notes carry twice one note's power, not four times (one shared source) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_OFF;
        p.layer[0][L_NOISE] = 64;
        auto power = [&p](bool two) {
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(48, 1.0f);
            if (two)
                e.noteOn(60, 1.0f);
            run(e, 4800);
            const float rms = run(e, 48000).rms;
            return rms * rms;
        };
        const float ratio = power(true) / power(false);
        CHECK(std::fabs(ratio - 2.0f) < 0.2f, "NOISE: two notes carry %.2f times one note's power, not 2", ratio);
    }
    /* NOISE as a mod source: the same level a hertz at any rate, like the audio NOISE. The period jitter measures
     * that level. */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_TRI;
        p.layer[0][L_MOD1 + MOD_SRC] = MS_NOISE;
        p.layer[0][L_MOD1 + MOD_AMT] = 127 + 8;
        p.layer[0][L_MOD1 + MOD_DST] = MD_OSC1_FREQ;
        auto jitter = [&p](double sr) {
            Engine e;
            e.prepare(sr);
            e.setProgram(p);
            e.noteOn(60, 1.0f);
            run(e, (int)(0.1 * sr));
            std::vector<float> L((size_t)(4.0 * sr)), R(L.size());
            e.render(L.data(), R.data(), (int)L.size());
            std::vector<double> rises;
            for (size_t i = 1; i < L.size(); i++)
                if (L[i - 1] < 0.0f && L[i] >= 0.0f)
                    rises.push_back((double)(i - 1) + L[i - 1] / (L[i - 1] - L[i]));
            double sum = 0.0, sumSq = 0.0;
            const double n = (double)(rises.size() - 1);
            for (size_t i = 1; i < rises.size(); i++) {
                sum += rises[i] - rises[i - 1];
                sumSq += (rises[i] - rises[i - 1]) * (rises[i] - rises[i - 1]);
            }
            const double mean = sum / n;
            return (float)(std::sqrt(sumSq / n - mean * mean) / mean);
        };
        const float at44 = jitter(44100.0), at96 = jitter(96000.0);
        const float db = 20.0f * std::log10(at96 / at44);
        CHECK(std::fabs(db) < 1.0f, "NOISE to Osc 1 Freq: period jitter %.4f at 44.1 kHz, %.4f at 96 kHz (%+.2f dB)",
              at44, at96, db);
    }
    /* OSC SLOP 0 holds the pitch ("very stable, and will not drift"); 127 moves it (Rev2 UG p.20, p.22) */
    {
        auto drift = [](int slop) {
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = SH_TRI;
            p.layer[0][L_SLOP] = (int16_t)slop;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(69, 1.0f);
            run(e, 4800);
            const float first = pitchHz(e, 48000.0);
            run(e, 96000);
            return 1200.0f * std::log2(pitchHz(e, 48000.0) / first);
        };
        const float still = drift(0), moved = drift(127);
        CHECK(std::fabs(still) < 0.1f && std::fabs(moved) > 1.0f,
              "OSC SLOP 0, 127: the pitch 3 s on %+.2f, %+.2f cents from the first second", still, moved);
    }
    /* OSC SLOP moves each oscillator on its own (Sound On Sound's Prophet '08 review): two saws in step
     * beat at 127, so the level of each 50 ms swings */
    {
        auto swing = [](int slop) {
            Program p;
            programInit(p);
            p.layer[0][L_O2_SHAPE] = SH_SAW;
            p.layer[0][L_OSC_MIX] = 64;
            p.layer[0][L_O1_RESET] = p.layer[0][L_O2_RESET] = 1;
            p.layer[0][L_SLOP] = (int16_t)slop;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(57, 1.0f);
            run(e, 4800);
            float lo = 1e9f, hi = 0.0f;
            for (int w = 0; w < 80; w++) {
                const float rms = run(e, 2400).rms;
                lo = std::min(lo, rms);
                hi = std::max(hi, rms);
            }
            return hi / lo - 1.0f;
        };
        const float steady = swing(0), beating = swing(127);
        CHECK(steady < 0.01f && beating > 0.1f, "OSC SLOP 0, 127: two saws' 50 ms level swings %.3f, %.3f", steady,
              beating);
    }
    /* NOTE RESET: on, each note starts its wave at the same point; off, the oscillator runs free (Rev2 UG p.64) */
    {
        /* samples from the key to the first rising zero crossing after 10 ms (past the attack and the hiss) */
        auto firstRise = [](const std::vector<float> &x) {
            auto rise = [](float a, float b) { return a < 0.0f && b >= 0.0f; };
            return (int)(std::adjacent_find(x.begin() + 480, x.end(), rise) - x.begin());
        };
        auto moved = [&firstRise](bool reset) {
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = SH_TRI;
            p.layer[0][L_O1_RESET] = reset;
            p.layer[0][L_AREL] = 0;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            std::vector<float> L(4800), R(4800);
            e.noteOn(57, 1.0f);
            e.render(L.data(), R.data(), 4800);
            const auto first = firstRise(L);
            e.noteOff(57);
            run(e, 48000);
            e.noteOn(57, 1.0f);
            e.render(L.data(), R.data(), 4800);
            return std::abs(firstRise(L) - first);
        };
        const int on = moved(true), off = moved(false);
        CHECK(on <= 2 && off > 2, "NOTE RESET on, off: the second note's first rise %d, %d samples from the first's",
              on, off);
    }
    /* GLIDE (Rev2 UG p.59-60): at 0 it has no effect; Fixed Rate takes twice as long for twice the interval; Fixed
     * Rate A glides when legato */
    {
        Program g;
        programInit(g);
        g.layer[0][L_O1_SHAPE] = SH_TRI;
        g.layer[0][L_AREL] = 0;
        g.layer[0][L_GLIDE] = 1;
        g.layer[0][L_O1_GLIDE] = g.layer[0][L_O2_GLIDE] = 0;
        const float none = secondsToNote(twoNotes(g, 72, false), 71.5f);
        g.layer[0][L_O1_GLIDE] = g.layer[0][L_O2_GLIDE] = 90;
        /* (halfway: 54 and 60) */
        const float t12 = secondsToNote(twoNotes(g, 60, false), 54.0f);
        const float t24 = secondsToNote(twoNotes(g, 72, false), 60.0f);
        g.layer[0][L_GLIDE_MODE] = GM_RATE_A;
        const float legato = secondsToNote(twoNotes(g, 72, true), 60.0f);
        CHECK(none >= 0.0f && none < 0.01f, "GLIDE on at 0: note 72's pitch after %.4f s", none);
        CHECK(t12 > 0.1f && std::fabs(t24 / t12 - 2.0f) < 0.2f,
              "Fixed Rate: halfway at %.3f s (12 semitones), %.3f s (24)", t12, t24);
        CHECK(legato > 0.1f, "Fixed Rate A, legato: halfway through 24 semitones at %.3f s", legato);
    }
    /* the basic program's oscillators and glide: layer B ("Basic Program B") of the Rev2's factory bank 2, program
     * 10 (a test vector, docs/SYSEX.md) */
    if (!rev2Bank.empty()) {
        const auto bank = rev2ReadSyx(rev2Bank.data(), rev2Bank.size());
        Program basic;
        programInit(basic);
        const int16_t *got = basic.layer[0], *want = bank.at(2 * 128 + 10).program.layer[1];
        /* (the oscillator and glide fields run from L_O1_FREQ to L_GLIDE_MODE) */
        const bool same = std::equal(got + L_O1_FREQ, got + L_CUTOFF, want + L_O1_FREQ) &&
                          got[L_PB_RANGE] == want[L_PB_RANGE];
        CHECK(same, "the basic program's oscillator or glide settings differ from the Rev2's (factory 2-10, layer B)");
    }
}

/* holds a note 0.5 s, then returns the rms of the next 0.5 s */
static float heldRms(const Program &p, int note)
{
    Engine e;
    e.prepare(48000.0);
    e.setProgram(p);
    e.noteOn(note, 1.0f);
    run(e, 24000);
    return run(e, 24000).rms;
}

/* renders 0.1 s and returns the left side's share of its power */
static float leftShare(Engine &e)
{
    std::vector<float> L(4800), R(4800);
    e.render(L.data(), R.data(), 4800);
    float l = 0.0f, r = 0.0f;
    for (int i = 0; i < 4800; i++) {
        l += L[i] * L[i];
        r += R[i] * R[i];
    }
    return l / (l + r);
}

static void filterFacts()
{
    /* the ranges in the Rev2 guide and the '08 manual */
    const struct {
        int param, hi;
    } RANGE[] = {{L_CUTOFF, 164}, {L_RESO, 127},       {L_FENV_AMT, 254}, {L_KEYAMT, 127},    {L_AUDIOMOD, 127},
                 {L_POLE4, 1},    {L_PAN_SPREAD, 127}, {L_AENV_AMT, 127}, {L_VCA_LEVEL, 127}, {L_PGM_VOL, 127}};
    for (const auto &r : RANGE)
        CHECK(LAYER[r.param].lo == 0 && LAYER[r.param].hi == r.hi, "%s: %d to %d, not 0 to %d", LAYER[r.param].name,
              LAYER[r.param].lo, LAYER[r.param].hi, r.hi);

    /* the Rev2 basic program on both layers (KnobKraft's init dump); filter ENV AMOUNT 0 is stored as 127 */
    Program basic;
    programInit(basic);
    const struct {
        int param, value;
    } BASIC[] = {{L_CUTOFF, 164},   {L_RESO, 0},       {L_POLE4, 1},     {L_KEYAMT, 0},
                 {L_AUDIOMOD, 0},   {L_FENV_AMT, 127}, {L_FVEL, 0},      {L_VCA_LEVEL, 0},
                 {L_AENV_AMT, 127}, {L_AVEL, 0},       {L_PGM_VOL, 127}, {L_PAN_SPREAD, 0}};
    for (const auto &b : BASIC)
        for (const int16_t *L : basic.layer)
            CHECK(L[b.param] == b.value, "basic program: %s is %d, not %d", LAYER[b.param].name, L[b.param], b.value);
    const float filterTestHz = noteHz(filterTest(), 60);

    /* a CUTOFF step is a semitone ('08 manual p.45): Nuthin'ButFilter's 12 and 36 sing an octave under and over 24 */
    {
        Program under = filterTest(), over = filterTest();
        under.layer[0][L_CUTOFF] = 12;
        over.layer[0][L_CUTOFF] = 36;
        const float down = 1200.0f * std::log2(filterTestHz / noteHz(under, 60));
        const float up = 1200.0f * std::log2(noteHz(over, 60) / filterTestHz);
        CHECK(std::fabs(down - 1200.0f) < 12.0f && std::fabs(up - 1200.0f) < 12.0f,
              "CUTOFF 12 and 36: %.1f cents under and %.1f over 24, not 1200", down, up);
    }

    /* CUTOFF 164 is fully open (Rev2 guide p.24): a full positive filter envelope, or AUDIO MOD, leaves a saw's level
     * as it is */
    {
        Program open;
        programInit(open);
        open.layer[0][L_O1_SHAPE] = SH_SAW;
        Program env = open, fm = open;
        env.layer[0][L_FENV_AMT] = 127 + 127;
        env.layer[0][L_FSUS] = 127;
        fm.layer[0][L_AUDIOMOD] = 127;
        const float change = heldRms(env, 96) / heldRms(open, 96) - 1.0f;
        const float fmChange = heldRms(fm, 96) / heldRms(open, 96) - 1.0f;
        CHECK(std::fabs(change) < 1e-4f && std::fabs(fmChange) < 1e-4f,
              "CUTOFF 164: filter ENV AMOUNT +127 changes a saw's level %+.3f %%, AUDIO MOD 127 %+.3f %%",
              100.0f * change, 100.0f * fmChange);
    }

    /* KEY AMOUNT 32 tracks half a semitone a key (Rev2 guide p.24) */
    {
        Program half = filterTest();
        half.layer[0][L_KEYAMT] = 32;
        half.layer[0][L_CUTOFF] = 60;
        const float cents = 1200.0f * std::log2(noteHz(half, 72) / noteHz(half, 48));
        CHECK(std::fabs(cents - 1200.0f) < 12.0f, "KEY AMOUNT 32: keys 48 and 72 sing %.1f cents apart, not 1200",
              cents);
    }

    /* the 2-pole does not self-oscillate (Rev2 guide p.23): RESONANCE 127 less than doubles Filter Test's noise */
    {
        Program full = filterTest();
        full.layer[0][L_POLE4] = 0;
        Program none = full;
        none.layer[0][L_RESO] = 0;
        const float ratio = heldRms(full, 60) / heldRms(none, 60);
        CHECK(ratio < 2.0f, "2-pole: RESONANCE 127 plays %.2f times as loud as 0", ratio);
    }

    /* 24 dB an octave in 4-pole, 12 in 2-pole (Rev2 guide p.23): 12 CUTOFF steps down take that off a tone far above */
    {
        Program high4;
        programInit(high4);
        high4.layer[0][L_O1_SHAPE] = SH_TRI;
        high4.layer[0][L_CUTOFF] = 69;
        Program low4 = high4;
        low4.layer[0][L_CUTOFF] = 57;
        Program high2 = high4, low2 = low4;
        high2.layer[0][L_POLE4] = low2.layer[0][L_POLE4] = 0;
        const float drop4 = 20.0f * std::log10(heldRms(high4, 69) / heldRms(low4, 69));
        const float drop2 = 20.0f * std::log10(heldRms(high2, 69) / heldRms(low2, 69));
        CHECK(std::fabs(drop4 - 24.0f) < 3.0f, "4-pole: CUTOFF 69 to 57 takes %.1f dB off 440 Hz, not 24", drop4);
        CHECK(std::fabs(drop2 - 12.0f) < 3.0f, "2-pole: CUTOFF 69 to 57 takes %.1f dB off 440 Hz, not 12", drop2);
    }

    /* filter VELOCITY scales the envelope and does not move the cutoff ('08 manual p.15) */
    {
        Program vel = filterTest();
        vel.layer[0][L_FVEL] = 127;
        vel.layer[0][L_FDEC] = 0;
        vel.layer[0][L_FSUS] = 0;
        const float cents = 1200.0f * std::log2(noteHz(vel, 60) / filterTestHz);
        CHECK(std::fabs(cents) < 2.0f, "filter VELOCITY 127 after the envelope ends: %+.1f cents", cents);
    }

    /* AUDIO MOD takes oscillator 1 before OSC MIX (Rev2 guide p.24): at OSC MIX 127 a slow saw still moves the pitch */
    {
        Program fm = filterTest();
        fm.layer[0][L_O1_SHAPE] = SH_SAW;
        fm.layer[0][L_O1_KEY] = 0;
        fm.layer[0][L_O1_FREQ] = 0;
        fm.layer[0][L_OSC_MIX] = 127;
        fm.layer[0][L_AUDIOMOD] = 127;
        const float semis = 12.0f * std::log2(noteHz(fm, 60) / filterTestHz);
        CHECK(std::fabs(semis) > 2.0f, "AUDIO MOD 127 at OSC MIX 127: Filter Test moves %+.2f semitones", semis);
    }

    /* with oscillator 1 off, AUDIO MOD 127 lifts Filter Test an octave (creativespiral, forum topic 3203) */
    {
        Program lifted = filterTest();
        lifted.layer[0][L_AUDIOMOD] = 127;
        const float cents = 1200.0f * std::log2(noteHz(lifted, 60) / filterTestHz);
        CHECK(std::fabs(cents - 1200.0f) < 12.0f, "AUDIO MOD 127, oscillator 1 off: %.1f cents up, not 1200", cents);
    }

    /* at full VCA LEVEL, amp ENV AMOUNT has no effect (Rev2 guide p.66) */
    {
        Program open;
        programInit(open);
        open.layer[0][L_VCA_LEVEL] = 127;
        Program none = open;
        none.layer[0][L_AENV_AMT] = 0;
        const float ratio = heldRms(open, 60) / heldRms(none, 60);
        CHECK(std::fabs(ratio - 1.0f) < 0.01f, "VCA LEVEL 127: amp ENV AMOUNT 127 plays %.3f times as loud as 0",
              ratio);
    }

    /* VCA LEVEL makes drones (Rev2 guide p.66, '08 manual p.15): 8 voices keep sounding after their release ends, and
     * a new note still takes one */
    {
        Program drone;
        programInit(drone);
        drone.layer[0][L_VCA_LEVEL] = 64;
        Engine e;
        e.prepare(48000.0);
        e.setVoices(8);
        e.setProgram(drone);
        for (int n = 0; n < 8; n++)
            e.noteOn(48 + n, 1.0f);
        run(e, 4800);
        for (int n = 0; n < 8; n++)
            e.noteOff(48 + n);
        run(e, 48000 * 3);
        const float rms = run(e, 4800).rms;
        const int droning = e.voicesSounding();
        e.noteOn(72, 1.0f);
        run(e, 4800);
        int taken = 0;
        for (int v = 0; v < 8; v++)
            taken += e.voiceLevel(v) > 0.5f;
        CHECK(rms > 0.01f && droning == 8 && taken == 1,
              "VCA LEVEL 64, 3 s after 8 releases: rms %.4f, %d voices, %d taken by a new note", rms, droning, taken);
    }

    /* PAN SPREAD 0 puts every voice in the centre (Rev2 guide p.28) */
    {
        Program centre;
        programInit(centre);
        centre.layer[0][L_PAN_SPREAD] = 0;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(centre);
        chord(e, true);
        std::vector<float> L(4800), R(4800);
        e.render(L.data(), R.data(), 4800);
        CHECK(L == R && *std::max_element(L.begin(), L.end()) > 0.01f, "PAN SPREAD 0: a chord's left and right differ");
    }

    /* PAN SPREAD sends every other voice the other way (Rev2 guide p.28): at 127 a first note plays on one side only,
     * and a second fills the other */
    {
        Program spread;
        programInit(spread);
        spread.layer[0][L_PAN_SPREAD] = 127;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(spread);
        e.noteOn(60, 1.0f);
        run(e, 4800);
        const float one = leftShare(e);
        e.noteOn(67, 1.0f);
        run(e, 4800);
        const float two = leftShare(e);
        CHECK(std::min(one, 1.0f - one) < 1e-4f && std::fabs(two - 0.5f) < 0.3f,
              "PAN SPREAD 127: one note leaves %.5f of the power on the left, two notes %.3f", one, two);
    }

    /* Pan Mod Mode Fixed pans the whole layer (Rev2 guide p.65): the mod wheel to Pan at +127 plays hard right, at
     * -127 hard left */
    {
        auto wheelToPan = [](int amount) {
            Program fixed;
            programInit(fixed);
            fixed.layer[0][L_PAN_MODE] = 1;   /* Fixed */
            fixed.layer[0][L_MW_DST] = MD_PAN;
            fixed.layer[0][L_MW_AMT] = (int16_t)(127 + amount);
            Engine e;
            e.prepare(48000.0);
            e.setProgram(fixed);
            e.modWheel(1.0f);
            chord(e, true);
            run(e, 4800);
            return leftShare(e);
        };
        const float hardRight = wheelToPan(127), hardLeft = wheelToPan(-127);
        CHECK(hardRight < 1e-4f && hardLeft > 1.0f - 1e-4f,
              "Fixed: the wheel to Pan at +127 and -127 leaves %.5f and %.5f of the power on the left", hardRight,
              hardLeft);
    }
}

/* layer A's LFO k as a sawtooth, the host at 120 BPM: its rate in Hz, from how far lfoValue moves in the seconds */
static float lfoRate(Program p, int k, float seconds)
{
    p.layer[0][L_LFO1 + k * LFO_N + LFO_SHAPE] = LS_SAW;
    Engine e;
    e.prepare(48000.0);
    e.setProgram(p);
    e.host(false, 0.0, 120.0, true);
    float L[CH], R[CH], start = e.lfoValue(0, k), last = start;
    int wraps = 0, chunks = (int)(seconds * 48000.0f) / CH;
    for (int c = 0; c < chunks; c++) {
        e.render(L, R, CH);
        float v = e.lfoValue(0, k);
        wraps += v < last;
        last = v;
    }
    return ((float)wraps + last - start) * 48000.0f / (float)(chunks * CH);
}

/* seconds until voice 0's VCA envelope rises to the level (or falls to it): -1 if not within the limit */
static float secondsTo(Engine &e, float level, bool rising, float limit)
{
    float L[CH], R[CH];
    for (int c = 0; c < (int)(limit * 48000.0f) / CH; c++) {
        if ((e.voiceLevel(0) >= level) == rising)
            return (float)(c * CH) / 48000.0f;
        e.render(L, R, CH);
    }
    return -1.0f;
}

/* when the peak of each 5 ms rises through half the highest one, over the seconds */
static std::vector<float> rises(Engine &e, float seconds)
{
    std::vector<float> peak((size_t)(seconds * 200.0f)), L(240), R(240), at;
    for (float &pk : peak) {
        e.render(L.data(), R.data(), 240);
        for (float x : L)
            pk = std::max(pk, std::fabs(x));
    }
    float half = 0.5f * *std::max_element(peak.begin(), peak.end());
    for (size_t w = 1; w < peak.size(); w++)
        if (peak[w - 1] < half && peak[w] >= half)
            at.push_back((float)w * 0.005f);
    return at;
}

static void envelopeFacts()
{
    /* ranges: the envelopes' stages and VELOCITY 0-127, ENV 3's destination 0-52, LFO AMOUNT 0-127, FREQ 0-150 */
    {
        const int stages[18] = {L_FDEL, L_FATT, L_FDEC, L_FSUS, L_FREL, L_FVEL, L_ADEL, L_AATT, L_ADEC,
                                L_ASUS, L_AREL, L_AVEL, L_E3DEL, L_E3ATT, L_E3DEC, L_E3SUS, L_E3REL, L_E3_VEL};
        for (int q : stages)
            CHECK(LAYER[q].lo == 0 && LAYER[q].hi == 127, "%s: %d-%d, not 0-127", LAYER[q].name, LAYER[q].lo,
                  LAYER[q].hi);
        CHECK(LAYER[L_E3_DEST].lo == 0 && LAYER[L_E3_DEST].hi == 52, "%s: %d-%d, not 0-52", LAYER[L_E3_DEST].name,
              LAYER[L_E3_DEST].lo, LAYER[L_E3_DEST].hi);
        for (int k = 0; k < 4; k++) {
            const ParamDef &amt = LAYER[L_LFO1 + k * LFO_N + LFO_AMT], &freq = LAYER[L_LFO1 + k * LFO_N + LFO_FREQ];
            CHECK(amt.lo == 0 && amt.hi == 127 && freq.lo == 0 && freq.hi == 150, "%s %d-%d, %s %d-%d", amt.name,
                  amt.lo, amt.hi, freq.name, freq.lo, freq.hi);
        }
    }
    /* ATTACK, the time to full level: 3 ms at 0, 24.66 s at 127 */
    {
        Program p;
        programInit(p);
        p.layer[0][L_AATT] = 0;
        Engine fast, slow;
        fast.prepare(48000.0);
        fast.setProgram(p);
        fast.noteOn(60, 1.0f);
        p.layer[0][L_AATT] = 127;
        slow.prepare(48000.0);
        slow.setProgram(p);
        slow.noteOn(60, 1.0f);
        float a = secondsTo(fast, 0.999f, true, 1.0f), b = secondsTo(slow, 0.999f, true, 30.0f);
        CHECK(std::fabs(a - 0.003f) < 0.001f && std::fabs(b / 24.66f - 1.0f) < 0.05f,
              "ATTACK 0 and 127: %.4f s and %.2f s, not 0.003 and 24.66", a, b);
    }
    /* the attack rises fast, then levels off: ATTACK 63 passes 60 % of full at half its 0.605 s */
    {
        Program p;
        programInit(p);
        p.layer[0][L_AATT] = 63;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.noteOn(60, 1.0f);
        run(e, 14520);                             /* (0.3025 s) */
        CHECK(e.voiceLevel(0) > 0.6f, "ATTACK 63 at half its time: %.3f of full", e.voiceLevel(0));
    }
    /* RELEASE, the time to -40 dB: 4.8 ms at 0 (ATT 0 x 1.6), 37 s at 127 */
    {
        Program p;
        programInit(p);
        p.layer[0][L_AREL] = 0;
        Engine fast, slow;
        fast.prepare(48000.0);
        fast.setProgram(p);
        p.layer[0][L_AREL] = 127;
        slow.prepare(48000.0);
        slow.setProgram(p);
        fast.noteOn(60, 1.0f);
        slow.noteOn(60, 1.0f);
        run(fast, 4800);
        run(slow, 4800);
        fast.noteOff(60);
        slow.noteOff(60);
        float a = secondsTo(fast, 0.01f, false, 1.0f), b = secondsTo(slow, 0.01f, false, 40.0f);
        CHECK(std::fabs(a - 0.0048f) < 0.001f && std::fabs(b / 37.0f - 1.0f) < 0.05f,
              "RELEASE 0 and 127: %.4f s and %.2f s, not 0.0048 and 37", a, b);
    }
    /* SUSTAIN 64 holds the level at 64/127 while the key is held */
    {
        Program p;
        programInit(p);
        p.layer[0][L_ASUS] = 64;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.noteOn(60, 1.0f);
        run(e, 4800);
        float early = e.voiceLevel(0);
        run(e, 19200);
        float late = e.voiceLevel(0);
        CHECK(std::fabs(early - 64.0f / 127.0f) < 0.005f && std::fabs(late - early) < 0.001f,
              "SUSTAIN 64: %.4f at 0.1 s, %.4f at 0.5 s, not %.4f", early, late, 64.0f / 127.0f);
    }
    /* at 192 kHz, DECAY 127 reaches SUSTAIN 64 (in float it stopped 0.031 above it) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_ADEC] = 127;
        p.layer[0][L_ASUS] = 64;
        Engine e;
        e.prepare(192000.0);
        e.setProgram(p);
        e.noteOn(60, 1.0f);
        run(e, 192000 * 60);
        CHECK(std::fabs(e.voiceLevel(0) - 64.0f / 127.0f) < 1e-4f, "R2-006 DECAY 127 at 192 kHz: %.4f after 60 s, not %.4f",
              e.voiceLevel(0), 64.0f / 127.0f);
    }
    /* the damper holds a key let go at its sustain level; lifted, the key falls 40 dB in its RELEASE time */
    {
        Program p;
        programInit(p);
        p.layer[0][L_AREL] = 40;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.sustain(true);
        e.noteOn(60, 1.0f);
        run(e, 4800);
        e.noteOff(60);
        run(e, 48000);
        float held = e.voiceLevel(0);
        e.sustain(false);
        float fall = secondsTo(e, 0.01f, false, 1.0f);
        CHECK(held > 0.99f && std::fabs(fall / 0.249f - 1.0f) < 0.05f,
              "damper: level %.3f 1 s after key up, then -40 dB in %.3f s, not 0.249", held, fall);
    }
    /* stage times take modulation: DC at +60 on VCA Decay makes DECAY 31 fall 40 dB more slowly */
    {
        Program p;
        programInit(p);
        p.layer[0][L_ADEC] = 31;
        p.layer[0][L_ASUS] = 0;
        Engine plain, routed;
        plain.prepare(48000.0);
        plain.setProgram(p);
        p.layer[0][L_MOD1 + MOD_SRC] = MS_DC;
        p.layer[0][L_MOD1 + MOD_DST] = MD_AENV_DEC;
        p.layer[0][L_MOD1 + MOD_AMT] = 127 + 60;
        routed.prepare(48000.0);
        routed.setProgram(p);
        plain.noteOn(60, 1.0f);
        routed.noteOn(60, 1.0f);
        run(plain, 480);
        run(routed, 480);
        float a = secondsTo(plain, 0.01f, false, 5.0f), b = secondsTo(routed, 0.01f, false, 5.0f);
        CHECK(b > 2.0f * a, "DECAY 31 falls 40 dB in %.3f s, and in %.3f s with DC +60 on VCA Decay", a, b);
    }
    /* filter VELOCITY deepens a negative amount: -12 moves the Filter Test note 11.52 semitones down, 23.04 with
     * VELOCITY 12 at full velocity */
    {
        Program flat = filterTest();
        float base = noteHz(flat, 81);
        flat.layer[0][L_FENV_AMT] = 127 - 12;
        flat.layer[0][L_FSUS] = 127;
        Program deep = flat;
        deep.layer[0][L_FVEL] = 12;
        float a = 12.0f * std::log2(noteHz(flat, 81) / base), b = 12.0f * std::log2(noteHz(deep, 81) / base);
        CHECK(std::fabs(a + 11.52f) < 0.3f && std::fabs(b + 23.04f) < 0.3f,
              "filter amount -12: %+.2f semitones, %+.2f with VELOCITY 12, not -11.52 and -23.04", a, b);
    }
    /* ENV 3 on OSC 1 pitch at SUSTAIN 127: amount +12 plays 6 semitones up, 12 with VELOCITY 12 at full velocity;
     * -24 plays an octave down */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_TRI;
        p.layer[0][L_E3_DEST] = MD_OSC1_FREQ;
        p.layer[0][L_E3SUS] = 127;
        p.layer[0][L_E3_AMT] = 127 + 12;
        Program vel = p, down = p;
        vel.layer[0][L_E3_VEL] = 12;
        down.layer[0][L_E3_AMT] = 127 - 24;
        float a = 12.0f * std::log2(noteHz(p, 57) / 220.0f), b = 12.0f * std::log2(noteHz(vel, 57) / 220.0f),
              c = 12.0f * std::log2(noteHz(down, 57) / 220.0f);
        CHECK(std::fabs(a - 6.0f) < 0.05f && std::fabs(b - 12.0f) < 0.05f && std::fabs(c + 12.0f) < 0.05f,
              "ENV 3 on pitch: +12 %+.2f, with VELOCITY 12 %+.2f, -24 %+.2f semitones, not +6, +12, -12", a, b, c);
    }
    /* REPEAT loops ENV 3 (here on the VCA level) while the key is held, its DELAY in each loop, and stops at key up */
    {
        Program p;
        programInit(p);
        p.layer[0][L_AENV_AMT] = 0;
        p.layer[0][L_E3_DEST] = MD_VCA;
        p.layer[0][L_E3_AMT] = 127 + 127;
        p.layer[0][L_E3ATT] = 31;
        p.layer[0][L_E3DEC] = 31;
        p.layer[0][L_E3SUS] = 0;
        p.layer[0][L_E3_REPEAT] = 1;
        Engine e, d;
        e.prepare(48000.0);
        e.setProgram(p);
        p.layer[0][L_E3DEL] = 64;
        d.prepare(48000.0);
        d.setProgram(p);
        e.noteOn(60, 1.0f);
        d.noteOn(60, 1.0f);
        std::vector<float> held = rises(e, 2.0f), delayed = rises(d, 4.0f);
        e.noteOff(60);
        size_t after = rises(e, 1.0f).size();
        CHECK(held.size() >= 3 && after == 0, "REPEAT: %zu loops in 2 s held, %zu after key up", held.size(), after);
        float longer = held.size() > 1 && delayed.size() > 1 ? delayed[1] - delayed[0] - (held[1] - held[0]) : 0.0f;
        CHECK(std::fabs(longer - 1.0f) < 0.05f, "REPEAT with DELAY 64: each loop %.3f s longer, not 1", longer);
    }
    /* only ENV 3 repeats: with REPEAT on, the VCA envelope decays to SUSTAIN 0 once and stays there */
    {
        Program p;
        programInit(p);
        p.layer[0][L_ADEC] = 31;
        p.layer[0][L_ASUS] = 0;
        p.layer[0][L_E3_REPEAT] = 1;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.noteOn(60, 1.0f);
        run(e, 24000);
        float again = secondsTo(e, 0.5f, true, 2.0f);
        CHECK(again < 0.0f, "REPEAT restarts the VCA envelope %.3f s after it decays", again);
    }
    /* KEY MODE acts only in UNISON: in poly, Low and High Retrigger play two overlapping notes the same */
    {
        const int modes[2] = {KM_LOW, KM_HIGH_R};
        std::vector<float> out[2];
        for (int m = 0; m < 2; m++) {
            Program p;
            programInit(p);
            p.layer[0][L_KEY_MODE] = (int16_t)modes[m];
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            std::vector<float> L(48000), R(48000);
            e.noteOn(60, 1.0f);
            e.render(L.data(), R.data(), 12000);
            e.noteOn(64, 1.0f);
            e.render(L.data() + 12000, R.data() + 12000, 24000);
            e.noteOff(60);
            e.render(L.data() + 36000, R.data() + 36000, 12000);
            out[m] = L;
        }
        CHECK(out[0] == out[1], "poly: KEY MODE Low and High Retrigger play two notes differently");
    }
    /* in UNISON, Last Retrigger restarts the envelopes on a legato key, and not when a key is let go; Last keeps them
     * at the SUSTAIN level */
    {
        const int modes[2] = {KM_LAST, KM_LAST_R};
        float level[2], letGo[2];
        for (int m = 0; m < 2; m++) {
            Program p;
            programInit(p);
            p.layer[0][L_UNISON] = 1;
            p.layer[0][L_UNI_POLY] = 0;
            p.layer[0][L_KEY_MODE] = (int16_t)modes[m];
            p.layer[0][L_AATT] = 63;
            p.layer[0][L_ASUS] = 64;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(60, 1.0f);
            run(e, 96000);
            e.noteOn(64, 1.0f);
            run(e, 14400);
            level[m] = e.voiceLevel(0);
            run(e, 96000);
            e.noteOff(64);
            run(e, 14400);
            letGo[m] = e.voiceLevel(0);
        }
        CHECK(std::fabs(level[0] - 64.0f / 127.0f) < 0.01f && level[1] > 0.6f,
              "a legato key in UNISON: level %.3f under Last, %.3f under Last Retrigger", level[0], level[1]);
        CHECK(std::fabs(letGo[0] - 64.0f / 127.0f) < 0.01f && std::fabs(letGo[1] - 64.0f / 127.0f) < 0.01f,
              "a key let go in UNISON: level %.3f under Last, %.3f under Last Retrigger", letGo[0], letGo[1]);
    }
    /* the gated sequencer's Normal mode strikes the envelopes each step; No Gate only at the key */
    {
        const int modes[2] = {GS_NORMAL, GS_NOGATE};
        size_t strikes[2];
        for (int m = 0; m < 2; m++) {
            Program p;
            programInit(p);
            p.layer[0][L_SEQ_ON] = 1;
            p.layer[0][L_SEQ_TYPE] = ST_GATED;
            p.layer[0][L_SEQ_MODE] = (int16_t)modes[m];
            p.layer[0][L_ADEC] = 31;
            p.layer[0][L_ASUS] = 0;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(60, 1.0f);
            strikes[m] = rises(e, 2.0f).size();
        }
        CHECK(strikes[0] >= 12 && strikes[1] == 0, "gated: %zu strikes in 2 s after the key in Normal, %zu in No Gate",
              strikes[0], strikes[1]);
    }
    /* free LFO rates: on a Rev2 program, FREQ 0 is its guide's 0.022 Hz, 90 the '08's 8.176 Hz, and 20, 100 and 150
     * Dafonk's 0.400, 14.51 and 250.6 Hz. On an '08 program, 0, 90, 120 and 150 follow its manual: 0.033, 8.176,
     * 46.25 and 261.63 Hz */
    {
        const int freq[9] = {0, 20, 90, 100, 150, 0, 90, 120, 150};
        const float hz[9] = {0.022f, 0.400f, 8.176f, 14.51f, 250.6f, 0.033f, 8.176f, 46.25f, 261.63f};
        for (int i = 0; i < 9; i++) {
            Program p;
            programInit(p);
            p.fromP08 = i >= 5;
            p.layer[0][L_LFO1 + LFO_FREQ] = (int16_t)freq[i];
            float got = lfoRate(p, 0, 2.0f);
            CHECK(std::fabs(got / hz[i] - 1.0f) < 0.01f, "LFO FREQ %d%s: %.4f Hz, not %.4f", freq[i],
                  p.fromP08 ? " ('08)" : "", got, hz[i]);
        }
    }
    /* synced LFOs at 120 BPM in 16ths: 32 Steps (FREQ 0) take 4 s, 2/3 Step (81) 83.3 ms, 1/16 Step (135) 7.8 ms;
     * 1 Step (76) in 64 Trip takes 20.8 ms */
    {
        const int freq[4] = {0, 81, 135, 76}, divide[4] = {DV_16, DV_16, DV_16, DV_64TRIP};
        const float period[4] = {4.0f, 0.25f / 3.0f, 0.125f / 16.0f, 0.5f / 24.0f};
        for (int i = 0; i < 4; i++) {
            Program p;
            programInit(p);
            p.layer[0][L_LFO1 + LFO_CLK] = 1;
            p.layer[0][L_LFO1 + LFO_FREQ] = (int16_t)freq[i];
            p.layer[0][L_DIVIDE] = (int16_t)divide[i];
            float got = 1.0f / lfoRate(p, 0, 2.0f);
            CHECK(std::fabs(got / period[i] - 1.0f) < 0.01f, "synced LFO FREQ %d in %s: %.4f s, not %.4f", freq[i],
                  DIVIDE_NAME[divide[i]], got, period[i]);
        }
    }
    /* CLK SYNC is each LFO's own: LFO 1 synced at 1 Step (8 Hz in 16ths at 120 BPM), LFO 2 free at FREQ 150 */
    {
        Program p;
        programInit(p);
        p.layer[0][L_LFO1 + LFO_CLK] = 1;
        p.layer[0][L_LFO1 + LFO_FREQ] = 76;
        p.layer[0][L_LFO1 + LFO_N + LFO_FREQ] = 150;
        float synced = lfoRate(p, 0, 2.0f), free = lfoRate(p, 1, 2.0f);
        CHECK(std::fabs(synced / 8.0f - 1.0f) < 0.01f && std::fabs(free / 250.6f - 1.0f) < 0.01f,
              "LFO 1 synced at 1 Step: %.3f Hz, not 8; LFO 2 free at FREQ 150: %.3f Hz, not 250.6", synced, free);
    }
    /* the synced LFO divisions, as the '08 manual and the Rev2's OS name them */
    {
        const char *const names[16] = {"32 Steps", "16 Steps", "8 Steps",  "6 Steps",  "4 Steps",  "3 Steps",
                                       "2 Steps",  "1.5 Step", "1 Step",   "2/3 Step", "1/2 Step", "1/3 Step",
                                       "1/4 Step", "1/6 Step", "1/8 Step", "1/16 Step"};
        for (int i = 0; i < 16; i++)
            CHECK(std::string(LFOSYNC_NAME[i]) == names[i], "synced LFO division %d: %s, not %s", i, LFOSYNC_NAME[i],
                  names[i]);
    }
    /* the shapes on a synced 1 s cycle (8 Steps, 16ths at 120 BPM): Triangle from 0 up to 1, down to -1 and back;
     * Sawtooth up from 0; Reverse Sawtooth down from 1; Square 1, then 0; none of the last three below 0 */
    {
        const int shapes[4] = {LS_TRI, LS_SAW, LS_REVSAW, LS_SQUARE};
        Program p;
        programInit(p);
        for (int k = 0; k < 4; k++) {
            p.layer[0][L_LFO1 + k * LFO_N + LFO_SHAPE] = (int16_t)shapes[k];
            p.layer[0][L_LFO1 + k * LFO_N + LFO_FREQ] = 18;
            p.layer[0][L_LFO1 + k * LFO_N + LFO_CLK] = 1;
        }
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.host(false, 0.0, 120.0, true);
        std::vector<float> v[4];
        float L[CH], R[CH], low = 0.0f;
        for (int c = 0; c < 3000; c++) {
            e.render(L, R, CH);
            for (int k = 0; k < 4; k++)
                v[k].push_back(e.lfoValue(0, k));
            low = std::min({low, v[1].back(), v[2].back(), v[3].back()});
        }
        const int eighths[4] = {1, 2, 5, 6};
        const float want[4][4] = {{0.5f, 1.0f, -0.5f, -1.0f},
                                  {0.125f, 0.25f, 0.625f, 0.75f},
                                  {0.875f, 0.75f, 0.375f, 0.25f},
                                  {1.0f, 1.0f, 0.0f, 0.0f}};
        for (int k = 0; k < 4; k++)
            for (int i = 0; i < 4; i++) {
                float got = v[k][(size_t)(375 * eighths[i] - 1)];
                CHECK(std::fabs(got - want[k][i]) < 0.01f, "%s at %d/8 of its cycle: %.3f, not %.3f",
                      LFOSHAPE_NAME[shapes[k]], eighths[i], got, want[k][i]);
            }
        CHECK(low >= 0.0f, "Sawtooth, Reverse Sawtooth and Square reach %.3f", low);
    }
    /* Random holds one value through each cycle, takes a new one at each wrap, and takes both signs (FREQ 100 for
     * 20 cycles, beside a Sawtooth at the same FREQ) */
    {
        Program p;
        programInit(p);
        p.layer[0][L_LFO1 + LFO_SHAPE] = LS_RANDOM;
        p.layer[0][L_LFO1 + LFO_FREQ] = 100;
        p.layer[0][L_LFO1 + LFO_N + LFO_SHAPE] = LS_SAW;
        p.layer[0][L_LFO1 + LFO_N + LFO_FREQ] = 100;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        float L[CH], R[CH], held = e.lfoValue(0, 0), saw = e.lfoValue(0, 1), lo = 0.0f, hi = 0.0f;
        int wraps = 0, offWrap = 0;
        for (int c = 0; c < 4200; c++) {
            e.render(L, R, CH);
            bool wrapped = e.lfoValue(0, 1) < saw, changed = e.lfoValue(0, 0) != held;
            wraps += wrapped;
            offWrap += wrapped != changed;
            saw = e.lfoValue(0, 1);
            held = e.lfoValue(0, 0);
            lo = std::min(lo, held);
            hi = std::max(hi, held);
        }
        CHECK(wraps >= 20 && offWrap == 0 && lo < 0.0f && hi > 0.0f,
              "Random over %d cycles: %d changes off a wrap, values from %.3f to %.3f", wraps, offWrap, lo, hi);
    }
    /* Random is each voice's own: on VCA Decay, it parts two voices' levels after its first cycle */
    {
        Program p;
        programInit(p);
        p.layer[0][L_ADEC] = 103;
        p.layer[0][L_ASUS] = 0;
        p.layer[0][L_LFO1 + LFO_SHAPE] = LS_RANDOM;
        p.layer[0][L_LFO1 + LFO_FREQ] = 100;
        p.layer[0][L_LFO1 + LFO_AMT] = 64;
        p.layer[0][L_LFO1 + LFO_DEST] = MD_AENV_DEC;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.noteOn(60, 1.0f);
        e.noteOn(64, 1.0f);
        run(e, 24000);
        CHECK(std::fabs(e.voiceLevel(0) - e.voiceLevel(1)) > 0.01f, "Random on VCA Decay: two voices at %.4f and %.4f",
              e.voiceLevel(0), e.voiceLevel(1));
    }
    /* KEY SYNC starts a voice's LFO at phase 0: with a Square on VCA Attack (slow while high), a note in the layer's
     * low half attacks slowly with KEY SYNC on and at once with it off */
    {
        float level[2];
        for (int sync = 0; sync < 2; sync++) {
            Program p;
            programInit(p);
            p.layer[0][L_LFO1 + LFO_SHAPE] = LS_SQUARE;
            p.layer[0][L_LFO1 + LFO_FREQ] = 40;
            p.layer[0][L_LFO1 + LFO_AMT] = 127;
            p.layer[0][L_LFO1 + LFO_DEST] = MD_AENV_ATT;
            p.layer[0][L_LFO1 + LFO_KEY] = (int16_t)sync;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            float L[CH], R[CH];
            e.render(L, R, CH);                    /* (the first chunk sets lfoValue) */
            for (int c = 0; c < 48000 * 10 / CH && e.lfoValue(0, 0) > 0.5f; c++)
                e.render(L, R, CH);
            e.noteOn(60, 1.0f);
            run(e, 480);
            level[sync] = e.voiceLevel(0);
        }
        CHECK(level[0] > 0.9f && level[1] < 0.5f,
              "a note in the LFO's low half: level %.3f 10 ms in, %.3f with KEY SYNC", level[0], level[1]);
    }
    /* KEY SYNC in UNISON (Last Retrigger): a legato key keeps the LFO's phase, a key after all are up restarts it. A
     * synced 4 s Square (32 Steps in 16ths at 120 BPM) puts OSC 1 an octave up for the first 2 s of its cycle. */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_TRI;
        p.layer[0][L_UNISON] = 1;
        p.layer[0][L_UNI_POLY] = 0;
        p.layer[0][L_KEY_MODE] = KM_LAST_R;
        p.layer[0][L_LFO1 + LFO_SHAPE] = LS_SQUARE;
        p.layer[0][L_LFO1 + LFO_CLK] = 1;
        p.layer[0][L_LFO1 + LFO_FREQ] = 0;
        p.layer[0][L_LFO1 + LFO_AMT] = 96;
        p.layer[0][L_LFO1 + LFO_DEST] = MD_OSC1_FREQ;
        p.layer[0][L_LFO1 + LFO_KEY] = 1;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.host(false, 0.0, 120.0, true);
        e.noteOn(57, 1.0f);
        run(e, 100800);                            /* (2.1 s: the Square's low half) */
        e.noteOn(69, 1.0f);
        float legato = pitchHz(e, 48000.0);
        e.noteOff(57);
        e.noteOff(69);
        e.noteOn(69, 1.0f);
        float again = pitchHz(e, 48000.0);
        CHECK(std::fabs(legato / 440.0f - 1.0f) < 0.003f && std::fabs(again / hzOf(75) - 1.0f) < 0.003f,
              "KEY SYNC in UNISON: a legato key plays %.1f Hz, not 440; a key after all are up %.1f Hz, not 622.3",
              legato, again);
    }
    /* an LFO as a matrix source: LFO 1 (a Square at AMOUNT 0, KEY SYNC on) at 24 on OSC 1 pitch plays an octave up */
    {
        Program p;
        programInit(p);
        p.layer[0][L_O1_SHAPE] = SH_TRI;
        p.layer[0][L_LFO1 + LFO_SHAPE] = LS_SQUARE;
        p.layer[0][L_LFO1 + LFO_FREQ] = 0;
        p.layer[0][L_LFO1 + LFO_KEY] = 1;
        p.layer[0][L_MOD1 + MOD_SRC] = MS_LFO1;
        p.layer[0][L_MOD1 + MOD_DST] = MD_OSC1_FREQ;
        p.layer[0][L_MOD1 + MOD_AMT] = 127 + 24;
        float hz = noteHz(p, 57);
        CHECK(std::fabs(hz / 440.0f - 1.0f) < 0.003f, "LFO 1 at 24 through the matrix on pitch: %.1f Hz, not 440", hz);
    }
    /* '08 LFO shapes 1 and 2: a reverse sawtooth and a sawtooth, on load and on write-back */
    {
        uint8_t raw[P08_BYTES] = {};
        raw[38] = 1;                               /* (LFO 1 shape) */
        raw[43] = 2;                               /* (LFO 2 shape) */
        Program p;
        p08ToProgram(raw, p);
        int a = p.layer[0][L_LFO1 + LFO_SHAPE], b = p.layer[0][L_LFO1 + LFO_N + LFO_SHAPE];
        CHECK(a == LS_REVSAW && b == LS_SAW, "'08 LFO shapes 1 and 2 load as %s and %s", LFOSHAPE_NAME[a],
              LFOSHAPE_NAME[b]);
        p.layer[0][L_LFO1 + LFO_SHAPE] = LS_SAW;
        p.layer[0][L_LFO1 + LFO_N + LFO_SHAPE] = LS_REVSAW;
        std::vector<std::string> losses;
        programToP08(p, raw, losses);
        CHECK(raw[38] == 2 && raw[43] == 1, "a Sawtooth and a Reverse Sawtooth write back as '08 shapes %d and %d",
              raw[38], raw[43]);
    }
    /* '08 LFO fields: frequency 0-150, amount and key sync load unchanged; 151-166 load synced, FREQ / 9 the
     * division; destinations 6-43, ENV 3's too, load one higher (the Rev2 adds Sub Osc at 6) */
    {
        uint8_t raw[P08_BYTES] = {};
        raw[37] = 150;                             /* (LFO 1: frequency, amount, destination, key sync) */
        raw[39] = 127;
        raw[40] = 43;
        raw[41] = 1;
        raw[42] = 151;                             /* (LFO 2 and 3 frequency: the first and last synced) */
        raw[47] = 166;
        raw[57] = 6;                               /* (ENV 3 destination) */
        Program p;
        p08ToProgram(raw, p);
        const int16_t *lfo1 = p.layer[0] + L_LFO1, *lfo2 = lfo1 + LFO_N, *lfo3 = lfo2 + LFO_N;
        CHECK(lfo1[LFO_FREQ] == 150 && !lfo1[LFO_CLK] && lfo1[LFO_AMT] == 127 && lfo1[LFO_KEY] == 1,
              "'08 LFO 1 loads as FREQ %d, CLK SYNC %d, AMOUNT %d, KEY SYNC %d", lfo1[LFO_FREQ], lfo1[LFO_CLK],
              lfo1[LFO_AMT], lfo1[LFO_KEY]);
        CHECK(lfo2[LFO_CLK] && lfo2[LFO_FREQ] / 9 == 0 && lfo3[LFO_CLK] && lfo3[LFO_FREQ] / 9 == 15,
              "'08 frequency 151 and 166 load as CLK SYNC %d and %d, FREQ %d and %d", lfo2[LFO_CLK], lfo3[LFO_CLK],
              lfo2[LFO_FREQ], lfo3[LFO_FREQ]);
        CHECK(lfo1[LFO_DEST] == MD_MOD4_AMT && p.layer[0][L_E3_DEST] == MD_OSC1_SHAPE,
              "'08 destinations 43 and 6 load as %s and %s", MODDST_NAME[lfo1[LFO_DEST]],
              MODDST_NAME[p.layer[0][L_E3_DEST]]);
    }
    /* '08 key modes 0-5 (byte 96): Low, Low Retrigger, High, High Retrigger, Last, Last Retrigger */
    {
        const int modes[6] = {KM_LOW, KM_LOW_R, KM_HIGH, KM_HIGH_R, KM_LAST, KM_LAST_R};
        for (int b = 0; b < 6; b++) {
            uint8_t raw[P08_BYTES] = {};
            raw[96] = (uint8_t)b;
            Program p;
            p08ToProgram(raw, p);
            int got = p.layer[0][L_KEY_MODE];
            CHECK(got == modes[b], "'08 key mode %d loads as %d, not %d", b, got, modes[b]);
        }
    }
    /* '08 envelope bytes load unchanged: the stages, amounts, velocities and REPEAT */
    {
        const int field[22][2] = {{20, L_FENV_AMT}, {21, L_FVEL}, {22, L_FDEL}, {23, L_FATT}, {24, L_FDEC},
                                  {25, L_FSUS}, {26, L_FREL}, {30, L_AENV_AMT}, {31, L_AVEL}, {32, L_ADEL},
                                  {33, L_AATT}, {34, L_ADEC}, {35, L_ASUS}, {36, L_AREL}, {58, L_E3_AMT},
                                  {59, L_E3_VEL}, {60, L_E3DEL}, {61, L_E3ATT}, {62, L_E3DEC}, {63, L_E3SUS},
                                  {64, L_E3REL}, {98, L_E3_REPEAT}};
        uint8_t raw[P08_BYTES] = {};
        for (const auto &f : field)
            raw[f[0]] = (uint8_t)(f[1] == L_E3_REPEAT ? 1 : f[0]);
        Program p;
        p08ToProgram(raw, p);
        for (const auto &f : field)
            CHECK(p.layer[0][f[1]] == raw[f[0]], "'08 byte %d loads as %s %d, not %d", f[0], LAYER[f[1]].name,
                  p.layer[0][f[1]], raw[f[0]]);
    }
}

/* p with mod slot 1 set (amount -127..127) */
static Program withSlot(Program p, int src, int amt, int dst)
{
    int16_t *Q = p.layer[0] + L_MOD1;
    Q[MOD_SRC] = (int16_t)src;
    Q[MOD_AMT] = (int16_t)(127 + amt);
    Q[MOD_DST] = (int16_t)dst;
    return p;
}

/* note 57's pitch with one controller, or the velocity, at v */
static float sourceHz(const Program &p, int src, float v)
{
    Engine e;
    e.prepare(48000.0);
    e.setProgram(p);
    switch (src) {
    case MS_MODWHEEL: e.modWheel(v); break;
    case MS_PRESSURE: e.pressure(v); break;
    case MS_BREATH: e.breath(v); break;
    case MS_FOOT: e.foot(v); break;
    case MS_EXPRESSION: e.expression(v); break;
    }
    e.noteOn(57, src == MS_VELOCITY ? v : 1.0f);
    run(e, 24000);
    return pitchHz(e, 48000.0);
}

/* the rms of note 57 from 0.1 s to 0.2 s */
static float heldRms(const Program &p)
{
    Engine e;
    e.prepare(48000.0);
    e.setProgram(p);
    e.noteOn(57, 1.0f);
    run(e, 4800);
    return run(e, 4800).rms;
}

/* the notes from 0.1 s to 0.2 s: left, then right */
static std::vector<float> heldStereo(const Program &p, const std::vector<int> &notes)
{
    Engine e;
    e.prepare(48000.0);
    e.setProgram(p);
    for (int n : notes)
        e.noteOn(n, 1.0f);
    run(e, 4800);
    std::vector<float> L(4800), R(4800);
    e.render(L.data(), R.data(), 4800);
    L.insert(L.end(), R.begin(), R.end());
    return L;
}

static void modulationFacts()
{
    Program tri;
    programInit(tri);
    tri.layer[0][L_O1_SHAPE] = SH_TRI;
    /* slot and route amounts 0-254 (127 is 0), destinations 0-52; pitch bend range 0-12 */
    {
        std::vector<std::pair<int, int>> fields = {{L_MW_AMT, L_MW_DST},   {L_AT_AMT, L_AT_DST}, {L_BR_AMT, L_BR_DST},
                                                   {L_VEL_AMT, L_VEL_DST}, {L_FT_AMT, L_FT_DST}};
        for (int k = 0; k < 8; k++)
            fields.push_back({L_MOD1 + k * MOD_N + MOD_AMT, L_MOD1 + k * MOD_N + MOD_DST});
        for (const auto &[amt, dst] : fields) {
            const ParamDef &a = LAYER[amt], &d = LAYER[dst];
            CHECK(a.lo == 0 && a.hi == 254 && a.def == 127 && d.lo == 0 && d.hi == MD_FX_P2, "%s %d-%d at %d, %s %d-%d",
                  a.name, a.lo, a.hi, a.def, d.name, d.lo, d.hi);
        }
        const ParamDef &pb = LAYER[L_PB_RANGE];
        CHECK(pb.lo == 0 && pb.hi == 12, "%s %d-%d", pb.name, pb.lo, pb.hi);
    }
    /* a negative amount: DC at -24 to Osc 1 Freq plays an octave down */
    {
        const float hz = noteHz(withSlot(tri, MS_DC, -24, MD_OSC1_FREQ), 69);
        CHECK(std::fabs(1200.0f * std::log2(hz / 220.0f)) < 5.0f, "DC -24 to Osc 1 Freq at A4: %.1f Hz, not 220", hz);
    }
    /* Note Number at +127 to Osc 1 Freq moves it half a semitone a key */
    {
        Program keys = withSlot(tri, MS_NOTE, 127, MD_OSC1_FREQ);
        keys.layer[0][L_O1_KEY] = 0;
        const float cents = 1200.0f * std::log2(noteHz(keys, 72) / noteHz(keys, 48)) - 1200.0f;
        CHECK(std::fabs(cents) < 10.0f, "Note Number +127, KEY off: notes 48 and 72 %+.1f cents from an octave", cents);
    }
    /* AMP ENV AMOUNT 127 is the top: DC at +127 to Amp Env Amount adds nothing */
    {
        Program half = tri;
        half.layer[0][L_ASUS] = 64;                /* (at full sustain the VCA's own limit hides the sum) */
        const float plain = heldRms(half), raised = heldRms(withSlot(half, MS_DC, 127, MD_AENV_AMT));
        CHECK(plain > 0.01f && std::fabs(raised / plain - 1.0f) < 0.001f,
              "DC +127 to Amp Env Amount at 127: rms %.4f, not %.4f", raised, plain);
    }
    /* Pan Mod Mode Alternate: DC at +127 to Pan at PAN SPREAD 0 plays as PAN SPREAD 127 */
    {
        Program spread = tri;
        spread.layer[0][L_PAN_SPREAD] = 127;
        const std::vector<float> moved = heldStereo(withSlot(tri, MS_DC, 127, MD_PAN), {48, 60});
        const std::vector<float> wide = heldStereo(spread, {48, 60});
        float diff = 0.0f;
        for (size_t i = 0; i < wide.size(); i++)
            diff = std::max(diff, std::fabs(moved[i] - wide[i]));
        CHECK(diff < 1e-6f, "Alternate: DC +127 to Pan at PAN SPREAD 0 differs from PAN SPREAD 127 by %.3g", diff);
    }
    /* Audio Out is each voice's own output after its VCA. At +127 to Osc 1 Freq it changes note 48, and note 55
     * held with it, on the right at PAN SPREAD 127, leaves note 48's left side as it was */
    {
        Program wide = tri;
        wide.layer[0][L_PAN_SPREAD] = 127;
        const Program fm = withSlot(wide, MS_AUDIO, 127, MD_OSC1_FREQ);
        const std::vector<float> plain = heldStereo(wide, {48}), alone = heldStereo(fm, {48});
        const std::vector<float> joined = heldStereo(fm, {48, 55});
        float moved = 0.0f, crossed = 0.0f;
        for (size_t i = 0; i < 4800; i++) {
            moved = std::max(moved, std::fabs(alone[i] - plain[i]));
            crossed = std::max(crossed, std::fabs(joined[i] - alone[i]));
        }
        CHECK(moved > 0.01f && crossed < 1e-6f, "Audio Out +127 to Osc 1 Freq: moves note 48 by %.3g; note 55 by %.3g",
              moved, crossed);
    }
    /* each controller route at +24 to Osc 1 Freq: an octave up with its source at full, no change at 0 */
    {
        const int route[5][3] = {{MS_MODWHEEL, L_MW_AMT, L_MW_DST}, {MS_PRESSURE, L_AT_AMT, L_AT_DST},
                                 {MS_BREATH, L_BR_AMT, L_BR_DST},   {MS_VELOCITY, L_VEL_AMT, L_VEL_DST},
                                 {MS_FOOT, L_FT_AMT, L_FT_DST}};
        for (const auto &r : route) {
            Program p = tri;
            p.layer[0][r[1]] = 127 + 24;
            p.layer[0][r[2]] = MD_OSC1_FREQ;
            const float up = sourceHz(p, r[0], 1.0f), down = sourceHz(p, r[0], 0.0f);
            CHECK(std::fabs(up - 440.0f) < 1.0f && std::fabs(down - 220.0f) < 0.5f,
                  "%s route +24 to Osc 1 Freq: %.1f Hz at full, %.1f Hz at 0", MODSRC_NAME[r[0]], up, down);
        }
    }
    /* Expression has no route: a slot with source 17 at +24 to Osc 1 Freq plays an octave up */
    {
        const Program p = withSlot(tri, MS_EXPRESSION, 24, MD_OSC1_FREQ);
        const float up = sourceHz(p, MS_EXPRESSION, 1.0f), down = sourceHz(p, MS_EXPRESSION, 0.0f);
        CHECK(std::fabs(up - 440.0f) < 1.0f && std::fabs(down - 220.0f) < 0.5f,
              "Expression slot +24 to Osc 1 Freq: %.1f Hz at full, %.1f Hz at 0", up, down);
    }
    /* channel pressure moves every held note: at +127 to VCA it plays two notes as VCA LEVEL 127 does */
    {
        auto level = [](const Program &p) {
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.pressure(1.0f);
            e.noteOn(48, 1.0f);
            e.noteOn(60, 1.0f);
            run(e, 4800);
            return run(e, 4800).rms;
        };
        Program pressed = tri;
        pressed.layer[0][L_AENV_AMT] = 0;
        Program open = pressed;
        pressed.layer[0][L_AT_AMT] = 127 + 127;
        pressed.layer[0][L_AT_DST] = MD_VCA;
        open.layer[0][L_VCA_LEVEL] = 127;
        const float a = level(pressed), b = level(open);
        CHECK(b > 0.01f && std::fabs(a / b - 1.0f) < 0.001f,
              "pressure +127 to VCA, two notes: rms %.4f, not %.4f", a, b);
    }
    /* Mod Wheel at +30 to LFO 1 Amount (AMOUNT 0) on Osc 1 Freq: 30 / 8 = 3.75 semitones at full wheel, none at 0 */
    {
        Program p = tri;
        int16_t *Q = p.layer[0] + L_LFO1;
        Q[LFO_FREQ] = 0;                         /* (the slowest rate: the square holds 1 through the test) */
        Q[LFO_SHAPE] = LS_SQUARE;
        Q[LFO_AMT] = 0;
        Q[LFO_DEST] = MD_OSC1_FREQ;
        Q[LFO_KEY] = 1;
        p.layer[0][L_MW_AMT] = 127 + 30;
        p.layer[0][L_MW_DST] = MD_LFO1_AMT;
        const float still = sourceHz(p, MS_MODWHEEL, 0.0f);
        const float semis = 12.0f * std::log2(sourceHz(p, MS_MODWHEEL, 1.0f) / still);
        CHECK(std::fabs(still - 220.0f) < 0.5f && std::fabs(semis - 1.875f) < 0.04f,
              "Mod Wheel +30 to LFO 1 Amount: %.1f Hz at 0, %+.2f semitones at full", still, semis);
    }
    /* the "gated VCA": LFO 1, a square at 127 to VCA, with AMP ENV AMOUNT 0, opens it half as far as VCA LEVEL 127
     * does (LFO AMOUNT runs at half the UG p.29 depth, by design) */
    {
        Program gated = tri;
        gated.layer[0][L_AENV_AMT] = 0;
        Program open = gated;
        open.layer[0][L_VCA_LEVEL] = 127;
        int16_t *Q = gated.layer[0] + L_LFO1;
        Q[LFO_FREQ] = 0;
        Q[LFO_SHAPE] = LS_SQUARE;
        Q[LFO_AMT] = 127;
        Q[LFO_DEST] = MD_VCA;
        Q[LFO_KEY] = 1;
        const float a = heldRms(gated), b = heldRms(open);
        CHECK(b > 0.01f && std::fabs(a / b - 0.5f) < 0.002f, "LFO 1 square at 127 to VCA: rms %.4f, not %.4f", a,
              b * 0.5f);
    }
    /* '08 destinations 6-43 are one higher on the Rev2 (Sub Osc at 6): the mod wheel's 5, 9 and 19 */
    {
        auto wheelTo = [](uint8_t b) {
            uint8_t raw[P08_BYTES] = {};
            raw[82] = b;                           /* (the mod wheel's destination) */
            Program p;
            p08ToProgram(raw, p);
            return (int)p.layer[0][L_MW_DST];
        };
        const int noise = wheelTo(5), cutoff = wheelTo(9), lfo1 = wheelTo(19);
        CHECK(noise == MD_NOISE && cutoff == MD_CUTOFF && lfo1 == MD_LFO1_AMT, "'08 mod wheel to 5, 9, 19: %d, %d, %d",
              noise, cutoff, lfo1);
    }
    /* shape at a quarter step a unit: DC at +100 to Osc 1 Shape on a pulse at 50 plays as SHAPE MOD 75 */
    {
        Program pulse = tri;
        pulse.layer[0][L_O1_SHAPE] = SH_PULSE;
        pulse.layer[0][L_O1_SHMOD] = 50;
        Program knob = pulse;
        knob.layer[0][L_O1_SHMOD] = 75;
        const std::vector<float> moved = heldStereo(withSlot(pulse, MS_DC, 100, MD_OSC1_SHAPE), {57});
        const std::vector<float> set = heldStereo(knob, {57});
        float diff = 0.0f;
        for (size_t i = 0; i < set.size(); i++)
            diff = std::max(diff, std::fabs(moved[i] - set[i]));
        CHECK(diff < 1e-6f, "DC +100 to Osc 1 Shape on a pulse at 50 differs from SHAPE MOD 75 by %.3g", diff);
    }
    /* '08 mode: a pulse at 50 under LFO 1, a triangle at 127 on Osc 1 Shape, never goes silent */
    {
        Program p = tri;
        p.fromP08 = true;
        p.layer[0][L_O1_SHAPE] = SH_PULSE;
        p.layer[0][L_O1_SHMOD] = 50;
        int16_t *Q = p.layer[0] + L_LFO1;
        Q[LFO_FREQ] = 90;                        /* (two cycles or more in the test) */
        Q[LFO_SHAPE] = LS_TRI;
        Q[LFO_AMT] = 127;
        Q[LFO_DEST] = MD_OSC1_SHAPE;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.noteOn(57, 1.0f);
        run(e, 4800);
        float quiet = 1.0f, loud = 0.0f;
        for (int w = 0; w < 50; w++) {           /* (5 ms windows over 0.25 s) */
            const float rms = run(e, 240).rms;
            quiet = std::min(quiet, rms);
            loud = std::max(loud, rms);
        }
        CHECK(loud > 0.01f && quiet > 0.1f * loud,
              "'08 pulse at 50, LFO triangle 127 on its shape: 5 ms rms %.4f to %.4f", quiet, loud);
    }
    /* Pressure +24 to cutoff, on the 2-pole filter */
    Program pressed = tri;
    pressed.layer[0][L_CUTOFF] = 60;
    pressed.layer[0][L_POLE4] = 0;
    pressed.layer[0][L_AT_AMT] = 127 + 24;
    pressed.layer[0][L_AT_DST] = MD_CUTOFF;
    auto sidePower = [](Engine &e, float out[2]) {   /* 0.1 s: the left's and the right's power */
        std::vector<float> L(4800), R(4800);
        e.render(L.data(), R.data(), 4800);
        out[0] = out[1] = 0.0f;
        for (int i = 0; i < 4800; i++) {
            out[0] += L[i] * L[i];
            out[1] += R[i] * R[i];
        }
    };
    /* estimate: poly pressure acts per voice, as the larger of the key's and the channel's */
    {
        Program p = pressed;
        p.layer[0][L_PAN_SPREAD] = 127;          /* (keys 48 and 52 on opposite sides) */
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.noteOn(48, 1.0f);
        e.noteOn(52, 1.0f);
        run(e, 4800);
        float none[2], poly[2], both[2];
        sidePower(e, none);
        e.polyPressure(52, 1.0f);
        run(e, 2400);
        sidePower(e, poly);
        e.pressure(1.0f);
        run(e, 2400);
        sidePower(e, both);
        const int k = poly[1] / none[1] > poly[0] / none[0] ? 1 : 0, o = 1 - k;   /* (k: key 52's side) */
        CHECK(poly[k] / none[k] > 2.0f && std::fabs(poly[o] / none[o] - 1.0f) < 0.02f && both[o] / none[o] > 2.0f
                  && std::fabs(both[k] / poly[k] - 1.0f) < 0.02f,
              "poly pressure on 52: its side x%.2f, 48's x%.3f; then channel pressure: 48's x%.2f, 52's x%.3f",
              poly[k] / none[k], poly[o] / none[o], both[o] / none[o], both[k] / poly[k]);
    }
    /* in UNISON the stack takes the pressure of the key it plays */
    {
        Program p = pressed;
        p.layer[0][L_UNISON] = 1;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.noteOn(48, 1.0f);
        run(e, 4800);
        const float none = run(e, 4800).rms;
        e.polyPressure(48, 1.0f);
        run(e, 2400);
        const float poly = run(e, 4800).rms;
        CHECK(poly > 1.4f * none, "UNISON: poly pressure on its key moves the rms from %.4f to %.4f", none, poly);
    }
    /* CC 74 (estimate: 0 to 127 cutoff steps): at 127 with CUTOFF 20 it plays as CUTOFF 147 */
    {
        auto held = [](const Program &p, float bright) {
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.brightness(bright);
            e.noteOn(57, 1.0f);
            run(e, 4800);
            return run(e, 4800).rms;
        };
        Program dark = tri, open = tri;
        dark.layer[0][L_CUTOFF] = 20;
        open.layer[0][L_CUTOFF] = 147;
        const float lit = held(dark, 1.0f), set = held(open, 0.0f), unlit = held(dark, 0.0f);
        CHECK(std::fabs(lit / set - 1.0f) < 0.01f && unlit < 0.5f * set,
              "CC 74 at 127 on CUTOFF 20: rms %.4f; CUTOFF 147: %.4f; CC 74 at 0: %.4f", lit, set, unlit);
    }
}

/* a mono signal through one effect at 48 kHz: the left output */
static std::vector<float> throughFx(std::vector<float> in, int type, float mix, float p1, float p2, bool synced = false,
                                    int syncTime = 3, float trackHz = 0.0f)
{
    Fx fx;
    fx.prepare(48000.0f);
    fx.set(true, type, mix, p1, p2, synced, syncTime, 120.0f, trackHz);
    std::vector<float> R = in;
    fx.process(in.data(), R.data(), (int)in.size());
    return in;
}

/* both layers: a short note (release 0) into Delay Mono at mix 127 and P2 0, synced to a quarter */
static Program quarterEcho()
{
    Program p;
    programInit(p);
    for (int16_t *L : p.layer) {
        L[L_AREL] = 0;
        L[L_FX_ON] = 1;
        L[L_FX_TYPE] = FX_DELAY_MONO;
        L[L_FX_MIX] = 127;
        L[L_FX_P2] = 0;
        L[L_FX_CLK] = 1;
        L[L_FX_SYNC] = 6;
    }
    return p;
}

/* a 10 ms note into a settled effect: when the output first passes 0.001 from fromMs on (ms after the note; -1 none) */
static float echoOnsetMs(Engine &e, int note, float fromMs = 0.0f)
{
    std::vector<float> L(48000 * 2), R(48000 * 2);
    e.render(L.data(), R.data(), 48000);                  /* (the delay time glides from 0.25 s) */
    e.noteOn(note, 1.0f);
    e.render(L.data(), R.data(), 480);
    e.noteOff(note);
    e.render(L.data() + 480, R.data() + 480, (int)L.size() - 480);
    const auto at =
        std::find_if(L.begin() + (long)(fromMs * 48.0f), L.end(), [](float x) { return std::fabs(x) > 0.001f; });
    if (at == L.end())
        return -1.0f;
    return (float)(at - L.begin()) / 48.0f;
}

/* an effect's gain at each frequency (dB): a Goertzel filter on its response to an impulse at mix 127, sent once the
 * delay time settles */
static std::vector<float> gainsDb(int type, float p1, float p2, const std::vector<float> &hz)
{
    const double level = 0.001;
    std::vector<float> click(96000 + 16384, 0.0f), db;
    click[96000] = (float)level;
    const std::vector<float> y = throughFx(click, type, 127.0f, p1, p2);
    for (float f : hz) {
        const double c = 2.0 * std::cos(2.0 * PI * f / 48000.0);
        double s1 = 0.0, s2 = 0.0;
        for (size_t i = 96000; i < y.size(); i++) {
            const double s0 = y[i] + c * s1 - s2;
            s2 = s1;
            s1 = s0;
        }
        db.push_back(10.0f * (float)std::log10((s1 * s1 + s2 * s2 - c * s1 * s2) / (level * level)));
    }
    return db;
}

/* impulses 1024 samples apart through Chorus at mix 127: the delay each one meets on one side (samples) */
static std::vector<float> chorusDelays(float p1, float p2, int seconds, bool right)
{
    Fx fx;
    fx.prepare(48000.0f);
    fx.set(true, FX_CHORUS, 127.0f, p1, p2, false, 3, 120.0f, 0.0f);
    std::vector<float> delays, L(1024), R(1024);
    for (int b = 0; b < seconds * 48000 / 1024; b++) {
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        L[0] = R[0] = 1.0f;
        fx.process(L.data(), R.data(), 1024);
        const std::vector<float> &y = right ? R : L;
        double sum = 0.0, at = 0.0;
        for (size_t i = 0; i < y.size(); i++) {
            sum += y[i];
            at += y[i] * (double)i;
        }
        delays.push_back((float)(at / sum));
    }
    return delays;
}

static void effectFacts()
{
    /* thirteen types, stored 1-13 with 0 off, in the manual's order */
    std::string types;
    for (const char *name : FXTYPE_NAME)
        types += std::string(name) + ",";
    CHECK(types == "Off,Delay Mono,DDL Stereo,BBD Delay,Chorus,Phaser High,Phaser Low,Phaser Mst,Flanger 1,Flanger 2,"
                   "Reverb,Ring Mod,Distortion,HP Filter,",
          "fx types: %s", types.c_str());
    /* the basic program's effect block on both layers: off, type 0, mix 64, P1 100, P2 100, clock sync off, an 8th */
    Program basic;
    programInit(basic);
    for (const int16_t *L : basic.layer)
        CHECK(L[L_FX_ON] == 0 && L[L_FX_TYPE] == FX_OFF && L[L_FX_MIX] == 64 && L[L_FX_P1] == 100 &&
                  L[L_FX_P2] == 100 && L[L_FX_CLK] == 0 && L[L_FX_SYNC] == 3,
              "fx: the basic program's effect block");
    /* P1 0-255, P2 and MIX 0-127 */
    CHECK(LAYER[L_FX_P1].lo == 0 && LAYER[L_FX_P1].hi == 255 && LAYER[L_FX_P2].lo == 0 && LAYER[L_FX_P2].hi == 127 &&
              LAYER[L_FX_MIX].lo == 0 && LAYER[L_FX_MIX].hi == 127,
          "fx: parameter ranges");
    /* the last three of 53 destinations */
    const std::string fxDests = std::string(MODDST_NAME[50]) + "," + MODDST_NAME[51] + "," + MODDST_NAME[52];
    CHECK(NMODDST == 53 && MD_FX_MIX == 50 && MD_FX_P1 == 51 && MD_FX_P2 == 52 &&
              fxDests == "FX Mix,FX Param 1,FX Param 2",
          "fx: destinations %s", fxDests.c_str());
    /* a Rev2 program's bytes 115-121 (layer B 1139-1145), kept while the effect is off (layer A) */
    {
        const int param[7] = {L_FX_TYPE, L_FX_ON, L_FX_MIX, L_FX_P1, L_FX_P2, L_FX_CLK, L_FX_SYNC};
        const uint8_t bytes[2][7] = {{FX_CHORUS, 0, 90, 250, 33, 1, 9}, {FX_DISTORTION, 1, 17, 201, 120, 0, 2}};
        std::vector<uint8_t> raw(2046, 0);
        for (int l = 0; l < 2; l++)
            std::copy(bytes[l], bytes[l] + 7, raw.begin() + 115 + 1024 * l);
        Program p;
        rev2ToProgram(raw.data(), p);
        for (int l = 0; l < 2; l++)
            for (int k = 0; k < 7; k++)
                CHECK(p.layer[l][param[k]] == bytes[l][k], "rev2 syx: byte %d reads %d, not %d", 115 + 1024 * l + k,
                      p.layer[l][param[k]], bytes[l][k]);
    }
    /* the '08 has no effects: Alan's programs convert with the effect off, and no '08 byte reaches an FX destination */
    {
        const std::vector<uint8_t> bank = fileBytes(OPENAMR2_BANK);
        const auto dumps = p08ReadSyx(bank.data(), bank.size());
        int on = 0;
        for (const auto &d : dumps) {
            Program p;
            p08ToProgram(d.raw.data(), p);
            on += (p.layer[0][L_FX_ON] || p.layer[0][L_FX_TYPE]) + (p.layer[1][L_FX_ON] || p.layer[1][L_FX_TYPE]);
        }
        CHECK(dumps.size() == 128 && on == 0, "'08 bank: %zu programs, %d layers with an effect", dumps.size(), on);
        int reach = 0;
        for (int v = 0; v < 256; v++) {
            const std::vector<uint8_t> raw(P08_BYTES, (uint8_t)v);
            Program p;
            p08ToProgram(raw.data(), p);
            for (int q = 0; q < NLAYER; q++)
                if (LAYER[q].choice == MODDST_NAME)
                    reach += (p.layer[0][q] >= MD_FX_MIX && p.layer[0][q] <= MD_FX_P2) +
                             (p.layer[1][q] >= MD_FX_MIX && p.layer[1][q] <= MD_FX_P2);
        }
        CHECK(reach == 0, "'08: %d destinations reach the effect", reach);
    }
    /* one effect a layer, after its voices: in SPLIT at 60, layer A's Delay Mono leaves layer B's note 72 alone; in
     * SINGLE, layer B's effect is not heard; a route past FX Mix 127 or P2 0 stops there */
    {
        auto render = [](const Program &p, std::initializer_list<int> notes) {
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            for (int n : notes)
                e.noteOn(n, 1.0f);
            std::vector<float> L(48000), R(48000);
            e.render(L.data(), R.data(), 48000);
            return L;
        };
        Program split = basic;
        split.prog[G_LAYER_MODE] = LM_SPLIT;
        split.prog[G_SPLIT_POINT] = 60;
        Program delayA = split;
        delayA.layer[0][L_FX_ON] = 1;
        delayA.layer[0][L_FX_TYPE] = FX_DELAY_MONO;
        delayA.layer[0][L_FX_MIX] = 127;
        CHECK(render(delayA, {72}) == render(split, {72}) && render(delayA, {48}) != render(split, {48}),
              "fx: in SPLIT, layer A's effect plays on the wrong side");
        Program distortB = basic;
        distortB.layer[1][L_FX_ON] = 1;
        distortB.layer[1][L_FX_TYPE] = FX_DISTORTION;
        distortB.layer[1][L_FX_MIX] = 127;
        CHECK(render(distortB, {48, 55, 60, 64}) == render(basic, {48, 55, 60, 64}),
              "fx: in SINGLE, layer B's effect is heard");
        Program plain = basic;
        plain.layer[0][L_FX_ON] = 1;
        plain.layer[0][L_FX_TYPE] = FX_DELAY_MONO;
        plain.layer[0][L_FX_MIX] = 127;
        plain.layer[0][L_FX_P2] = 0;
        Program routed = plain;
        int16_t *mod1 = routed.layer[0] + L_MOD1, *mod2 = mod1 + MOD_N;
        routed.layer[0][L_FX_MIX] = 100;
        mod1[MOD_SRC] = mod2[MOD_SRC] = MS_DC;
        mod1[MOD_AMT] = 254;                   /* (+127: an amount's 0 is 127) */
        mod1[MOD_DST] = MD_FX_MIX;
        mod2[MOD_AMT] = 0;                     /* (-127) */
        mod2[MOD_DST] = MD_FX_P2;
        CHECK(render(routed, {60}) == render(plain, {60}), "fx: a route goes on past the end of FX Mix or P2");
    }
    std::vector<float> noise(48000);
    uint32_t seed = 1;
    for (float &x : noise)
        x = 0.25f * rndF(seed);
    /* switched off, the effect passes the layer as it is once its 12 ms fade ends */
    {
        std::vector<float> L = noise, R = noise;
        Fx fx;
        fx.prepare(48000.0f);
        fx.set(true, FX_CHORUS, 64.0f, 100.0f, 100.0f, false, 3, 120.0f, 0.0f);
        fx.process(L.data(), R.data(), 48000);
        fx.set(false, FX_CHORUS, 64.0f, 100.0f, 100.0f, false, 3, 120.0f, 0.0f);
        L = R = noise;
        fx.process(L.data(), R.data(), 48000);
        CHECK(L[0] != noise[0] && std::equal(L.begin() + 600, L.end(), noise.begin() + 600),
              "fx: switched off, the effect still acts after its fade");
    }
    /* a new program empties the effect: an echo due after it never plays */
    {
        const Program p = quarterEcho();
        float loudest[2] = {};
        for (int change = 0; change < 2; change++) {
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            std::vector<float> L(48000), R(48000);
            e.render(L.data(), R.data(), 48000);
            e.noteOn(60, 1.0f);
            e.render(L.data(), R.data(), 480);
            e.noteOff(60);
            e.render(L.data(), R.data(), 4800);
            if (change)
                e.setProgram(p);
            e.render(L.data(), R.data(), 48000);
            for (float x : L)
                loudest[change] = std::max(loudest[change], std::fabs(x));
        }
        CHECK(loudest[0] > 0.01f && loudest[1] < 1e-4f,
              "fx: a quarter's echo plays at %.4f, and %.4f after a new program", loudest[0], loudest[1]);
    }
    /* switched off and on again before an echo is due, a delay never plays it */
    {
        Fx fx;
        fx.prepare(48000.0f);
        fx.set(true, FX_DELAY_MONO, 127.0f, 50.0f, 0.0f, false, 3, 120.0f, 0.0f);
        std::vector<float> L(48000, 0.0f), R(48000, 0.0f);
        L[0] = R[0] = 1.0f;
        fx.process(L.data(), R.data(), 4800);
        fx.set(false, FX_DELAY_MONO, 127.0f, 50.0f, 0.0f, false, 3, 120.0f, 0.0f);
        fx.process(L.data() + 4800, R.data() + 4800, 960);
        fx.set(true, FX_DELAY_MONO, 127.0f, 50.0f, 0.0f, false, 3, 120.0f, 0.0f);
        fx.process(L.data() + 5760, R.data() + 5760, 48000 - 5760);
        CHECK(std::all_of(L.begin(), L.end(), [](float x) { return x == 0.0f; }),
              "fx: an echo from before the effect was switched off still plays");
    }
    /* MIX 0 is all dry and 127 all wet: noise through Reverb at 0 comes out as it went in, and an impulse through
     * Delay Mono at 127 is gone at its own time */
    {
        std::vector<float> click(4800, 0.0f);
        click[0] = 1.0f;
        CHECK(throughFx(noise, FX_REVERB, 0.0f, 200.0f, 100.0f) == noise, "fx: mix 0 changes the dry");
        CHECK(throughFx(click, FX_DELAY_MONO, 127.0f, 50.0f, 0.0f)[0] == 0.0f, "fx: mix 127 keeps some dry");
    }
    /* CLOCK SYNC acts on the delays alone: Reverb, Chorus and Ring Mod sound the same with it on */
    for (int type : {FX_REVERB, FX_CHORUS, FX_RINGMOD})
        CHECK(throughFx(noise, type, 127.0f, 100.0f, 100.0f, true) == throughFx(noise, type, 127.0f, 100.0f, 100.0f),
              "fx %s: CLOCK SYNC changes it", FXTYPE_NAME[type]);
    /* RING MOD with tracking off (P2 0): the same carrier whatever the lowest note; from P2 1 it tracks */
    CHECK(throughFx(noise, FX_RINGMOD, 127.0f, 100.0f, 0.0f, false, 3, 110.0f) ==
              throughFx(noise, FX_RINGMOD, 127.0f, 100.0f, 0.0f, false, 3, 440.0f),
          "fx: Ring Mod with tracking off follows the note");
    CHECK(throughFx(noise, FX_RINGMOD, 127.0f, 100.0f, 1.0f, false, 3, 110.0f) !=
              throughFx(noise, FX_RINGMOD, 127.0f, 100.0f, 1.0f, false, 3, 440.0f),
          "fx: Ring Mod at P2 1 does not track");
    /* DELAY MONO and BBD DELAY: an impulse on the left alone echoes the same on both sides */
    for (int type : {FX_DELAY_MONO, FX_BBD}) {
        Fx fx;
        fx.prepare(48000.0f);
        fx.set(true, type, 127.0f, 50.0f, 0.0f, false, 3, 120.0f, 0.0f);
        std::vector<float> L(48000, 0.0f), R(48000, 0.0f);
        L[0] = 1.0f;
        fx.process(L.data(), R.data(), 48000);
        CHECK(L == R && *std::max_element(L.begin(), L.end()) > 0.1f, "fx %s: the echo of a left impulse",
              FXTYPE_NAME[type]);
    }
    /* DDL STEREO crosses its feedback: a left impulse repeats on the right after 145 ms (P1 50), then on the left; a
     * centred one repeats in the centre */
    {
        auto run = [](bool centred, std::vector<float> &L, std::vector<float> &R) {
            Fx fx;
            fx.prepare(48000.0f);
            fx.set(true, FX_DDL_STEREO, 127.0f, 50.0f, 64.0f, false, 3, 120.0f, 0.0f);
            L.assign(48000 + 24000, 0.0f);
            R.assign(L.size(), 0.0f);
            L[48000] = 1.0f;
            R[48000] = centred ? 1.0f : 0.0f;
            fx.process(L.data(), R.data(), (int)L.size());
        };
        auto onset = [](const std::vector<float> &y) {
            return (int)(std::find_if(y.begin() + 48000, y.end(), [](float x) { return std::fabs(x) > 0.01f; }) -
                         y.begin()) - 48000;
        };
        std::vector<float> L, R;
        run(false, L, R);
        const int right = onset(R), left = onset(L);
        run(true, L, R);
        CHECK(std::abs(right - 6957) < 48 && std::abs(left - 2 * 6957) < 48 && L == R,
              "fx: DDL Stereo's left impulse repeats on the right at %d and on the left at %d samples", right, left);
    }
    /* echo times once the time settles: the free times from Dafonk's recordings, via REEVES (BBD Delay's within its
     * wobble), and the synced note values at 120 BPM, halved while over a second */
    {
        struct Echo {
            int type, p1, syncTime;   /* (sync time -1: free) */
            float ms;
        };
        const Echo echoes[] = {
            {FX_DELAY_MONO, 0, -1, 2.87f},  {FX_DELAY_MONO, 128, -1, 730.8f}, {FX_DELAY_MONO, 255, -1, 1453.0f},
            {FX_DDL_STEREO, 0, -1, 2.87f},  {FX_DDL_STEREO, 128, -1, 366.6f}, {FX_DDL_STEREO, 255, -1, 727.4f},
            {FX_BBD, 0, -1, 187.6f},        {FX_BBD, 128, -1, 840.3f},        {FX_BBD, 255, -1, 1487.9f},
            {FX_DELAY_MONO, 0, 0, 125.0f},  {FX_DELAY_MONO, 0, 1, 187.5f},    {FX_DELAY_MONO, 0, 2, 166.7f},
            {FX_DELAY_MONO, 0, 3, 250.0f},  {FX_DELAY_MONO, 0, 4, 375.0f},    {FX_DELAY_MONO, 0, 5, 333.3f},
            {FX_DELAY_MONO, 0, 6, 500.0f},  {FX_DELAY_MONO, 0, 7, 750.0f},    {FX_DELAY_MONO, 0, 8, 1000.0f},
            {FX_DELAY_MONO, 0, 9, 750.0f},  {FX_DELAY_MONO, 0, 10, 1000.0f}};
        for (const Echo &c : echoes) {
            std::vector<float> click(48000 * 4, 0.0f);
            click[96000] = 1.0f;                   /* (after the time glides from 0.25 s) */
            const std::vector<float> y =
                throughFx(click, c.type, 127.0f, (float)c.p1, 0.0f, c.syncTime >= 0, c.syncTime);
            const auto peak = std::max_element(y.begin() + 96000, y.end(),
                                               [](float a, float b) { return std::fabs(a) < std::fabs(b); });
            const float ms = (float)(peak - y.begin() - 96000) / 48.0f;
            CHECK(std::fabs(ms - c.ms) < (c.type == FX_BBD ? 0.005f * c.ms : 1.0f),
                  "fx %s, P1 %d, sync time %d: an echo at %.1f ms, not %.1f", FXTYPE_NAME[c.type], c.p1, c.syncTime, ms,
                  c.ms);
        }
    }
    /* BBD DELAY: turning the time down bends the repeats up while it moves (a 1 kHz tone, P1 100 to 50) */
    {
        Fx fx;
        fx.prepare(48000.0f);
        fx.set(true, FX_BBD, 127.0f, 100.0f, 120.0f, false, 3, 120.0f, 0.0f);
        std::vector<float> L(48000), R(48000);
        for (int i = 0; i < 48000; i++)
            L[(size_t)i] = R[(size_t)i] = 0.1f * (float)std::sin(2.0 * PI * 1000.0 * i / 48000.0);
        fx.process(L.data(), R.data(), 48000);
        fx.set(true, FX_BBD, 127.0f, 50.0f, 120.0f, false, 3, 120.0f, 0.0f);
        std::fill(L.begin(), L.end(), 0.0f);
        std::fill(R.begin(), R.end(), 0.0f);
        fx.process(L.data(), R.data(), 4800);
        int crossings = 0;
        for (int i = 1; i < 4800; i++)
            crossings += (L[(size_t)i - 1] < 0.0f) != (L[(size_t)i] < 0.0f);
        CHECK(crossings > 220, "fx: BBD Delay's repeats at %d Hz while the time moves down", crossings * 5);
    }
    /* the tempo: the layer's BPM with HOST SYNC off, the host's with it on, and a change followed */
    {
        Program p = quarterEcho();
        p.layer[0][L_BPM] = 90;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.host(false, 0.0, 150.0, false);
        const float own = echoOnsetMs(e, 60);
        e.host(false, 0.0, 150.0, true);
        const float host = echoOnsetMs(e, 60);
        e.host(false, 0.0, 100.0, true);
        const float changed = echoOnsetMs(e, 60);
        CHECK(std::fabs(own - 666.7f) < 1.0f && std::fabs(host - 400.0f) < 1.0f && std::fabs(changed - 600.0f) < 1.0f,
              "fx: a synced quarter at BPM 90, host 150, host 100: %.1f, %.1f, %.1f ms", own, host, changed);
    }
    /* in a stack each layer's synced delay follows its own BPM (HOST SYNC off) */
    {
        Program p = quarterEcho();
        p.prog[G_LAYER_MODE] = LM_STACK;
        p.layer[1][L_BPM] = 60;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.host(false, 0.0, 120.0, false);
        const float a = echoOnsetMs(e, 60);
        const float b = echoOnsetMs(e, 60, 750.0f);
        CHECK(std::fabs(a - 500.0f) < 1.0f && std::fabs(b - 1000.0f) < 1.0f,
              "fx: in STACK at 120 and 60 BPM, the quarters echo at %.1f and %.1f ms", a, b);
    }
    /* Mod Wheel to FX Mix at +127 on a mix-0 Delay Mono: no echo with the wheel down, no dry with it up (a note
     * carries the wheel to the effect, so a first note sets it) */
    {
        Program p = quarterEcho();
        p.layer[0][L_FX_CLK] = 0;
        p.layer[0][L_FX_P1] = 50;
        p.layer[0][L_FX_MIX] = 0;
        p.layer[0][L_MW_AMT] = 254;
        p.layer[0][L_MW_DST] = MD_FX_MIX;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        const float down = echoOnsetMs(e, 60, 100.0f);
        e.modWheel(1.0f);
        echoOnsetMs(e, 60);
        const float up = echoOnsetMs(e, 60);
        CHECK(down < 0.0f && up > 250.0f, "fx: Mod Wheel to FX Mix: sound after 100 ms at %.1f with the wheel down, "
              "first at %.1f with it up", down, up);
    }
    /* single notes, each silent before the next: Note Number to FX Param 1 gives each note its own echo time, the
     * same as the note alone */
    {
        Program p = quarterEcho();
        int16_t *mod = p.layer[0] + L_MOD1;
        p.layer[0][L_FX_CLK] = 0;
        p.layer[0][L_FX_P1] = 0;
        mod[MOD_SRC] = MS_NOTE;
        mod[MOD_AMT] = 254;
        mod[MOD_DST] = MD_FX_P1;
        Engine e, fresh;
        e.prepare(48000.0);
        fresh.prepare(48000.0);
        e.setProgram(p);
        fresh.setProgram(p);
        const float low = echoOnsetMs(e, 36);
        const float high = echoOnsetMs(e, 96);
        const float alone = echoOnsetMs(fresh, 96);
        CHECK(high > low + 100.0f && std::fabs(high - alone) < 1.0f,
              "fx: Note Number to FX Param 1: notes 36 then 96 echo at %.1f and %.1f ms, 96 alone at %.1f", low, high,
              alone);
    }
    /* the echoes' tone, from Dafonk's recordings via REEVES: a low-pass about 3 dB down at 7.5 kHz (Delay Mono),
     * 5.6 kHz (DDL Stereo) and 5.9 kHz (BBD Delay), against 200 Hz */
    {
        struct Tone {
            int type;
            float hz;
        };
        for (const Tone &t : {Tone{FX_DELAY_MONO, 7500.0f}, Tone{FX_DDL_STEREO, 5600.0f}, Tone{FX_BBD, 5900.0f}}) {
            const std::vector<float> db = gainsDb(t.type, 0.0f, 0.0f, {200.0f, t.hz});
            CHECK(db[0] - db[1] > 2.0f && db[0] - db[1] < 4.0f, "fx %s: %.0f Hz echoes %.2f dB under 200 Hz",
                  FXTYPE_NAME[t.type], t.hz, db[0] - db[1]);
        }
    }
    /* CHORUS, from Dafonk's recordings via REEVES: 0.045, 0.52, 1.84, 3.16 and 3.66 Hz at P1 0, 25, 50, 75 and 100 %
     * (within 2 %) */
    {
        struct Rate {
            int p1;
            float hz;
        };
        for (const Rate &r : {Rate{0, 0.045f}, Rate{64, 0.52f}, Rate{128, 1.84f}, Rate{191, 3.16f}, Rate{255, 3.66f}}) {
            const std::vector<float> d = chorusDelays((float)r.p1, 127.0f, 30, false);
            const auto [lo, hi] = std::minmax_element(d.begin(), d.end());
            const float mid = 0.5f * (*lo + *hi);
            float first = 0.0f, last = 0.0f;
            int crossings = 0;
            for (size_t i = 1; i < d.size(); i++)
                if ((d[i - 1] < mid) != (d[i] < mid)) {
                    last = (float)i - (d[i] - mid) / (d[i] - d[i - 1]);
                    if (crossings++ == 0)
                        first = last;
                }
            const float hz = (float)(crossings - 1) * 0.5f * 48000.0f / 1024.0f / (last - first);
            CHECK(std::fabs(hz / r.hz - 1.0f) < 0.02f, "fx: Chorus at P1 %d cycles at %.3f Hz, not %.3f", r.p1, hz,
                  r.hz);
        }
    }
    /* CHORUS, from Dafonk's recordings via REEVES: a triangle, the sides 180 degrees apart, and a depth of 8.8 ms peak
     * to peak at P2 127, half that at 64 (P1 0: a cycle in 22 s) */
    {
        const std::vector<float> left = chorusDelays(0.0f, 127.0f, 24, false);
        const std::vector<float> right = chorusDelays(0.0f, 127.0f, 24, true);
        float drift = 0.0f, steepest = 0.0f;
        for (size_t i = 1; i < left.size(); i++) {
            drift = std::max(drift, std::fabs(left[i] + right[i] - left[0] - right[0]));
            steepest = std::max(steepest, std::fabs(left[i] - left[i - 1]));
        }
        int steady = 0;
        for (size_t i = 1; i < left.size(); i++)
            steady += std::fabs(left[i] - left[i - 1]) > 0.95f * steepest;
        CHECK(drift < 2.0f && steady > 0.9f * (float)(left.size() - 1),
              "fx: Chorus's sides %.2f samples from mirrored, %d of %zu steps at full slope", drift, steady,
              left.size() - 1);
        const std::vector<float> half = chorusDelays(0.0f, 64.0f, 24, false);
        const auto [fullLo, fullHi] = std::minmax_element(left.begin(), left.end());
        const auto [halfLo, halfHi] = std::minmax_element(half.begin(), half.end());
        const float fullMs = (*fullHi - *fullLo) / 48.0f, halfMs = (*halfHi - *halfLo) / 48.0f;
        CHECK(std::fabs(fullMs - 8.8f) < 0.1f && std::fabs(halfMs / fullMs - 64.0f / 127.0f) < 0.01f,
              "fx: Chorus's depth %.2f ms at P2 127, %.2f ms at 64", fullMs, halfMs);
    }
    /* the phasers' six stages at P2 0, where the corner holds still: three notches in Phaser Low, and Phaser High's
     * higher feedback raises its peaks */
    {
        std::vector<float> hz(300);
        for (size_t k = 0; k < hz.size(); k++)
            hz[k] = 30.0f * std::pow(500.0f, (float)k / 299.0f);
        const std::vector<float> low = gainsDb(FX_PHASER_LO, 0.0f, 0.0f, hz);
        const std::vector<float> high = gainsDb(FX_PHASER_HI, 0.0f, 0.0f, hz);
        int notches = 0;
        for (size_t k = 1; k + 1 < low.size(); k++)
            notches += low[k] < -10.0f && low[k] < low[k - 1] && low[k] <= low[k + 1];
        const float peakLow = *std::max_element(low.begin(), low.end());
        const float peakHigh = *std::max_element(high.begin(), high.end());
        CHECK(notches == 3 && peakHigh > peakLow + 3.0f,
              "fx: Phaser Low has %d notches and peaks at %.1f dB, High at %.1f", notches, peakLow, peakHigh);
    }
    /* both flangers go through zero: noise at P1 0 and P2 127 dips over 30 dB as the sweep passes its middle; Flanger 2
     * has no feedback, so an impulse leaves nothing after 20 ms */
    {
        std::vector<float> in;
        for (int k = 0; k < 30; k++)
            in.insert(in.end(), noise.begin(), noise.end());
        for (int type : {FX_FLANGER1, FX_FLANGER2}) {
            const std::vector<float> y = throughFx(in, type, 127.0f, 0.0f, 127.0f);
            std::vector<double> e(y.size() / 64);   /* (64-sample windows; the first second left out) */
            for (size_t i = 0; i < y.size(); i++)
                e[i / 64] += (double)y[i] * y[i];
            double all = 0.0;
            for (size_t w = 750; w < e.size(); w++)
                all += e[w];
            const double least = *std::min_element(e.begin() + 750, e.end());
            const float dip = 10.0f * (float)std::log10(all / (double)(e.size() - 750) / least);
            CHECK(dip > 30.0f, "fx: %s dips %.1f dB under its average", FXTYPE_NAME[type], dip);
        }
        std::vector<float> click(4800, 0.0f);
        click[0] = 1.0f;
        const std::vector<float> y = throughFx(click, FX_FLANGER2, 127.0f, 0.0f, 127.0f);
        CHECK(std::all_of(y.begin() + 960, y.end(), [](float x) { return x == 0.0f; }), "fx: Flanger 2 feeds back");
    }
    /* REVERB: P1 sets the time; the tail lasts longer at 128 than at 0, and at 255 than at 128 */
    {
        /* (the last 10 ms within 40 dB of the loudest) */
        auto tailMs = [](float p1) {
            std::vector<float> click(48000 * 12, 0.0f);
            click[0] = 1.0f;
            const std::vector<float> y = throughFx(click, FX_REVERB, 127.0f, p1, 100.0f);
            std::vector<float> rms(y.size() / 480);
            for (size_t w = 0; w < rms.size(); w++) {
                double e = 0.0;
                for (size_t i = w * 480; i < w * 480 + 480; i++)
                    e += (double)y[i] * y[i];
                rms[w] = (float)std::sqrt(e / 480.0);
            }
            const float top = *std::max_element(rms.begin(), rms.end());
            const auto last = std::find_if(rms.rbegin(), rms.rend(), [top](float r) { return r > 0.01f * top; });
            return (float)(rms.rend() - last) * 10.0f;
        };
        const float t0 = tailMs(0.0f), t128 = tailMs(128.0f), t255 = tailMs(255.0f);
        CHECK(t0 < t128 && t128 < t255, "fx: Reverb tails of %.0f, %.0f and %.0f ms at P1 0, 128 and 255", t0, t128,
              t255);
    }
    /* RING MOD with tracking on (P2 127): the carrier follows OSC 1 on the lowest key held (FREQ an octave up), 1:1 at
     * P1 128 and 2:1 at 160 (the engine's output is its dry through an effect at that pitch) */
    {
        auto render = [](int p1, bool on) {
            Program p;
            programInit(p);
            p.layer[0][L_FX_ON] = on;
            p.layer[0][L_FX_TYPE] = FX_RINGMOD;
            p.layer[0][L_FX_MIX] = 127;
            p.layer[0][L_FX_P1] = (int16_t)p1;
            p.layer[0][L_FX_P2] = 127;
            p.layer[0][L_O1_FREQ] = 36;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(48, 1.0f);
            e.noteOn(60, 1.0f);
            std::vector<float> L(24000), R(24000);
            e.render(L.data(), R.data(), 24000);
            return L;
        };
        const std::vector<float> dry = render(128, false), unison = render(128, true), octave = render(160, true);
        const float lowest = hzOf(60.0f);
        const std::vector<float> want1 = throughFx(dry, FX_RINGMOD, 127.0f, 128.0f, 127.0f, false, 3, lowest);
        const std::vector<float> want2 = throughFx(dry, FX_RINGMOD, 127.0f, 128.0f, 127.0f, false, 3, 2.0f * lowest);
        float worst = 0.0f;
        for (size_t i = 0; i < dry.size(); i++)
            worst = std::max({worst, std::fabs(unison[i] - want1[i]), std::fabs(octave[i] - want2[i])});
        CHECK(worst < 1e-5f, "fx: Ring Mod's carrier is off OSC 1 on the lowest key (by up to %.6f)", worst);
    }
    /* PHASER HIGH, PHASER LOW and FLANGER 1 restart their LFO when P1 moves, so modulation steps: two that ran 1 s and
     * 1.3 s before P1 moves give the same output after it; PHASER MST and FLANGER 2 do not */
    {
        auto after = [&noise](int type, int before) {
            Fx fx;
            fx.prepare(48000.0f);
            fx.set(true, type, 127.0f, 100.0f, 127.0f, false, 3, 120.0f, 0.0f);
            std::vector<float> L((size_t)before, 0.0f), R = L;
            fx.process(L.data(), R.data(), before);
            fx.set(true, type, 127.0f, 150.0f, 127.0f, false, 3, 120.0f, 0.0f);
            L = R = noise;
            fx.process(L.data(), R.data(), (int)L.size());
            return L;
        };
        for (int type : {FX_PHASER_HI, FX_PHASER_LO, FX_FLANGER1, FX_PHASER_MST, FX_FLANGER2}) {
            const std::vector<float> a = after(type, 48000), b = after(type, 62400);
            float worst = 0.0f;
            for (size_t i = 0; i < a.size(); i++)
                worst = std::max(worst, std::fabs(a[i] - b[i]));
            const bool steps = type != FX_PHASER_MST && type != FX_FLANGER2;
            CHECK(steps ? worst < 1e-4f : worst > 0.01f, "fx: %s after P1 moves, two runs differ by up to %f",
                  FXTYPE_NAME[type], worst);
        }
    }
    /* RING MOD tracking keeps its carrier once no key is held (the engine then sends no pitch) */
    {
        Fx held, kept;
        std::vector<float> a = noise, b = noise, c = noise, d = noise;
        for (Fx *fx : {&held, &kept}) {
            fx->prepare(48000.0f);
            fx->set(true, FX_RINGMOD, 127.0f, 128.0f, 127.0f, false, 3, 120.0f, hzOf(60.0f));
        }
        held.process(a.data(), b.data(), (int)a.size());
        kept.process(c.data(), d.data(), (int)c.size());
        held.set(true, FX_RINGMOD, 127.0f, 128.0f, 127.0f, false, 3, 120.0f, 0.0f);
        a = b = c = d = noise;
        held.process(a.data(), b.data(), (int)a.size());
        kept.process(c.data(), d.data(), (int)c.size());
        CHECK(a == c, "fx: Ring Mod's carrier moves when the last key is let go");
    }
    /* the three phasers, and RING MOD with tracking off, widen a centred input; RING MOD tracking keeps it centred */
    {
        struct Width {
            int type;
            float p2;
            bool wide;
        };
        for (const Width &w : {Width{FX_PHASER_HI, 127.0f, true}, Width{FX_PHASER_LO, 127.0f, true},
                               Width{FX_PHASER_MST, 127.0f, true}, Width{FX_RINGMOD, 0.0f, true},
                               Width{FX_RINGMOD, 127.0f, false}}) {
            Fx fx;
            fx.prepare(48000.0f);
            fx.set(true, w.type, 127.0f, 100.0f, w.p2, false, 3, 120.0f, hzOf(60.0f));
            std::vector<float> L = noise, R = noise;
            fx.process(L.data(), R.data(), (int)L.size());
            CHECK((L != R) == w.wide, "fx: %s at P2 %.0f %s a centred input", FXTYPE_NAME[w.type], w.p2,
                  w.wide ? "keeps" : "widens");
        }
    }
    /* BBD DELAY at P2 127 loops without end: a 50 ms burst of 100 Hz keeps its level from the 1st repeat to the 10th
     * (within 1 dB), 187.6 ms apart at P1 0 */
    {
        std::vector<float> in(96000 + 48000 * 3, 0.0f);
        for (size_t i = 0; i < 2400; i++)
            in[96000 + i] = 0.1f * std::sin(2.0f * PI * 100.0f * (float)i / 48000.0f);
        const std::vector<float> y = throughFx(in, FX_BBD, 127.0f, 0.0f, 127.0f);
        auto levelDb = [&y](int repeat) {   /* (10 ms either side of the burst) */
            const size_t from = 96000 + (size_t)((float)repeat * 187.6f * 48.0f) - 480;
            double e = 0.0;
            for (size_t i = from; i < from + 3360; i++)
                e += (double)y[i] * y[i];
            return 10.0f * (float)std::log10(e);
        };
        const float drop = levelDb(1) - levelDb(10);
        CHECK(std::fabs(drop) < 1.0f, "fx: BBD Delay at P2 127 falls %.2f dB from the 1st repeat to the 10th", drop);
    }
    /* RING MOD at P1 0 is a tremolo, fixed and tracking middle C: a steady input crosses zero 14 to 18 times in 2 s
     * (a carrier near 4 Hz) */
    for (float p2 : {0.0f, 127.0f}) {
        const std::vector<float> y =
            throughFx(std::vector<float>(96000, 1.0f), FX_RINGMOD, 127.0f, 0.0f, p2, false, 3, hzOf(60.0f));
        int crossings = 0;
        for (size_t i = 1; i < y.size(); i++)
            crossings += (y[i - 1] < 0.0f) != (y[i] < 0.0f);
        CHECK(crossings >= 14 && crossings <= 18, "fx: Ring Mod at P1 0 and P2 %.0f crosses zero %d times in 2 s", p2,
              crossings);
    }
    /* DISTORTION stays near clean at P1 150 and drives hard at 230: how far a 0.25 sine's output strays from 100 times
     * a 0.0025 sine's, against its peak */
    {
        auto strays = [](float p1) {
            std::vector<float> small(9600), big(9600);
            for (size_t i = 0; i < small.size(); i++) {
                small[i] = 0.0025f * std::sin(2.0f * PI * 200.0f * (float)i / 48000.0f);
                big[i] = 100.0f * small[i];
            }
            const std::vector<float> a = throughFx(big, FX_DISTORTION, 127.0f, p1, 127.0f);
            const std::vector<float> b = throughFx(small, FX_DISTORTION, 127.0f, p1, 127.0f);
            float off = 0.0f, peak = 0.0f;
            for (size_t i = 4800; i < a.size(); i++) {
                off = std::max(off, std::fabs(a[i] - 100.0f * b[i]));
                peak = std::max(peak, std::fabs(a[i]));
            }
            return off / peak;
        };
        const float clean = strays(150.0f), driven = strays(230.0f);
        CHECK(clean < 0.05f && driven > 0.3f, "fx: Distortion strays %.1f %% at P1 150, %.1f %% at 230",
              100.0f * clean, 100.0f * driven);
    }
    /* HP FILTER at P1 64 and P2 0: 5 kHz passes within 1 dB, 50 Hz falls over 20 dB */
    {
        const std::vector<float> db = gainsDb(FX_HPF, 64.0f, 0.0f, {5000.0f, 50.0f});
        CHECK(std::fabs(db[0]) < 1.0f && db[1] < -20.0f, "fx: HP Filter at 5 kHz %.1f dB, at 50 Hz %.1f dB", db[0],
              db[1]);
    }
    /* HP FILTER at P2 64 (medium resonance) peaks within 10 % of 50 Hz at P1 6 and of 120 Hz at P1 18 */
    {
        std::vector<float> hz;
        for (int k = 0; k < 200; k++)
            hz.push_back(30.0f * std::pow(1.01f, (float)k));   /* (30 to 218 Hz in 1 % steps) */
        const float at[2][2] = {{6.0f, 50.0f}, {18.0f, 120.0f}};   /* (P1, Hz) */
        for (const auto &a : at) {
            const std::vector<float> db = gainsDb(FX_HPF, a[0], 64.0f, hz);
            const float peak = hz[(size_t)(std::max_element(db.begin(), db.end()) - db.begin())];
            CHECK(std::fabs(peak / a[1] - 1.0f) < 0.1f, "fx: HP Filter at P1 %.0f peaks at %.0f Hz", a[0], peak);
        }
    }
    /* REVERB's COLOUR tilts: at P2 0 the octave round 8 kHz falls over 10 dB below P2 42's, at P2 127 the octave round
     * 100 Hz falls over 20 dB, and at 42 the 8 kHz octave is within 8 dB of the 1 kHz octave */
    {
        std::vector<float> hz;
        for (float centre : {100.0f, 1000.0f, 8000.0f})
            for (int k = 0; k < 24; k++)
                hz.push_back(centre * std::exp2((float)(k - 12) / 24.0f));
        auto octaves = [&hz](float p2) {
            const std::vector<float> db = gainsDb(FX_REVERB, 64.0f, p2, hz);
            std::vector<float> mean;
            for (size_t b = 0; b < 3; b++) {
                double e = 0.0;
                for (size_t k = b * 24; k < b * 24 + 24; k++)
                    e += std::pow(10.0, db[k] / 10.0);
                mean.push_back(10.0f * (float)std::log10(e / 24.0));
            }
            return mean;
        };
        const std::vector<float> dark = octaves(0.0f), flat = octaves(42.0f), thin = octaves(127.0f);
        CHECK(dark[2] < flat[2] - 10.0f && thin[0] < flat[0] - 20.0f && std::fabs(flat[2] - flat[1]) < 8.0f,
              "fx: Reverb's 100 Hz, 1 kHz and 8 kHz octaves at P2 0: %.1f %.1f %.1f dB, 42: %.1f %.1f %.1f, 127: %.1f "
              "%.1f %.1f",
              dark[0], dark[1], dark[2], flat[0], flat[1], flat[2], thin[0], thin[1], thin[2]);
    }
}

/* layer A on a triangle with no release tail, at 60 BPM quarter notes (a step is 1 s), with these parameters and a
 * poly sequence of 64 rests for PLAY */
static void stepSetUp(Engine &e, std::initializer_list<std::array<int, 2>> params)
{
    Program p;
    programInit(p);
    p.layer[0][L_O1_SHAPE] = SH_TRI;
    p.layer[0][L_AREL] = 0;
    p.layer[0][L_BPM] = 60;
    p.layer[0][L_DIVIDE] = DV_QUARTER;
    p.seq[0].length = PSEQ_STEPS;
    for (const auto &pv : params)
        p.layer[0][pv[0]] = (int16_t)pv[1];
    e.prepare(48000.0);
    e.setProgram(p);
    e.host(false, 0.0, 120.0, false);
}

/* the notes of the next 1 s steps at 48 kHz, each from the pitch in the step's first half */
static std::string stepNotes(Engine &e, int steps)
{
    std::string notes;
    std::vector<float> L(48000), R(48000);
    for (int s = 0; s < steps; s++) {
        e.render(L.data(), R.data(), 48000);
        int first = 0, last = 0, n = 0;
        for (int i = 4800; i < 21600; i++)
            if (L[i - 1] < 0.0f && L[i] >= 0.0f) {
                first = n++ ? first : i;
                last = i;
            }
        const float hz = n > 1 ? (float)(n - 1) * 48000.0f / (float)(last - first) : 1.0f;
        notes += (s ? " " : "") + std::to_string(std::lround(69.0f + 12.0f * std::log2(hz / 440.0f)));
    }
    return notes;
}

/* the steps layer l's playing 64-step poly sequence takes in the second that starts 0.6 s from now (the tests' rates
 * put no step on either edge) */
static int polyStepsASecond(Engine &e, int l)
{
    run(e, 28800);
    const int from = e.seqStep(l);
    run(e, 48000);
    return (e.seqStep(l) - from + PSEQ_STEPS) % PSEQ_STEPS;
}

static void voiceFacts()
{
    /* '08 arp mode (P08 manual 1.3 p.31): byte 97 holds the octaves too, 5-9 over 2 and 10-14 over 3 */
    {
        uint8_t raw[P08_BYTES] = {};
        Program random, upDown2, assign3;
        raw[97] = 4;
        p08ToProgram(raw, random);
        raw[97] = 7;
        p08ToProgram(raw, upDown2);
        raw[97] = 13;
        p08ToProgram(raw, assign3);
        CHECK(random.layer[0][L_ARP_MODE] == AM_RANDOM && random.layer[0][L_ARP_RANGE] == 0,
              "'08 arp mode 4: mode %d, range %d, not Random over 1 octave", random.layer[0][L_ARP_MODE],
              random.layer[0][L_ARP_RANGE]);
        CHECK(upDown2.layer[0][L_ARP_MODE] == AM_UPDOWN && upDown2.layer[0][L_ARP_RANGE] == 1,
              "'08 arp mode 7: mode %d, range %d, not Up Down over 2 octaves", upDown2.layer[0][L_ARP_MODE],
              upDown2.layer[0][L_ARP_RANGE]);
        CHECK(assign3.layer[0][L_ARP_MODE] == AM_ASSIGN && assign3.layer[0][L_ARP_RANGE] == 2,
              "'08 arp mode 13: mode %d, range %d, not Assign over 3 octaves", assign3.layer[0][L_ARP_MODE],
              assign3.layer[0][L_ARP_RANGE]);
    }
    /* octaves in Assign (P08 manual 1.3 p.31; Tetra manual 1.3 p.27): each key, then its copy an octave up */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_ARP_MODE, AM_ASSIGN}, {L_ARP_RANGE, 1}});
        e.noteOn(48, 1.0f);
        e.noteOn(52, 1.0f);
        e.noteOn(55, 1.0f);
        const std::string walk = stepNotes(e, 6);
        CHECK(walk == "48 60 52 64 55 67", "Assign over 2 octaves plays %s, not 48 60 52 64 55 67", walk.c_str());
    }
    /* HOLD with the arp (Rev2 UG 1.2.4 p.40, p.59): released keys keep arpeggiating and a new key joins */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_ARP_MODE, AM_UP}});
        e.hold(true);
        e.noteOn(48, 1.0f);
        e.noteOn(52, 1.0f);
        e.noteOff(48);
        e.noteOff(52);
        const std::string held = stepNotes(e, 3);
        run(e, 30000);
        e.noteOn(55, 1.0f);
        run(e, 18000);
        const std::string joined = stepNotes(e, 3);
        CHECK(held == "48 52 48" && joined == "55 48 52" && e.voicesSounding() < 3,
              "HOLD with the arp: %s, then %s with 55, %d voices sounding", held.c_str(), joined.c_str(),
              e.voicesSounding());
    }
    /* the arp in Key Step (OS log 1.1.5.9.7): each arp note steps the gated sequence */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_SEQ_TYPE, ST_GATED}, {L_SEQ_MODE, GS_KEYSTEP}, {L_SEQ_ON, 1}});
        const int before = e.seqStep(0);
        e.noteOn(48, 1.0f);
        run(e, 3 * 48000 - 24000);
        CHECK(e.seqStep(0) == before + 3, "arp in Key Step: 3 notes move the gated sequence from step %d to %d",
              before, e.seqStep(0));
    }
    /* a reset per track (P08 manual 1.3 p.26): track 1 loops over its 3 steps, clock step 17 plays its step 2 */
    {
        Engine e;
        stepSetUp(e, {{L_SEQ_TYPE, ST_GATED}, {L_SEQ_ON, 1}, {L_SEQ_D1, MD_OSC1_FREQ}});
        e.setGatedStep(0, 0, 1, 24);
        e.setGatedStep(0, 0, 2, 48);
        e.setGatedStep(0, 0, 3, GSEQ_RESET);
        e.noteOn(48, 1.0f);
        run(e, 16 * 48000);
        const std::string step17 = stepNotes(e, 1);
        CHECK(step17 == "60", "a reset at track 1's step 4: clock step 17 plays %s, not 60 (step 2)", step17.c_str());
    }
    /* Normal with a second key (Rev2 UG 1.2.4 p.52; P08 manual 1.3 p.29): each new note starts at step 1 */
    {
        Engine e;
        stepSetUp(e, {{L_SEQ_TYPE, ST_GATED}, {L_SEQ_ON, 1}});
        e.noteOn(48, 1.0f);
        run(e, 4 * 48000 + 24000);
        const int held = e.seqStep(0);
        e.noteOn(52, 1.0f);
        CHECK(held == 4 && e.seqStep(0) == 0, "Normal: a second key at step %d moves the sequence to step %d, not 1",
              held + 1, e.seqStep(0) + 1);
    }
    /* a key latched twice (P08 manual 1.3 p.31): it plays once, at the latest hit's velocity */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_ARP_MODE, AM_UP}, {L_AENV_AMT, 0}, {L_AVEL, 127}});
        e.hold(true);
        chord(e, true);
        chord(e, false);
        run(e, 24000);
        e.noteOn(55, 0.4f);
        e.noteOff(55);
        run(e, 24000);
        const std::string walk = stepNotes(e, 4);
        const float soft = run(e, 24000).rms;
        run(e, 24000 + 2 * 48000);
        const float loud = run(e, 24000).rms;
        CHECK(walk == "55 60 64 48" && std::fabs(soft / loud - 0.5f) < 0.05f,
              "a key latched twice: the walk %s, 55 at %.2f x 48's level, not 0.5", walk.c_str(), soft / loud);
    }
    /* byte 137 (Rev2 UG 1.2.4 p.50; the factory's gated layers hold 0 there): a gated sequence runs while a key is
     * held */
    {
        std::vector<uint8_t> raw(2046, 0);
        raw[130] = 120;
        raw[131] = DV_16;
        Program p;
        rev2ToProgram(raw.data(), p);
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.host(false, 0.0, 120.0, false);
        e.noteOn(48, 1.0f);
        run(e, 26000);
        CHECK(e.seqStep(0) == 4, "byte 139 = 0 and byte 137 = 0: the gated sequence is at step %d after 0.54 s, not 5",
              e.seqStep(0) + 1);
    }
    /* the velocity byte (Rev2 UG 1.2.4 p.48, p.94): 128 + velocity a note, 128 no new note; a tie (the factory
     * bank's) is slot 1's note + 128 at velocity 128 */
    {
        std::vector<uint8_t> raw(2046, 0);
        raw[256] = 60 + 128; raw[320] = 128;
        raw[257] = 60; raw[321] = 128;
        raw[258] = 60; raw[322] = 128 + 1;
        Program p;
        rev2ToProgram(raw.data(), p);
        const SeqData &s = p.seq[0];
        CHECK(s.note[0][0] == PN_TIE && s.note[1][0] == PN_REST && s.note[2][0] == 60 + 2 && s.vel[2][0] == 1,
              "poly steps: note 188 at velocity 128 loads %d (a tie is %d), note 60 at 128 loads %d (a rest is %d), "
              "velocity 129 loads note %d at %d, not 60 at 1",
              s.note[0][0], PN_TIE, s.note[1][0], PN_REST, s.note[2][0] - 2, s.vel[2][0]);
    }
    /* lost velocities (the factory bank's 2046-byte programs): layer B's slot 6 has none for steps 63 and 64 */
    {
        std::vector<uint8_t> raw(2048, 0);
        raw[1024 + 256 + 128 * 5 + 62] = raw[1024 + 256 + 128 * 5 + 63] = 60;
        raw[2046] = raw[2047] = 255;
        Program p;
        rev2ToProgram(raw.data(), p);
        CHECK(p.seq[1].note[62][5] == PN_REST && p.seq[1].note[63][5] == PN_REST,
              "layer B slot 6, steps 63 and 64: the bytes past the 2046 load notes %d and %d", p.seq[1].note[62][5] - 2,
              p.seq[1].note[63][5] - 2);
    }
    /* chord storage (the factory bank: 'Chord Stab Maj7' holds 0, 4, 7, 11): bytes 126-129, 127 an empty slot */
    {
        std::vector<uint8_t> raw(2046, 0);
        raw[124] = 16;
        raw[127] = 4; raw[128] = 7; raw[129] = 11;
        raw[1024 + 127] = 12; raw[1024 + 128] = raw[1024 + 129] = 127;
        Program p;
        rev2ToProgram(raw.data(), p);
        const int8_t *a = p.chord[0], *b = p.chord[1];
        CHECK(p.layer[0][L_UNI_MODE] == UNI_CHORD && a[0] == 0 && a[1] == 4 && a[2] == 7 && a[3] == 11 && a[4] == -1,
              "chord bytes 0, 4, 7, 11 load %d %d %d %d %d", a[0], a[1], a[2], a[3], a[4]);
        CHECK(b[0] == 0 && b[1] == 12 && b[2] == -1 && b[3] == -1, "chord bytes 0, 12, 127, 127 load %d %d %d %d", b[0],
              b[1], b[2], b[3]);
    }
    /* arp modes (Rev2 UG 1.2.4 p.43), from the second step: the first plays the first key at once */
    {
        auto walk = [](int mode, int first, int second, int third) {
            Engine e;
            stepSetUp(e, {{L_ARP_ON, 1}, {L_ARP_MODE, mode}});
            e.noteOn(first, 1.0f);
            e.noteOn(second, 1.0f);
            e.noteOn(third, 1.0f);
            run(e, 48000);
            return stepNotes(e, 4);
        };
        const std::string up = walk(AM_UP, 48, 52, 55), down = walk(AM_DOWN, 48, 52, 55),
                          assign = walk(AM_ASSIGN, 52, 55, 48);
        CHECK(up == "52 55 48 52" && down == "55 52 48 55" && assign == "55 48 52 55",
              "arp modes: Up %s, Down %s, Assign with 52, 55, 48 pressed %s", up.c_str(), down.c_str(), assign.c_str());
    }
    /* arp range (Rev2 UG 1.2.4 p.44): range 2 adds the keys one and two octaves up */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_ARP_MODE, AM_UP}, {L_ARP_RANGE, 2}});
        e.noteOn(48, 1.0f);
        const std::string walk = stepNotes(e, 4);
        CHECK(walk == "48 60 72 48", "arp range 2 with key 48 plays %s, not 48 60 72 48", walk.c_str());
    }
    /* octaves in Up (P08 manual 1.3 p.31): the octave copies join the keys in pitch order */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_ARP_MODE, AM_UP}, {L_ARP_RANGE, 1}});
        e.noteOn(48, 1.0f);
        e.noteOn(52, 1.0f);
        e.noteOn(55, 1.0f);
        const std::string walk = stepNotes(e, 6);
        CHECK(walk == "48 52 55 60 64 67", "Up over 2 octaves plays %s, not 48 52 55 60 64 67", walk.c_str());
    }
    /* arp repeats (Rev2 UG 1.2.4 p.44): repeats 1 plays each note twice */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_ARP_MODE, AM_UP}, {L_ARP_REPEAT, 1}});
        e.noteOn(48, 1.0f);
        e.noteOn(52, 1.0f);
        const std::string walk = stepNotes(e, 5);
        CHECK(walk == "48 48 52 52 48", "arp repeats 1 plays %s, not 48 48 52 52 48", walk.c_str());
    }
    /* keys held (Rev2 UG 1.2.4 p.40): a key added joins the walk, and with every key up no note starts */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_ARP_MODE, AM_UP}});
        e.noteOn(48, 1.0f);
        run(e, 24000);
        e.noteOn(52, 1.0f);
        run(e, 24000);
        const std::string walk = stepNotes(e, 3);
        e.noteOff(48);
        e.noteOff(52);
        run(e, 2 * 48000);
        CHECK(walk == "52 48 52" && e.voicesSounding() == 0, "keys held: %s with 52 added, %d voices after the keys",
              walk.c_str(), e.voicesSounding());
    }
    /* relatch (Rev2 UG 1.2.4 p.40, p.44): with HOLD, a key after the latched keys are up starts a new walk */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_ARP_MODE, AM_UP}, {L_ARP_RELATCH, 1}});
        e.hold(true);
        e.noteOn(48, 1.0f);
        e.noteOn(52, 1.0f);
        e.noteOff(48);
        e.noteOff(52);
        run(e, 24000);
        e.noteOn(60, 1.0f);
        e.noteOff(60);
        run(e, 24000);
        const std::string walk = stepNotes(e, 3);
        CHECK(walk == "60 60 60", "relatch: 48 and 52 latched, then 60 plays %s, not 60 60 60", walk.c_str());
    }
    /* HOLD without the arp (Rev2 UG 1.2.4 p.59): a released key sounds on until HOLD goes off */
    {
        Engine e;
        stepSetUp(e, {});
        e.hold(true);
        e.noteOn(60, 1.0f);
        e.noteOff(60);
        run(e, 4800);
        const float held = run(e, 4800).rms;
        e.hold(false);
        run(e, 4800);
        const float after = run(e, 4800).rms;
        CHECK(held > 0.01f && after < 0.0001f, "HOLD: rms %.4f while held, %.5f after HOLD goes off", held, after);
    }
    /* arp phase (forum topic 1752): the first note starts at the key, in the next 16-sample chunk */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}});
        run(e, 1000);
        e.noteOn(60, 1.0f);
        CHECK(run(e, 16).peak > 0.0f, "arp phase: silence in the 16 samples after the key");
    }
    /* Start 30 ms before a sixteenth or one sample past the midpoint, inside a partial DSP chunk. */
    for (int lead : {1440, 2999}) {
        Engine e;
        stepSetUp(e, {{L_DIVIDE, DV_16}, {L_SEQ_TYPE, ST_GATED}, {L_SEQ_MODE, GS_NORMAL}, {L_SEQ_ON, 1}});
        run(e, 3);
        e.host(true, 0.25 - (lead + 6) / 24000.0, 120.0, true);
        run(e, 6);
        e.noteOn(60, 1.0f);
        run(e, 3840);
        CHECK(e.seqStep(0) == 0, "gated sequence retriggered at the nearby host edge, step %d", e.seqStep(0));
        run(e, 5760);
        CHECK(e.seqStep(0) == 1, "gated sequence lost the following host sixteenth, step %d", e.seqStep(0));
    }
    /* Swing delays the odd step. No Reset still gates envelopes, No Gate only updates modulation. */
    for (int mode : {GS_NORESET, GS_NOGATE}) {
        Engine e;
        stepSetUp(e, {{L_DIVIDE, DV_16SWING}, {L_SEQ_TYPE, ST_GATED}, {L_SEQ_MODE, mode}, {L_SEQ_ON, 1}});
        e.host(true, 0.30, 120.0, true);
        run(e, 16);
        e.noteOn(60, 1.0f);
        const int first = e.seqStep(0);
        run(e, 1440);
        const int afterSwing = first + (mode == GS_NOGATE ? 1 : 0);
        CHECK(e.seqStep(0) == afterSwing, "unexpected swung step in mode %d at the nearby edge", mode);
        run(e, 3840);
        CHECK(e.seqStep(0) == afterSwing + 1, "lost the next swung step in mode %d", mode);
    }
    /* the arp and the gated sequencer (Rev2 UG 1.2.4 p.40, p.45): with the arp on, a Normal sequence does not run */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}, {L_SEQ_TYPE, ST_GATED}, {L_SEQ_ON, 1}});
        e.noteOn(48, 1.0f);
        run(e, 2 * 48000);
        CHECK(e.seqStep(0) == -1, "the arp and a Normal gated sequence: the sequence is at step %d", e.seqStep(0) + 1);
    }
    /* '08 arp parameters (P08 manual 1.3 pp.47-49): the '08 stores no repeats and no relatch */
    {
        const std::vector<uint8_t> raw(P08_BYTES, 1);
        Program p;
        p08ToProgram(raw.data(), p);
        CHECK(p.layer[0][L_ARP_REPEAT] == 0 && p.layer[0][L_ARP_RELATCH] == 0,
              "'08 bytes all 1: arp repeats %d, relatch %d, not 0", p.layer[0][L_ARP_REPEAT],
              p.layer[0][L_ARP_RELATCH]);
    }
    /* the '08's sustain pedal in its Arp settings (P08 manual 1.3 p.9): it latches the arp, or sustains without it */
    {
        Engine arp;
        stepSetUp(arp, {{L_ARP_ON, 1}, {L_ARP_MODE, AM_UP}});
        arp.sustain(true);
        arp.noteOn(48, 1.0f);
        arp.noteOn(52, 1.0f);
        arp.noteOff(48);
        arp.noteOff(52);
        const std::string walk = stepNotes(arp, 3);
        CHECK(walk == "48 52 48", "sustain with the arp: the released keys play %s, not 48 52 48", walk.c_str());
        Engine plain;
        stepSetUp(plain, {});
        plain.sustain(true);
        plain.noteOn(60, 1.0f);
        plain.noteOff(60);
        run(plain, 4800);
        const float held = run(plain, 4800).rms;
        plain.sustain(false);
        run(plain, 4800);
        const float after = run(plain, 4800).rms;
        CHECK(held > 0.01f && after < 0.0001f, "sustain: rms %.4f while down, %.5f after", held, after);
    }
    /* BPM (Rev2 UG 1.2.4 p.53): 30-250 */
    {
        Engine e;
        e.setParam(0, L_BPM, 300);
        const int high = e.program().layer[0][L_BPM];
        e.setParam(0, L_BPM, 10);
        CHECK(high == 250 && e.program().layer[0][L_BPM] == 30,
              "BPM 300 stores %d and BPM 10 stores %d, not 250 and 30", high, e.program().layer[0][L_BPM]);
    }
    /* tempo per layer (Rev2 UG 1.2.4 p.48; OS log 1.1.5): with HOST SYNC off, a stack's layers keep their own BPM */
    {
        Program p;
        programInit(p);
        p.prog[G_LAYER_MODE] = LM_STACK;
        p.layer[0][L_BPM] = 60;
        p.seq[0].length = p.seq[1].length = PSEQ_STEPS;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.host(false, 0.0, 120.0, false);
        e.seqPlay(0, true);
        e.seqPlay(1, true);
        const int a = polyStepsASecond(e, 0), b = polyStepsASecond(e, 1);
        CHECK(a == 4 && b == 8, "16ths at 60 BPM on layer A and 120 BPM on B: %d and %d steps a second, not 4 and 8", a,
              b);
    }
    /* clock divide (Rev2 UG 1.2.4 p.44, p.53): the steps a second at 120 BPM, Half to 64 Trip */
    {
        std::string rates;
        for (int d = 0; d < NDIVIDE; d++) {
            Engine e;
            stepSetUp(e, {{L_BPM, 120}, {L_DIVIDE, d}});
            e.seqPlay(0, true);
            rates += (d ? " " : "") + std::to_string(polyStepsASecond(e, 0));
        }
        CHECK(rates == "1 2 4 4 4 6 8 8 8 12 16 24 48", "clock divides at 120 BPM: %s steps a second", rates.c_str());
    }
    /* the divide with external clock (Rev2 UG 1.2.4 p.53): HOST SYNC follows the host's tempo, not the layer's */
    {
        Engine e;
        stepSetUp(e, {{L_DIVIDE, DV_16}});
        e.host(true, 0.0, 120.0, true);
        e.seqPlay(0, true);
        const int rate = polyStepsASecond(e, 0);
        CHECK(rate == 8, "16ths with the host playing at 120 BPM (the layer at 60): %d steps a second, not 8", rate);
    }
    /* defaults (the Rev2 factory bank's Basic Program layers) */
    {
        Program p;
        programInit(p);
        const int16_t *A = p.layer[0];
        CHECK(A[L_BPM] == 120 && A[L_DIVIDE] == DV_16 && A[L_ARP_ON] == 0 && A[L_ARP_MODE] == AM_UPDOWN
                  && A[L_ARP_RANGE] == 0 && A[L_ARP_REPEAT] == 0 && A[L_ARP_RELATCH] == 0,
              "the basic program's clock and arp: BPM %d, divide %d, arp %d, mode %d, range %d, repeats %d, relatch %d",
              A[L_BPM], A[L_DIVIDE], A[L_ARP_ON], A[L_ARP_MODE], A[L_ARP_RANGE], A[L_ARP_REPEAT], A[L_ARP_RELATCH]);
        CHECK(A[L_SEQ_TYPE] == ST_POLY && A[L_SEQ_MODE] == GS_NORMAL && A[L_SEQ_D1] == MD_OFF && A[L_SEQ_D2] == MD_OFF
                  && A[L_SEQ_D3] == MD_OFF && A[L_SEQ_D4] == MD_OFF,
              "the basic program's sequencer: type %d, mode %d, destinations %d %d %d %d", A[L_SEQ_TYPE], A[L_SEQ_MODE],
              A[L_SEQ_D1], A[L_SEQ_D2], A[L_SEQ_D3], A[L_SEQ_D4]);
        CHECK(A[L_UNISON] == 0 && A[L_UNI_MODE] == 0 && A[L_UNI_DETUNE] == 0 && A[L_KEY_MODE] == KM_LOW
                  && p.chord[0][0] == -1,
              "the basic program's unison: %d, mode %d, detune %d, key mode %d, chord %d", A[L_UNISON], A[L_UNI_MODE],
              A[L_UNI_DETUNE], A[L_KEY_MODE], p.chord[0][0]);
    }
    /* a rest on track 1 only (P08 manual 1.3 pp.26-27): 127 on another track is 0 */
    {
        Engine e;
        e.setGatedStep(0, 0, 0, GSEQ_REST);
        e.setGatedStep(0, 1, 0, GSEQ_REST);
        CHECK(e.seqData(0).gated[0][0] == GSEQ_REST && e.seqData(0).gated[1][0] == 0,
              "127 on tracks 1 and 2 stores %d and %d, not a rest and 0", e.seqData(0).gated[0][0],
              e.seqData(0).gated[1][0]);
    }
    /* destinations (Rev2 UG 1.2.4 p.94): tracks 1 and 3 take the modulation destinations, 2 and 4 add Slew */
    CHECK(LAYER[L_SEQ_D1].hi == MD_FX_P2 && LAYER[L_SEQ_D3].hi == MD_FX_P2 && LAYER[L_SEQ_D2].hi == MD_SLEW
              && LAYER[L_SEQ_D4].hi == MD_SLEW,
          "gated destinations top out at %d, %d, %d and %d, not 52, 53, 52 and 53", LAYER[L_SEQ_D1].hi,
          LAYER[L_SEQ_D2].hi, LAYER[L_SEQ_D3].hi, LAYER[L_SEQ_D4].hi);
    /* slew (Rev2 UG 1.2.4 pp.51-52): track 2 at 20 brings track 1's pitch to its step sooner than at 100 */
    {
        auto twoSteps = [](int slew) {
            Engine e;
            stepSetUp(e, {{L_SEQ_TYPE, ST_GATED}, {L_SEQ_ON, 1}, {L_SEQ_D1, MD_OSC1_FREQ}, {L_SEQ_D2, MD_SLEW}});
            e.setGatedStep(0, 0, 1, 48);
            e.setGatedStep(0, 1, 0, slew);
            e.setGatedStep(0, 1, 1, slew);
            e.noteOn(48, 1.0f);
            return stepNotes(e, 2);
        };
        const std::string fast = twoSteps(20), slow = twoSteps(100);
        const int slowNote = std::stoi(slow.substr(slow.find(' ') + 1));
        CHECK(fast == "48 72" && slowNote < 70, "a +24 semitone step: slewed at 20 plays %s, at 100 %s", fast.c_str(),
              slow.c_str());
    }
    /* Normal and No Reset (Rev2 UG 1.2.4 p.52): a key played again starts at step 1, or goes on to the next step */
    {
        auto again = [](int mode) {
            Engine e;
            stepSetUp(e, {{L_SEQ_TYPE, ST_GATED}, {L_SEQ_ON, 1}, {L_SEQ_MODE, mode}});
            e.noteOn(48, 1.0f);
            run(e, 4 * 48000 + 24000);
            const int before = e.seqStep(0);
            e.noteOff(48);
            e.noteOn(48, 1.0f);
            return std::array<int, 2>{before, e.seqStep(0)};
        };
        const std::array<int, 2> normal = again(GS_NORMAL), noReset = again(GS_NORESET);
        CHECK(normal[1] == 0 && noReset[1] == noReset[0] + 1,
              "a key again at step %d: Normal plays step %d (not 1); at step %d, No Reset plays step %d", normal[0] + 1,
              normal[1] + 1, noReset[0] + 1, noReset[1] + 1);
    }
    /* No Gate (Rev2 UG 1.2.4 p.53): the steps do not gate the envelopes */
    {
        Engine e;
        stepSetUp(e, {{L_SEQ_TYPE, ST_GATED}, {L_SEQ_ON, 1}, {L_SEQ_MODE, GS_NOGATE}});
        e.noteOn(48, 1.0f);
        run(e, 48000 + 36000);
        CHECK(e.voiceLevel(0) > 0.9f, "No Gate: the amp envelope at %.2f in a step's second half", e.voiceLevel(0));
    }
    /* Key Step (Rev2 UG 1.2.4 p.53): each new key steps the sequence, the clock does not */
    {
        Engine e;
        stepSetUp(e, {{L_SEQ_TYPE, ST_GATED}, {L_SEQ_ON, 1}, {L_SEQ_MODE, GS_KEYSTEP}});
        e.noteOn(48, 1.0f);
        const int first = e.seqStep(0);
        run(e, 2 * 48000);
        const int held = e.seqStep(0);
        e.noteOn(52, 1.0f);
        CHECK(held == first && e.seqStep(0) == first + 1,
              "Key Step: step %d at the first key, %d after 2 s held, %d at the second key", first + 1, held + 1,
              e.seqStep(0) + 1);
    }
    /* the step gate (Rev2 UG 1.2.4 p.50; P08 manual 1.3 p.25): Normal gates the envelopes for each step's first half */
    {
        Engine e;
        stepSetUp(e, {{L_SEQ_TYPE, ST_GATED}, {L_SEQ_ON, 1}, {L_BPM, 120}, {L_DIVIDE, DV_16}});
        e.noteOn(48, 1.0f);
        run(e, 4500);
        const float late = e.voiceLevel(0);
        run(e, 3000);
        CHECK(late < 0.05f && e.voiceLevel(0) > 0.9f,
              "the step gate: amp envelope %.2f late in a 6000-sample step, %.2f early in the next", late,
              e.voiceLevel(0));
    }
    /* when it runs (Rev2 UG 1.2.4 p.50): only while a key is held */
    {
        Engine e;
        stepSetUp(e, {{L_SEQ_TYPE, ST_GATED}, {L_SEQ_ON, 1}});
        e.noteOn(48, 1.0f);
        run(e, 72000);
        const int held = e.seqStep(0);
        e.noteOff(48);
        CHECK(held == 1 && e.seqStep(0) == -1, "the gated sequence at step %d after 1.5 s, at %d with the key up",
              held + 1, e.seqStep(0) + 1);
    }
    /* '08 gated on (P08 manual 1.3 p.49): byte 101 = 1 runs the gated sequence while a key is held */
    {
        uint8_t raw[P08_BYTES] = {};
        raw[91] = 120;
        raw[92] = DV_16;
        raw[101] = 1;
        Program p;
        p08ToProgram(raw, p);
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.host(false, 0.0, 120.0, false);
        e.noteOn(48, 1.0f);
        run(e, 26000);
        CHECK(e.seqStep(0) == 4, "'08 byte 101 = 1: the gated sequence is at step %d after 0.54 s, not 5",
              e.seqStep(0) + 1);
    }
    /* six notes (Rev2 UG 1.2.4 p.45): a recorded step keeps the first six keys of a chord */
    {
        Engine e;
        stepSetUp(e, {});
        e.seqRecord(0, true);
        for (int n = 48; n < 55; n++)
            e.noteOn(n, 1.0f);
        std::string step;
        for (int k = 0; k < PSEQ_NOTES; k++)
            step += (k ? " " : "") + std::to_string(e.seqData(0).note[0][k] - 2);
        CHECK(step == "48 49 50 51 52 53", "keys 48 to 54 record %s, not 48 to 53", step.c_str());
    }
    /* 64 steps (Rev2 UG 1.2.4 p.45): step 64 plays, then step 1 */
    {
        Engine e;
        stepSetUp(e, {{L_BPM, 240}, {L_DIVIDE, DV_64TRIP}});
        e.seqPlay(0, true);
        run(e, 31750);                          /* (500 samples a step: halfway through step 64) */
        const int last = e.seqStep(0);
        run(e, 500);
        CHECK(last == 63 && e.seqStep(0) == 0, "a 64-step sequence plays step %d, then step %d, not 64, then 1",
              last + 1, e.seqStep(0) + 1);
    }
    /* a tie (Rev2 UG 1.2.4 p.47): a recorded tie holds the chord before it into the next step */
    {
        Engine e;
        stepSetUp(e, {});
        e.seqRecord(0, true);
        chord(e, true);
        chord(e, false);
        e.seqTie(0);
        e.seqRest(0);
        e.seqRecord(0, false);
        e.seqPlay(0, true);
        run(e, 60000);
        const int tied = e.voicesSounding();
        run(e, 48000);
        CHECK(tied == 4 && e.voicesSounding() == 0,
              "a 4-note chord, a tie, a rest: %d voices in the tie, %d in the rest", tied, e.voicesSounding());
    }
    /* recording a tie and a step back (Rev2 UG 1.2.4 p.47): TIE stores a tie in slot 1, BACK goes back a step */
    {
        Engine e;
        stepSetUp(e, {});
        e.seqRecord(0, true);
        e.noteOn(48, 1.0f);
        e.noteOff(48);
        e.seqTie(0);
        const int afterTie = e.seqRecStep(0);
        e.seqBack(0);
        CHECK(e.seqData(0).note[1][0] == PN_TIE && afterTie == 2 && e.seqRecStep(0) == 1,
              "TIE at step 2 stores %d (a tie is %d) and goes to step %d; BACK goes to step %d, not 3, then 2",
              e.seqData(0).note[1][0], PN_TIE, afterTie + 1, e.seqRecStep(0) + 1);
    }
    /* RECORD while the sequence plays (Rev2 UG 1.2.4 p.48: held with a key, it transposes): the sequence stays */
    {
        Engine e;
        stepSetUp(e, {});
        e.seqRecord(0, true);
        e.noteOn(48, 1.0f);
        e.noteOff(48);
        e.seqRecord(0, false);
        e.seqPlay(0, true);
        e.seqRecord(0, true);
        e.noteOn(50, 1.0f);
        e.noteOff(50);
        CHECK(e.seqData(0).note[0][0] - 2 == 48 && e.seqData(0).length == PSEQ_STEPS,
              "RECORD and key 50 while the sequence plays: step 1 holds %d and the length is %d, not 48 and 64",
              e.seqData(0).note[0][0] - 2, e.seqData(0).length);
    }
    /* RECORD held and a key while PLAY runs (Rev2 UG 1.2.4 p.48): from the next step, the sequence moves by the key's
     * interval from middle C */
    {
        Engine e;
        stepSetUp(e, {});
        Program p = e.program();
        p.seq[0].note[0][0] = 48 + 2;
        p.seq[0].length = 1;
        e.setProgram(p);
        e.seqPlay(0, true);
        e.seqTranspose(50);
        const std::string notes = stepNotes(e, 2);
        CHECK(notes == "48 38", "key 50 transposes a sequence of 48: the steps play %s, not 48 38", notes.c_str());
    }
    /* a transpose lasts while PLAY runs (estimate): a program change keeps it, and PLAY off ends it */
    {
        Engine e;
        stepSetUp(e, {});
        Program p = e.program();
        p.seq[0].note[0][0] = 48 + 2;
        p.seq[0].length = 1;
        e.setProgram(p);
        e.seqPlay(0, true);
        e.seqTranspose(64);
        e.setProgram(p);
        const std::string kept = stepNotes(e, 2);
        e.seqPlay(0, false);
        e.seqPlay(0, true);
        const std::string after = stepNotes(e, 1);
        CHECK(kept == "48 52" && after == "48",
              "a transpose by key 64: %s after a program change, %s after PLAY off and on, not 48 52 and 48",
              kept.c_str(), after.c_str());
    }
    /* in a STACK (estimate): a layer that a program change starts takes the transpose, and a key moves both layers */
    {
        Engine e;
        stepSetUp(e, {});
        Program p = e.program();
        p.seq[0].note[0][0] = 48 + 2;
        p.seq[0].length = 1;
        e.setProgram(p);
        e.seqPlay(0, true);
        e.seqTranspose(62);
        Program stack = p;
        stack.prog[G_LAYER_MODE] = LM_STACK;
        stack.layer[0][L_PGM_VOL] = 0;          /* (layer B alone is heard) */
        stack.layer[1][L_O1_SHAPE] = SH_TRI;
        stack.layer[1][L_AREL] = 0;
        stack.layer[1][L_BPM] = 60;
        stack.layer[1][L_DIVIDE] = DV_QUARTER;
        stack.seq[1] = p.seq[0];
        e.setProgram(stack);
        run(e, 48000);
        const std::string taken = stepNotes(e, 1);
        run(e, 24000);
        e.seqTranspose(64);
        run(e, 24000);
        const std::string moved = stepNotes(e, 1);
        CHECK(taken == "50" && moved == "52",
              "a STACK after key 62 moved SINGLE: layer B plays %s, and after key 64 %s, not 50 and 52", taken.c_str(),
              moved.c_str());
    }
    /* a note the transpose takes past 127 does not play (estimate) */
    {
        Engine e;
        stepSetUp(e, {});
        Program p = e.program();
        p.seq[0].note[0][0] = 100 + 2;
        p.seq[0].length = 1;
        e.setProgram(p);
        e.seqPlay(0, true);
        e.seqTranspose(100);
        run(e, 60000);                          /* (the next step) */
        CHECK(e.voicesSounding() == 0, "note 100 transposed by 40 sounds %d voices a step later, not 0",
              e.voicesSounding());
    }
    /* program recall (Rev2 UG 1.2.4 p.46): a program does not start its poly sequence; PLAY does */
    {
        Engine e;
        stepSetUp(e, {{L_SEQ_ON, 1}});
        run(e, 4800);
        CHECK(e.seqStep(0) == -1, "a program stored with Seq Play on starts its poly sequence (step %d)",
              e.seqStep(0) + 1);
    }
    /* a program change while PLAY runs (Rev2 UG 1.2.4 p.46): PLAY goes on at its step, with the new sequence */
    {
        Engine e;
        stepSetUp(e, {});
        Program next = e.program();
        next.seq[0].note[2][0] = 62 + 2;
        e.seqPlay(0, true);
        run(e, 72000);                          /* (step 2) */
        e.setProgram(next);
        const int at = e.seqStep(0);
        run(e, 24000);
        const std::string notes = stepNotes(e, 1);
        CHECK(at == 1 && notes == "62" && e.program().layer[0][L_SEQ_ON] == 1,
              "a program change in step 2: PLAY is at step %d, step 3 plays %s and Seq On is %d, not 2, 62 and 1",
              at + 1, notes.c_str(), e.program().layer[0][L_SEQ_ON]);
    }
    /* a STACK program while PLAY runs (Rev2 UG 1.2.4 p.46): both layers play, layer B at A's step */
    {
        Engine e;
        stepSetUp(e, {});
        Program stack = e.program();
        stack.prog[G_LAYER_MODE] = LM_STACK;
        stack.layer[1][L_BPM] = 60;
        stack.layer[1][L_DIVIDE] = DV_QUARTER;
        stack.seq[1].length = PSEQ_STEPS;
        e.seqPlay(0, true);
        run(e, 72000);
        e.setProgram(stack);
        run(e, 48000);
        CHECK(e.seqStep(0) == 2 && e.seqStep(1) == 2 && e.program().layer[1][L_SEQ_ON] == 1,
              "a STACK program in step 2: a second later A plays step %d and B step %d, B's Seq On is %d, not 3, 3, 1",
              e.seqStep(0) + 1, e.seqStep(1) + 1, e.program().layer[1][L_SEQ_ON]);
    }
    /* PLAY stops in a layer the new program plays no poly sequence on: B in SINGLE, and a gated A, which keeps its
     * stored Seq On */
    {
        Engine e;
        stepSetUp(e, {});
        Program stack = e.program();
        stack.prog[G_LAYER_MODE] = LM_STACK;
        stack.layer[1][L_AREL] = 0;
        stack.layer[1][L_BPM] = 60;
        stack.layer[1][L_DIVIDE] = DV_QUARTER;
        stack.seq[0].length = stack.seq[1].length = 1;
        stack.seq[0].note[0][0] = stack.seq[1].note[0][0] = 62 + 2;
        Program single = stack;
        single.prog[G_LAYER_MODE] = LM_SINGLE;
        single.layer[0][L_SEQ_TYPE] = ST_GATED;
        single.layer[0][L_SEQ_ON] = 1;
        e.setProgram(stack);
        e.seqPlay(0, true);
        e.seqPlay(1, true);
        run(e, 12000);
        const int voices = e.voicesSounding();
        e.setProgram(single);
        run(e, 4800);
        CHECK(voices == 2 && e.voicesSounding() == 0 && e.seqStep(1) == -1 && e.program().layer[0][L_SEQ_ON] == 1,
              "a STACK that plays, then SINGLE with A gated: %d voices, then %d; B at step %d and A's Seq On %d, not "
              "2, 0, 0 (none) and 1",
              voices, e.voicesSounding(), e.seqStep(1) + 1, e.program().layer[0][L_SEQ_ON]);
    }
    /* PLAY off turns the arp off too (Rev2 UG 1.2.4 p.46); a program change that ends PLAY keeps the new program's */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}});
        Program gated = e.program();
        gated.layer[0][L_SEQ_TYPE] = ST_GATED;
        e.seqPlay(0, true);
        e.seqPlay(0, false);
        const int off = e.program().layer[0][L_ARP_ON];
        e.seqPlay(0, true);
        e.setProgram(gated);
        CHECK(off == 0 && e.program().layer[0][L_ARP_ON] == 1,
              "Arp On %d after PLAY off, and %d after a program change to a gated layer with the arp on, not 0 and 1",
              off, e.program().layer[0][L_ARP_ON]);
    }
    /* All Sound Off stops PLAY as PLAY does: Seq On and the arp go off */
    {
        Engine e;
        stepSetUp(e, {{L_ARP_ON, 1}});
        e.seqPlay(0, true);
        e.panic();
        CHECK(e.seqStep(0) == -1 && e.program().layer[0][L_SEQ_ON] == 0 && e.program().layer[0][L_ARP_ON] == 0,
              "after a panic with PLAY on: step %d, Seq On %d and Arp On %d, not 0 (none), 0 and 0", e.seqStep(0) + 1,
              e.program().layer[0][L_SEQ_ON], e.program().layer[0][L_ARP_ON]);
    }
    /* PLAY on a gated layer does not start the poly sequencer (Rev2 UG 1.2.4 pp.45, 50) */
    {
        Engine e;
        stepSetUp(e, {{L_SEQ_TYPE, ST_GATED}});
        e.seqPlay(0, true);
        CHECK(!e.seqPlaying() && e.seqStep(0) == -1 && e.program().layer[0][L_SEQ_ON] == 0,
              "PLAY on gated layer: playing %d, step %d, Seq On %d, not 0, -1, 0", e.seqPlaying(), e.seqStep(0),
              e.program().layer[0][L_SEQ_ON]);
    }
    /* estimate: switching EDIT LAYER in SINGLE stops PLAY on the old layer */
    {
        Engine e;
        stepSetUp(e, {});
        e.seqPlay(0, true);
        e.setProgramParam(G_EDIT_B, 1);
        CHECK(!e.seqPlaying() && e.seqStep(0) == -1 && e.program().layer[0][L_SEQ_ON] == 0,
              "EDIT LAYER B in SINGLE while PLAY runs: playing %d, step %d, A Seq On %d, not 0, -1, 0",
              e.seqPlaying(), e.seqStep(0), e.program().layer[0][L_SEQ_ON]);
    }
    /* SPLIT (Rev2 UG 1.2.4 p.9, p.66): keys below the split point play layer A, the others layer B */
    {
        Program p;
        programInit(p);
        p.prog[G_LAYER_MODE] = LM_SPLIT;
        p.prog[G_SPLIT_POINT] = 60;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        e.noteOn(59, 1.0f);
        const int below = e.voiceLayer(0);
        e.noteOn(60, 1.0f);
        CHECK(below == 0 && e.voiceLayer(12) == 1 && e.voicesSounding() == 2,
              "split at 60: key 59 on voice 1 of layer %d, key 60 on voice 13 of layer %d, %d voices", below,
              e.voiceLayer(12), e.voicesSounding());
    }
    /* voice halves (P08 manual 1.3 p.23): in STACK, layer A plays voices 1-12 and layer B voices 13-24 */
    {
        Program p;
        programInit(p);
        p.prog[G_LAYER_MODE] = LM_STACK;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        for (int n = 48; n < 62; n++)
            e.noteOn(n, 1.0f);
        std::string layers;
        for (int v = 0; v < MAXV; v++)
            layers += std::to_string(e.voiceLayer(v));
        CHECK(layers == "000000000000111111111111", "14 keys in STACK: the voices' layers are %s", layers.c_str());
    }
    /* EDIT LAYER B (Rev2 UG 1.2.4 p.6): with neither STACK nor SPLIT on, layer B plays alone, with all the voices */
    {
        Program p;
        programInit(p);
        p.prog[G_EDIT_B] = 1;
        Engine e;
        e.prepare(48000.0);
        e.setProgram(p);
        for (int n = 36; n < 60; n++)
            e.noteOn(n, 1.0f);
        std::string layers;
        for (int v = 0; v < MAXV; v++)
            layers += std::to_string(e.voiceLayer(v));
        CHECK(layers == std::string(MAXV, '1'), "24 keys with EDIT LAYER B: the voices' layers are %s", layers.c_str());
    }
    /* '08 split point and keyboard mode (P08 manual 1.3 p.49): bytes 118 and 119 */
    {
        uint8_t raw[P08_BYTES] = {};
        raw[118] = 127;
        raw[119] = 2;
        Program p;
        p08ToProgram(raw, p);
        CHECK(p.prog[G_SPLIT_POINT] == 127 && p.prog[G_LAYER_MODE] == LM_SPLIT,
              "'08 bytes 118 = 127 and 119 = 2: split point %d and layer mode %d, not 127 and SPLIT",
              p.prog[G_SPLIT_POINT], p.prog[G_LAYER_MODE]);
    }
    /* voices (Rev2 UG 1.2.4 p.7): 16 voices sound 16 of 17 keys */
    {
        Engine e;
        e.prepare(48000.0);
        e.setVoices(16);
        for (int n = 48; n < 65; n++)
            e.noteOn(n, 1.0f);
        run(e, 4800);
        CHECK(e.voicesSounding() == 16, "16 voices and 17 keys: %d voices sound", e.voicesSounding());
    }
    /* Key Mode (Rev2 UG 1.2.4 p.56, p.66): in UNISON, Low, Hi and Last pick the note; with UNISON off, each key
     * gets a voice */
    {
        auto plays = [](int mode) {
            Engine e;
            stepSetUp(e, {{L_UNISON, 1}, {L_UNI_POLY, 0}, {L_KEY_MODE, mode}});
            e.noteOn(60, 1.0f);
            e.noteOn(64, 1.0f);
            e.noteOn(62, 1.0f);
            return stepNotes(e, 1);
        };
        const std::string low = plays(KM_LOW), high = plays(KM_HIGH), last = plays(KM_LAST);
        CHECK(low == "60" && high == "64" && last == "62",
              "keys 60, 64 and 62 in UNISON: Low plays %s, Hi %s and Last %s, not 60, 64 and 62", low.c_str(),
              high.c_str(), last.c_str());
        Engine e;
        stepSetUp(e, {{L_KEY_MODE, KM_HIGH}});
        e.noteOn(60, 1.0f);
        e.noteOn(64, 1.0f);
        CHECK(e.voicesSounding() == 2, "Key Mode Hi with UNISON off: 2 keys sound %d voices", e.voicesSounding());
    }
    /* retrigger (Rev2 UG 1.2.4 p.56; P08 manual 1.3 p.20): in UNISON, a key that takes over starts the envelopes
     * again in LowR, not in Low */
    {
        auto level = [](int mode) {
            Engine e;
            stepSetUp(e, {{L_UNISON, 1}, {L_UNI_POLY, 0}, {L_KEY_MODE, mode}, {L_ADEC, 31}, {L_ASUS, 0}});
            e.noteOn(64, 1.0f);
            run(e, 48000);
            e.noteOn(60, 1.0f);
            run(e, 480);
            return e.voiceLevel(0);
        };
        const float low = level(KM_LOW), lowR = level(KM_LOW_R);
        CHECK(lowR > 0.5f && low < 0.05f, "a lower key after the decay: amp level %.2f in LowR and %.2f in Low", lowR,
              low);
    }
    /* '08 Key Mode (P08 manual 1.3 p.20): byte 96 */
    {
        std::string modes;
        for (int b = 0; b < 6; b++) {
            uint8_t raw[P08_BYTES] = {};
            raw[96] = (uint8_t)b;
            Program p;
            p08ToProgram(raw, p);
            modes += std::string(b ? ", " : "") + LAYER[L_KEY_MODE].choice[p.layer[0][L_KEY_MODE]];
        }
        CHECK(modes == "Low, Low Retrig, High, High Retrig, Last, Last Retrig", "'08 byte 96 = 0-5 loads %s",
              modes.c_str());
    }
    /* MONO UNISON: two keys at Unison Mode 3 sound 4 voices; POLY UNISON (default) sounds 8 voices */
    {
        Engine e;
        stepSetUp(e, {{L_UNISON, 1}, {L_UNI_POLY, 0}, {L_UNI_MODE, 3}});
        e.noteOn(60, 1.0f);
        e.noteOn(64, 1.0f);
        CHECK(e.voicesSounding() == 4, "MONO UNISON at Unison Mode 3 with 2 keys: %d voices, not 4", e.voicesSounding());

        Engine p;
        stepSetUp(p, {{L_UNISON, 1}, {L_UNI_MODE, 1}});
        for (int n = 0; n < 25; n++)
            p.noteOn(36 + n, 0.8f);
        CHECK(p.voicesSounding() == 48, "POLY UNISON 24x2 with 25 keys: %d voices, not 48", p.voicesSounding());
        for (int n = 0; n < 25; n++)
            p.noteOff(36 + n);
        run(p, 48000 * 3);
        CHECK(p.voicesSounding() == 0, "POLY UNISON 24x2 after release: %d voices hang", p.voicesSounding());
    }
    /* Unison Width: 0% is mono, 100% is stereo */
    {
        auto stereoDiff = [](int width) {
            Engine e;
            stepSetUp(e, {{L_UNISON, 1}, {L_UNI_MODE, 3}, {L_UNI_DETUNE, 8}, {L_UNI_WIDTH, width}});
            e.noteOn(60, 1.0f);
            float L[2048] = {}, R[2048] = {};
            e.render(L, R, 2048);
            float d = 0.0f;
            for (int i = 0; i < 2048; i++)
                d = std::max(d, std::fabs(L[i] - R[i]));
            return d;
        };
        CHECK(stereoDiff(0) < 1e-6f, "UNISON width 0%% is not mono");
        CHECK(stereoDiff(100) > 0.05f, "UNISON width 100%% is not stereo");
    }
    /* Unison Detune (Rev2 UG 1.2.4 p.65): 0-16 */
    {
        Engine e;
        e.setParam(0, L_UNI_DETUNE, 20);
        CHECK(e.program().layer[0][L_UNI_DETUNE] == 16, "Unison Detune 20 stores %d, not 16",
              e.program().layer[0][L_UNI_DETUNE]);
    }
    /* '08 Unison Mode (P08 manual 1.3 p.20): byte 95 = 0 is one voice; 2, 3 and 4 detune more and more */
    {
        auto load = [](int b) {
            uint8_t raw[P08_BYTES] = {};
            raw[95] = (uint8_t)b;
            raw[99] = 1;                           /* (UNISON on) */
            Program p;
            p08ToProgram(raw, p);
            return p;
        };
        Engine e;
        e.prepare(48000.0);
        e.setProgram(load(0));
        e.noteOn(60, 1.0f);
        const int d2 = load(2).layer[0][L_UNI_DETUNE], d3 = load(3).layer[0][L_UNI_DETUNE],
                  d4 = load(4).layer[0][L_UNI_DETUNE];
        CHECK(e.voicesSounding() == 1 && d2 < d3 && d3 < d4,
              "'08 unison: byte 95 = 0 sounds %d voices; 2, 3 and 4 give detunes %d, %d and %d",
              e.voicesSounding(), d2, d3, d4);
    }
    /* CHORD (Rev2 UG 1.2.4 p.55): UNISON keeps the chord held, then one key plays all of it */
    {
        Engine e;
        stepSetUp(e, {{L_UNISON, 1}, {L_UNI_MODE, UNI_CHORD}});
        for (int n : {48, 52, 55})
            e.noteOn(n, 1.0f);
        e.unisonChord(0);
        for (int n : {48, 52, 55})
            e.noteOff(n);
        run(e, 4800);
        e.noteOn(50, 1.0f);
        CHECK(e.voicesSounding() == 3, "a 3-note chord memory: key 50 sounds %d voices, not 3", e.voicesSounding());
    }
    /* UNISON is mono (Rev2 UG 1.2.4 p.54): a sequenced chord plays one stack, the note the key mode picks */
    {
        std::string notes;
        int voices = 0;
        for (int mode : {KM_LOW, KM_HIGH, KM_LAST}) {
            Engine e;
            stepSetUp(e, {{L_UNISON, 1}, {L_UNI_POLY, 0}, {L_UNI_MODE, 3}, {L_KEY_MODE, mode}});
            e.seqRecord(0, true);
            for (int n : {48, 64, 55})
                e.noteOn(n, 1.0f);
            for (int n : {48, 64, 55})
                e.noteOff(n);
            e.seqRecord(0, false);
            run(e, 4800);                       /* (the keys' release ends) */
            e.seqPlay(0, true);
            voices = std::max(voices, e.voicesSounding());
            notes += (notes.empty() ? "" : " ") + stepNotes(e, 1);
        }
        CHECK(notes == "48 64 55" && voices == 4,
              "a step of 48, 64, 55 in 4-voice UNISON: Low, High and Last play %s on %d voices, not 48 64 55 on 4",
              notes.c_str(), voices);
    }
    /* releasing a key stops its voices even if UNISON, ARP or UNISON MODE changed while it was held */
    {
        auto releasesAfter = [](auto setup, auto change) {
            Engine e;
            stepSetUp(e, {{L_AREL, 0}});
            setup(e);
            e.noteOn(60, 0.8f);
            run(e, 480);
            change(e);
            run(e, 480);
            e.noteOff(60);
            run(e, 24000);
            return e.voicesSounding();
        };
        const int polyToUni = releasesAfter([](Engine &) {}, [](Engine &e) { e.setParam(0, L_UNISON, 1); });
        const int uniToPoly =
            releasesAfter([](Engine &e) { e.setParam(0, L_UNISON, 1); }, [](Engine &e) { e.setParam(0, L_UNISON, 0); });
        const int polyToArp = releasesAfter([](Engine &) {}, [](Engine &e) { e.setParam(0, L_ARP_ON, 1); });
        const int arpToOff =
            releasesAfter([](Engine &e) { e.setParam(0, L_ARP_ON, 1); }, [](Engine &e) { e.setParam(0, L_ARP_ON, 0); });
        CHECK(polyToUni == 0 && uniToPoly == 0 && polyToArp == 0 && arpToOff == 0,
              "mode changed while held: poly->uni %d, uni->poly %d, poly->arp %d, arp->off %d voices stuck",
              polyToUni, uniToPoly, polyToArp, arpToOff);

        Engine e;
        stepSetUp(e, {{L_AREL, 0}, {L_ARP_ON, 1}});
        e.noteOn(60, 0.8f);
        run(e, 480);
        e.seqPlay(0, true);
        e.noteOff(60);
        e.seqPlay(0, false);
        e.setParam(0, L_ARP_ON, 1);
        run(e, 24000);
        CHECK(e.voicesSounding() == 0, "arp held across PLAY on/off leaves %d ghost voices", e.voicesSounding());

        Engine u;
        stepSetUp(u, {{L_AREL, 0}, {L_UNISON, 1}, {L_UNI_POLY, 0}, {L_UNI_MODE, 7}});
        u.noteOn(60, 0.8f);
        u.noteOn(64, 0.8f);
        run(u, 480);
        u.setParam(0, L_UNI_MODE, 1);
        u.noteOff(64);
        run(u, 24000);
        CHECK(u.voicesSounding() == 2, "UNISON MODE 8->2 while held leaves %d voices instead of 2", u.voicesSounding());
    }
}

/* engine_tests ['08 factory bank] [Rev2 factory bank] */
static void analogUnisonFacts()
{
    CHECK(openam_unison::Settings{}.model == 1, "AnalogUnison default model is %d, not 1", openam_unison::Settings{}.model);
    const float pan2L = openam_unison::pan(0, 2);
    const float pan2R = openam_unison::pan(1, 2);
    const float meanPan2Sq = 0.5f * (pan2L * pan2L + pan2R * pan2R);
    CHECK(std::fabs(pan2L - (-0.70710678f)) < 1e-5f && std::fabs(pan2R - 0.70710678f) < 1e-5f
              && std::fabs(meanPan2Sq - 0.5f) < 1e-5f,
          "2-voice pan (%.6f, %.6f), mean(pan^2)=%.6f", pan2L, pan2R, meanPan2Sq);

    auto render = [](int mode, int model, bool reset, int sub, int poly) {
        Engine e;
        stepSetUp(e, {{L_UNISON, 1}, {L_UNI_POLY, poly}, {L_UNI_MODE, mode}, {L_UNI_DETUNE, 4}, {L_UNI_WIDTH, 0},
                      {L_O1_SHAPE, SH_SAW}, {L_O2_SHAPE, SH_OFF}, {L_OSC_MIX, 0}, {L_SUB, sub},
                      {L_O1_RESET, reset}, {L_O2_RESET, reset}, {L_PAN_SPREAD, 0}});
        e.setVintageDriftScale(0.3f);
        e.setAnalogUnison(model, 1.0f, 1.0f);
        e.noteOn(60, 0.9f);
        std::vector<float> left(96000), right(96000);
        e.render(left.data(), right.data(), 96000);
        return left;
    };
    for (int mode : {3, 7}) {
        const int poly = (mode == 7);
        const double classic = unison_test::dipDb(render(mode, 0, false, 0, poly));
        const double analog = unison_test::dipDb(render(mode, 1, false, 0, poly));
        CHECK(analog > -7.0 && analog > classic, "Analog %d-voice dip %.2f, Classic %.2f", mode + 1, analog, classic);
    }
    const double sub = unison_test::dipDb(render(7, 1, false, 127, 0), 130.812783);
    CHECK(sub > -7.0, "Analog sub dip %.2f", sub);
    CHECK(render(3, 1, true, 127, 0) == render(3, 0, true, 127, 0), "Both note resets must restart the oscillators");
    CHECK(render(UNI_CHORD, 1, false, 0, 0) == render(UNI_CHORD, 0, false, 0, 0), "Preserve chord memory");

    // Preceding silence before the first note must advance free-running oscillator phases in Analog mode.
    auto renderAfterSilence = [](int mode, int model, int leadSilence) {
        Engine e;
        stepSetUp(e, {{L_UNISON, 1}, {L_UNI_POLY, 0}, {L_UNI_MODE, mode}, {L_UNI_DETUNE, 4}, {L_UNI_WIDTH, 0},
                      {L_O1_SHAPE, SH_SAW}, {L_O2_SHAPE, SH_OFF}, {L_OSC_MIX, 0}, {L_SUB, 0},
                      {L_O1_RESET, 0}, {L_O2_RESET, 0}, {L_PAN_SPREAD, 0}});
        e.setVintageDriftScale(0.3f);
        e.setAnalogUnison(model, 1.0f, 1.0f);
        if (leadSilence > 0)
            run(e, leadSilence);
        e.noteOn(60, 0.9f);
        std::vector<float> left(96000), right(96000);
        e.render(left.data(), right.data(), 96000);
        return left;
    };
    const auto atZero = renderAfterSilence(7, 1, 0);
    const auto afterSilence = renderAfterSilence(7, 1, 9607);
    const double afterSilenceDip = unison_test::dipDb(afterSilence);
    CHECK(afterSilence != atZero, "Analog initial oscillator phases must advance across preceding silence");
    CHECK(afterSilenceDip > -7.0, "Analog 8-voice dip after preceding silence %.2f", afterSilenceDip);
}

int main(int argc, char **argv)
{
    if (argc > 1)
        p08Bank = fileBytes(argv[1]);
    if (argc > 2)
        rev2Bank = fileBytes(argv[2]);
    oscillatorFacts();
    filterFacts();
    envelopeFacts();
    modulationFacts();
    effectFacts();
    voiceFacts();
    analogUnisonFacts();
    Program basic;
    programInit(basic);
    /* the basic program, three rates */
    const double rates[3] = {44100.0, 48000.0, 96000.0};
    for (double sr : rates) {
        Engine e;
        e.prepare(sr);
        e.setProgram(basic);
        e.host(false, 0.0, 120.0, false);
        chord(e, true);
        Stats a = run(e, (int)(sr * 1.5));
        chord(e, false);
        Stats b = run(e, (int)(sr * 1.0));
        CHECK(!a.nan && !b.nan, "%s @%g: NaN", basic.name, sr);
        CHECK(a.peak < 4.0f, "%s @%g: peak %.2f", basic.name, sr, a.peak);
        CHECK(a.rms > 0.003f, "%s @%g: too quiet (rms %.4f)", basic.name, sr, a.rms);
        if (sr == 44100.0)
            std::printf("  %-20s peak %.2f rms %.3f\n", basic.name, a.peak, a.rms);
    }
    /* every effect, the filter both ways, resonance at the top */
    for (int fx = FX_DELAY_MONO; fx < NFXTYPE; fx++)
        for (int pole = 0; pole < 2; pole++) {
            Engine e;
            e.prepare(48000.0);
            Program p;
            programInit(p);
            p.layer[0][L_FX_ON] = 1;
            p.layer[0][L_FX_TYPE] = (int16_t)fx;
            p.layer[0][L_FX_MIX] = 127;
            p.layer[0][L_FX_P1] = 200;
            p.layer[0][L_FX_P2] = 127;
            p.layer[0][L_POLE4] = (int16_t)pole;
            p.layer[0][L_RESO] = 127;
            p.layer[0][L_CUTOFF] = 74;
            e.setProgram(p);
            chord(e, true);
            Stats a = run(e, 48000 * 2);
            chord(e, false);
            Stats b = run(e, 48000 * 3);
            CHECK(!a.nan && !b.nan, "fx %s pole %d: NaN", FXTYPE_NAME[fx], pole);
            CHECK(a.peak < 6.0f && b.peak < 6.0f, "fx %s pole %d: peak %.2f / %.2f", FXTYPE_NAME[fx], pole, a.peak, b.peak);
        }
    /* OSC FREQ 24 plays the key's pitch, and with KEY off FREQ 60 plays 261.6 Hz (a triangle's zero crossings) */
    {
        auto hz = [](int freq, int key, int note) {
            Engine e;
            e.prepare(48000.0);
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = SH_TRI;
            p.layer[0][L_O1_FREQ] = (int16_t)freq;
            p.layer[0][L_O1_KEY] = (int16_t)key;
            e.setProgram(p);
            e.noteOn(note, 1.0f);
            std::vector<float> L(48000), R(48000);
            e.render(L.data(), R.data(), 48000);
            int n = 0;
            for (int i = 4801; i < 48000; i++)
                n += (L[i - 1] < 0.0f) != (L[i] < 0.0f);
            return (float)n / 2.0f / 0.9f;
        };
        float a4 = hz(24, 1, 69), keyOff = hz(60, 0, 40);
        CHECK(std::fabs(a4 - 440.0f) < 3.0f, "osc freq 24 plays A4 at %.1f Hz", a4);
        CHECK(std::fabs(keyOff - 261.6f) < 3.0f, "osc freq 60 with key off plays %.1f Hz", keyOff);
    }
    /* an effect turned on with a new type while silent plays that type */
    {
        Fx fx;
        fx.prepare(48000.0f);
        fx.set(false, FX_DELAY_MONO, 127.0f, 100.0f, 0.0f, false, 3, 120.0f, 0.0f);
        std::vector<float> L(48000, 0.0f), R(48000, 0.0f);
        fx.process(L.data(), R.data(), 4800);
        fx.set(true, FX_REVERB, 127.0f, 200.0f, 100.0f, false, 3, 120.0f, 0.0f);
        L[2400] = R[2400] = 1.0f;                  /* (after the 12 ms fade in) */
        fx.process(L.data(), R.data(), 48000);
        float wet = 0.0f;
        for (int i = 4800; i < 48000; i++)
            wet += std::fabs(L[i]) + std::fabs(R[i]);
        CHECK(wet > 0.01f, "fx: a new type while off stays silent (%.4f)", wet);
    }
    /* a synced delay takes its time from FX SYNC TIME: 6 is a quarter, 0.5 s at 120 BPM
     * 8, a half at 60 BPM, plays as 1 s, not 2 (the manual's example) */
    {
        auto echoAt = [](int type, int syncTime, float bpm) {
            Fx fx;
            fx.prepare(48000.0f);
            fx.set(true, type, 127.0f, 0.0f, 0.0f, true, syncTime, bpm, 0.0f);
            std::vector<float> L(60000, 0.0f), R(60000, 0.0f);
            fx.process(L.data(), R.data(), 60000);   /* (the time glides from its start) */
            std::fill(L.begin(), L.end(), 0.0f);
            std::fill(R.begin(), R.end(), 0.0f);
            L[0] = R[0] = 1.0f;
            fx.process(L.data(), R.data(), 60000);
            int at = 0;
            for (int i = 1; i < 60000; i++)
                if (std::fabs(L[i]) > std::fabs(L[at]))
                    at = i;
            return at;
        };
        int quarter = echoAt(FX_DELAY_MONO, 6, 120.0f), half = echoAt(FX_DDL_STEREO, 8, 60.0f);
        CHECK(std::abs(quarter - 24000) < 48, "fx: the synced quarter echoes at %d, not 24000", quarter);
        CHECK(std::abs(half - 48000) < 48, "fx: the synced half at 60 BPM echoes at %d, not 48000", half);
    }
    /* a synced LFO: 76 is 1 Step, 94 is 1/2 Step, a step follows CLOCK DIVIDE */
    {
        auto period = [](int freq, int divide, bool p08 = false) {
            Engine e;
            e.prepare(48000.0);
            Program p;
            programInit(p);
            p.fromP08 = p08;
            p.layer[0][L_LFO1 + LFO_CLK] = 1;
            p.layer[0][L_LFO1 + LFO_FREQ] = (int16_t)freq;
            p.layer[0][L_LFO1 + LFO_SHAPE] = LS_SAW;
            p.layer[0][L_DIVIDE] = (int16_t)divide;
            e.setProgram(p);
            e.host(false, 0.0, 120.0, false);
            float L[CH], R[CH], last = e.lfoValue(0, 0);
            int wraps = 0, first = 0, at = 0;
            for (int c = 0; c < 48000 * 4 / CH; c++) {
                e.render(L, R, CH);
                float v = e.lfoValue(0, 0);
                if (v < last - 0.5f) {
                    first = wraps++ ? first : c;
                    at = c;
                }
                last = v;
            }
            return wraps > 1 ? (float)((at - first) * CH) / 48000.0f / (float)(wraps - 1) : 0.0f;
        };
        float a = period(76, 6), b = period(76, 1), c = period(94, 6), d = period(76, 6, true);
        std::printf("  synced LFO at 120 BPM: 1 Step %.4f s (16ths), %.4f s (quarters), 1/2 Step %.4f s\n", a, b, c);
        CHECK(std::fabs(a - 0.125f) < 0.001f && std::fabs(b - 0.5f) < 0.001f && std::fabs(c - 0.0625f) < 0.001f,
              "synced LFO periods %.4f %.4f %.4f s", a, b, c);
        CHECK(std::fabs(d - 0.125f) < 0.001f, "'08 mode: a synced 1 Step in 16ths takes %.4f s, not 0.125", d);
    }
    /* '08 mode: shape, pulse ends, noise and the A glide modes */
    {
        auto render = [](Program p, bool p08, const std::vector<int> &notes, std::vector<float> &out) {
            p.fromP08 = p08;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            for (size_t k = 0; k < notes.size(); k++) {
                e.noteOn(notes[k], 1.0f);
                if (k + 1 < notes.size()) {
                    std::vector<float> L(48000), R(48000);
                    e.render(L.data(), R.data(), 48000);
                    e.noteOff(notes[k]);
                    e.render(L.data(), R.data(), 48000);
                }
            }
            out.assign(9600, 0.0f);
            std::vector<float> R(9600);
            e.render(out.data(), R.data(), 9600);
            double sum = 0;
            for (float x : out)
                sum += x * x;
            return (float)std::sqrt(sum / 9600.0);
        };
        std::vector<float> a, b;
        Program p;
        programInit(p);
        p.layer[0][L_LFO1 + LFO_DEST] = MD_OSC1_SHAPE;
        p.layer[0][L_LFO1 + LFO_FREQ] = 60;
        Program plain = p;
        p.layer[0][L_LFO1 + LFO_AMT] = 127;
        auto diff = [&](bool p08) {
            render(p, p08, {48}, a);
            render(plain, p08, {48}, b);
            float d = 0.0f;
            for (size_t i = 0; i < a.size(); i++)
                d = std::max(d, std::fabs(a[i] - b[i]));
            return d;
        };
        CHECK(diff(false) > 0.01f && diff(true) == 0.0f, "'08 mode: an LFO on a saw's shape (%.4f, '08 %.4f)",
              diff(false), diff(true));
        Program q;
        programInit(q);
        q.layer[0][L_O1_SHAPE] = SH_PULSE;
        for (int w : {0, 99}) {
            q.layer[0][L_O1_SHMOD] = (int16_t)w;
            float rev2 = render(q, false, {48}, a), p08 = render(q, true, {48}, a);
            CHECK(rev2 > 0.002f && p08 < 0.0002f, "pulse width %d: rms %.4f, '08 mode %.5f", w, rev2, p08);
        }
        q.layer[0][L_O1_SHAPE] = SH_OFF;
        q.layer[0][L_NOISE] = 64;
        float ratio = render(q, true, {48}, a) / render(q, false, {48}, a);
        CHECK(ratio > 1.85f && ratio < 2.05f, "'08 mode: noise %.2f times the Rev2's", ratio);
        /* two notes apart: Fixed Rate A glides only in '08 mode (zero crossings) */
        Program g;
        programInit(g);
        g.layer[0][L_O1_SHAPE] = SH_TRI;
        g.layer[0][L_GLIDE] = 1;
        g.layer[0][L_GLIDE_MODE] = GM_RATE_A;
        g.layer[0][L_O1_GLIDE] = g.layer[0][L_O2_GLIDE] = 100;
        auto crossings = [&](bool p08) {
            render(g, p08, {48, 72}, a);
            int n = 0;
            for (size_t i = 1; i < 2400; i++)
                n += (a[i - 1] < 0.0f) != (a[i] < 0.0f);
            return n;
        };
        int rev2 = crossings(false), p08 = crossings(true);
        std::printf("  Fixed Rate A, two notes apart: %d zero crossings, %d in '08 mode\n", rev2, p08);
        CHECK(p08 < rev2 * 7 / 10, "'08 mode: Fixed Rate A without legato (%d crossings, Rev2 %d)", p08, rev2);
    }
    /* '08 UNISON stacks 8 voices, or 4 a layer in STACK */
    {
        uint8_t raw[P08_BYTES] = {};
        raw[35] = raw[235] = 127;                  /* (VCA sustain) */
        raw[95] = raw[99] = 1;                     /* (A: all voices, unison on) */
        for (int stack = 0; stack < 2; stack++) {
            raw[119] = (uint8_t)stack;
            raw[295] = raw[299] = (uint8_t)stack;
            Program p;
            p08ToProgram(raw, p);
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(48, 1.0f);
            run(e, 4800);
            CHECK(e.voicesSounding() == 8, "'08 unison%s: %d voices", stack ? " in STACK" : "", e.voicesSounding());
        }
    }
    /* the '08 bank in presets/, mod wheel down and up (FX Filter fx needs it up) */
    {
        std::ifstream in(OPENAMR2_BANK, std::ios::binary);
        const std::vector<uint8_t> file{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        const auto dumps = p08ReadSyx(file.data(), file.size());
        CHECK(dumps.size() == 128, "Alan's bank: %zu programs", dumps.size());
        float hot = 0.0f, quiet = 1.0f;
        for (double sr : {44100.0, 48000.0, 96000.0})
            for (const auto &d : dumps) {
                Program p;
                p08ToProgram(d.raw.data(), p);
                for (float wheel : {0.0f, 1.0f}) {
                    Engine e;
                    e.prepare(sr);
                    e.setProgram(p);
                    e.modWheel(wheel);
                    chord(e, true);
                    Stats a = run(e, (int)(sr * 1.5));
                    chord(e, false);
                    Stats b = run(e, (int)sr);
                    CHECK(!a.nan && !b.nan && a.peak < 1.0f && b.peak < 1.0f, "%s @%g, wheel %g: peak %.3f / %.3f",
                          p.name, sr, wheel, a.peak, b.peak);
                    // PD Orbital and PD Saw That Spr route MW (-70 / -67) to MD_FENV_AMT with cutoff <= 13.
                    const bool mwClosed = wheel == 1.0f &&
                        (std::string(p.name) == "PD Orbital" || std::string(p.name) == "PD Saw That Spr");
                    const float floor = mwClosed ? 1e-5f : 0.001f;
                    CHECK(a.rms > floor, "%s @%g, wheel %g: too quiet (rms %.5f)", p.name, sr, wheel, a.rms);
                    hot = std::max(hot, a.peak);
                    quiet = std::min(quiet, a.rms);
                }
            }
        std::printf("  Alan's bank: hottest peak %.3f, quietest rms %.4f\n", hot, quiet);
    }
    /* Filter Test (cutoff 24, key amount 64, full resonance): the 4-pole sings at the key's pitch */
    for (int note : {36, 60, 84}) {
        Engine e;
        e.prepare(44100.0);
        e.setProgram(filterTest());
        e.noteOn(note, 1.0f);
        run(e, 44100);
        float hz = pitchHz(e, 44100.0);
        float cents = hz > 0.0f ? 1200.0f * std::log2(hz / (440.0f * std::exp2((float)(note - 69) / 12.0f))) : 999.0f;
        Stats a = run(e, 44100);
        std::printf("  self-oscillation at note %d: %+.1f cents, rms %.3f\n", note, cents, a.rms);
        CHECK(a.rms > 0.02f && std::fabs(cents) < 12.0f, "Filter Test at note %d: %+.1f cents, rms %.4f", note, cents,
              a.rms);
    }
    /* the 4-pole rings by itself at RESONANCE 114 (BD in the '08 factory bank) and stays quiet at 100 */
    {
        auto ringRms = [](int reso) {
            Engine e;
            e.prepare(44100.0);
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = p.layer[0][L_O2_SHAPE] = SH_OFF;
            p.layer[0][L_RESO] = (int16_t)reso;
            p.layer[0][L_CUTOFF] = 45;
            p.layer[0][L_KEYAMT] = 64;
            e.setProgram(p);
            e.noteOn(60, 1.0f);
            run(e, 44100);
            return run(e, 44100).rms;
        };
        const float r114 = ringRms(114), r100 = ringRms(100);
        std::printf("  resonance 114: rms %.4f, 100: rms %.5f\n", r114, r100);
        CHECK(r114 > 0.01f && r100 < 0.001f, "4-pole at 114: rms %.4f, at 100: rms %.5f", r114, r100);
    }
    /* modulation depths: an octave each, but LFO 96 gives half an octave (LFO AMOUNT runs at half depth, by design) */
    {
        auto dc = [](Program p, int amt, int dst) {
            p.layer[0][L_MOD1 + MOD_SRC] = MS_DC;
            p.layer[0][L_MOD1 + MOD_AMT] = (int16_t)(127 + amt);
            p.layer[0][L_MOD1 + MOD_DST] = (int16_t)dst;
            return p;
        };
        Program tri, sing = filterTest();
        programInit(tri);
        tri.layer[0][L_O1_SHAPE] = SH_TRI;
        Program lfo = tri, seq = tri;
        int16_t *Q = lfo.layer[0] + L_LFO1;
        Q[LFO_FREQ] = 0;                         /* (the square holds 1 for 22 s) */
        Q[LFO_SHAPE] = LS_SQUARE;
        Q[LFO_AMT] = 96;
        Q[LFO_DEST] = MD_OSC1_FREQ;
        Q[LFO_KEY] = 1;
        seq.layer[0][L_SEQ_ON] = 1;
        seq.layer[0][L_SEQ_TYPE] = ST_GATED;
        seq.layer[0][L_SEQ_D1] = MD_OSC1_FREQ;
        for (auto &s : seq.seq[0].gated[0])
            s = 24;
        const char *what[4] = {"matrix 24 to pitch", "LFO 96 to pitch", "sequencer 24 to pitch", "matrix 12 to cutoff"};
        float got[4] = {noteHz(dc(tri, 24, MD_OSC1_FREQ), 57), noteHz(lfo, 57), noteHz(seq, 57),
                        noteHz(dc(sing, 12, MD_CUTOFF), 57)};
        float want[4] = {440.0f, hzOf(63), 440.0f, noteHz(sing, 69)};
        for (int i = 0; i < 4; i++) {
            float cents = 1200.0f * std::log2(got[i] / want[i]);
            std::printf("  %s: %+.1f cents from its target\n", what[i], cents);
            CHECK(std::fabs(cents) < 5.0f, "%s: %.1f Hz, not %.1f", what[i], got[i], want[i]);
        }
    }
    /* VELOCITY adds to the VCA and filter amounts */
    {
        auto level = [](int amount, float vel) {
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = SH_TRI;
            p.layer[0][L_AENV_AMT] = (int16_t)amount;
            p.layer[0][L_AVEL] = 127;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(69, vel);
            run(e, 4800);
            return run(e, 4800).rms;
        };
        float alone = level(0, 1.0f), half = level(0, 0.5f), full = level(127, 1.0f), soft = level(127, 0.3f);
        Program flat = filterTest();
        flat.layer[0][L_FENV_AMT] = 127 + 12;
        flat.layer[0][L_FSUS] = 127;
        Program deep = flat;
        deep.layer[0][L_FVEL] = 12;
        float semis = 12.0f * std::log2(noteHz(deep, 57) / noteHz(flat, 57));
        std::printf("  VCA amount 0: rms %.4f, %.4f at half velocity; 127: %.4f, %.4f at 0.3; filter %+.2f semitones\n",
                    alone, half, full, soft, semis);
        CHECK(alone > 0.01f && std::fabs(alone / half - 2.0f) < 0.05f, "VCA amount 0 by velocity: rms %.4f, %.4f",
              alone, half);
        CHECK(std::fabs(full / soft - 1.0f) < 0.01f, "VCA amount 127 with velocity: rms %.4f, %.4f", full, soft);
        CHECK(std::fabs(semis - 11.52f) < 0.3f, "filter amount 12, VELOCITY 12: %+.2f semitones, not 11.52", semis);
    }
    /* envelope times: ATTACK to full level, DECAY and RELEASE to -40 dB */
    {
        /* the peak of each 5 ms, the key up at 2 s */
        auto windows = [](int stage, int value, int sustain) {
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = SH_TRI;
            p.layer[0][L_AREL] = 0;
            p.layer[0][L_ASUS] = (int16_t)sustain;
            p.layer[0][stage] = (int16_t)value;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(69, 1.0f);
            std::vector<float> peak(600), L(240), R(240);
            for (size_t w = 0; w < peak.size(); w++) {
                if (w == 400)
                    e.noteOff(69);
                e.render(L.data(), R.data(), 240);
                for (float x : L)
                    peak[w] = std::max(peak[w], std::fabs(x));
            }
            return peak;
        };
        auto when = [](const std::vector<float> &pk, size_t lo, size_t hi, size_t from, float level) {
            float at = level * *std::max_element(pk.begin() + (long)lo, pk.begin() + (long)hi);
            bool up = pk[from] < at;
            for (size_t w = from; w < pk.size(); w++)
                if (up ? pk[w] >= at : pk[w] <= at)
                    return (float)(w - from) * 0.005f;
            return -1.0f;
        };
        float got[4] = {when(windows(L_AATT, 63, 127), 300, 400, 0, 0.98f),
                        when(windows(L_ADEC, 63, 0), 0, 2, 0, 0.01f),
                        when(windows(L_AREL, 64, 127), 300, 400, 400, 0.01f),
                        when(windows(L_ADEL, 64, 127), 300, 400, 0, 0.5f)};
        const float want[4] = {0.605f, 0.605f, 0.758f, 1.0f};
        const char *what[4] = {"ATTACK 63", "DECAY 63", "RELEASE 64", "DELAY 64"};
        for (int i = 0; i < 4; i++) {
            std::printf("  %s: %.3f s\n", what[i], got[i]);
            CHECK(std::fabs(got[i] / want[i] - 1.0f) < (i ? 0.05f : 0.1f), "%s: %.3f s, not %.3f", what[i], got[i],
                  want[i]);
        }
    }
    /* eight notes, the filter swept wide open and shut in big steps (a controller): never past full scale */
    {
        Engine e;
        e.prepare(48000.0);
        Program p;
        programInit(p);
        p.layer[0][L_RESO] = 100;
        e.setProgram(p);
        const int notes[8] = {48, 52, 55, 60, 64, 67, 72, 76};
        for (int nt : notes)
            e.noteOn(nt, 1.0f);
        float L[64], R[64], pk = 0.0f;
        for (int b = 0; b < 48000 * 2 / 64; b++) {
            int sb = (b / 30) * 30;
            float t = (float)(sb % 600) / 600.0f, tri = t < 0.5f ? t * 2.0f : 2.0f - t * 2.0f;
            e.setParam(0, L_CUTOFF, (int)(30.0f + 105.0f * tri));
            e.render(L, R, 64);
            for (int i = 0; i < 64; i++)
                pk = std::max(pk, std::max(std::fabs(L[i]), std::fabs(R[i])));
        }
        std::printf("  eight notes swept: peak %.3f\n", pk);
        CHECK(pk <= 1.0f, "the output goes past full scale (%.3f)", pk);
    }
    /* any buffer size: the same samples */
    {
        Engine a, b;
        a.prepare(44100.0);
        b.prepare(44100.0);
        a.setProgram(basic);
        b.setProgram(basic);
        chord(a, true);
        chord(b, true);
        std::vector<float> L1(44100), R1(44100), L2(44100), R2(44100);
        a.render(L1.data(), R1.data(), 44100);
        int done = 0, sizes[5] = {1, 7, 64, 333, 1000}, k = 0;
        while (done < 44100) {
            int n = std::min(sizes[k++ % 5], 44100 - done);
            b.render(L2.data() + done, R2.data() + done, n);
            done += n;
        }
        float diff = 0;
        for (int i = 0; i < 44100; i++)
            diff = std::max(diff, std::fabs(L1[i] - L2[i]));
        CHECK(diff < 1e-6f, "the buffer size changes the sound (%.3g)", diff);
    }
    /* 24 voices: a 25th note takes one, none hangs; 12 a layer in STACK, UNISON too */
    {
        Engine e;
        e.prepare(44100.0);
        Program p;
        programInit(p);
        e.setProgram(p);
        for (int n = 0; n < 25; n++)
            e.noteOn(36 + n, 0.8f);
        run(e, 4410);
        CHECK(e.voicesSounding() == 24, "25 notes: %d voices", e.voicesSounding());
        for (int n = 0; n < 25; n++)
            e.noteOff(36 + n);
        run(e, 44100 * 3);
        CHECK(e.voicesSounding() == 0, "25 notes: %d voices after", e.voicesSounding());
        p.prog[G_LAYER_MODE] = LM_STACK;
        p.layer[0][L_UNISON] = 1;
        p.layer[0][L_UNI_POLY] = 0;
        p.layer[0][L_UNI_MODE] = 23;
        e.setProgram(p);
        for (int n = 0; n < 13; n++)
            e.noteOn(48 + n, 0.8f);
        run(e, 4410);
        CHECK(e.voicesSounding() == 24, "stack, A in unison: %d voices", e.voicesSounding());
        for (int n = 0; n < 13; n++)
            e.noteOff(48 + n);
        run(e, 44100 * 3);
    }
    /* unison 24, chord memory, the arp, both sequencers, stack and split, 8 voices */
    {
        Engine e;
        e.prepare(44100.0);
        Program p;
        programInit(p);
        p.layer[0][L_UNISON] = 1;
        p.layer[0][L_UNI_MODE] = 23;
        p.layer[0][L_UNI_DETUNE] = 8;
        e.setProgram(p);
        e.noteOn(40, 1.0f);
        Stats a = run(e, 44100);
        CHECK(e.voicesSounding() == 24, "unison 24: %d voices", e.voicesSounding());
        CHECK(!a.nan && a.peak < 6.0f, "unison: peak %.2f", a.peak);
        e.setVoices(8);
        run(e, 4410);
        CHECK(e.voicesSounding() <= 8, "8 voices: %d sound", e.voicesSounding());
        e.noteOff(40);
        run(e, 44100);
    }
    {
        Engine e;
        e.prepare(44100.0);
        Program p;
        programInit(p);
        p.layer[0][L_ARP_ON] = 1;
        p.layer[0][L_ARP_RANGE] = 1;
        p.layer[0][L_ARP_MODE] = AM_UPDOWN;
        p.layer[0][L_AREL] = 5;
        e.setProgram(p);
        e.host(false, 0.0, 120.0, false);
        chord(e, true);
        Stats a = run(e, 44100 * 2);
        CHECK(a.rms > 0.005f && !a.nan, "arp: rms %.4f", a.rms);
        chord(e, false);
        run(e, 44100);
        CHECK(e.voicesSounding() == 0, "arp: %d voices after", e.voicesSounding());
        /* the arp with UNISON: each note a stack */
        p.layer[0][L_UNISON] = 1;
        p.layer[0][L_UNI_MODE] = 3;
        e.setProgram(p);
        chord(e, true);
        Stats u = run(e, 44100);
        CHECK(!u.nan && u.rms > 0.005f && u.peak < 4.0f, "arp + unison: rms %.4f peak %.2f", u.rms, u.peak);
        chord(e, false);
        run(e, 44100);
    }
    {
        Engine e;
        e.prepare(44100.0);
        Program p;
        programInit(p);
        p.layer[0][L_SEQ_TYPE] = ST_POLY;
        p.layer[0][L_AREL] = 5;
        p.seq[0].length = 4;
        for (int s = 0; s < 4; s++) {
            p.seq[0].note[s][0] = (uint8_t)(48 + s * 3 + 2);
            p.seq[0].vel[s][0] = 100;
        }
        p.seq[0].note[2][0] = PN_TIE;
        e.setProgram(p);
        e.host(false, 0.0, 120.0, false);
        e.seqPlay(0, true);
        Stats a = run(e, 44100 * 2);
        CHECK(a.rms > 0.005f, "poly seq: rms %.4f", a.rms);
        e.seqPlay(0, false);
        run(e, 44100);
        CHECK(e.voicesSounding() == 0, "poly seq: %d voices after stop", e.voicesSounding());
        /* recording */
        e.seqRecord(0, true);
        e.noteOn(60, 0.9f);
        e.noteOn(64, 0.9f);
        e.noteOff(60);
        e.noteOff(64);
        e.seqRest(0);
        e.noteOn(67, 0.9f);
        e.noteOff(67);
        e.seqRecord(0, false);
        const SeqData &s = e.seqData(0);
        CHECK(s.length == 4 && s.note[3][0] - 2 == 57,
              "3 steps recorded over 4: the length is %d and step 4 holds %d, not 4 and 57 (p.47: RECORD keeps them)",
              s.length, s.note[3][0] - 2);
        CHECK(s.note[0][0] == 62 && s.note[0][1] == 66 && s.note[2][0] == 69, "recorded notes");
    }
    {
        Engine e;
        e.prepare(44100.0);
        Program p;
        programInit(p);
        p.layer[0][L_SEQ_ON] = 1;
        p.layer[0][L_SEQ_TYPE] = ST_GATED;
        p.layer[0][L_SEQ_D1] = MD_OSC_FREQ;
        p.layer[0][L_SEQ_D2] = MD_SLEW;
        for (int s = 0; s < 16; s++) {
            p.seq[0].gated[0][s] = (uint8_t)((s * 5) % 24);
            p.seq[0].gated[1][s] = (uint8_t)(s & 1 ? 40 : 0);
        }
        p.seq[0].gated[0][12] = GSEQ_RESET;
        e.setProgram(p);
        e.noteOn(48, 1.0f);
        Stats a = run(e, 44100 * 2);
        CHECK(a.rms > 0.005f && !a.nan, "gated seq: rms %.4f", a.rms);
        e.noteOff(48);
        run(e, 44100);
    }
    /* a REST (127 on track 1) skips its step's gate */
    {
        Engine e;
        e.prepare(48000.0);
        Program p;
        programInit(p);
        p.layer[0][L_SEQ_ON] = 1;
        p.layer[0][L_SEQ_TYPE] = ST_GATED;
        p.layer[0][L_AREL] = 0;
        p.seq[0].gated[0][1] = GSEQ_REST;
        e.setProgram(p);
        e.noteOn(60, 1.0f);
        float rms[3];
        for (float &r : rms) {   /* (16ths at 120 BPM: 6000 samples, gated for the first half) */
            r = run(e, 3000).rms;
            run(e, 3000);
        }
        CHECK(rms[1] < 0.01f * rms[0] && rms[2] > 0.5f * rms[0], "gated rest: steps at rms %.4f, %.4f, %.4f", rms[0],
              rms[1], rms[2]);
    }
    {
        Engine e;
        e.prepare(44100.0);
        Program p = basic;
        p.prog[G_LAYER_MODE] = LM_STACK;
        e.setProgram(p);
        chord(e, true);
        run(e, 4410);
        CHECK(e.voicesSounding() == 8, "stack: %d voices for 4 notes", e.voicesSounding());
        chord(e, false);
        p.prog[G_LAYER_MODE] = LM_SPLIT;
        e.setProgram(p);
        run(e, 44100 * 10);
        e.noteOn(40, 1.0f);
        e.noteOn(80, 1.0f);
        run(e, 4410);
        CHECK(e.voicesSounding() == 2, "split: %d voices", e.voicesSounding());
    }
    /* 24 BASIC PROGRAM voices stay under the safety (0.8); two saws or a stack in phase, under 0 dBFS */
    {
        auto peak = [](const Program &p, const std::vector<int> &notes) {
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            for (int n : notes)
                e.noteOn(n, 1.0f);
            return run(e, 48000 * 3).peak;
        };
        std::vector<int> close, wide;
        for (int k = 0; k < 24; k++) {
            close.push_back(48 + k);
            wide.push_back(36 + 2 * k);
        }
        Program p;
        programInit(p);
        float chordPeak = std::max(peak(p, close), peak(p, wide));
        Program u = p;
        u.layer[0][L_UNISON] = 1;
        u.layer[0][L_UNI_MODE] = 23;
        float uniPeak = 0.0f;
        for (int d : {0, 8, 16}) {
            u.layer[0][L_UNI_DETUNE] = (int16_t)d;
            uniPeak = std::max(uniPeak, peak(u, {48}));
        }
        std::printf("  24 voices: peak %.3f, UNISON 24: peak %.3f\n", chordPeak, uniPeak);
        CHECK(chordPeak < 0.8f && uniPeak < 0.8f, "24 voices reach the safety (%.3f, UNISON %.3f)", chordPeak, uniPeak);
        Program t = p;
        t.layer[0][L_O2_SHAPE] = t.layer[0][L_O1_SHAPE];
        t.layer[0][L_OSC_MIX] = 64;
        u.layer[0][L_UNI_DETUNE] = 0;
        u.layer[0][L_O1_RESET] = u.layer[0][L_O2_RESET] = 1;
        float hot = std::max(peak(t, close), peak(u, {48}));
        std::printf("  two saws, a stack in phase: peak %.3f\n", hot);
        CHECK(hot < 1.0f, "the output reaches 0 dBFS (%.3f)", hot);
    }
    /* Prophet '08 voice character: '08 SLOP 5, 2-pole musical resonance, PA397 voice spread, PA397 VCA mild clip */
    {
        /* '08 mode SLOP 5 (stored as 10) produces audible analog beating on two saws */
        auto slopSwing = [](int slop) {
            Program p;
            programInit(p);
            p.fromP08 = true;
            p.layer[0][L_O2_SHAPE] = p.layer[0][L_O1_SHAPE];
            p.layer[0][L_OSC_MIX] = 64;
            p.layer[0][L_O1_RESET] = p.layer[0][L_O2_RESET] = 1;
            p.layer[0][L_SLOP] = (int16_t)slop;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(60, 1.0f);
            run(e, 4800);
            float lo = 1e9f, hi = 0.0f;
            for (int k = 0; k < 30; k++) {
                float r = run(e, 2400).rms;
                lo = std::min(lo, r);
                hi = std::max(hi, r);
            }
            return hi > 0.0f ? (hi - lo) / hi : 0.0f;
        };
        float p08Still = slopSwing(0), p08Slop5 = slopSwing(10);
        std::printf("  '08 OSC SLOP 0, 5: two saws' level swings %.3f, %.3f\n", p08Still, p08Slop5);
        CHECK(p08Still < 0.01f && p08Slop5 > 0.05f, "'08 OSC SLOP 0, 5 swings %.3f, %.3f", p08Still, p08Slop5);

        /* 2-pole PA397 resonance gives a musical peak without self-oscillating */
        auto p2Rms = [](int reso, bool oscOn) {
            Program p;
            programInit(p);
            p.layer[0][L_POLE4] = 0;
            p.layer[0][L_O1_SHAPE] = oscOn ? SH_TRI : SH_OFF;
            p.layer[0][L_CUTOFF] = 93;
            p.layer[0][L_KEYAMT] = 0;
            p.layer[0][L_RESO] = (int16_t)reso;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(69, 1.0f);
            run(e, 4800);
            return run(e, 9600).rms;
        };
        float r0 = p2Rms(0, true), r127 = p2Rms(127, true), rQuiet = p2Rms(127, false);
        float p2Ratio = r0 > 0.0f ? r127 / r0 : 0.0f;
        std::printf("  2-pole PA397 Q: RESO 127/0 ratio %.2f, self-osc rms %.5f\n", p2Ratio, rQuiet);
        CHECK(p2Ratio > 1.15f && p2Ratio < 2.0f && rQuiet < 0.001f,
              "2-pole PA397 Q: ratio %.2f, self-osc rms %.5f", p2Ratio, rQuiet);

        /* per-voice PA397 component tolerance: two voices on the same note diverge subtly even at SLOP 0 */
        {
            Program p;
            programInit(p);
            p.layer[0][L_O1_RESET] = 1;
            p.layer[0][L_CUTOFF] = 72;
            p.layer[0][L_RESO] = 70;
            p.layer[0][L_SLOP] = 0;
            auto voiceWave = [&](bool useSecondVoice) {
                Engine e;
                e.prepare(48000.0);
                e.setProgram(p);
                if (useSecondVoice) {
                    e.noteOn(36, 1.0f);
                    e.noteOff(36);
                    run(e, 24000);
                }
                e.noteOn(60, 1.0f);
                std::vector<float> L(4800), R(4800);
                e.render(L.data(), R.data(), 4800);
                return L;
            };
            auto v0 = voiceWave(false), v1 = voiceWave(true);
            float maxDiff = 0.0f;
            for (size_t i = 0; i < v0.size(); i++)
                maxDiff = std::max(maxDiff, std::fabs(v0[i] - v1[i]));
            std::printf("  PA397 voice spread (v0 vs v1): max diff %.5f\n", maxDiff);
            CHECK(maxDiff > 1e-4f && maxDiff < 0.03f, "PA397 voice spread max diff %.5f", maxDiff);
        }

        /* PA397 VCA mild overdrive: linear at working level, asymmetric soft clip when driven hot */
        {
            float lin = vcaSat(0.5f), pos = vcaSat(1.5f), neg = vcaSat(-1.5f);
            CHECK(std::fabs(lin - 0.5f) < 1e-6f && pos > 1.0f && pos < 1.35f && pos > -neg,
                  "PA397 VCA sat: 0.5->%.5f, +1.5->%.3f, -1.5->%.3f", lin, pos, neg);
        }

        /* exponential AUDIO MOD: at 64 with Osc 1 off, lifts Filter Test half an octave (+600 cents) */
        {
            Program halfAm = filterTest();
            halfAm.layer[0][L_AUDIOMOD] = 64;
            const float cents = 1200.0f * std::log2(noteHz(halfAm, 60) / noteHz(filterTest(), 60));
            std::printf("  AUDIO MOD 64 (Osc 1 off): %+.1f cents (exp half-octave ~605)\n", cents);
            CHECK(std::fabs(cents - 604.7f) < 20.0f, "AUDIO MOD 64 exp: %+.1f cents, not ~605", cents);
        }

        /* constant-power pan law: hard-panned voice keeps equal stereo power (sqrt(2) x single-side amplitude) */
        {
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = SH_TRI;
            p.layer[0][L_PAN_SPREAD] = 0;
            const float centerL = noteRms(p, 69);
            p.layer[0][L_PAN_SPREAD] = 127;
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            e.noteOn(69, 1.0f);
            run(e, 4800);
            std::vector<float> L(9600), R(9600);
            e.render(L.data(), R.data(), 9600);
            double sL = 0.0;
            for (float x : L)
                sL += x * x;
            const float hardL = (float)std::sqrt(sL / (double)L.size());
            const float ratio = hardL / centerL;
            std::printf("  constant-power pan: hard-left / center-left = %.3f (target 1.414)\n", ratio);
            CHECK(std::fabs(ratio - 1.4142f) < 0.03f, "constant-power pan ratio %.3f, not 1.414", ratio);
        }

        /* Gaussian analog noise: excess kurtosis well above uniform (-1.2) */
        {
            Program p;
            programInit(p);
            p.layer[0][L_O1_SHAPE] = SH_OFF;
            p.layer[0][L_NOISE] = 64;
            const auto x = noteSamples(p, 57);
            double m2 = 0.0, m4 = 0.0;
            for (float v : x) {
                double v2 = (double)v * (double)v;
                m2 += v2;
                m4 += v2 * v2;
            }
            m2 /= (double)x.size();
            m4 /= (double)x.size();
            const float exKurt = (float)(m4 / (m2 * m2) - 3.0);
            std::printf("  Gaussian noise excess kurtosis: %+.2f (uniform is -1.20)\n", exKurt);
            CHECK(exKurt > -0.6f, "noise excess kurtosis %+.2f looks uniform", exKurt);
        }

        /* analog summing bus glue: linear below knee, gently compressed above */
        {
            float lo = busSat(0.25f), hi = busSat(0.75f);
            CHECK(std::fabs(lo - 0.25f) < 1e-6f && hi < 0.75f && hi > 0.55f,
                  "busSat: 0.25->%.5f, 0.75->%.3f", lo, hi);
        }
    }
    /* the real-time factor of UNISON 24 at 48 kHz in each QUALITY */
    for (int q = 0; q < 2; q++) {
        Engine e;
        e.prepare(48000.0);
        e.setQuality(q);
        Program p;
        programInit(p);
        p.layer[0][L_O2_SHAPE] = p.layer[0][L_O1_SHAPE];
        p.layer[0][L_OSC_MIX] = 64;
        p.layer[0][L_UNISON] = 1;
        p.layer[0][L_UNI_MODE] = 23;
        p.layer[0][L_UNI_DETUNE] = 8;
        p.layer[0][L_FX_ON] = 1;
        p.layer[0][L_FX_TYPE] = FX_REVERB;
        e.setProgram(p);
        e.noteOn(48, 0.9f);
        auto t0 = std::chrono::steady_clock::now();
        run(e, 48000 * 10);
        double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("  CPU: UNISON 24, %s: real-time factor %.3f (%d voices)\n", q ? "HIGH" : "ECO", s / 10.0,
                    e.voicesSounding());
    }
    /* a Rev2 SysEx program (made up here, packed as a Rev2 sends it): read back into a program */
    {
        std::vector<uint8_t> raw(2046, 0);
        raw[0] = 36; raw[2] = 60; raw[4] = 4; raw[17] = 1; raw[22] = 100; raw[23] = 64; raw[32] = 200;
        raw[53] = 80; raw[65] = 11; raw[77] = 13; raw[85] = 27; raw[93] = 3; raw[115] = 10; raw[116] = 1;
        raw[124] = 16; raw[137] = 1; raw[139] = 1; raw[231] = 2; raw[232] = 64;
        raw[121] = 7; raw[208] = 5; raw[209] = 1;
        raw[28] = 100; raw[33] = 127; raw[48] = 127;            /* (audible: volume, VCA env amount, sustain) */
        const char *nm = "Test Patch";
        for (int i = 0; i < 20; i++)
            raw[235 + i] = (uint8_t)(i < 10 ? nm[i] : ' ');
        raw[140] = 30; raw[141] = 126;                           /* gated track 1: one step, then its end */
        raw[256] = 60; raw[320] = 128 + 100;                     /* poly: C4 at velocity 100, then a tie */
        raw[257] = 60 + 128; raw[321] = 128;
        raw[1024 + 22] = 7;                                      /* layer B's cutoff */
        std::vector<uint8_t> sx = {0xF0, 0x01, 0x2F, 0x02, 2, 5};
        for (size_t i = 0; i < raw.size(); i += 7) {
            uint8_t ms = 0;
            for (size_t j = 0; j < 7 && i + j < raw.size(); j++)
                ms |= (uint8_t)((raw[i + j] >> 7) << j);
            sx.push_back(ms);
            for (size_t j = 0; j < 7 && i + j < raw.size(); j++)
                sx.push_back(raw[i + j] & 0x7F);
        }
        sx.push_back(0xF7);
        std::vector<uint8_t> file = {0xF0, 0x7E, 0x00, 0x06, 0x01, 0xF7};   /* other SysEx around it */
        file.insert(file.end(), sx.begin(), sx.end());
        auto got = rev2ReadSyx(file.data(), file.size());
        CHECK(got.size() == 1, "rev2 syx: %d programs", (int)got.size());
        if (got.size() == 1) {
            const Program &p = got[0].program;
            const int16_t *A = p.layer[0];
            CHECK(got[0].bank == 2 && got[0].number == 5, "rev2 syx: place");
            CHECK(std::string(p.name) == "Test Patch", "rev2 syx: name '%s'", p.name);
            CHECK(A[L_O1_FREQ] == 36 && A[L_O1_FINE] == 60 && A[L_O1_SHAPE] == 4 && A[L_SYNC] == 1, "rev2 syx: osc");
            CHECK(A[L_CUTOFF] == 100 && A[L_RESO] == 64 && A[L_FENV_AMT] == 200, "rev2 syx: filter");
            CHECK(A[L_LFO1 + LFO_FREQ] == 80 && A[L_LFO1 + LFO_DEST] == 11, "rev2 syx: lfo");
            CHECK(A[L_MOD1 + MOD_SRC] == 13 && A[L_MOD1 + MOD_AMT] == 27 && A[L_MOD1 + MOD_DST] == 3, "rev2 syx: mod");
            CHECK(A[L_FX_ON] == 1 && A[L_FX_TYPE] == FX_REVERB, "rev2 syx: fx");
            CHECK(A[L_UNI_MODE] == UNI_CHORD && A[L_UNI_DETUNE] == 5 && A[L_PAN_MODE] == 1, "rev2 syx: unison, pan");
            CHECK(A[L_SEQ_TYPE] == ST_POLY && A[L_SEQ_ON] == 0 && A[L_FX_SYNC] == 7, "rev2 syx: poly seq off, fx sync");
            CHECK(p.prog[G_LAYER_MODE] == LM_SPLIT && p.prog[G_SPLIT_POINT] == 64, "rev2 syx: split");
            CHECK(p.layer[1][L_CUTOFF] == 7, "rev2 syx: layer B");
            CHECK(p.seq[0].gated[0][0] == 30 && p.seq[0].gated[0][1] == GSEQ_RESET, "rev2 syx: gated");
            CHECK(p.seq[0].note[0][0] == 62 && p.seq[0].vel[0][0] == 100 && p.seq[0].note[1][0] == PN_TIE &&
                      p.seq[0].length == 2, "rev2 syx: poly seq");
            Engine e;
            e.prepare(48000.0);
            e.setProgram(p);
            chord(e, true);
            Stats a = run(e, 48000);
            CHECK(!a.nan && a.peak < 4.0f && a.rms > 0.001f, "rev2 syx: plays (peak %.2f rms %.4f)", a.peak, a.rms);
        }
        /* regressions: bounded otaGain, Pade tanW accuracy, hard-sync narrow pulse, 128-key cap, prepare(0) */
        {
            CHECK(std::fabs(otaGain(50.0f, 1.55f) * 50.0f) < 1.7f && std::fabs(otaGain(-50.0f, 1.55f) * -50.0f) < 1.7f,
                  "otaGain unbounded at d=+-50: %.3f", otaGain(50.0f, 1.55f) * 50.0f);
            CHECK(std::fabs(tanW(1.35f) - std::tan(1.35f)) < 1e-3f,
                  "tanW(1.35) error too large: %.5f vs %.5f", tanW(1.35f), std::tan(1.35f));
            const float *btab = blepTables();
            Osc osc;
            Wave w;
            w.set(4, 0.0f);
            double mph = 0.0;
            float maxHs = 0.0f;
            for (int i = 0; i < 4096; i++) {
                mph += 1300.0 / 44100.0;
                float rst = -1.0f;
                if (mph >= 1.0) { mph -= 1.0; rst = (float)(mph / (1300.0 / 44100.0)); }
                int wr = 0;
                float wd = 0.0f;
                float v = osc.tick(btab, w, 4700.0f / 44100.0f, rst, wr, wd);
                if (i > 512) maxHs = std::max(maxHs, std::fabs(v));
            }
            CHECK(maxHs < 0.35f, "hard-sync 1%% pulse spike %.3f", maxHs);
            Engine e;
            e.prepare(0.0);
            for (int n = 10; n < 60; n++) e.noteOn(n, 0.8f);
            for (int n = 10; n < 60; n++) e.noteOff(n);
            e.setParam(0, L_AREL, 0);
            Stats s = run(e, 22050);
            CHECK(!s.nan && e.voicesSounding() == 0, "50-key release or prepare(0): nan=%d voices=%d", s.nan, e.voicesSounding());
        }
        /* regression R2-1: slow-target ramping stays active when nFast > 0 and v.sm is not polluted by fast LFOs */
        {
            auto makeRampProg = [](bool withSilentFastLfo) {
                Program p;
                programInit(p);
                p.layer[0][L_O1_SHAPE] = SH_SAW;
                p.layer[0][L_O2_SHAPE] = SH_OFF;
                p.layer[0][L_SUB] = 0;
                p.layer[0][L_OSC_MIX] = 0;
                p.layer[0][L_CUTOFF] = 0;
                p.layer[0][L_RESO] = 0;
                p.layer[0][L_FENV_AMT] = 127;
                p.layer[0][L_AATT] = 0;
                p.layer[0][L_ASUS] = 127;
                p.layer[0][L_SLOP] = 0;
                p.layer[0][L_O1_RESET] = 1;
                p.layer[0][L_PB_RANGE] = 7;
                if (withSilentFastLfo) {
                    p.layer[0][L_LFO1 + LFO_AMT] = 1;
                    p.layer[0][L_LFO1 + LFO_DEST] = MD_OSC2_SHAPE;
                }
                return p;
            };
            Engine eSlow, eFast;
            eSlow.prepare(44100.0);
            eFast.prepare(44100.0);
            eSlow.setProgram(makeRampProg(false));
            eFast.setProgram(makeRampProg(true));
            eSlow.noteOn(60, 1.0f);
            eFast.noteOn(60, 1.0f);
            std::vector<float> sL(1024), sR(1024), fL(1024), fR(1024);
            eSlow.render(sL.data(), sR.data(), 1024);
            eFast.render(fL.data(), fR.data(), 1024);
            eSlow.setParam(0, L_CUTOFF, 120);
            eFast.setParam(0, L_CUTOFF, 120);
            eSlow.bend(1.0f);
            eFast.bend(1.0f);
            eSlow.render(sL.data(), sR.data(), 1024);
            eFast.render(fL.data(), fR.data(), 1024);
            float maxDiff = 0.0f;
            for (int i = 0; i < 1024; i++)
                maxDiff = std::max(maxDiff, std::fabs(fL[i] - sL[i]));
            CHECK(maxDiff < 1e-4f, "R2-1 slow ramp bypassed when nFast>0: maxDiff=%.6f", maxDiff);

            auto makeLfoOffProg = [](int lfoAmt) {
                Program p;
                programInit(p);
                p.layer[0][L_O1_SHAPE] = SH_TRI;
                p.layer[0][L_O2_SHAPE] = SH_OFF;
                p.layer[0][L_OSC_MIX] = 0;
                p.layer[0][L_CUTOFF] = 127;
                p.layer[0][L_RESO] = 0;
                p.layer[0][L_FENV_AMT] = 127;
                p.layer[0][L_AATT] = 0;
                p.layer[0][L_ASUS] = 127;
                p.layer[0][L_SLOP] = 0;
                p.layer[0][L_O1_RESET] = 1;
                p.layer[0][L_LFO1 + LFO_SHAPE] = LS_SQUARE;
                p.layer[0][L_LFO1 + LFO_FREQ] = 0;
                p.layer[0][L_LFO1 + LFO_KEY] = 1;
                p.layer[0][L_LFO1 + LFO_AMT] = (int16_t)lfoAmt;
                p.layer[0][L_LFO1 + LFO_DEST] = MD_OSC_MIX;
                return p;
            };
            Engine eCtrl, ePollute;
            eCtrl.prepare(44100.0);
            ePollute.prepare(44100.0);
            eCtrl.setProgram(makeLfoOffProg(0));
            ePollute.setProgram(makeLfoOffProg(127));
            eCtrl.noteOn(60, 1.0f);
            ePollute.noteOn(60, 1.0f);
            std::vector<float> cL(64), cR(64), pL(64), pR(64);
            eCtrl.render(cL.data(), cR.data(), 64);
            ePollute.render(pL.data(), pR.data(), 64);
            ePollute.setParam(0, L_LFO1 + LFO_AMT, 0);
            eCtrl.render(cL.data(), cR.data(), 16);
            ePollute.render(pL.data(), pR.data(), 16);
            float postDiff = 0.0f;
            for (int i = 0; i < 16; i++)
                postDiff = std::max(postDiff, std::fabs(pL[i] - cL[i]));
            CHECK(postDiff < 0.05f, "R2-1 v.sm polluted by fast LFO after route off: postDiff=%.4f", postDiff);
        }
        /* regression R2-2: OSC SLOP thermal offset scales linearly with vintageDriftScale */
        {
            auto measureHz = [](float scale, int voiceIdx) {
                Program p;
                programInit(p);
                p.fromP08 = false;
                p.layer[0][L_O1_SHAPE] = SH_TRI;
                p.layer[0][L_O2_SHAPE] = SH_OFF;
                p.layer[0][L_OSC_MIX] = 0;
                p.layer[0][L_CUTOFF] = 127;
                p.layer[0][L_RESO] = 0;
                p.layer[0][L_FENV_AMT] = 127;
                p.layer[0][L_AATT] = 0;
                p.layer[0][L_ASUS] = 127;
                p.layer[0][L_AENV_AMT] = 0;
                p.layer[0][L_AVEL] = 127;
                p.layer[0][L_O1_RESET] = 1;
                p.layer[0][L_SLOP] = 127;
                Engine e;
                e.prepare(48000.0);
                e.setVintageDriftScale(scale);
                e.setProgram(p);
                for (int k = 0; k < voiceIdx; k++)
                    e.noteOn(30 + k, 0.0f);
                e.noteOn(81, 1.0f);
                std::vector<float> L(2400), R(2400);
                e.render(L.data(), R.data(), 2400);
                double first = -1.0, last = -1.0;
                int crossings = 0;
                for (int i = 160; i < 2400; i++) {
                    if (L[i - 1] < 0.0f && L[i] >= 0.0f) {
                        double frac = (double)(-L[i - 1]) / (double)(L[i] - L[i - 1]);
                        double pos = (double)(i - 1) + frac;
                        if (first < 0.0)
                            first = pos;
                        else
                            last = pos;
                        crossings++;
                    }
                }
                return crossings > 1 ? 48000.0 * (double)(crossings - 1) / (last - first) : 0.0;
            };
            double bestAbs = 0.0, d03 = 0.0, d10 = 0.0, d20 = 0.0;
            for (int v = 0; v < 4; v++) {
                double h00 = measureHz(0.0f, v);
                double h03 = measureHz(0.3f, v);
                double h10 = measureHz(1.0f, v);
                double h20 = measureHz(2.0f, v);
                if (std::fabs(h10 - h00) > bestAbs) {
                    bestAbs = std::fabs(h10 - h00);
                    d03 = h03 - h00;
                    d10 = h10 - h00;
                    d20 = h20 - h00;
                }
            }
            const double r03 = bestAbs > 0.0 ? d03 / d10 : 0.0;
            const double r20 = bestAbs > 0.0 ? d20 / d10 : 0.0;
            CHECK(bestAbs > 0.2 && std::fabs(r03 - 0.3) < 0.05 && std::fabs(r20 - 2.0) < 0.1,
                  "R2-2 slop drift scaling not linear: d10=%.3f Hz r03=%.3f r20=%.3f", d10, r03, r20);
        }
        /* regression R2-4: cross-layer voice steal keeps fade on old layer and avoids stale chunk handoff */
        {
            Program p;
            programInit(p);
            p.prog[G_LAYER_MODE] = LM_SINGLE;
            p.prog[G_EDIT_B] = 0;
            for (int l = 0; l < 2; l++) {
                p.layer[l][L_O1_SHAPE] = SH_SAW;
                p.layer[l][L_O2_SHAPE] = SH_OFF;
                p.layer[l][L_OSC_MIX] = 0;
                p.layer[l][L_CUTOFF] = 127;
                p.layer[l][L_RESO] = 0;
                p.layer[l][L_FENV_AMT] = 127;
                p.layer[l][L_AATT] = 0;
                p.layer[l][L_ADEC] = 0;
                p.layer[l][L_ASUS] = 127;
                p.layer[l][L_AREL] = l == 0 ? 100 : 0;
                p.layer[l][L_SLOP] = 0;
                p.layer[l][L_PAN_MODE] = 1;
                p.layer[l][L_PAN_SPREAD] = 0;
                p.layer[l][L_MOD1 + MOD_SRC] = MS_DC;
                p.layer[l][L_MOD1 + MOD_DST] = MD_PAN;
                p.layer[l][L_MOD1 + MOD_AMT] = l == 0 ? 0 : 254;   /* A hard left, B hard right */
            }
            Engine e;
            e.prepare(48000.0);
            e.setVoices(8);
            e.setPolyLimitOverride(1);
            e.setProgram(p);
            std::vector<float> mL(512), mR(512), aL(512), aR(512), bL(512), bR(512);
            e.noteOn(48, 1.0f);
            e.renderMulti(mL.data(), mR.data(), aL.data(), aR.data(), bL.data(), bR.data(), 512);
            e.setProgramParam(G_EDIT_B, 1);
            e.noteOn(84, 1.0f);
            e.renderMulti(mL.data(), mR.data(), aL.data(), aR.data(), bL.data(), bR.data(), 512);
            float aFadeRms = 0.0f, bEarlyPeak = 0.0f;
            for (int i = 0; i < 144; i++) {
                aFadeRms += aL[i] * aL[i] + aR[i] * aR[i];
                bEarlyPeak = std::max(bEarlyPeak, std::max(std::fabs(bL[i]), std::fabs(bR[i])));
            }
            aFadeRms = std::sqrt(aFadeRms / 288.0f);
            int firstB = -1;
            for (int i = 0; i < 512; i++) {
                if (std::max(std::fabs(bL[i]), std::fabs(bR[i])) > 1e-4f) {
                    firstB = i;
                    break;
                }
            }
            CHECK(aFadeRms > 0.01f && bEarlyPeak == 0.0f,
                  "R2-4 cross-layer fade jumped early: aFadeRms=%.4f bEarlyPeak=%.6f", aFadeRms, bEarlyPeak);
            CHECK(firstB >= 144 && std::fabs(bR[firstB]) > std::fabs(bL[firstB]) * 5.0f,
                  "R2-4 handoff chunk state stale: firstB=%d bL=%.6f bR=%.6f",
                  firstB, firstB >= 0 ? bL[firstB] : 0.0f, firstB >= 0 ? bR[firstB] : 0.0f);

            /* cancelling the pending Layer B key during Layer A fade-out keeps Layer B silent */
            Engine eCancel;
            eCancel.prepare(48000.0);
            eCancel.setVoices(8);
            eCancel.setPolyLimitOverride(1);
            eCancel.setProgram(p);
            eCancel.noteOn(48, 1.0f);
            eCancel.renderMulti(mL.data(), mR.data(), aL.data(), aR.data(), bL.data(), bR.data(), 512);
            eCancel.setProgramParam(G_EDIT_B, 1);
            eCancel.noteOn(84, 1.0f);
            eCancel.renderMulti(mL.data(), mR.data(), aL.data(), aR.data(), bL.data(), bR.data(), 64);
            eCancel.noteOff(84);
            eCancel.renderMulti(mL.data(), mR.data(), aL.data(), aR.data(), bL.data(), bR.data(), 512);
            float bCancelPeak = 0.0f;
            for (int i = 0; i < 512; i++)
                bCancelPeak = std::max(bCancelPeak, std::max(std::fabs(bL[i]), std::fabs(bR[i])));
            CHECK(bCancelPeak == 0.0f, "R2-4 cancelled pending Layer B still played: peak=%.6f", bCancelPeak);
        }

        // R2-5: smooth release tail across 10 ms windows in Single, Stack, Split, and Unison modes.
        {
            constexpr int kWin = 480;
            auto checkModeRelease = [](int layerMode, bool unisonOn) {
                Program p;
                programInit(p);
                p.prog[G_LAYER_MODE] = (int16_t)layerMode;
                p.prog[G_SPLIT_POINT] = 60;
                int l = 0;
                while (l < 2) {
                    p.layer[l][L_O1_SHAPE] = SH_SAW;
                    p.layer[l][L_O2_SHAPE] = SH_OFF;
                    p.layer[l][L_OSC_MIX] = 0;
                    p.layer[l][L_CUTOFF] = 127;
                    p.layer[l][L_RESO] = 0;
                    p.layer[l][L_FENV_AMT] = 127;
                    p.layer[l][L_AATT] = 0;
                    p.layer[l][L_ADEC] = 0;
                    p.layer[l][L_ASUS] = 127;
                    p.layer[l][L_AREL] = 42;
                    p.layer[l][L_FX_ON] = 0;
                    p.layer[l][L_UNISON] = unisonOn ? 1 : 0;
                    p.layer[l][L_UNI_MODE] = 3;
                    l++;
                }
                Engine e;
                e.prepare(48000.0);
                e.setProgram(p);
                e.noteOn(48, 1.0f);
                if (layerMode == LM_SPLIT)
                    e.noteOn(72, 1.0f);
                run(e, 12000);
                std::vector<float> wL(kWin), wR(kWin);
                auto nextWinRms = [&]() {
                    e.render(wL.data(), wR.data(), kWin);
                    double acc = 0.0;
                    int idx = 0;
                    while (idx < kWin) {
                        const double lVal = (double)wL[(size_t)idx];
                        const double rVal = (double)wR[(size_t)idx];
                        acc += 0.5 * (lVal * lVal + rVal * rVal);
                        idx++;
                    }
                    return (float)std::sqrt(acc / (double)kWin);
                };
                float prevRms = nextWinRms();
                CHECK(prevRms > 0.02f, "R2-5 mode=%d uni=%d sustained RMS too low: %.5f",
                      layerMode, (int)unisonOn, prevRms);
                e.noteOff(48);
                if (layerMode == LM_SPLIT)
                    e.noteOff(72);
                bool cliff = false;
                bool steepStep = false;
                bool sawDeepTail = false;
                int w = 0;
                while (w < 180) {
                    const float curRms = nextWinRms();
                    if (prevRms > 0.012589f && curRms < 3.1623e-5f)
                        cliff = true;
                    if (prevRms > 1e-3f && curRms < prevRms * 0.316f)
                        steepStep = true;
                    if (curRms > 0.0f && curRms < 5e-4f)
                        sawDeepTail = true;
                    prevRms = curRms;
                    w++;
                }
                CHECK(!cliff && !steepStep, "R2-5 mode=%d uni=%d abrupt release cliff=%d steep=%d",
                      layerMode, (int)unisonOn, (int)cliff, (int)steepStep);
                CHECK(sawDeepTail, "R2-5 mode=%d uni=%d missed smooth deep tail (0 < rms < 5e-4)",
                      layerMode, (int)unisonOn);
                CHECK(e.voicesSounding() == 0 && prevRms < 1e-6f,
                      "R2-5 mode=%d uni=%d did not reach idle silence (voices=%d endRms=%.3e)",
                      layerMode, (int)unisonOn, e.voicesSounding(), prevRms);
            };
            checkModeRelease(LM_SINGLE, false);
            checkModeRelease(LM_STACK, false);
            checkModeRelease(LM_SPLIT, false);
            checkModeRelease(LM_SINGLE, true);
        }

        // PA397 hardware-calibrated contracts: < 5 ms self-oscillation onset from cold silence, diode-folder triangle
        // harmonics, low dual-saw fifth IMD, non-uniform analog unison voice gaps, and scalar vs 4-voice SIMD parity.
        {
            auto coldSelfOscRms5ms = [](int reso, int note) {
                Program p;
                programInit(p);
                p.layer[0][L_O1_SHAPE] = SH_OFF;
                p.layer[0][L_O2_SHAPE] = SH_OFF;
                p.layer[0][L_NOISE] = 0;
                p.layer[0][L_CUTOFF] = 45;
                p.layer[0][L_KEYAMT] = 64;
                p.layer[0][L_RESO] = (int16_t)reso;
                Engine e;
                e.prepare(48000.0);
                e.setProgram(p);
                e.noteOn(note, 1.0f);
                return run(e, 240).rms;
            };
            const float onset100 = coldSelfOscRms5ms(100, 36);
            const float onset114 = coldSelfOscRms5ms(114, 36);
            const float onset127 = coldSelfOscRms5ms(127, 36);
            CHECK(onset100 < 1e-4f && onset114 > 0.004f && onset127 > 0.015f,
                  "PA397 4-pole cold self-oscillation 5 ms RMS out of bounds: res100=%.6f res114=%.5f res127=%.5f",
                  onset100, onset114, onset127);

            Program triP;
            programInit(triP);
            triP.layer[0][L_O1_SHAPE] = SH_TRI;
            const auto triWave = noteSamples(triP, 57);
            const float triA1 = amplitudeAt(triWave, 220.0);
            const float triH2 = 20.0f * std::log10(amplitudeAt(triWave, 440.0) / triA1);
            const float triH3 = 20.0f * std::log10(amplitudeAt(triWave, 660.0) / triA1);
            CHECK(triH2 > -48.0f && triH2 < -40.5f && triH3 > -20.4f && triH3 < -19.2f,
                  "PA397 triangle folder harmonics out of range: H2=%.2f dBc H3=%.2f dBc", triH2, triH3);

            Program fifthP;
            programInit(fifthP);
            fifthP.layer[0][L_O1_SHAPE] = SH_SAW;
            fifthP.layer[0][L_O2_SHAPE] = SH_SAW;
            fifthP.layer[0][L_O2_FREQ] = 31;
            fifthP.layer[0][L_OSC_MIX] = 64;
            fifthP.layer[0][L_CUTOFF] = 115;
            fifthP.layer[0][L_RESO] = 0;
            const auto fifthWave = noteSamples(fifthP, 48);
            const double f1 = 440.0 * std::exp2((48.0 - 69.0) / 12.0);
            const double f2 = 440.0 * std::exp2((55.0 - 69.0) / 12.0);
            const float aRef = amplitudeAt(fifthWave, f1);
            const float imd2Db = 20.0f * std::log10(amplitudeAt(fifthWave, f1 + f2) / aRef);
            const float imd3Db = 20.0f * std::log10(amplitudeAt(fifthWave, 2.0 * f1 + f2) / aRef);
            CHECK(imd2Db < -38.0f && imd3Db < -44.0f,
                  "PA397 dual-saw fifth IMD too high: IMD2=%.2f dBc IMD3=%.2f dBc", imd2Db, imd3Db);

            openam_unison::Settings sAn{2, 1.0f, 1.0f};
            openam_unison::Settings sClean{2, 0.0f, 1.0f};
            std::array<float, 8> detAn = {sAn.detune(0, 8), sAn.detune(1, 8), sAn.detune(2, 8), sAn.detune(3, 8),
                                          sAn.detune(4, 8), sAn.detune(5, 8), sAn.detune(6, 8), sAn.detune(7, 8)};
            std::array<float, 8> detCl = {sClean.detune(0, 8), sClean.detune(1, 8), sClean.detune(2, 8), sClean.detune(3, 8),
                                          sClean.detune(4, 8), sClean.detune(5, 8), sClean.detune(6, 8), sClean.detune(7, 8)};
            std::sort(detAn.begin(), detAn.end());
            std::sort(detCl.begin(), detCl.end());
            std::array<float, 8> diffAn{}, diffCl{};
            std::adjacent_difference(detAn.begin(), detAn.end(), diffAn.begin());
            std::adjacent_difference(detCl.begin(), detCl.end(), diffCl.begin());
            const auto [minAn, maxAn] = std::minmax_element(diffAn.begin() + 1, diffAn.begin() + 4);
            const auto [minCl, maxCl] = std::minmax_element(diffCl.begin() + 1, diffCl.begin() + 4);
            CHECK((*maxAn - *minAn) > 0.04f && (*maxCl - *minCl) < 1e-5f,
                  "AnalogUnison 8-voice gap spread: analog=%.4f clean=%.6f", *maxAn - *minAn, *maxCl - *minCl);

            auto checkBatchParity = [](int reso) {
                Program p1;
                programInit(p1);
                p1.layer[0][L_O1_SHAPE] = SH_SAW;
                p1.layer[0][L_O1_RESET] = 1;
                p1.layer[0][L_O2_RESET] = 1;
                p1.layer[0][L_CUTOFF] = 104;
                p1.layer[0][L_RESO] = (int16_t)reso;
                p1.layer[0][L_PGM_VOL] = 50;
                Program p4 = p1;
                p4.layer[0][L_UNISON] = 1;
                p4.layer[0][L_UNI_MODE] = 3;
                p4.layer[0][L_UNI_DETUNE] = 0;
                p4.layer[0][L_UNI_WIDTH] = 0;
                Engine e1, e4;
                e1.prepare(48000.0);
                e4.prepare(48000.0);
                e1.setVolume(0.35f);
                e4.setVolume(0.35f);
                e1.setVintageDriftScale(0.0f);
                e4.setVintageDriftScale(0.0f);
                e1.setAnalogUnison(0, 0.0f, 0.0f);
                e4.setAnalogUnison(0, 0.0f, 0.0f);
                e1.setProgram(p1);
                e4.setProgram(p4);
                e1.noteOn(48, 1.0f);
                e4.noteOn(48, 1.0f);
                std::vector<float> sL(1024), sR(1024), bL(1024), bR(1024);
                e1.render(sL.data(), sR.data(), 1024);
                e4.render(bL.data(), bR.data(), 1024);
                return std::inner_product(sL.begin(), sL.end(), bL.begin(), 0.0f,
                                          [](float a, float b) { return std::max(a, b); },
                                          [](float s, float b) { return std::fabs(2.0f * s - b); });
            };
            const float errR0 = checkBatchParity(0);
            const float errR72 = checkBatchParity(72);
            const float errR96 = checkBatchParity(96);
            CHECK(errR0 < 1e-4f && errR72 < 1e-4f && errR96 < 1e-4f,
                  "Scalar voiceChunk vs SIMD runVoiceBatch4 mismatch: r0=%.6f r72=%.6f r96=%.6f",
                  errR0, errR72, errR96);

            auto drivenFormantHz = [](int oscMix) {
                Program p;
                programInit(p);
                p.layer[0][L_O1_SHAPE] = SH_SAW;
                p.layer[0][L_O2_SHAPE] = SH_OFF;
                p.layer[0][L_O1_RESET] = 1;
                p.layer[0][L_OSC_MIX] = (int16_t)oscMix;
                p.layer[0][L_CUTOFF] = 104;
                p.layer[0][L_RESO] = 86;
                const auto wave = noteSamples(p, 24);
                const double f0 = 440.0 * std::exp2((24.0 - 69.0) / 12.0);
                const std::array<double, 5> freqs = {23.0 * f0, 24.0 * f0, 25.0 * f0, 26.0 * f0, 27.0 * f0};
                const std::array<double, 5> weights = {
                    std::pow((double)amplitudeAt(wave, freqs[0]), 4.0),
                    std::pow((double)amplitudeAt(wave, freqs[1]), 4.0),
                    std::pow((double)amplitudeAt(wave, freqs[2]), 4.0),
                    std::pow((double)amplitudeAt(wave, freqs[3]), 4.0),
                    std::pow((double)amplitudeAt(wave, freqs[4]), 4.0),
                };
                const double wSum = std::accumulate(weights.begin(), weights.end(), 1e-30);
                return std::inner_product(freqs.begin(), freqs.end(), weights.begin(), 0.0) / wSum;
            };
            const double fSoft = drivenFormantHz(119);
            const double fMid = drivenFormantHz(64);
            const double fHot = drivenFormantHz(0);
            const double pullMidCents = 1200.0 * std::log2(fMid / fSoft);
            const double pullCents = 1200.0 * std::log2(fHot / fSoft);
            CHECK(std::fabs(pullMidCents) < 35.0 && std::fabs(pullCents) < 35.0,
                  "PA397 4-pole resonant formant pulled mid=%.2f hot=%.2f cents under +24 dB input drive (soft=%.1f Hz hot=%.1f Hz)",
                  pullMidCents, pullCents, fSoft, fHot);

            // High-frequency 4-pole OTA GBW phase lag lowers the Hopf threshold above 2 kHz (RESO 106 sings at
            // ~3 kHz while staying silent at ~370 Hz, and RESO 101 remains sub-Hopf at both frequencies).
            auto zeroInHopfRms = [](int cutoff, int reso) {
                Program p;
                programInit(p);
                p.layer[0][L_O1_SHAPE] = SH_OFF;
                p.layer[0][L_O2_SHAPE] = SH_OFF;
                p.layer[0][L_NOISE] = 0;
                p.layer[0][L_CUTOFF] = (int16_t)cutoff;
                p.layer[0][L_KEYAMT] = 0;
                p.layer[0][L_RESO] = (int16_t)reso;
                Engine e;
                e.prepare(48000.0);
                e.setProgram(p);
                e.noteOn(60, 1.0f);
                run(e, 4800);
                return run(e, 9600).rms;
            };
            const float lfR101 = zeroInHopfRms(90, 101);
            const float lfR106 = zeroInHopfRms(90, 106);
            const float hfR101 = zeroInHopfRms(126, 101);
            const float hfR106 = zeroInHopfRms(126, 106);
            CHECK(lfR101 < 1e-4f && lfR106 < 1e-4f && hfR101 < 1e-4f && hfR106 > 0.004f,
                  "PA397 HF GBW Hopf shift out of bounds: lf101=%.6f lf106=%.6f hf101=%.6f hf106=%.5f",
                  lfR101, lfR106, hfR101, hfR106);

            // Fast swept-cutoff 4-pole substep g(t) interpolation and VCA attack pedestal keep scalar vs 4-voice SIMD parity.
            auto sweptBatchParity = [](int cutoff, int reso, int fenvDelta) {
                Program p1;
                programInit(p1);
                p1.layer[0][L_O1_SHAPE] = SH_SAW;
                p1.layer[0][L_O1_RESET] = 1;
                p1.layer[0][L_O2_RESET] = 1;
                p1.layer[0][L_CUTOFF] = (int16_t)cutoff;
                p1.layer[0][L_RESO] = (int16_t)reso;
                p1.layer[0][L_FENV_AMT] = (int16_t)(127 + fenvDelta);
                p1.layer[0][L_FATT] = 0;
                p1.layer[0][L_FDEC] = 18;
                p1.layer[0][L_FSUS] = 0;
                p1.layer[0][L_PGM_VOL] = 50;
                Program p4 = p1;
                p4.layer[0][L_UNISON] = 1;
                p4.layer[0][L_UNI_MODE] = 3;
                p4.layer[0][L_UNI_DETUNE] = 0;
                p4.layer[0][L_UNI_WIDTH] = 0;
                Engine e1, e4;
                e1.prepare(48000.0);
                e4.prepare(48000.0);
                e1.setVolume(0.35f);
                e4.setVolume(0.35f);
                e1.setVintageDriftScale(0.0f);
                e4.setVintageDriftScale(0.0f);
                e1.setAnalogUnison(0, 0.0f, 0.0f);
                e4.setAnalogUnison(0, 0.0f, 0.0f);
                e1.setProgram(p1);
                e4.setProgram(p4);
                e1.noteOn(36, 1.0f);
                e4.noteOn(36, 1.0f);
                std::vector<float> sL(1536), sR(1536), bL(1536), bR(1536);
                e1.render(sL.data(), sR.data(), 1536);
                e4.render(bL.data(), bR.data(), 1536);
                return std::inner_product(sL.begin(), sL.end(), bL.begin(), 0.0f,
                                          [](float a, float b) { return std::max(a, b); },
                                          [](float s, float b) { return std::fabs(2.0f * s - b); });
            };
            const float swChirp = sweptBatchParity(62, 96, 78);
            const float swHopfCross = sweptBatchParity(74, 106, 78);
            const float swDown = sweptBatchParity(124, 88, -64);
            CHECK(swChirp < 1e-4f && swHopfCross < 1e-4f && swDown < 1e-4f,
                  "Swept-cutoff scalar vs SIMD mismatch: chirp=%.6f hopf=%.6f down=%.6f",
                  swChirp, swHopfCross, swDown);

            // Pin-6 capacitive hard-sync over-discharge (~-14.5 % phase) excites flat master-period sub-harmonics
            // (~-13.5 dBc H1..H3) even at an exact 4:1 integer slave-to-master frequency ratio.
            Program sync4;
            programInit(sync4);
            sync4.layer[0][L_O1_SHAPE] = SH_SAW;
            sync4.layer[0][L_O1_FREQ] = 48;
            sync4.layer[0][L_O2_SHAPE] = SH_SAW;
            sync4.layer[0][L_O2_FREQ] = 24;
            sync4.layer[0][L_SYNC] = 1;
            sync4.layer[0][L_SLOP] = 0;
            const auto syncWave = noteSamples(sync4, 48);
            const double fMaster = 440.0 * std::exp2((48.0 - 69.0) / 12.0);
            const float aH4 = amplitudeAt(syncWave, 4.0 * fMaster);
            const float syncH1Db = 20.0f * std::log10(amplitudeAt(syncWave, fMaster) / aH4);
            const float syncH2Db = 20.0f * std::log10(amplitudeAt(syncWave, 2.0 * fMaster) / aH4);
            const float syncH3Db = 20.0f * std::log10(amplitudeAt(syncWave, 3.0 * fMaster) / aH4);
            CHECK(syncH1Db > -17.0f && syncH1Db < -9.5f && syncH2Db > -16.5f && syncH2Db < -9.5f
                      && syncH3Db > -17.0f && syncH3Db < -9.5f,
                  "4:1 hard-sync over-discharge sub-harmonics out of range: H1=%.2f H2=%.2f H3=%.2f dBc",
                  syncH1Db, syncH2Db, syncH3Db);
        }
    }
    std::printf(fails ? "%d FAILED\n" : "all passed\n", fails);
    return fails ? 1 : 0;
}
