#pragma once

#include <string>

struct Settings
{
    bool        firstRunDone = false;   // "Привет Мопс!" + language choice done
    std::string language;               // empty until the user picks one
    int         theme = 0;              // ui::PugTheme
    bool        reduceMotion = false;
    bool        showNameless = true;    // show devices without a name (other apps hide them)
    bool        autoTrust = true;       // trust devices after pairing so they reconnect
    bool        demoMode = false;       // simulated devices instead of real Bluetooth
    bool        voiceGreeting = true;   // say "Привет Мопс!" out loud on first start
    bool        sounds = true;          // clicks, pops and woofs
    float       soundVolume = 0.7f;     // 0..1

    std::string path;

    bool Load(const std::string& file);
    bool Save() const;
};
