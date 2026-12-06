#include "ui/Widgets.h"

#include "imgui_internal.h"
#include "Sound.h"
#include "ui/Anim.h"
#include "ui/Fonts.h"
#include "ui/Icons.h"
#include "ui/Pug.h"
#include "ui/Theme.h"

#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>

namespace ui {

// ---------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------

ImVec2 TextSize(ImFont* font, float size, const char* text, float wrap)
{
    const char* end = ImGui::FindRenderedTextEnd(text);
    return font->CalcTextSizeA(S(size), FLT_MAX, wrap > 0.0f ? wrap : 0.0f, text, end);
}

void DrawText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text, float wrap)
{
    const char* end = ImGui::FindRenderedTextEnd(text);
    dl->AddText(font, S(size), pos, col, text, end, wrap);
}

void DrawTextCentered(ImDrawList* dl, ImFont* font, float size, ImVec2 center, ImU32 col, const char* text, float wrap)
{
    ImVec2 ts = TextSize(font, size, text, wrap);
    if (wrap > 0.0f)
    {
        // Centre every line of wrapped text separately.
        const char* end = ImGui::FindRenderedTextEnd(text);
        float y = center.y - ts.y * 0.5f;
        const char* s = text;
        float lh = S(size) * 1.0f;
        while (s < end)
        {
            const char* lineEnd = font->CalcWordWrapPosition(S(size), s, end, wrap);
            if (lineEnd == s)
                lineEnd++;
            ImVec2 ls = font->CalcTextSizeA(S(size), FLT_MAX, 0.0f, s, lineEnd);
            dl->AddText(font, S(size), ImVec2(std::floor(center.x - ls.x * 0.5f), std::floor(y)), col, s, lineEnd);
            y += lh;
            s = lineEnd;
            while (s < end && (*s == ' ' || *s == '\n'))
                s++;
        }
        return;
    }
    DrawText(dl, font, size, ImVec2(std::floor(center.x - ts.x * 0.5f), std::floor(center.y - ts.y * 0.5f)), col, text);
}

void TextColored(ImFont* font, float size, const ImVec4& col, const char* text, float wrap)
{
    ImGui::PushFont(font, size);
    ImGui::PushStyleColor(ImGuiCol_Text, col);
    if (wrap > 0.0f)
    {
        ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + wrap);
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
    }
    else
    {
        ImGui::TextUnformatted(text);
    }
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

const char* Ellipsize(ImFont* font, float size, const char* text, float maxWidth)
{
    static std::string buf;
    ImVec2 ts = TextSize(font, size, text);
    if (ts.x <= maxWidth)
        return text;
    const char* ell = "…";
    float ellW = TextSize(font, size, ell).x;
    buf.clear();
    const char* s = text;
    const char* end = text + std::strlen(text);
    float w = 0.0f;
    while (s < end)
    {
        unsigned int c = 0;
        int n = ImTextCharFromUtf8(&c, s, end);
        if (n <= 0)
            break;
        float cw = font->CalcTextSizeA(S(size), FLT_MAX, 0.0f, s, s + n).x;
        if (w + cw + ellW > maxWidth)
            break;
        buf.append(s, (size_t)n);
        w += cw;
        s += n;
    }
    buf += ell;
    return buf.c_str();
}

void SectionHeader(const char* icon, const char* text, const char* right)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    float h = S(24);
    const Palette& p = P();
    std::string label = icon ? (std::string(icon) + "  " + text) : std::string(text);
    DrawText(dl, fonts::Bold, fonts::kSmall, ImVec2(pos.x, pos.y + S(3)), Col(p.textDim), label.c_str());
    if (right)
    {
        ImVec2 rs = TextSize(fonts::Regular, fonts::kSmall, right);
        DrawText(dl, fonts::Regular, fonts::kSmall, ImVec2(pos.x + w - rs.x, pos.y + S(3)), Col(p.textFaint), right);
    }
    ImGui::Dummy(ImVec2(w, h));
}

bool Disclosure(const char* id, const char* icon, const char* text, bool* open, const char* rightWhenOpen)
{
    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 pos = ImGui::GetCursorScreenPos();
    float w = ImGui::GetContentRegionAvail().x;
    float h = S(28);
    const Palette& p = P();
    bool clicked = ImGui::InvisibleButton(id, ImVec2(w, h));
    bool hovered = ImGui::IsItemHovered();
    if (clicked)
    {
        *open = !*open;
        sound::Play(*open ? sound::Sfx::Open : sound::Sfx::Close, 0.5f);
    }
    if (hovered)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    float hov = Approach(ImGui::GetItemID() + 3, hovered ? 1.0f : 0.0f, 14.0f);
    if (hov > 0.01f)
        dl->AddRectFilled(ImVec2(pos.x - S(8), pos.y), ImVec2(pos.x + w + S(8), pos.y + h),
                          Col(ImVec4(p.text.x, p.text.y, p.text.z, 0.05f * hov)), S(10));
    float rot = Approach(ImGui::GetItemID() + 5, *open ? 1.0f : 0.0f, 14.0f);
    std::string label = icon ? (std::string(icon) + "  " + text) : std::string(text);
    DrawText(dl, fonts::Bold, fonts::kSmall, ImVec2(pos.x, pos.y + S(5)), Col(hovered ? p.text : p.textDim), label.c_str());
    // Chevron turns from "right" to "down".
    ImVec2 cc(pos.x + w - S(8), pos.y + h * 0.5f);
    float a = rot * 1.5707963f, r = S(4.5f);
    ImVec2 dir(std::cos(a), std::sin(a)), nrm(-dir.y, dir.x);
    ImVec2 tip(cc.x + dir.x * r * 0.6f, cc.y + dir.y * r * 0.6f);
    ImVec2 b1(cc.x - dir.x * r * 0.6f + nrm.x * r, cc.y - dir.y * r * 0.6f + nrm.y * r);
    ImVec2 b2(cc.x - dir.x * r * 0.6f - nrm.x * r, cc.y - dir.y * r * 0.6f - nrm.y * r);
    dl->AddPolyline(std::array<ImVec2, 3>{ b1, tip, b2 }.data(), 3, Col(p.textDim), S(1.8f));
    if (rightWhenOpen && *open)
    {
        ImVec2 rs = TextSize(fonts::Regular, fonts::kSmall, rightWhenOpen);
        DrawText(dl, fonts::Regular, fonts::kSmall, ImVec2(pos.x + w - S(24) - rs.x, pos.y + S(5)), Col(p.textFaint), rightWhenOpen);
    }
    return *open;
}

void Tooltip(const char* text)
{
    if (!text || !*text)
        return;
    if (!ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled))
        return;
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(S(12), S(8)));
    if (ImGui::BeginTooltip())
    {
        GlassWindowBackground(DialogMaterial(), S(12));
        ImGui::PushFont(fonts::Regular, fonts::kSmall);
        ImGui::PushTextWrapPos(S(320));
        ImGui::TextUnformatted(text);
        ImGui::PopTextWrapPos();
        ImGui::PopFont();
        ImGui::EndTooltip();
    }
    ImGui::PopStyleVar();
}

void InfoRow(const char* label, const char* value, float labelWidth)
{
    const Palette& p = P();
    ImGui::PushFont(fonts::Regular, fonts::kSmall);
    ImGui::PushStyleColor(ImGuiCol_Text, p.textDim);
    ImGui::TextUnformatted(label);
    ImGui::PopStyleColor();
    ImGui::SameLine(labelWidth);
    ImGui::PushStyleColor(ImGuiCol_Text, p.text);
    ImGui::PushTextWrapPos(0.0f);
    ImGui::TextUnformatted(value);
    ImGui::PopTextWrapPos();
    ImGui::PopStyleColor();
    if (ImGui::IsItemHovered())
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    if (ImGui::IsItemClicked())
        ImGui::SetClipboardText(value);
    ImGui::PopFont();
}

// ---------------------------------------------------------------------------
// Glass surfaces
// ---------------------------------------------------------------------------

void Card(const ImVec2& min, const ImVec2& max, float alpha, float rounding)
{
    glass::Panel(ImGui::GetWindowDrawList(), min, max, rounding >= 0.0f ? rounding : S(26), CardMaterial(alpha));
}

void GlassWindowBackground(const glass::Material& m, float rounding)
{
    ImGuiWindow* w = ImGui::GetCurrentWindow();
    glass::Panel(w->DrawList, w->Pos, ImVec2(w->Pos.x + w->Size.x, w->Pos.y + w->Size.y), rounding, m);
}

// ---------------------------------------------------------------------------
// Buttons
// ---------------------------------------------------------------------------

namespace {

glass::Material MaterialFor(ButtonStyle style, float alpha)
{
    const Palette& p = P();
    switch (style)
    {
    case ButtonStyle::Accent: return AccentMaterial(p.accent, alpha);
    case ButtonStyle::Danger: return AccentMaterial(p.bad, alpha);
    case ButtonStyle::Good: return AccentMaterial(p.good, alpha);
    default: return ControlMaterial(alpha);
    }
}

ImVec4 TextColorFor(ButtonStyle style)
{
    const Palette& p = P();
    switch (style)
    {
    case ButtonStyle::Accent:
    case ButtonStyle::Danger:
    case ButtonStyle::Good: return p.accentText;
    default: return p.text;
    }
}

float ButtonHeight(const ButtonOpts& o) { return S(o.small ? 34.0f : (o.large ? 54.0f : 44.0f)); }
float ButtonFont(const ButtonOpts& o) { return o.small ? fonts::kSmall : (o.large ? 19.0f : fonts::kBody); }

} // namespace

ImVec2 ButtonSize(const char* label, const ButtonOpts& o)
{
    float h = ButtonHeight(o);
    std::string text = o.icon ? (std::string(o.icon) + (label[0] && label[0] != '#' ? "  " : "") + label) : std::string(label);
    ImVec2 ts = TextSize(fonts::Bold, ButtonFont(o), text.c_str());
    float w = o.size.x > 0.0f ? o.size.x : ts.x + h * 0.9f + S(8);
    return ImVec2(w, o.size.y > 0.0f ? o.size.y : h);
}

bool Button(const char* label, const ButtonOpts& o)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;
    const ImGuiID id = window->GetID(label);
    ImVec2 size = ButtonSize(label, o);
    if (o.size.x < 0.0f)
        size.x = ImMax(ImGui::GetContentRegionAvail().x + o.size.x + 1.0f, S(40));
    ImVec2 pos = window->DC.CursorPos;
    ImRect bb(pos, ImVec2(pos.x + size.x, pos.y + size.y));
    ImGui::ItemSize(size);
    if (!ImGui::ItemAdd(bb, id))
        return false;

    if (o.disabled)
        ImGui::BeginDisabled();
    bool hovered = false, held = false;
    bool pressed = ImGui::ButtonBehavior(bb, id, &hovered, &held) && !o.disabled;
    if (o.disabled)
        ImGui::EndDisabled();
    if (pressed && !o.silent)
        sound::Play(sound::Sfx::Tap);

    float hov = Approach(id + 1, hovered && !o.disabled ? 1.0f : 0.0f, 14.0f);
    float prs = Spring(id + 2, held && !o.disabled ? 1.0f : 0.0f, 420.0f, 26.0f);
    float scale = 1.0f + 0.025f * hov - 0.05f * prs;
    ImVec2 c = bb.GetCenter();
    ImVec2 hs(size.x * 0.5f * scale, size.y * 0.5f * scale);
    ImVec2 mn(c.x - hs.x, c.y - hs.y), mx(c.x + hs.x, c.y + hs.y);

    float alpha = o.disabled ? 0.45f : 1.0f;
    ImDrawList* dl = window->DrawList;
    if (o.style == ButtonStyle::Ghost)
    {
        if (hov > 0.01f)
            dl->AddRectFilled(mn, mx, Col(P().hover, hov), hs.y);
    }
    else
    {
        glass::Material m = MaterialFor(o.style, alpha);
        m.glow = ImVec4(1, 1, 1, 0.10f * hov + 0.16f * prs);
        glass::Panel(dl, mn, mx, hs.y, m);
    }

    std::string text = o.icon ? (std::string(o.icon) + (label[0] && label[0] != '#' ? "  " : "")) : std::string();
    const char* labelEnd = ImGui::FindRenderedTextEnd(label);
    text.append(label, labelEnd);
    ImVec4 tc = TextColorFor(o.style);
    DrawTextCentered(dl, fonts::Bold, ButtonFont(o) * scale, c, Col(tc, alpha), text.c_str());

    if (o.tooltip)
        Tooltip(o.tooltip);
    if (hovered && !o.disabled)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return pressed;
}

bool IconButton(const char* id, const char* icon, float size, ButtonStyle style, const char* tooltip, bool disabled)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;
    const ImGuiID gid = window->GetID(id);
    float sz = S(size);
    ImVec2 pos = window->DC.CursorPos;
    ImRect bb(pos, ImVec2(pos.x + sz, pos.y + sz));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, gid))
        return false;
    bool hovered = false, held = false;
    if (disabled)
        ImGui::BeginDisabled();
    bool pressed = ImGui::ButtonBehavior(bb, gid, &hovered, &held) && !disabled;
    if (disabled)
        ImGui::EndDisabled();
    if (pressed)
        sound::Play(sound::Sfx::Tap, 0.8f);
    float hov = Approach(gid + 1, hovered && !disabled ? 1.0f : 0.0f, 14.0f);
    float prs = Spring(gid + 2, held && !disabled ? 1.0f : 0.0f, 420.0f, 26.0f);
    float scale = 1.0f + 0.05f * hov - 0.08f * prs;
    ImVec2 c = bb.GetCenter();
    float r = sz * 0.5f * scale;
    float alpha = disabled ? 0.45f : 1.0f;
    ImDrawList* dl = window->DrawList;
    if (style == ButtonStyle::Ghost)
    {
        if (hov > 0.01f)
            dl->AddCircleFilled(c, r, Col(P().hover, hov));
    }
    else
    {
        glass::Material m = MaterialFor(style, alpha);
        m.glow = ImVec4(1, 1, 1, 0.10f * hov + 0.16f * prs);
        m.rim = ImMin(m.rim, r * 0.8f);
        glass::Panel(dl, ImVec2(c.x - r, c.y - r), ImVec2(c.x + r, c.y + r), r, m);
    }
    DrawTextCentered(dl, fonts::Regular, size * 0.50f * scale, ImVec2(c.x, c.y), Col(TextColorFor(style), alpha), icon);
    if (tooltip)
        Tooltip(tooltip);
    if (hovered && !disabled)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return pressed;
}

// ---------------------------------------------------------------------------
// Toggle
// ---------------------------------------------------------------------------

bool Toggle(const char* id, bool* v, bool disabled)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;
    const ImGuiID gid = window->GetID(id);
    const float w = S(54), h = S(32);
    ImVec2 pos = window->DC.CursorPos;
    pos.y += ImMax(0.0f, (window->DC.CurrLineSize.y - h) * 0.5f);
    ImRect bb(pos, ImVec2(pos.x + w, pos.y + h));
    ImGui::ItemSize(ImVec2(w, h));
    if (!ImGui::ItemAdd(bb, gid))
        return false;
    bool hovered = false, held = false;
    if (disabled)
        ImGui::BeginDisabled();
    bool pressed = ImGui::ButtonBehavior(bb, gid, &hovered, &held) && !disabled;
    if (disabled)
        ImGui::EndDisabled();
    if (pressed)
    {
        *v = !*v;
        ImGui::MarkItemEdited(gid);
        sound::Play(*v ? sound::Sfx::ToggleOn : sound::Sfx::ToggleOff);
    }
    const Palette& p = P();
    float on = Spring(gid + 1, *v ? 1.0f : 0.0f, 300.0f, 24.0f, *v ? 1.0f : 0.0f);
    float vel = SpringVelocity(gid + 1);
    float grab = Approach(gid + 2, held ? 1.0f : 0.0f, 18.0f);
    float alpha = disabled ? 0.45f : 1.0f;

    ImDrawList* dl = window->DrawList;
    glass::Material track = ControlMaterial(alpha);
    ImVec4 offTint = p.dark ? ImVec4(1, 1, 1, 0.10f) : ImVec4(0.55f, 0.50f, 0.48f, 0.30f);
    ImVec4 onTint(p.good.x, p.good.y, p.good.z, 0.75f);
    track.tint = Mix(offTint, onTint, Saturate(on));
    track.shadow = 0.0f;
    glass::Panel(dl, bb.Min, bb.Max, h * 0.5f, track);

    // Knob: a white droplet that stretches while it travels and turns into a
    // clear lens while you hold it.
    float pad = S(2.5f);
    float kr = h * 0.5f - pad;
    float stretch = ImMin(std::fabs(vel) * 0.06f, 0.45f) + grab * 0.25f;
    float kw = kr * (1.0f + stretch), kh = kr * (1.0f + grab * 0.12f);
    float x0 = bb.Min.x + pad + kw, x1 = bb.Max.x - pad - kw;
    float kx = x0 + (x1 - x0) * on;
    float ky = bb.GetCenter().y;
    glass::Material knob = ControlMaterial(alpha);
    knob.tint = ImVec4(1, 1, 1, 0.92f - 0.55f * grab);
    knob.frost = 1.0f - 0.7f * grab;
    knob.refraction = 0.6f + 1.2f * grab;
    knob.rim = kh;
    knob.shadow = 0.25f;
    knob.shadowSize = S(6);
    knob.highlight = 1.3f;
    glass::Panel(dl, ImVec2(kx - kw, ky - kh), ImVec2(kx + kw, ky + kh), kh, knob);
    if (hovered && !disabled)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return pressed;
}

bool ToggleRow(const char* id, const char* label, const char* desc, bool* v, bool disabled)
{
    const Palette& p = P();
    float avail = ImGui::GetContentRegionAvail().x;
    float toggleW = S(54);
    float textW = avail - toggleW - S(16);
    ImVec2 start = ImGui::GetCursorScreenPos();
    ImGui::BeginGroup();
    TextColored(fonts::Bold, fonts::kBody, disabled ? p.textFaint : p.text, label, textW);
    if (desc && *desc)
        TextColored(fonts::Regular, fonts::kSmall, p.textDim, desc, textW);
    ImGui::EndGroup();
    float groupH = ImGui::GetItemRectSize().y;
    ImVec2 after = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(start.x + avail - toggleW, start.y + ImMax(0.0f, (groupH - S(32)) * 0.5f)));
    bool changed = Toggle(id, v, disabled);
    ImGui::SetCursorScreenPos(ImVec2(after.x, ImMax(after.y, start.y + S(32) + ImGui::GetStyle().ItemSpacing.y)));
    ImGui::Dummy(ImVec2(0, 0));
    return changed;
}

// ---------------------------------------------------------------------------
// Slider
// ---------------------------------------------------------------------------

bool Slider(const char* id, float* v, float width, bool disabled)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;
    const ImGuiID gid = window->GetID(id);
    const float h = S(32);
    if (width <= 0.0f)
        width = ImGui::GetContentRegionAvail().x;
    ImVec2 pos = window->DC.CursorPos;
    ImRect bb(pos, ImVec2(pos.x + width, pos.y + h));
    ImGui::ItemSize(bb.GetSize());
    if (!ImGui::ItemAdd(bb, gid))
        return false;
    bool hovered = false, held = false;
    if (disabled)
        ImGui::BeginDisabled();
    ImGui::ButtonBehavior(bb, gid, &hovered, &held, ImGuiButtonFlags_PressedOnClick);
    if (disabled)
        ImGui::EndDisabled();

    const Palette& p = P();
    const float kr = S(12);
    const float x0 = bb.Min.x + kr, x1 = bb.Max.x - kr;
    const float cy = bb.GetCenter().y;
    bool changed = false;
    if (held && !disabled)
    {
        float t = Saturate((ImGui::GetIO().MousePos.x - x0) / ImMax(1.0f, x1 - x0));
        if (t != *v)
        {
            *v = t;
            changed = true;
            ImGui::MarkItemEdited(gid);
        }
    }
    if (ImGui::IsItemDeactivated() && !disabled)
        sound::Play(sound::Sfx::Tap);   // hear the new volume

    float alpha = disabled ? 0.45f : 1.0f;
    float grab = Approach(gid + 1, held ? 1.0f : 0.0f, 18.0f);
    float shown = Approach(gid + 2, Saturate(*v), 22.0f, Saturate(*v));
    ImDrawList* dl = window->DrawList;
    const float th = S(8);
    glass::Material track = ControlMaterial(alpha);
    track.rim = th * 0.5f;
    track.shadow = 0.0f;
    track.tint = p.dark ? ImVec4(1, 1, 1, 0.10f) : ImVec4(0.55f, 0.50f, 0.48f, 0.25f);
    glass::Panel(dl, ImVec2(x0 - th * 0.5f, cy - th * 0.5f), ImVec2(x1 + th * 0.5f, cy + th * 0.5f), th * 0.5f, track);
    float kx = x0 + (x1 - x0) * shown;
    dl->AddRectFilled(ImVec2(x0 - th * 0.5f, cy - th * 0.5f), ImVec2(kx, cy + th * 0.5f), Col(p.accent, 0.85f * alpha), th * 0.5f);

    float r = kr * (1.0f + 0.12f * grab);
    glass::Material knob = ControlMaterial(alpha);
    knob.tint = ImVec4(1, 1, 1, 0.92f - 0.55f * grab);
    knob.frost = 1.0f - 0.7f * grab;
    knob.refraction = 0.6f + 1.2f * grab;
    knob.rim = r;
    knob.shadow = 0.25f;
    knob.shadowSize = S(6);
    knob.highlight = 1.3f;
    glass::Panel(dl, ImVec2(kx - r, cy - r), ImVec2(kx + r, cy + r), r, knob);
    if ((hovered || held) && !disabled)
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
    return changed;
}

// ---------------------------------------------------------------------------
// Search field
// ---------------------------------------------------------------------------

static void AppendUtf8(char* buf, size_t bufSize, unsigned int c)
{
    char tmp[5] = {};
    int add = ImTextCharToUtf8(tmp, c);
    size_t len = std::strlen(buf);
    if (add > 0 && len + (size_t)add < bufSize)
        std::memcpy(buf + len, tmp, (size_t)add + 1);
}

static void PopUtf8(char* buf)
{
    size_t len = std::strlen(buf);
    while (len > 0)
    {
        len--;
        if (((unsigned char)buf[len] & 0xC0) != 0x80)
            break;
    }
    buf[len] = 0;
}

bool SearchField(const char* id, char* buf, size_t bufSize, const char* hint, float width, bool focus, bool typeToSearch)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems)
        return false;
    const Palette& p = P();
    ImGui::PushID(id);
    const float h = S(44);
    ImVec2 pos = window->DC.CursorPos;
    if (width <= 0.0f)
        width = ImGui::GetContentRegionAvail().x;
    ImDrawList* dl = window->DrawList;
    ImGuiID gid = window->GetID("##field");
    ImGuiID toEndId = window->GetID("##toend");
    bool active = ImGui::GetActiveID() == gid;
    bool typedHere = false;

    // Type-to-search: keys pressed while the field isn't focused still land in it. ImGui
    // only focuses the field a frame later and drops what was typed in between, so the
    // characters are added here and the field picks them up when it activates.
    if (typeToSearch && !active && !ImGui::IsAnyItemActive() && !ImGui::IsMouseClicked(ImGuiMouseButton_Left))
    {
        ImGuiIO& io = ImGui::GetIO();
        if (!(io.KeyCtrl && !io.KeyAlt) && !io.KeySuper)
            for (int n = 0; n < io.InputQueueCharacters.Size; n++)
            {
                unsigned int c = (unsigned int)io.InputQueueCharacters[n];
                if (c < 32 || c == 127)
                    continue;
                AppendUtf8(buf, bufSize, c);
                typedHere = true;
            }
        if (buf[0] && ImGui::IsKeyPressed(ImGuiKey_Backspace))
        {
            PopUtf8(buf);
            typedHere = true;
        }
        if (typedHere)
        {
            focus = true;
            window->StateStorage.SetBool(toEndId, true);
        }
    }

    // ImGui edits its own copy of the text while the field is active. If the caller changed
    // the text meanwhile (or characters were added above), show it and put the cursor at the
    // end instead of selecting everything.
    if (active)
    {
        if (ImGuiInputTextState* st = ImGui::GetInputTextState(gid))
        {
            size_t len = std::strlen(buf);
            bool differs = (size_t)st->TextLen != len || std::memcmp(st->TextA.Data, buf, len) != 0;
            if (differs || window->StateStorage.GetBool(toEndId))
                st->ReloadUserBufAndMoveToEnd();
        }
        window->StateStorage.SetBool(toEndId, false);
    }
    float act = Approach(gid + 7, active ? 1.0f : 0.0f, 12.0f);
    glass::Material m = ControlMaterial();
    m.glow = ImVec4(p.accent.x, p.accent.y, p.accent.z, 0.10f * act);
    glass::Panel(dl, pos, ImVec2(pos.x + width, pos.y + h), h * 0.5f, m);
    DrawTextCentered(dl, fonts::Regular, fonts::kBody, ImVec2(pos.x + h * 0.55f, pos.y + h * 0.5f), Col(p.textDim), ICON_SEARCH);

    bool hasText = buf[0] != 0;
    float clearW = hasText ? h : S(14);
    float fieldX = pos.x + h * 0.95f;
    float fieldW = width - (fieldX - pos.x) - clearW;
    ImGui::PushFont(fonts::Regular, fonts::kBody);
    float fh = ImGui::GetFontSize() + S(8) * 2.0f;
    ImGui::SetCursorScreenPos(ImVec2(fieldX, pos.y + (h - fh) * 0.5f));
    ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgHovered, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_FrameBgActive, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_TextDisabled, p.textFaint);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0, S(8)));
    ImGui::SetNextItemWidth(fieldW);
    if (focus)
        ImGui::SetKeyboardFocusHere();
    bool changed = ImGui::InputTextWithHint("##field", hint, buf, bufSize) || typedHere;
    ImGui::PopStyleVar();
    ImGui::PopStyleColor(4);
    ImGui::PopFont();

    if (hasText)
    {
        ImGui::SetCursorScreenPos(ImVec2(pos.x + width - h + S(6), pos.y + S(6)));
        if (IconButton("##clear", ICON_X, (h - S(12)) / UiScale(), ButtonStyle::Ghost))
        {
            buf[0] = 0;
            changed = true;
        }
    }
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(width, h));
    ImGui::PopID();
    return changed;
}

// ---------------------------------------------------------------------------
// Segmented control
// ---------------------------------------------------------------------------

bool Segmented(const char* id, const char* const* labels, const char* const* icons, int count, int* current, float width)
{
    ImGuiWindow* window = ImGui::GetCurrentWindow();
    if (window->SkipItems || count <= 0)
        return false;
    const Palette& p = P();
    ImGui::PushID(id);
    const float h = S(40);
    if (width <= 0.0f)
        width = ImGui::GetContentRegionAvail().x;
    ImVec2 pos = window->DC.CursorPos;
    ImDrawList* dl = window->DrawList;
    glass::Material track = ControlMaterial();
    track.tint = p.dark ? ImVec4(1, 1, 1, 0.06f) : ImVec4(1, 1, 1, 0.26f);
    track.shadow = 0.0f;
    glass::Panel(dl, pos, ImVec2(pos.x + width, pos.y + h), h * 0.5f, track);

    // Segments are as wide as their labels need, and share what's left equally, so a long
    // label ("Keyboards & mice") isn't cut while a short one ("All") wastes space.
    std::vector<std::string> texts((size_t)count);
    std::vector<float> segX((size_t)count + 1), segW((size_t)count);
    float natural = 0.0f;
    for (int i = 0; i < count; i++)
    {
        texts[(size_t)i] = (icons && icons[i]) ? (std::string(icons[i]) + " " + labels[i]) : std::string(labels[i]);
        segW[(size_t)i] = TextSize(fonts::Bold, fonts::kSmall, texts[(size_t)i].c_str()).x + S(26);
        natural += segW[(size_t)i];
    }
    float extra = (width - natural) / (float)count;
    for (int i = 0; i < count; i++)
        segW[(size_t)i] = extra >= 0.0f ? segW[(size_t)i] + extra : segW[(size_t)i] * width / natural;
    segX[0] = pos.x;
    for (int i = 0; i < count; i++)
        segX[(size_t)i + 1] = segX[(size_t)i] + segW[(size_t)i];

    ImGuiID gid = window->GetID("##seg");
    float target = (float)*current;
    float x = Spring(gid, target, 320.0f, 26.0f, target);
    float vel = SpringVelocity(gid);
    float stretch = ImMin(std::fabs(vel) * 0.10f, 0.5f);
    float pad = S(3);
    // Pill between the two segments the spring is passing.
    float xc = ImClamp(x, 0.0f, (float)(count - 1));
    int i0 = (int)std::floor(xc);
    int i1 = ImMin(i0 + 1, count - 1);
    float t = xc - (float)i0;
    float c0 = segX[(size_t)i0] + segW[(size_t)i0] * 0.5f, c1 = segX[(size_t)i1] + segW[(size_t)i1] * 0.5f;
    float pcx = c0 + (c1 - c0) * t;
    float pw = (segW[(size_t)i0] + (segW[(size_t)i1] - segW[(size_t)i0]) * t) - pad * 2.0f;
    float hw = pw * 0.5f * (1.0f + stretch * 0.25f);
    float hh = (h - pad * 2.0f) * 0.5f * (1.0f - stretch * 0.12f);
    glass::Material pill = ControlMaterial();
    pill.tint = p.dark ? ImVec4(1, 1, 1, 0.18f) : ImVec4(1, 1, 1, 0.75f);
    pill.refraction = 1.2f;
    pill.shadow = p.dark ? 0.3f : 0.12f;
    pill.shadowSize = S(6);
    glass::Panel(dl, ImVec2(pcx - hw, pos.y + h * 0.5f - hh), ImVec2(pcx + hw, pos.y + h * 0.5f + hh), hh, pill);

    bool changed = false;
    for (int i = 0; i < count; i++)
    {
        float sw = segW[(size_t)i];
        ImVec2 mn(segX[(size_t)i], pos.y);
        ImGui::SetCursorScreenPos(mn);
        ImGui::PushID(i);
        if (ImGui::InvisibleButton("##s", ImVec2(sw, h)))
        {
            if (*current != i)
            {
                *current = i;
                changed = true;
                sound::Play(sound::Sfx::Tab);
            }
        }
        bool hov = ImGui::IsItemHovered();
        if (hov)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        ImGui::PopID();
        bool sel = *current == i;
        float maxW = sw - S(12);
        const char* shown = Ellipsize(fonts::Bold, fonts::kSmall, texts[(size_t)i].c_str(), maxW);
        ImVec4 tc = sel ? p.text : Mix(p.textDim, p.text, hov ? 0.5f : 0.0f);
        DrawTextCentered(dl, sel ? fonts::Bold : fonts::Regular, fonts::kSmall, ImVec2(mn.x + sw * 0.5f, pos.y + h * 0.5f), Col(tc), shown);
    }
    ImGui::SetCursorScreenPos(pos);
    ImGui::Dummy(ImVec2(width, h));
    ImGui::PopID();
    return changed;
}

// ---------------------------------------------------------------------------
// Badges & loaders
// ---------------------------------------------------------------------------

ImVec2 BadgeSize(const char* text, bool small)
{
    ImVec2 ts = TextSize(fonts::Bold, small ? 12.5f : fonts::kSmall, text);
    return ImVec2(ts.x + S(small ? 16.0f : 20.0f), S(small ? 22.0f : 26.0f));
}

void DrawBadge(ImDrawList* dl, ImVec2 pos, const char* text, const ImVec4& color, bool filled, bool small)
{
    ImVec2 sz = BadgeSize(text, small);
    ImVec2 mx(pos.x + sz.x, pos.y + sz.y);
    if (filled)
    {
        dl->AddRectFilled(pos, mx, Col(color, 0.92f), sz.y * 0.5f);
        DrawTextCentered(dl, fonts::Bold, small ? 12.5f : fonts::kSmall, ImVec2((pos.x + mx.x) * 0.5f, (pos.y + mx.y) * 0.5f), Col(ImVec4(1, 1, 1, 1)), text);
    }
    else
    {
        dl->AddRectFilled(pos, mx, Col(color, P().dark ? 0.22f : 0.16f), sz.y * 0.5f);
        ImVec4 tc = P().dark ? Mix(color, ImVec4(1, 1, 1, 1), 0.35f) : Mix(color, ImVec4(0, 0, 0, 1), 0.25f);
        DrawTextCentered(dl, fonts::Bold, small ? 12.5f : fonts::kSmall, ImVec2((pos.x + mx.x) * 0.5f, (pos.y + mx.y) * 0.5f), Col(tc), text);
    }
}

void Badge(const char* text, const ImVec4& color, bool filled)
{
    ImVec2 pos = ImGui::GetCursorScreenPos();
    ImVec2 sz = BadgeSize(text);
    DrawBadge(ImGui::GetWindowDrawList(), pos, text, color, filled);
    ImGui::Dummy(sz);
}

void PawLoader(ImDrawList* dl, ImVec2 center, float size, const ImVec4& color)
{
    // Four paw prints "walking" from left to right.
    float t = Time() * 1.8f;
    for (int i = 0; i < 4; i++)
    {
        float phase = std::fmod(t - i * 0.25f + 10.0f, 1.0f);
        float a = Saturate(1.0f - phase * 1.3f);
        float x = center.x + (i - 1.5f) * size * 0.75f;
        float y = center.y + ((i % 2) ? -size * 0.18f : size * 0.18f);
        DrawPaw(dl, ImVec2(x, y), size * 0.6f, Col(color, a), 1.57f);
    }
    MarkAnimating();
}

void RadarRings(ImDrawList* dl, ImVec2 center, float radius, const ImVec4& color, float intensity)
{
    if (intensity <= 0.01f)
        return;
    float t = Time();
    for (int i = 0; i < 3; i++)
    {
        float ph = std::fmod(t * 0.6f + i / 3.0f, 1.0f);
        float r = radius * (0.35f + ph * 0.9f);
        float a = (1.0f - ph) * 0.55f * intensity;
        dl->AddCircle(center, r, Col(color, a), 0, S(2.0f));
    }
    MarkAnimating();
}

} // namespace ui
