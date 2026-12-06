#pragma once
// UI sounds: short WAVs compiled into the executable, mixed in software and
// played through miniaudio (WASAPI, CoreAudio, PipeWire/PulseAudio, ALSA).
// Play() never blocks on audio; without a sound device BluePug just stays quiet.
//
// The sounds come from earshot (rendered from code) and from CC0 recordings
// found on Openverse; see assets/sounds/CREDITS.md and tools/make_sounds.py.

namespace sound {

enum class Sfx : int
{
    Tap,        // button press (a soft glass tap)
    Tab,        // tab / segment switch
    ToggleOn,
    ToggleOff,
    Open,       // a dialog opens
    Close,      // a dialog closes
    Found,      // a new device popped up while scanning
    Scan,       // scanning starts (a water drop)
    Key,        // a digit typed on the keyboard while pairing
    Notify,     // the device asks a pairing question
    Success,    // paired, fixed, saved
    Connected,  // connected: the happiest sound
    Error,
    Woof,       // poke the pug
    Hello,      // "Привет Мопс!" (woof woof)
    Snore,      // the pug sleeps while Bluetooth is off
    Count
};

bool  Init();
void  Shutdown();
void  Update(double now);        // call once per frame: lets an idle device sleep
bool  Available();

void  SetEnabled(bool on);
bool  Enabled();
void  SetVolume(float v);        // 0..1
float Volume();

// gain multiplies the sound's own level; pitch is the playback rate
// (0 = a slight random variation so repeated clicks don't sound robotic).
void  Play(Sfx s, float gain = 1.0f, float pitch = 0.0f);

} // namespace sound
