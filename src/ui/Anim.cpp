#include "ui/Anim.h"

#include <cmath>
#include <unordered_map>

namespace ui {
namespace {

struct SpringState
{
    float x = 0.0f, v = 0.0f;
    int   lastFrame = 0;
};

float g_dt = 1.0f / 60.0f;
float g_time = 0.0f;
int   g_frame = 0;
bool  g_animating = true;
bool  g_animatingNext = false;
bool  g_reduced = false;
std::unordered_map<ImGuiID, SpringState> g_values;

SpringState& Get(ImGuiID id, float target, float initial)
{
    auto it = g_values.find(id);
    if (it == g_values.end())
    {
        SpringState s;
        s.x = (initial > -1e29f) ? initial : target;
        it = g_values.emplace(id, s).first;
    }
    it->second.lastFrame = g_frame;
    return it->second;
}

} // namespace

void AnimNewFrame(float dt)
{
    if (dt <= 0.0f) dt = 1.0f / 60.0f;
    if (dt > 0.1f) dt = 0.1f; // after stalls (window drag, breakpoints) don't jump
    g_dt = dt;
    g_time += dt;
    g_frame++;
    g_animating = g_animatingNext;
    g_animatingNext = false;
    // Garbage-collect values not touched for a while.
    if ((g_frame % 600) == 0)
    {
        for (auto it = g_values.begin(); it != g_values.end();)
        {
            if (g_frame - it->second.lastFrame > 600)
                it = g_values.erase(it);
            else
                ++it;
        }
    }
}

float Dt() { return g_dt; }
float Time() { return g_time; }
bool  AnimationsActive() { return g_animating; }
void  MarkAnimating() { g_animatingNext = true; }
void  SetReducedMotion(bool reduced) { g_reduced = reduced; }
bool  ReducedMotion() { return g_reduced; }

float Approach(ImGuiID id, float target, float speed, float initial)
{
    SpringState& s = Get(id, target, initial);
    if (g_reduced)
    {
        s.x = target;
        return s.x;
    }
    float k = 1.0f - std::exp(-speed * g_dt);
    s.x += (target - s.x) * k;
    if (std::fabs(target - s.x) < 0.0005f)
        s.x = target;
    else
        MarkAnimating();
    return s.x;
}

float Spring(ImGuiID id, float target, float stiffness, float damping, float initial)
{
    SpringState& s = Get(id, target, initial);
    if (g_reduced)
    {
        s.x = target;
        s.v = 0.0f;
        return s.x;
    }
    // Semi-implicit Euler with sub-steps for stability.
    const int steps = 4;
    float h = g_dt / (float)steps;
    for (int i = 0; i < steps; i++)
    {
        float a = stiffness * (target - s.x) - damping * s.v;
        s.v += a * h;
        s.x += s.v * h;
    }
    if (std::fabs(target - s.x) < 0.0005f && std::fabs(s.v) < 0.001f)
    {
        s.x = target;
        s.v = 0.0f;
    }
    else
    {
        MarkAnimating();
    }
    return s.x;
}

float SpringVelocity(ImGuiID id)
{
    auto it = g_values.find(id);
    return it == g_values.end() ? 0.0f : it->second.v;
}

void AnimReset(ImGuiID id) { g_values.erase(id); }

float EaseOutCubic(float t)
{
    t = Saturate(t);
    float u = 1.0f - t;
    return 1.0f - u * u * u;
}

float EaseInOutCubic(float t)
{
    t = Saturate(t);
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f;
}

float EaseOutBack(float t, float s)
{
    t = Saturate(t);
    float u = t - 1.0f;
    return 1.0f + (s + 1.0f) * u * u * u + s * u * u;
}

float EaseOutElastic(float t)
{
    t = Saturate(t);
    if (t == 0.0f || t == 1.0f) return t;
    const float c4 = (2.0f * 3.14159265f) / 3.0f;
    return std::pow(2.0f, -10.0f * t) * std::sin((t * 10.0f - 0.75f) * c4) + 1.0f;
}

} // namespace ui
