#include "ui/Pug.h"

#include "ui/Anim.h"

#include <cmath>
#include <initializer_list>

namespace ui {
namespace {

constexpr float kPi = 3.14159265358979f;

// Unit-space -> screen transform (unit space: head ~1.0 wide, y down).
struct Xf
{
    ImVec2 c;
    float  s, cs, sn, sy;
    ImVec2 operator()(float x, float y) const
    {
        y *= sy;
        float rx = x * cs - y * sn;
        float ry = x * sn + y * cs;
        return ImVec2(c.x + rx * s, c.y + ry * s);
    }
    ImVec2 R(float rx, float ry) const { return ImVec2(rx * s, ry * s * sy); }
};

ImU32 C(const ImVec4& v, float alpha) { return ImGui::ColorConvertFloat4ToU32(ImVec4(v.x, v.y, v.z, v.w * alpha * GlobalAlpha())); }
ImVec4 Scale(const ImVec4& v, float k) { return ImVec4(v.x * k, v.y * k, v.z * k, v.w); }
ImVec4 Lighten(const ImVec4& v, float k) { return ImVec4(v.x + (1 - v.x) * k, v.y + (1 - v.y) * k, v.z + (1 - v.z) * k, v.w); }

void Ellipse(ImDrawList* dl, const Xf& x, float cx, float cy, float rx, float ry, ImU32 col, float rot = 0.0f)
{
    float angle = std::atan2(x.sn, x.cs) + rot;
    dl->AddEllipseFilled(x(cx, cy), x.R(rx, ry), col, angle, 0);
}

void Bezier(ImDrawList* dl, const Xf& x, float x0, float y0, float x1, float y1, float x2, float y2, float x3, float y3, ImU32 col, float th)
{
    dl->AddBezierCubic(x(x0, y0), x(x1, y1), x(x2, y2), x(x3, y3), col, th * x.s, 0, ImDrawFlags_AALineEnds);
}

void EyeArc(ImDrawList* dl, const Xf& x, float cx, float cy, float w, float h, ImU32 col, float th)
{
    // h < 0 draws an inverted arc ("^"), h > 0 a "u".
    Bezier(dl, x, cx - w, cy, cx - w * 0.45f, cy + h, cx + w * 0.45f, cy + h, cx + w, cy, col, th);
}

void Ear(ImDrawList* dl, const Xf& x, float side, float wiggle, const PugColors& c, float alpha)
{
    // Points for the right ear; mirrored with 'side' = -1.
    const float ax = 0.25f, ay = -0.35f;
    float a = wiggle * 0.28f * side;
    float ca = std::cos(a), sa = std::sin(a);
    auto P = [&](float px, float py) {
        float dx = px - ax, dy = py - ay;
        float rx = ax + dx * ca - dy * sa;
        float ry = ay + dx * sa + dy * ca;
        return x(rx * side, ry);
    };
    dl->PathClear();
    dl->PathLineTo(P(0.25f, -0.35f));
    dl->PathBezierCubicCurveTo(P(0.33f, -0.45f), P(0.46f, -0.43f), P(0.52f, -0.33f));
    dl->PathBezierCubicCurveTo(P(0.59f, -0.24f), P(0.60f, -0.13f), P(0.55f, -0.07f));
    dl->PathBezierCubicCurveTo(P(0.48f, -0.10f), P(0.40f, -0.19f), P(0.33f, -0.24f));
    dl->PathBezierCubicCurveTo(P(0.29f, -0.27f), P(0.26f, -0.31f), P(0.25f, -0.35f));
    // Concave fills are not anti-aliased: stroke the outline with a thin line to smooth it.
    {
        ImVector<ImVec2> outline = dl->_Path;
        dl->PathFillConcave(C(c.ear, alpha));
        dl->AddPolyline(outline.Data, outline.Size, C(c.ear, alpha), 1.0f, ImDrawFlags_Closed);
    }
    // fold highlight
    dl->PathClear();
    dl->PathLineTo(P(0.36f, -0.36f));
    dl->PathBezierCubicCurveTo(P(0.45f, -0.35f), P(0.52f, -0.25f), P(0.53f, -0.14f));
    dl->PathStroke(C(Lighten(c.ear, 0.35f), alpha * 0.55f), 0.018f * x.s, ImDrawFlags_AALineEnds);
}

void Eye(ImDrawList* dl, const Xf& x, float side, const PugParams& p, float r)
{
    const float ex = 0.205f * side, ey = -0.03f;
    const ImVec4 dark(0.07f, 0.05f, 0.05f, 1.0f);
    const float a = p.alpha;
    const float th = 0.034f;

    PugMood mood = p.mood;
    if (mood == PugMood::Wink && side > 0)
        mood = PugMood::Happy; // right eye winks
    else if (mood == PugMood::Wink)
        mood = PugMood::Idle;

    if (mood == PugMood::Happy || mood == PugMood::Love)
    {
        EyeArc(dl, x, ex, ey + r * 0.25f, r * 0.85f, -r * 1.05f, C(dark, a), th);
        return;
    }
    if (mood == PugMood::Sleep)
    {
        EyeArc(dl, x, ex, ey, r * 0.8f, r * 0.75f, C(dark, a), th);
        return;
    }

    float blink = p.blink;
    if (mood == PugMood::Sniff)
        blink = std::fmax(blink, 0.45f);
    if (mood == PugMood::Surprised)
        r *= 1.15f;

    float open = 1.0f - Saturate(blink);
    if (open < 0.12f)
    {
        EyeArc(dl, x, ex, ey, r * 0.8f, r * 0.45f, C(dark, a), th);
        return;
    }
    // White of the eye peeking at the bottom (pugs have big round eyes).
    Ellipse(dl, x, ex, ey, r * 1.04f, r * 1.04f * open, C(ImVec4(0.97f, 0.95f, 0.93f, 1.0f), a * 0.9f));
    Ellipse(dl, x, ex, ey - r * 0.03f, r, r * open, C(dark, a));
    float lx = p.look.x * r * 0.24f, ly = p.look.y * r * 0.20f * open;
    if (open > 0.5f)
    {
        Ellipse(dl, x, ex + lx, ey + ly, r * 0.74f, r * 0.74f * open, C(ImVec4(0.30f, 0.19f, 0.13f, 1.0f), a));
        Ellipse(dl, x, ex + lx * 1.2f, ey + ly * 1.2f, r * 0.48f, r * 0.48f * open, C(ImVec4(0.03f, 0.02f, 0.02f, 1.0f), a));
    }
    // Sparkly highlights.
    Ellipse(dl, x, ex + lx + r * 0.30f, ey + ly - r * 0.32f * open, r * 0.30f, r * 0.30f * open, C(ImVec4(1, 1, 1, 1), a * 0.95f));
    Ellipse(dl, x, ex + lx - r * 0.34f, ey + ly + r * 0.30f * open, r * 0.12f, r * 0.12f * open, C(ImVec4(1, 1, 1, 1), a * 0.8f));
    // Upper eyelid line when partly closed.
    if (blink > 0.05f)
    {
        float ly2 = ey - r * open;
        EyeArc(dl, x, ex, ly2 + r * 0.05f, r * 1.02f, r * 0.10f, C(Scale(p.colors.furShade, 0.75f), a), 0.03f);
    }
    if (mood == PugMood::Sad)
    {
        // Worried eyebrows: inner ends raised.
        float inner = ex - side * r * 0.65f, outer = ex + side * r * 0.95f;
        Bezier(dl, x, outer, ey - r * 1.20f, outer - side * r * 0.4f, ey - r * 1.30f, inner + side * r * 0.3f, ey - r * 1.52f, inner, ey - r * 1.66f,
               C(Scale(p.colors.furShade, 0.6f), a), 0.03f);
    }
}

void Nose(ImDrawList* dl, const Xf& x, float wiggle, float alpha)
{
    float w = wiggle;
    dl->PathClear();
    dl->PathLineTo(x(-0.075f + w, 0.058f));
    dl->PathBezierCubicCurveTo(x(-0.04f + w, 0.036f), x(0.04f + w, 0.036f), x(0.075f + w, 0.058f));
    dl->PathBezierCubicCurveTo(x(0.085f + w, 0.08f), x(0.05f + w, 0.112f), x(0.02f + w, 0.122f));
    dl->PathBezierCubicCurveTo(x(0.008f + w, 0.127f), x(-0.008f + w, 0.127f), x(-0.02f + w, 0.122f));
    dl->PathBezierCubicCurveTo(x(-0.05f + w, 0.112f), x(-0.085f + w, 0.08f), x(-0.075f + w, 0.058f));
    dl->PathFillConvex(C(ImVec4(0.05f, 0.035f, 0.035f, 1.0f), alpha));
    Ellipse(dl, x, w - 0.012f, 0.062f, 0.032f, 0.011f, C(ImVec4(1, 1, 1, 1), alpha * 0.35f));
}

void Heart(ImDrawList* dl, ImVec2 c, float s, ImU32 col)
{
    dl->AddCircleFilled(ImVec2(c.x - s * 0.25f, c.y - s * 0.1f), s * 0.28f, col);
    dl->AddCircleFilled(ImVec2(c.x + s * 0.25f, c.y - s * 0.1f), s * 0.28f, col);
    dl->AddTriangleFilled(ImVec2(c.x - s * 0.51f, c.y), ImVec2(c.x + s * 0.51f, c.y), ImVec2(c.x, c.y + s * 0.55f), col);
}

} // namespace

void DrawHeart(ImDrawList* dl, ImVec2 center, float size, ImU32 col) { Heart(dl, center, size, col); }

void DrawPug(ImDrawList* dl, ImVec2 center, float size, const PugParams& p)
{
    const PugColors& c = p.colors;
    const float a = p.alpha;
    if (a <= 0.003f || size < 2.0f)
        return;

    Xf x;
    x.c = center;
    x.s = size;
    x.cs = std::cos(p.tilt);
    x.sn = std::sin(p.tilt);
    x.sy = 1.0f - p.squash * 0.12f;

    if (p.shadow)
        dl->AddEllipseFilled(ImVec2(center.x, center.y + size * 0.50f), ImVec2(size * 0.40f, size * 0.07f), C(ImVec4(0, 0, 0, 1), a * 0.13f));

    // Accessory behind the head (headphone band).
    if (p.accessory == PugAccessory::Headphones)
    {
        dl->PathClear();
        dl->PathLineTo(x(-0.50f, -0.02f));
        dl->PathBezierCubicCurveTo(x(-0.52f, -0.62f), x(0.52f, -0.62f), x(0.50f, -0.02f));
        dl->PathStroke(C(ImVec4(0.22f, 0.24f, 0.30f, 1.0f), a), 0.075f * size, ImDrawFlags_AALineEnds);
    }

    // Head: shaded chin + fur + cheeks.
    ImU32 shade = C(c.furShade, a);
    ImU32 fur = C(c.fur, a);
    Ellipse(dl, x, 0.0f, 0.06f, 0.50f, 0.42f, shade);
    Ellipse(dl, x, -0.235f, 0.20f, 0.285f, 0.235f, shade);
    Ellipse(dl, x, 0.235f, 0.20f, 0.285f, 0.235f, shade);
    Ellipse(dl, x, 0.0f, 0.02f, 0.49f, 0.41f, fur);
    Ellipse(dl, x, -0.23f, 0.16f, 0.27f, 0.23f, fur);
    Ellipse(dl, x, 0.23f, 0.16f, 0.27f, 0.23f, fur);
    Ellipse(dl, x, 0.0f, -0.19f, 0.30f, 0.15f, C(Lighten(c.fur, 0.18f), a * 0.55f));

    // Dark mask around the eyes and the muzzle.
    Ellipse(dl, x, -0.205f, -0.025f, 0.140f, 0.128f, C(c.mask, a * 0.50f), -0.25f);
    Ellipse(dl, x, 0.205f, -0.025f, 0.140f, 0.128f, C(c.mask, a * 0.50f), 0.25f);
    Ellipse(dl, x, 0.0f, 0.185f, 0.265f, 0.195f, C(c.mask, a));
    Ellipse(dl, x, 0.0f, 0.15f, 0.20f, 0.10f, C(Lighten(c.mask, 0.10f), a * 0.6f));

    // Forehead wrinkles (the most important pug feature).
    ImU32 wr = C(Scale(c.furShade, 0.72f), a * 0.85f);
    Bezier(dl, x, -0.17f, -0.25f, -0.07f, -0.33f, 0.07f, -0.33f, 0.17f, -0.25f, wr, 0.024f);
    Bezier(dl, x, -0.11f, -0.17f, -0.04f, -0.225f, 0.04f, -0.225f, 0.11f, -0.17f, wr, 0.022f);
    Bezier(dl, x, 0.0f, -0.33f, -0.012f, -0.28f, 0.012f, -0.23f, 0.0f, -0.19f, wr, 0.018f);

    // Eyes.
    Eye(dl, x, -1.0f, p, 0.105f);
    Eye(dl, x, 1.0f, p, 0.105f);

    // Tongue, nose, mouth.
    float tongue = p.tongue;
    if (p.mood == PugMood::Happy || p.mood == PugMood::Love)
        tongue = std::fmax(tongue, 0.65f);
    if (tongue > 0.01f && p.mood != PugMood::Sad && p.mood != PugMood::Surprised)
    {
        float ty = 0.205f + 0.045f * tongue;
        Ellipse(dl, x, 0.0f, ty, 0.055f, 0.04f + 0.045f * tongue, C(c.tongue, a));
        Bezier(dl, x, 0.0f, 0.18f, 0.0f, ty, 0.0f, ty + 0.01f, 0.0f, ty + 0.02f + 0.02f * tongue, C(Scale(c.tongue, 0.75f), a * 0.8f), 0.012f);
    }
    float sniff = (p.mood == PugMood::Sniff) ? std::sin(p.time * 22.0f) * 0.006f : 0.0f;
    Nose(dl, x, sniff, a);
    ImU32 mouth = C(ImVec4(0.04f, 0.025f, 0.025f, 1.0f), a * 0.9f);
    if (p.mood == PugMood::Surprised)
    {
        Ellipse(dl, x, 0.0f, 0.205f, 0.035f, 0.045f, mouth);
    }
    else if (p.mood == PugMood::Sad)
    {
        Bezier(dl, x, 0.0f, 0.125f, 0.0f, 0.15f, 0.0f, 0.16f, 0.0f, 0.17f, mouth, 0.018f);
        Bezier(dl, x, -0.10f, 0.225f, -0.07f, 0.17f, 0.07f, 0.17f, 0.10f, 0.225f, mouth, 0.018f);
    }
    else
    {
        Bezier(dl, x, 0.0f, 0.125f, 0.0f, 0.145f, 0.0f, 0.16f, 0.0f, 0.172f, mouth, 0.018f);
        Bezier(dl, x, 0.0f, 0.172f, -0.012f, 0.205f, -0.06f, 0.215f, -0.105f, 0.195f, mouth, 0.018f);
        Bezier(dl, x, 0.0f, 0.172f, 0.012f, 0.205f, 0.06f, 0.215f, 0.105f, 0.195f, mouth, 0.018f);
    }
    // Whisker dots.
    ImU32 dots = C(ImVec4(0.03f, 0.02f, 0.02f, 1.0f), a * 0.55f);
    const float wd[6][2] = { { -0.15f, 0.15f }, { -0.18f, 0.19f }, { -0.13f, 0.20f }, { 0.15f, 0.15f }, { 0.18f, 0.19f }, { 0.13f, 0.20f } };
    for (auto& d : wd)
        dl->AddCircleFilled(x(d[0], d[1]), 0.009f * size, dots);

    // Cheek blush.
    Ellipse(dl, x, -0.34f, 0.12f, 0.075f, 0.045f, C(c.blush, a * 0.28f));
    Ellipse(dl, x, 0.34f, 0.12f, 0.075f, 0.045f, C(c.blush, a * 0.28f));

    // Ears on top of the head.
    Ear(dl, x, -1.0f, p.earWiggle, c, a);
    Ear(dl, x, 1.0f, p.earWiggle, c, a);

    // Tear when sad.
    if (p.mood == PugMood::Sad)
    {
        float ty = 0.08f + std::fmod(p.time * 0.35f, 0.25f);
        Ellipse(dl, x, -0.27f, ty, 0.022f, 0.032f, C(ImVec4(0.55f, 0.80f, 1.0f, 1.0f), a * 0.85f));
    }

    // Accessories in front.
    switch (p.accessory)
    {
    case PugAccessory::Headphones:
    {
        ImVec4 cup(0.10f, 0.48f, 1.0f, 1.0f);
        for (float side : { -1.0f, 1.0f })
        {
            Ellipse(dl, x, 0.50f * side, 0.04f, 0.085f, 0.15f, C(Scale(cup, 0.7f), a));
            Ellipse(dl, x, 0.47f * side, 0.04f, 0.07f, 0.13f, C(cup, a));
            Ellipse(dl, x, 0.45f * side, -0.02f, 0.025f, 0.05f, C(ImVec4(1, 1, 1, 1), a * 0.35f));
        }
        break;
    }
    case PugAccessory::Doctor:
    {
        // Head mirror (the classic doctor's reflector) on a white band.
        Bezier(dl, x, -0.47f, -0.12f, -0.30f, -0.40f, 0.30f, -0.40f, 0.47f, -0.12f, C(ImVec4(0.96f, 0.96f, 0.98f, 1.0f), a), 0.045f);
        ImVec2 m = x(-0.12f, -0.33f);
        dl->AddCircleFilled(m, 0.115f * size, C(ImVec4(0.72f, 0.76f, 0.82f, 1.0f), a));
        dl->AddCircleFilled(m, 0.09f * size, C(ImVec4(0.90f, 0.93f, 0.97f, 1.0f), a));
        dl->AddCircleFilled(m, 0.025f * size, C(ImVec4(0.30f, 0.32f, 0.38f, 1.0f), a));
        dl->AddCircleFilled(ImVec2(m.x - 0.03f * size, m.y - 0.035f * size), 0.02f * size, C(ImVec4(1, 1, 1, 1), a * 0.9f));
        break;
    }
    case PugAccessory::PartyHat:
    {
        ImVec2 b0 = x(-0.15f, -0.36f), b1 = x(0.15f, -0.36f), tip = x(0.03f, -0.80f);
        dl->AddTriangleFilled(b0, b1, tip, C(ImVec4(0.98f, 0.36f, 0.55f, 1.0f), a));
        dl->AddLine(x(-0.09f, -0.48f), x(0.11f, -0.48f), C(ImVec4(1.0f, 0.88f, 0.35f, 1.0f), a), 0.03f * size);
        dl->AddLine(x(-0.04f, -0.62f), x(0.08f, -0.62f), C(ImVec4(0.45f, 0.85f, 1.0f, 1.0f), a), 0.03f * size);
        dl->AddCircleFilled(tip, 0.045f * size, C(ImVec4(1.0f, 0.88f, 0.35f, 1.0f), a));
        break;
    }
    case PugAccessory::Nightcap:
    {
        dl->PathClear();
        dl->PathLineTo(x(-0.30f, -0.33f));
        dl->PathBezierCubicCurveTo(x(-0.25f, -0.70f), x(0.30f, -0.75f), x(0.58f, -0.52f));
        dl->PathBezierCubicCurveTo(x(0.40f, -0.50f), x(0.30f, -0.42f), x(0.30f, -0.33f));
        ImVector<ImVec2> outline = dl->_Path;
        dl->PathFillConcave(C(ImVec4(0.36f, 0.42f, 0.86f, 1.0f), a));
        dl->AddPolyline(outline.Data, outline.Size, C(ImVec4(0.36f, 0.42f, 0.86f, 1.0f), a), 1.0f, ImDrawFlags_Closed);
        dl->AddLine(x(-0.32f, -0.33f), x(0.32f, -0.33f), C(ImVec4(0.96f, 0.96f, 1.0f, 1.0f), a), 0.07f * size, ImDrawFlags_AALineEnds);
        dl->AddCircleFilled(x(0.60f, -0.51f), 0.06f * size, C(ImVec4(0.96f, 0.96f, 1.0f, 1.0f), a));
        break;
    }
    default:
        break;
    }

    // Sleeping Zzz and love hearts float above the head.
    if (p.mood == PugMood::Sleep)
    {
        ImFont* f = ImGui::GetFont();
        for (int i = 0; i < 3; i++)
        {
            float t = std::fmod(p.time * 0.45f + i / 3.0f, 1.0f);
            ImVec2 zp = x(0.30f + t * 0.32f, -0.42f - t * 0.45f);
            float fs = size * (0.10f + 0.10f * t);
            dl->AddText(f, fs, zp, C(ImVec4(0.30f, 0.38f, 0.75f, 1.0f), a * (1.0f - t) * 0.9f), "z");
        }
    }
    if (p.mood == PugMood::Love)
    {
        for (int i = 0; i < 3; i++)
        {
            float t = std::fmod(p.time * 0.40f + i / 3.0f, 1.0f);
            ImVec2 hp = x(-0.35f + i * 0.35f + std::sin((t + i) * 6.0f) * 0.04f, -0.45f - t * 0.40f);
            Heart(dl, hp, size * 0.10f, C(ImVec4(1.0f, 0.36f, 0.50f, 1.0f), a * (1.0f - t)));
        }
    }
    if (p.mood == PugMood::Sniff)
    {
        ImU32 lc = C(Scale(c.mask, 1.0f), a * 0.45f);
        for (int i = 0; i < 3; i++)
        {
            float t = std::fmod(p.time * 1.6f + i / 3.0f, 1.0f);
            float sx = 0.14f + t * 0.10f;
            dl->AddLine(x(sx, 0.05f - i * 0.03f), x(sx + 0.05f, 0.03f - i * 0.04f), lc, 0.012f * size, ImDrawFlags_AALineEnds);
            dl->AddLine(x(-sx, 0.05f - i * 0.03f), x(-sx - 0.05f, 0.03f - i * 0.04f), lc, 0.012f * size, ImDrawFlags_AALineEnds);
        }
    }
}

void DrawPugPaws(ImDrawList* dl, ImVec2 center, float size, const PugColors& c, float alpha, float wave)
{
    for (int i = 0; i < 2; i++)
    {
        float side = i == 0 ? -1.0f : 1.0f;
        float lift = (i == 1) ? wave : 0.0f;
        ImVec2 pc(center.x + side * size * 0.22f, center.y - lift * size * 0.10f);
        ImVec2 r(size * 0.13f, size * 0.085f);
        dl->AddEllipseFilled(ImVec2(pc.x, pc.y + size * 0.01f), r, C(c.furShade, alpha));
        dl->AddEllipseFilled(pc, ImVec2(r.x * 0.97f, r.y * 0.92f), C(c.fur, alpha));
        ImU32 toe = C(Scale(c.furShade, 0.75f), alpha * 0.8f);
        for (int t = -1; t <= 1; t++)
        {
            float tx = pc.x + t * r.x * 0.38f;
            dl->AddLine(ImVec2(tx, pc.y + r.y * 0.25f), ImVec2(tx, pc.y + r.y * 0.85f), toe, size * 0.012f, ImDrawFlags_AALineEnds);
        }
    }
}

void DrawPaw(ImDrawList* dl, ImVec2 c, float s, ImU32 col, float angle)
{
    float cs = std::cos(angle), sn = std::sin(angle);
    auto P = [&](float x, float y) { return ImVec2(c.x + (x * cs - y * sn) * s, c.y + (x * sn + y * cs) * s); };
    dl->AddEllipseFilled(P(0.0f, 0.15f), ImVec2(0.30f * s, 0.24f * s), col, angle);
    const float toes[4][2] = { { -0.34f, -0.10f }, { -0.12f, -0.30f }, { 0.12f, -0.30f }, { 0.34f, -0.10f } };
    for (auto& t : toes)
        dl->AddEllipseFilled(P(t[0], t[1]), ImVec2(0.11f * s, 0.14f * s), col, angle);
}

void DrawPawSignal(ImDrawList* dl, ImVec2 min, float h, int level, ImU32 on, ImU32 off)
{
    float x = min.x;
    for (int i = 0; i < 4; i++)
    {
        float s = h * (0.55f + 0.15f * i);
        ImVec2 c(x + s * 0.5f, min.y + h - s * 0.5f);
        DrawPaw(dl, c, s, i < level ? on : off, -0.15f);
        x += s * 0.92f;
    }
}

void PugMascot::Update(ImVec2 center, float size, bool followMouse)
{
    float dt = Dt();
    // Blinking.
    if (blinkPhase >= 0.0f)
    {
        blinkPhase += dt / 0.17f;
        if (blinkPhase >= 1.0f)
            blinkPhase = -1.0f;
        MarkAnimating();
    }
    else
    {
        blinkTimer -= dt;
        if (blinkTimer <= 0.0f)
        {
            blinkPhase = 0.0f;
            seed = seed * 1664525u + 1013904223u;
            blinkTimer = 2.2f + (float)(seed % 3000u) / 1000.0f;
        }
    }
    // Gaze follows the mouse.
    ImVec2 target(0, 0);
    if (followMouse && ImGui::IsMousePosValid())
    {
        ImVec2 m = ImGui::GetIO().MousePos;
        float dx = (m.x - center.x) / (size * 2.5f), dy = (m.y - center.y) / (size * 2.5f);
        float len = std::sqrt(dx * dx + dy * dy);
        if (len > 1.0f) { dx /= len; dy /= len; }
        target = ImVec2(dx, dy);
    }
    float k = 1.0f - std::exp(-10.0f * dt);
    look.x += (target.x - look.x) * k;
    look.y += (target.y - look.y) * k;
    // Ear and bounce springs.
    float ea = -180.0f * ear - 9.0f * earVel;
    earVel += ea * dt;
    ear += earVel * dt;
    float ba = -220.0f * bounce - 12.0f * bounceVel;
    bounceVel += ba * dt;
    bounce += bounceVel * dt;
    if (std::fabs(ear) > 0.002f || std::fabs(bounce) > 0.002f)
        MarkAnimating();
}

void PugMascot::Poke()
{
    earVel += 9.0f;
    bounceVel += 6.0f;
}

float PugMascot::Blink() const
{
    if (blinkPhase < 0.0f)
        return 0.0f;
    return std::sin(blinkPhase * kPi);
}

void PugMascot::Fill(PugParams& p) const
{
    p.blink = std::fmax(p.blink, Blink());
    p.look = look;
    p.earWiggle += ear;
    p.squash += bounce;
    p.time = Time();
}

PugColors AvatarColors(unsigned hash)
{
    return PugColorsFor((PugTheme)(hash % (unsigned)PugTheme::Count));
}

} // namespace ui
