#pragma once
// Tiny animation helpers keyed by ImGuiID: exponential smoothing and springs.

#include "imgui.h"

namespace ui {

void  AnimNewFrame(float dt);
float Dt();
float Time();
bool  AnimationsActive();      // true if something animated during the last frame
void  MarkAnimating();         // tell the main loop to keep rendering at full rate
void  SetReducedMotion(bool reduced);
bool  ReducedMotion();

// Smoothly moves a stored value towards 'target'. 'speed' ~ 1/seconds.
float Approach(ImGuiID id, float target, float speed = 12.0f, float initial = -1e30f);
// Damped spring; returns current position.
float Spring(ImGuiID id, float target, float stiffness = 260.0f, float damping = 22.0f, float initial = -1e30f);
// Velocity of a spring (for squash and stretch effects).
float SpringVelocity(ImGuiID id);
// Forget a stored value (next call starts from 'initial' again).
void  AnimReset(ImGuiID id);

inline float Saturate(float v) { return v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v); }
inline float Lerp(float a, float b, float t) { return a + (b - a) * t; }
float EaseOutCubic(float t);
float EaseInOutCubic(float t);
float EaseOutBack(float t, float overshoot = 1.70158f);
float EaseOutElastic(float t);

} // namespace ui
