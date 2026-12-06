#pragma once
// Liquid glass renderer.
//
// Every frame the animated wallpaper is rendered into an off-screen texture and a
// blurred copy is made with a dual-Kawase blur. Glass panels are injected into
// Dear ImGui draw lists as draw callbacks, so they are composited in the right
// order with the rest of the UI: a glass panel samples the wallpaper behind it,
// bends it at the rounded rim (refraction), splits colours slightly (chromatic
// aberration), frosts it, tints it and adds a specular rim and a drop shadow.

#include "imgui.h"

namespace glass {

struct Material
{
    float  frost      = 0.85f;                    // 0 = crystal clear, 1 = fully frosted
    float  refraction = 1.0f;                     // strength of the lensing at the rim
    float  rim        = 16.0f;                    // width of the curved rim (UI units)
    ImVec4 tint       = ImVec4(1, 1, 1, 0.18f);   // rgb + amount
    float  highlight  = 1.0f;                     // specular rim intensity
    float  shadow     = 0.22f;                    // drop shadow opacity
    float  shadowSize = 18.0f;                    // drop shadow blur (UI units)
    float  alpha      = 1.0f;                     // overall opacity (fades)
    float  chroma     = 1.0f;                     // chromatic aberration amount
    ImVec4 glow       = ImVec4(1, 1, 1, 0.0f);    // rgb + amount (hover / pressed states)
};

struct Backdrop
{
    ImVec4 top, bottom;   // vertical gradient
    ImVec4 blobs[4];      // big soft colour blobs drifting around
    ImVec4 pattern;       // rgb + opacity of the paw / pug / bone pattern
    float  dark = 0.0f;   // 0 = light theme, 1 = dark theme (blob blending)
};

bool  Init();
void  Shutdown();
bool  IsAvailable();   // false if shaders failed: panels fall back to plain translucent rects

// Renders the wallpaper to the current (default) framebuffer and prepares the blurred copy.
// 'time' should stop advancing when motion is reduced, then the cached frame is reused.
void  RenderBackdrop(int fbWidth, int fbHeight, float time, float uiScale, const Backdrop& bd);

// Call right before ImGui_ImplOpenGL3_RenderDrawData().
void  BeginDraw(const ImDrawData* dd);

// Adds a liquid glass rounded rectangle to a draw list (in UI coordinates).
void  Panel(ImDrawList* dl, const ImVec2& min, const ImVec2& max, float rounding, const Material& m);

// Snapshot everything drawn so far (use at the start of modals) so the next panels
// refract the UI below them instead of only the wallpaper.
void  CaptureBackdrop(ImDrawList* dl);

// Render a standalone draw list (built in UI units, origin 0,0) into an RGBA8 buffer.
// Must be called after the first frame was rendered (font atlas uploaded).
bool  RenderDrawListToRGBA(ImDrawList* dl, int width, int height, unsigned char* outRGBA);

// Read back the current framebuffer (top-left origin, RGBA8).
bool  ReadFramebuffer(int width, int height, unsigned char* outRGBA);

} // namespace glass
