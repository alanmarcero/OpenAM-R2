/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (REEVES) */
#include "Render.h"
#include "Look.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <functional>
#include <thread>
#include <vector>

namespace rvart {
namespace {
struct V3 { float x, y, z; };
inline V3 nrm(V3 v) { float l = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); return { v.x / l, v.y / l, v.z / l }; }
inline float dot3(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline juce::uint8 toSrgb(float v)
{
    v = juce::jlimit(0.0f, 1.0f, v);
    v = v <= 0.0031308f ? 12.92f * v : 1.055f * std::pow(v, 1.0f / 2.4f) - 0.055f;
    return (juce::uint8)juce::jlimit(0, 255, (int)std::lround(v * 255.0f));
}
inline float sstep(float a, float b, float x) { float t = juce::jlimit(0.0f, 1.0f, (x - a) / (b - a)); return t * t * (3.0f - 2.0f * t); }
/* rows on all the cores (each row its own: the picture the same however many there are) */
void rows(int H, const std::function<void(int)> &row)
{
    std::atomic<int> next{ 0 };
    auto work = [&] { for (int y; (y = next.fetch_add(2)) < H;) for (int yy = y; yy < std::min(H, y + 2); yy++) row(yy); };
    unsigned n = juce::jlimit(1u, 12u, std::thread::hardware_concurrency());
    std::vector<std::thread> pool;
    for (unsigned i = 1; i < n; i++) pool.emplace_back(work);
    work();
    for (auto &t : pool) t.join();
}
inline juce::PixelARGB px4(V3 c, float a, float sh)   /* (the solid over its shadow, premultiplied) */
{
    auto cl = [](float v) { return juce::jlimit(0.0f, 1.0f, v); };
    a = cl(a); sh = cl(sh);
    float A = a + sh * (1.0f - a);
    if (A <= 0.0f) return juce::PixelARGB(0, 0, 0, 0);
    /* the shadow: the black steel's own black */
    float r = c.x * a + 0.004f * sh * (1.0f - a), g = c.y * a + 0.004f * sh * (1.0f - a), b = c.z * a + 0.005f * sh * (1.0f - a);
    auto s8 = [](float v) { return toSrgb(v); };
    float k = 1.0f / A;
    return juce::PixelARGB((juce::uint8)std::lround(A * 255.0f), (juce::uint8)std::lround(s8(r * k) * A),
                           (juce::uint8)std::lround(s8(g * k) * A), (juce::uint8)std::lround(s8(b * k) * A));
}

/* the knob (mm): 16 tall, its flat top 8.7 across in a 0.7 mm bevel, its body 10.1 across flaring to a 12.0 skirt;
 * seen from 1/16 in front of straight down, so its top shows 1 mm up the face */
const float H = 16.0f, TILT = 1.0f / 16.0f, R_TOP = 4.35f, R_RIM = 5.05f, R_SKIRT = 6.0f, FLARE = 3.2f, FLUTES = 36.0f;
const V3 LIGHT = nrm({-0.5f, -0.5f, 0.707f}), EYE = nrm({0.0f, TILT, 1.0f});
const V3 HALF = nrm({LIGHT.x + EYE.x, LIGHT.y + EYE.y, LIGHT.z + EYE.z});
const float LX = -0.70711f, LY = -0.70711f;   /* (the light's way across the face) */
/* an sRGB colour in linear light */
V3 linear(juce::Colour c)
{
    const auto channel = [](juce::uint8 v) {
        const float s = (float)v / 255.0f;
        if (s <= 0.04045f)
            return s / 12.92f;
        return std::pow((s + 0.055f) / 1.055f, 2.4f);
    };
    return {channel(c.getRed()), channel(c.getGreen()), channel(c.getBlue())};
}
/* the palette (reference.md section 2), linear: the body, the top, the chrome's dark and its shine */
const V3 BODY = linear(rvui::col::knob), TOP = linear(rvui::col::knobTop), CHROME = linear(rvui::col::chrome),
    SHINE = linear(rvui::col::chromeShine);

struct Sample { V3 c; bool solid; };
/* what the eye sees at (x, y) (mm from the knob's foot, on the face's plane) */
Sample sample(float x, float y, float phase, float sheen, const float *rings)
{
    const float ty = y + H * TILT, r = std::hypot(x, ty);
    if (r <= R_TOP) {
        /* the top: dark spun metal, a soft sheen offset toward the light, the light drawn out along the spinning's
         * fine rings into a faint bar through the middle */
        const float gx = x / R_TOP + 0.35f, gy = ty / R_TOP + 0.35f, d = juce::jmax(r, 1.0e-4f);
        const float across = std::fabs(-ty * LX + x * LY) / d, toward = (x * LX + ty * LY) / d;
        const float glow = std::exp(-(gx * gx + gy * gy) * 2.2f) * 0.018f;
        const float bar = std::pow(1.0f - across, 4.0f) * (0.55f + 0.45f * toward) * 0.02f;
        const float v = (glow + bar) * sheen * (0.9f + 0.2f * rings[(int)(r * 40.0f)]);
        return {{TOP.x + v, TOP.y + v, TOP.z + v * 1.03f}, true};
    }
    if (r <= R_RIM) {
        /* the bevel: polished chrome, a little rounded, so its inner edge mirrors the room above and its outer edge
         * the dark face; bright toward the light, dark away from it, a hard highlight where it faces the light */
        const float lean = 0.55f + 0.5f * (r - R_TOP) / (R_RIM - R_TOP), cx = x / r, cy = ty / r;
        const V3 n{std::sin(lean) * cx, std::sin(lean) * cy, std::cos(lean)};
        const float ne = dot3(n, EYE);
        const V3 rf{2.0f * ne * n.x - EYE.x, 2.0f * ne * n.y - EYE.y, 2.0f * ne * n.z - EYE.z};
        const float az = (rf.x * LX + rf.y * LY) / juce::jmax(1.0e-4f, std::hypot(rf.x, rf.y));
        const float room = sstep(-0.9f, 0.45f, rf.z), toward = (0.5f + 0.5f * az) * (0.5f + 0.5f * az);
        const float hot = std::pow(juce::jmax(0.0f, az), 24.0f) * sstep(-0.2f, 0.3f, rf.z);
        const float rimBounce = std::pow(juce::jmax(0.0f, -az), 4.0f) * sstep(-0.35f, 0.35f, rf.z) * 0.08f;
        const float k = (0.52f + 0.48f * toward) * (0.72f + 0.28f * room) * 1.65f;
        const float s = 0.58f * toward * (0.45f + 0.55f * room) + hot + rimBounce;
        return {{CHROME.x * k + SHINE.x * s, CHROME.y * k + SHINE.y * s, CHROME.z * k + SHINE.z * s}, true};
    }
    /* the line of sight goes from (x, yTop) to (x, y). Outside the skirt, it misses the knob */
    const float zTop = H - 0.7f, yTop = y + zTop * TILT;
    if (std::hypot(x, juce::jlimit(y, yTop, 0.0f)) > R_SKIRT)
        return {{}, false};
    /* step down to the body, then bisect. Its radius grows from R_RIM to R_SKIRT in the bottom FLARE mm */
    float lo = -1.0f;
    for (int i = 1; i <= 64 && lo < 0.0f; i++) {
        const float z = zTop * (1.0f - (float)i / 64.0f), s = 1.0f - juce::jmin(1.0f, z / FLARE);
        if (std::hypot(x, y + z * TILT) <= R_RIM + (R_SKIRT - R_RIM) * s * s)
            lo = z;
    }
    if (lo < 0.0f)
        return {{}, false};
    float hi = lo + zTop / 64.0f;
    for (int i = 0; i < 8; i++) {
        const float z = 0.5f * (lo + hi), s = 1.0f - juce::jmin(1.0f, z / FLARE);
        const bool inside = std::hypot(x, y + z * TILT) <= R_RIM + (R_SKIRT - R_RIM) * s * s;
        lo = inside ? z : lo;
        hi = inside ? hi : z;
    }
    /* the body's wall and flare at height lo: black plastic, each flute a rounded rib catching the light on its upper
     * left (the skirt's lip plain) */
    const float yb = y + lo * TILT;
    const float rb = std::hypot(x, yb), cx = x / rb, cy = yb / rb, s = 1.0f - juce::jmin(1.0f, lo / FLARE);
    const V3 wall = nrm({cx, cy, 2.0f * (R_SKIRT - R_RIM) * s / FLARE});
    const float f = std::sin(FLUTES * std::atan2(yb, x) + phase) * 0.5f * sstep(0.3f, 1.0f, lo);
    const V3 n = nrm({wall.x - cy * f, wall.y + cx * f, wall.z});
    const float k = 0.22f + 0.2f * n.z + juce::jmax(0.0f, dot3(n, LIGHT));
    const float spec = std::pow(juce::jmax(0.0f, dot3(n, HALF)), 24.0f) * 0.14f;
    return {{BODY.x * k + spec, BODY.y * k + spec, BODY.z * k + spec * 1.02f}, true};
}
} // namespace

/* Each knob rendered on the face's own pixel grid (rvui::snapped's), with a few samples a pixel each way */
void knobBody(juce::Graphics &g, juce::Point<float> c, float size)
{
    using namespace juce;
    const float reach = (R_SKIRT + 4.2f) * size;   /* (the shadow's reach) */
    const auto box = Rectangle<float>(2.0f * reach, 2.0f * reach).withCentre(c);
    if (!g.getClipBounds().toFloat().expanded(1.0f).intersects(box))
        return;
    const float dpm = g.getInternalContext().getPhysicalPixelScaleFactor();
    const int x0 = (int)std::floor((c.x - reach - rvui::X0) * dpm);
    const int y0 = (int)std::floor((c.y - reach - rvui::Y0) * dpm);
    const int w = (int)std::ceil((c.x + reach - rvui::X0) * dpm) - x0;
    const int h = (int)std::ceil((c.y + reach - rvui::Y0) * dpm) - y0;
    const int n = dpm >= 5.0f ? 2 : 3;
    /* (seeded by its face position, not by the drawing order) */
    Random rnd((int64)std::lround(c.x * 10.0f) * 100000 + std::lround(c.y * 10.0f));
    const float phase = rnd.nextFloat() * MathConstants<float>::twoPi, sheen = 0.85f + 0.3f * rnd.nextFloat();
    std::vector<float> rings((size_t)(R_TOP * 40.0f) + 1);   /* (the top's spun rings, 40 a millimetre) */
    for (auto &ring : rings)
        ring = rnd.nextFloat();
    Image img(Image::ARGB, w, h, true);
    {
        Image::BitmapData bd(img, Image::BitmapData::writeOnly);
        rows(h, [&](int py) {
            for (int px = 0; px < w; px++) {
                V3 acc{0.0f, 0.0f, 0.0f};
                float cover = 0.0f, shadow = 0.0f;
                for (int j = 0; j < n; j++)
                    for (int i = 0; i < n; i++) {
                        /* (in the knob's own millimetres) */
                        const float x = (((float)(x0 + px) + ((float)i + 0.5f) / (float)n) / dpm + rvui::X0 - c.x)
                                        / size;
                        const float y = (((float)(y0 + py) + ((float)j + 0.5f) / (float)n) / dpm + rvui::Y0 - c.y)
                                        / size;
                        const auto s = sample(x, y, phase, sheen, rings.data());
                        if (!s.solid) {
                            /* the knob's shadow on the face: soft, 1.5 mm down and to the right, and a dark seam
                             * round the skirt's foot */
                            const float drop =
                                0.55f * (1.0f - sstep(-1.5f, 1.5f, std::hypot(x - 1.06f, y - 1.06f) - R_SKIRT));
                            const float seam = 0.6f * (1.0f - sstep(0.0f, 0.6f, std::hypot(x, y) - R_SKIRT));
                            const float dark = 1.0f - (1.0f - drop) * (1.0f - seam);
                            shadow += dark;
                            continue;
                        }
                        acc = {acc.x + s.c.x, acc.y + s.c.y, acc.z + s.c.z};
                        cover += 1.0f;
                    }
                const float all = (float)(n * n);
                const V3 col = cover > 0.0f ? V3{acc.x / cover, acc.y / cover, acc.z / cover} : V3{0.0f, 0.0f, 0.0f};
                *(PixelARGB *)bd.getPixelPointer(px, py) = px4(col, cover / all, shadow / all);
            }
        });
    }
    g.setOpacity(1.0f);
    const auto at =
        AffineTransform::scale(1.0f / dpm).translated((float)x0 / dpm + rvui::X0, (float)y0 / dpm + rvui::Y0);
    g.drawImageTransformed(img, at);
}

void knobPointer(juce::Graphics &g, juce::Point<float> c, float angle, float size, bool active)
{
    const auto t = c.translated(0.0f, -H * TILT * size);   /* (the top's centre, as seen) */
    const juce::Point<float> d(std::sin(angle) * size, -std::cos(angle) * size);
    const juce::Point<float> a = t + d * 1.15f, b = t + d * 4.35f;
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.drawLine({a.translated(0.18f * size, 0.22f * size), b.translated(0.18f * size, 0.22f * size)}, 0.72f * size);
    g.setColour(active ? juce::Colours::white : rvui::col::ink);
    g.drawLine({a, b}, (active ? 0.68f : 0.60f) * size);
}

void knobFeedback(juce::Graphics &g, juce::Point<float> c, float size, bool dragging, bool encoder, float encAngle)
{
    const auto t = c.translated(0.0f, -H * TILT * size);
    const float r = (R_RIM - 0.15f) * size;
    g.setColour((dragging ? rvui::col::oled : juce::Colours::white).withAlpha(dragging ? 0.42f : 0.22f));
    g.drawEllipse(juce::Rectangle<float>(2.0f * r, 2.0f * r).withCentre(t), (dragging ? 0.45f : 0.30f) * size);
    if (!encoder)
        return;
    const juce::Point<float> d(std::sin(encAngle) * size, -std::cos(encAngle) * size);
    const auto dot = t + d * 2.9f;
    const float dia = 1.05f * size;
    g.setColour(juce::Colours::black.withAlpha(0.55f));
    g.fillEllipse(juce::Rectangle<float>(dia, dia).withCentre(dot.translated(0.12f * size, 0.14f * size)));
    g.setColour((dragging ? rvui::col::oled : rvui::col::ink).withAlpha(dragging ? 0.92f : 0.62f));
    g.fillEllipse(juce::Rectangle<float>(dia, dia).withCentre(dot));
}
} // namespace rvart
