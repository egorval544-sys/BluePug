#pragma once
// Pug colour themes: every theme is named after a pug coat colour and drives the
// wallpaper, the glass tint, the text colours and the mascot's fur.

#include "imgui.h"
#include "gfx/Glass.h"

namespace ui {

enum class PugTheme : int { Fawn = 0, Black, Apricot, Silver, Count };

struct PugColors
{
    ImVec4 fur, furShade, mask, ear, tongue, blush;
};

struct Palette
{
    bool   dark = false;
    ImVec4 text, textDim, textFaint;
    ImVec4 accent, accentText;
    ImVec4 good, bad, warn;
    ImVec4 glassTint;     // rgb + amount for big panels
    ImVec4 controlTint;   // rgb + amount for controls on top of panels
    ImVec4 hover;         // overlay for hovered rows
    ImVec4 separator;
    glass::Backdrop backdrop;
    PugColors pug;
};

void            SetTheme(PugTheme t);
PugTheme        CurrentTheme();
const Palette&  P();
const PugColors& PugColorsFor(PugTheme t);
const char*     ThemeKey(PugTheme t);   // i18n key, e.g. "set.theme.fawn"

void   ApplyImGuiStyle(float uiScale);
float  UiScale();                     // current UI scale (DPI)
inline float S(float v) { return v * UiScale(); }

// Colours for custom drawing. Col() also applies the global alpha, which
// screens use to fade in and out as a whole.
ImU32  Col(const ImVec4& c, float alphaMul = 1.0f);
void   SetGlobalAlpha(float a);
float  GlobalAlpha();
ImVec4 Mix(const ImVec4& a, const ImVec4& b, float t);
ImVec4 WithAlpha(const ImVec4& c, float a);

// Ready-made glass materials.
glass::Material CardMaterial(float alpha = 1.0f);
glass::Material BarMaterial(float alpha = 1.0f);
glass::Material ControlMaterial(float alpha = 1.0f);
glass::Material AccentMaterial(const ImVec4& color, float alpha = 1.0f);
glass::Material DialogMaterial(float alpha = 1.0f);

} // namespace ui
