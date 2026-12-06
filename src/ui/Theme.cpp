#include "ui/Theme.h"

namespace ui {
namespace {

PugTheme g_theme = PugTheme::Fawn;
float    g_scale = 1.0f;
float    g_alpha = 1.0f;

ImVec4 V(float r, float g, float b, float a = 1.0f) { return ImVec4(r, g, b, a); }

const PugColors kPugColors[(int)PugTheme::Count] = {
    // Fawn
    { V(0.94f, 0.80f, 0.63f), V(0.83f, 0.66f, 0.48f), V(0.21f, 0.16f, 0.14f), V(0.23f, 0.17f, 0.15f), V(0.97f, 0.52f, 0.60f), V(1.00f, 0.56f, 0.56f) },
    // Black
    { V(0.22f, 0.21f, 0.23f), V(0.14f, 0.13f, 0.15f), V(0.09f, 0.08f, 0.10f), V(0.07f, 0.065f, 0.08f), V(0.96f, 0.47f, 0.57f), V(0.95f, 0.47f, 0.52f) },
    // Apricot
    { V(0.96f, 0.71f, 0.46f), V(0.86f, 0.57f, 0.34f), V(0.23f, 0.15f, 0.11f), V(0.25f, 0.16f, 0.12f), V(0.97f, 0.50f, 0.58f), V(1.00f, 0.52f, 0.50f) },
    // Silver
    { V(0.84f, 0.83f, 0.82f), V(0.69f, 0.68f, 0.68f), V(0.17f, 0.16f, 0.17f), V(0.19f, 0.18f, 0.19f), V(0.96f, 0.52f, 0.60f), V(1.00f, 0.60f, 0.64f) },
};

Palette MakePalette(PugTheme t)
{
    Palette p;
    p.accent     = V(0.10f, 0.48f, 1.00f);
    p.accentText = V(1, 1, 1);
    p.good       = V(0.16f, 0.70f, 0.40f);
    p.bad        = V(0.92f, 0.27f, 0.27f);
    p.warn       = V(0.96f, 0.60f, 0.12f);
    p.pug        = kPugColors[(int)t];
    glass::Backdrop& b = p.backdrop;
    switch (t)
    {
    case PugTheme::Fawn:
        p.dark = false;
        b.top = V(0.99f, 0.84f, 0.70f);
        b.bottom = V(0.69f, 0.58f, 0.87f);
        b.blobs[0] = V(1.00f, 0.62f, 0.55f);
        b.blobs[1] = V(0.48f, 0.71f, 1.00f);
        b.blobs[2] = V(1.00f, 0.87f, 0.53f);
        b.blobs[3] = V(0.75f, 0.56f, 0.96f);
        b.pattern = V(1.0f, 1.0f, 1.0f, 0.20f);
        p.text = V(0.17f, 0.11f, 0.09f);
        p.textDim = V(0.38f, 0.29f, 0.25f);
        p.textFaint = V(0.52f, 0.43f, 0.39f);
        p.glassTint = V(1.0f, 0.98f, 0.96f, 0.30f);
        p.controlTint = V(1.0f, 1.0f, 1.0f, 0.42f);
        break;
    case PugTheme::Black:
        p.dark = true;
        b.top = V(0.11f, 0.11f, 0.21f);
        b.bottom = V(0.02f, 0.02f, 0.05f);
        b.blobs[0] = V(0.13f, 0.30f, 0.90f);
        b.blobs[1] = V(0.55f, 0.18f, 0.70f);
        b.blobs[2] = V(0.05f, 0.48f, 0.58f);
        b.blobs[3] = V(0.80f, 0.38f, 0.22f);
        b.pattern = V(1.0f, 1.0f, 1.0f, 0.06f);
        p.text = V(0.96f, 0.95f, 0.98f);
        p.textDim = V(0.76f, 0.75f, 0.82f);
        p.textFaint = V(0.56f, 0.55f, 0.62f);
        p.glassTint = V(0.07f, 0.07f, 0.11f, 0.38f);
        p.controlTint = V(1.0f, 1.0f, 1.0f, 0.10f);
        p.accent = V(0.24f, 0.57f, 1.00f);
        break;
    case PugTheme::Apricot:
        p.dark = false;
        b.top = V(1.00f, 0.79f, 0.56f);
        b.bottom = V(0.93f, 0.49f, 0.56f);
        b.blobs[0] = V(1.00f, 0.56f, 0.31f);
        b.blobs[1] = V(0.98f, 0.42f, 0.63f);
        b.blobs[2] = V(1.00f, 0.86f, 0.46f);
        b.blobs[3] = V(0.54f, 0.64f, 1.00f);
        b.pattern = V(1.0f, 1.0f, 1.0f, 0.18f);
        p.text = V(0.21f, 0.10f, 0.06f);
        p.textDim = V(0.42f, 0.25f, 0.18f);
        p.textFaint = V(0.56f, 0.38f, 0.30f);
        p.glassTint = V(1.0f, 0.97f, 0.94f, 0.30f);
        p.controlTint = V(1.0f, 1.0f, 1.0f, 0.42f);
        break;
    case PugTheme::Silver:
    default:
        p.dark = false;
        b.top = V(0.86f, 0.92f, 1.00f);
        b.bottom = V(0.60f, 0.68f, 0.86f);
        b.blobs[0] = V(0.45f, 0.70f, 1.00f);
        b.blobs[1] = V(0.76f, 0.60f, 1.00f);
        b.blobs[2] = V(0.55f, 0.95f, 0.90f);
        b.blobs[3] = V(1.00f, 0.75f, 0.80f);
        b.pattern = V(1.0f, 1.0f, 1.0f, 0.22f);
        p.text = V(0.10f, 0.12f, 0.19f);
        p.textDim = V(0.28f, 0.32f, 0.42f);
        p.textFaint = V(0.42f, 0.46f, 0.56f);
        p.glassTint = V(0.98f, 0.99f, 1.0f, 0.32f);
        p.controlTint = V(1.0f, 1.0f, 1.0f, 0.42f);
        break;
    }
    b.dark = p.dark ? 1.0f : 0.0f;
    p.hover = p.dark ? V(1, 1, 1, 0.07f) : V(1, 1, 1, 0.28f);
    p.separator = p.dark ? V(1, 1, 1, 0.10f) : V(0.25f, 0.15f, 0.10f, 0.12f);
    return p;
}

Palette g_palette = MakePalette(PugTheme::Fawn);

} // namespace

void SetTheme(PugTheme t)
{
    if ((int)t < 0 || (int)t >= (int)PugTheme::Count)
        t = PugTheme::Fawn;
    g_theme = t;
    g_palette = MakePalette(t);
    ApplyImGuiStyle(g_scale);
}

PugTheme CurrentTheme() { return g_theme; }
const Palette& P() { return g_palette; }
const PugColors& PugColorsFor(PugTheme t) { return kPugColors[(int)t % (int)PugTheme::Count]; }
float UiScale() { return g_scale; }

const char* ThemeKey(PugTheme t)
{
    switch (t)
    {
    case PugTheme::Fawn: return "set.theme.fawn";
    case PugTheme::Black: return "set.theme.black";
    case PugTheme::Apricot: return "set.theme.apricot";
    case PugTheme::Silver: return "set.theme.silver";
    default: return "set.theme.fawn";
    }
}

ImU32 Col(const ImVec4& c, float alphaMul)
{
    return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w * alphaMul * g_alpha));
}

void  SetGlobalAlpha(float a) { g_alpha = a < 0.0f ? 0.0f : (a > 1.0f ? 1.0f : a); }
float GlobalAlpha() { return g_alpha; }

ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t)
{
    return ImVec4(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
}

ImVec4 WithAlpha(const ImVec4& c, float a) { return ImVec4(c.x, c.y, c.z, a); }

void ApplyImGuiStyle(float uiScale)
{
    g_scale = uiScale;
    const Palette& p = g_palette;
    ImGuiStyle& st = ImGui::GetStyle();
    st = ImGuiStyle();
    st.WindowPadding = ImVec2(16, 16);
    st.FramePadding = ImVec2(12, 8);
    st.ItemSpacing = ImVec2(10, 10);
    st.ItemInnerSpacing = ImVec2(8, 6);
    st.ScrollbarSize = 10;
    st.GrabMinSize = 12;
    st.WindowRounding = 22;
    st.ChildRounding = 18;
    st.FrameRounding = 12;
    st.PopupRounding = 16;
    st.ScrollbarRounding = 6;
    st.GrabRounding = 10;
    st.WindowBorderSize = 0;
    st.ChildBorderSize = 0;
    st.PopupBorderSize = 0;
    st.FrameBorderSize = 0;
    st.WindowTitleAlign = ImVec2(0.5f, 0.5f);
    st.SelectableTextAlign = ImVec2(0.0f, 0.5f);
    st.ScaleAllSizes(uiScale);
    st.FontScaleDpi = uiScale;

    ImVec4* c = st.Colors;
    const ImVec4 clear(0, 0, 0, 0);
    c[ImGuiCol_Text] = p.text;
    c[ImGuiCol_TextDisabled] = p.textFaint;
    c[ImGuiCol_WindowBg] = clear;
    c[ImGuiCol_ChildBg] = clear;
    c[ImGuiCol_PopupBg] = clear;
    c[ImGuiCol_Border] = clear;
    c[ImGuiCol_BorderShadow] = clear;
    c[ImGuiCol_FrameBg] = p.dark ? ImVec4(1, 1, 1, 0.07f) : ImVec4(1, 1, 1, 0.38f);
    c[ImGuiCol_FrameBgHovered] = p.dark ? ImVec4(1, 1, 1, 0.11f) : ImVec4(1, 1, 1, 0.50f);
    c[ImGuiCol_FrameBgActive] = p.dark ? ImVec4(1, 1, 1, 0.14f) : ImVec4(1, 1, 1, 0.60f);
    c[ImGuiCol_TitleBg] = clear;
    c[ImGuiCol_TitleBgActive] = clear;
    c[ImGuiCol_TitleBgCollapsed] = clear;
    c[ImGuiCol_MenuBarBg] = clear;
    c[ImGuiCol_ScrollbarBg] = clear;
    c[ImGuiCol_ScrollbarGrab] = WithAlpha(p.text, 0.22f);
    c[ImGuiCol_ScrollbarGrabHovered] = WithAlpha(p.text, 0.35f);
    c[ImGuiCol_ScrollbarGrabActive] = WithAlpha(p.text, 0.45f);
    c[ImGuiCol_CheckMark] = p.accent;
    c[ImGuiCol_SliderGrab] = p.accent;
    c[ImGuiCol_SliderGrabActive] = p.accent;
    c[ImGuiCol_Button] = p.dark ? ImVec4(1, 1, 1, 0.08f) : ImVec4(1, 1, 1, 0.35f);
    c[ImGuiCol_ButtonHovered] = p.dark ? ImVec4(1, 1, 1, 0.14f) : ImVec4(1, 1, 1, 0.50f);
    c[ImGuiCol_ButtonActive] = p.dark ? ImVec4(1, 1, 1, 0.20f) : ImVec4(1, 1, 1, 0.65f);
    c[ImGuiCol_Header] = clear;
    c[ImGuiCol_HeaderHovered] = clear;
    c[ImGuiCol_HeaderActive] = clear;
    c[ImGuiCol_Separator] = p.separator;
    c[ImGuiCol_SeparatorHovered] = p.separator;
    c[ImGuiCol_SeparatorActive] = p.separator;
    c[ImGuiCol_ResizeGrip] = clear;
    c[ImGuiCol_ResizeGripHovered] = clear;
    c[ImGuiCol_ResizeGripActive] = clear;
    c[ImGuiCol_TextSelectedBg] = WithAlpha(p.accent, 0.35f);
    c[ImGuiCol_InputTextCursor] = p.accent;
    c[ImGuiCol_NavCursor] = WithAlpha(p.accent, 0.80f);
    c[ImGuiCol_ModalWindowDimBg] = p.dark ? ImVec4(0, 0, 0, 0.35f) : ImVec4(0.20f, 0.12f, 0.10f, 0.18f);
    c[ImGuiCol_DragDropTarget] = p.accent;
}

glass::Material CardMaterial(float alpha)
{
    const Palette& p = g_palette;
    glass::Material m;
    m.frost = 0.92f;
    m.refraction = 1.0f;
    m.rim = S(26);
    m.tint = p.glassTint;
    m.highlight = p.dark ? 0.65f : 1.0f;
    m.shadow = p.dark ? 0.38f : 0.16f;
    m.shadowSize = S(24);
    m.alpha = alpha * g_alpha;
    m.chroma = 1.0f;
    return m;
}

glass::Material BarMaterial(float alpha)
{
    glass::Material m = CardMaterial(alpha);
    m.frost = 0.82f;
    m.rim = S(16);
    m.refraction = 1.25f;
    m.shadowSize = S(18);
    return m;
}

glass::Material DialogMaterial(float alpha)
{
    glass::Material m = CardMaterial(alpha);
    m.frost = 0.96f;
    m.tint = g_palette.dark ? ImVec4(0.06f, 0.06f, 0.10f, 0.56f) : ImVec4(1.0f, 0.99f, 0.97f, 0.54f);
    m.shadow = g_palette.dark ? 0.50f : 0.28f;
    m.shadowSize = S(34);
    return m;
}

glass::Material ControlMaterial(float alpha)
{
    const Palette& p = g_palette;
    glass::Material m;
    m.frost = 1.0f;
    m.refraction = 0.7f;
    m.rim = S(10);
    m.tint = p.controlTint;
    m.highlight = p.dark ? 0.85f : 1.15f;
    m.shadow = p.dark ? 0.25f : 0.10f;
    m.shadowSize = S(8);
    m.alpha = alpha * g_alpha;
    m.chroma = 0.6f;
    return m;
}

glass::Material AccentMaterial(const ImVec4& color, float alpha)
{
    glass::Material m = ControlMaterial(alpha);
    m.tint = ImVec4(color.x, color.y, color.z, 0.62f);
    m.highlight = 1.2f;
    m.shadow = g_palette.dark ? 0.35f : 0.18f;
    m.shadowSize = S(10);
    return m;
}

} // namespace ui
