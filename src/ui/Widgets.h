#pragma once
// Liquid glass widgets built on top of Dear ImGui's item system.

#include "imgui.h"
#include "gfx/Glass.h"

namespace ui {

enum class ButtonStyle { Glass, Accent, Danger, Good, Ghost };

struct ButtonOpts
{
    const char* icon = nullptr;
    ButtonStyle style = ButtonStyle::Glass;
    ImVec2      size = ImVec2(0, 0);  // 0 = auto
    bool        disabled = false;
    bool        small = false;
    bool        large = false;
    const char* tooltip = nullptr;
    bool        silent = false;       // no click sound (the caller plays its own)
};

bool Button(const char* label, const ButtonOpts& o = ButtonOpts());
bool IconButton(const char* id, const char* icon, float size, ButtonStyle style = ButtonStyle::Glass,
                const char* tooltip = nullptr, bool disabled = false);
ImVec2 ButtonSize(const char* label, const ButtonOpts& o = ButtonOpts());

// iOS-like switch with a liquid glass knob.
bool Toggle(const char* id, bool* v, bool disabled = false);
// Label (+ optional description) on the left, switch on the right, full width.
bool ToggleRow(const char* id, const char* label, const char* desc, bool* v, bool disabled = false);

// Horizontal glass slider for a 0..1 value (volume). Returns true while it changes.
bool Slider(const char* id, float* v, float width, bool disabled = false);

// Rounded glass search field. Returns true when the text changed.
// typeToSearch: letters typed while nothing else has focus go into the field.
bool SearchField(const char* id, char* buf, size_t bufSize, const char* hint, float width, bool focus = false,
                 bool typeToSearch = false);

// Glass segmented control with a sliding pill.
bool Segmented(const char* id, const char* const* labels, const char* const* icons, int count, int* current, float width);

// Big glass card in the current window draw list.
void Card(const ImVec2& min, const ImVec2& max, float alpha = 1.0f, float rounding = -1.0f);
// Glass background for the current window (call right after Begin).
void GlassWindowBackground(const glass::Material& m, float rounding);

// Small text pill.
ImVec2 BadgeSize(const char* text, bool small = true);
void   DrawBadge(ImDrawList* dl, ImVec2 pos, const char* text, const ImVec4& color, bool filled = false, bool small = true);
void   Badge(const char* text, const ImVec4& color, bool filled = false);

// Loading indicators.
void PawLoader(ImDrawList* dl, ImVec2 center, float size, const ImVec4& color);
void RadarRings(ImDrawList* dl, ImVec2 center, float radius, const ImVec4& color, float intensity = 1.0f);

// Text helpers (sizes are in UI points, scaled internally).
ImVec2 TextSize(ImFont* font, float size, const char* text, float wrap = 0.0f);
void   DrawText(ImDrawList* dl, ImFont* font, float size, ImVec2 pos, ImU32 col, const char* text, float wrap = 0.0f);
void   DrawTextCentered(ImDrawList* dl, ImFont* font, float size, ImVec2 center, ImU32 col, const char* text, float wrap = 0.0f);
void   TextColored(ImFont* font, float size, const ImVec4& col, const char* text, float wrap = 0.0f);
void   SectionHeader(const char* icon, const char* text, const char* right = nullptr);
// Section header that folds its content: click toggles *open. Returns *open.
bool   Disclosure(const char* id, const char* icon, const char* text, bool* open, const char* rightWhenOpen = nullptr);
void   Tooltip(const char* text);

// Draws "label: value" with the value selectable for copying.
void   InfoRow(const char* label, const char* value, float labelWidth);

// Truncates text with an ellipsis to fit 'maxWidth'.
const char* Ellipsize(ImFont* font, float size, const char* text, float maxWidth);

} // namespace ui
