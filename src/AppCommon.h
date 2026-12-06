#pragma once
// Small helpers shared by the App*.cpp files.

#include "imgui.h"
#include "ui/Theme.h"

#include <cstdint>
#include <string>

namespace appui {

// Fades everything drawn inside a scope: BluePug's own drawing (colours and
// glass materials follow the global alpha) and Dear ImGui's widgets.
class Fade
{
public:
    explicit Fade(float a) : m_prev(ui::GlobalAlpha())
    {
        ui::SetGlobalAlpha(m_prev * a);
        ImGui::PushStyleVar(ImGuiStyleVar_Alpha, ImGui::GetStyle().Alpha * a);
    }
    ~Fade()
    {
        ImGui::PopStyleVar();
        ui::SetGlobalAlpha(m_prev);
    }
    Fade(const Fade&) = delete;
    Fade& operator=(const Fade&) = delete;

private:
    float m_prev;
};

inline uint32_t Hash(const std::string& s)
{
    uint32_t h = 2166136261u;
    for (unsigned char c : s)
        h = (h ^ c) * 16777619u;
    return h;
}

// Window flags for the invisible full-screen host windows.
constexpr ImGuiWindowFlags kHostFlags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize |
                                        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground |
                                        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoFocusOnAppearing;

// A transparent child window used for scrolling lists inside glass cards.
constexpr ImGuiWindowFlags kListFlags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoSavedSettings;

} // namespace appui
