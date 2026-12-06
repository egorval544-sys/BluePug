#pragma once
// Fonts: Nunito (rounded, Latin + Cyrillic + Vietnamese) with Lucide icons merged
// in. Chinese / Japanese / Korean glyphs come from a system font that is loaded on
// demand (Dear ImGui 1.92+ rasterizes glyphs lazily, so this is cheap).

#include "imgui.h"

namespace ui::fonts {

extern ImFont* Regular;
extern ImFont* Bold;
extern ImFont* Black;

constexpr float kBody    = 17.0f;
constexpr float kSmall   = 14.5f;
constexpr float kTitle   = 26.0f;
constexpr float kHuge    = 60.0f;

bool Load();
// Ask for a CJK fallback font. Safe to call any time; the font is merged at the
// next ProcessRequests() (which must run outside of NewFrame()/Render()).
void RequestCjk();
void ProcessRequests();
bool HasCjk();
const char* CjkFontPath();   // path of the loaded system font, or "" if none

} // namespace ui::fonts
