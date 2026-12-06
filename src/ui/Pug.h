#pragma once
// Vector pugs. Everything in BluePug is a pug, so this is an important file.

#include "imgui.h"
#include "ui/Theme.h"

namespace ui {

enum class PugMood { Idle, Happy, Sniff, Sad, Sleep, Surprised, Love, Wink };
enum class PugAccessory { None, Headphones, Doctor, PartyHat, Nightcap, Gamepad, Keyboard };

struct PugParams
{
    PugMood      mood = PugMood::Idle;
    PugAccessory accessory = PugAccessory::None;
    ImVec2       look = ImVec2(0, 0);   // gaze, each axis -1..1
    float        blink = 0.0f;          // 0 = open, 1 = closed
    float        tilt = 0.0f;           // head tilt (radians)
    float        tongue = 0.0f;         // 0..1
    float        earWiggle = 0.0f;      // -1..1
    float        squash = 0.0f;         // >0 squashes vertically (bounces)
    float        alpha = 1.0f;
    float        time = 0.0f;           // drives small idle motions
    bool         shadow = true;
    PugColors    colors;
};

// Draws a pug head centred on 'center'. 'size' is the head width in pixels.
void DrawPug(ImDrawList* dl, ImVec2 center, float size, const PugParams& p);
// Two front paws (for a pug peeking over the edge of a card).
void DrawPugPaws(ImDrawList* dl, ImVec2 center, float size, const PugColors& c, float alpha = 1.0f, float wave = 0.0f);
// A paw print.
void DrawPaw(ImDrawList* dl, ImVec2 center, float size, ImU32 col, float angle = 0.0f);
// Signal strength drawn as four paw prints (level 0..4).
void DrawPawSignal(ImDrawList* dl, ImVec2 min, float height, int level, ImU32 on, ImU32 off);
// A small heart.
void DrawHeart(ImDrawList* dl, ImVec2 center, float size, ImU32 col);

// Keeps the state that makes a mascot feel alive: blinking, following the mouse.
struct PugMascot
{
    float  blinkTimer = 2.0f;
    float  blinkPhase = -1.0f;
    ImVec2 look = ImVec2(0, 0);
    float  ear = 0.0f;
    float  earVel = 0.0f;
    float  bounce = 0.0f;
    float  bounceVel = 0.0f;
    unsigned seed = 1;

    void   Update(ImVec2 center, float size, bool followMouse = true);
    void   Poke();            // ears flap + bounce (e.g. when clicked)
    float  Blink() const;
    void   Fill(PugParams& p) const;
};

// Deterministic pug coat colours for a device avatar.
PugColors AvatarColors(unsigned hash);

} // namespace ui
