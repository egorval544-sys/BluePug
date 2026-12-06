#include "Sound.h"

#include "Embedded.h"

#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_GENERATION
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE
#include "miniaudio.h"

#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace sound {

namespace {

const char* const kFiles[(int)Sfx::Count] = {
    "sounds/tap.wav",    "sounds/tab.wav",     "sounds/toggle_on.wav", "sounds/toggle_off.wav",
    "sounds/open.wav",   "sounds/close.wav",   "sounds/found.wav",     "sounds/scan.wav",
    "sounds/key.wav",    "sounds/notify.wav",  "sounds/success.wav",   "sounds/connected.wav",
    "sounds/error.wav",  "sounds/woof.wav",    "sounds/hello.wav",     "sounds/snore.wav",
};

struct Clip
{
    std::vector<float> samples;   // mono
    double             rate = 32000.0;
};

struct Voice
{
    const Clip* clip = nullptr;
    double      pos = 0.0;
    double      step = 1.0;
    float       gain = 1.0f;
    uint64_t    serial = 0;
};

struct Command
{
    int   sfx;
    float gain;
    float pitch;
};

constexpr int      kVoices = 24;
constexpr uint32_t kQueue = 64;   // power of two
constexpr double   kIdleStop = 20.0;

struct State
{
    Clip              clips[(int)Sfx::Count];
    ma_context        context;
    ma_device         device;
    bool              contextOk = false;
    bool              deviceOk = false;
    bool              running = false;
    std::atomic<bool> enabled{ true };
    std::atomic<float> volume{ 0.7f };

    // single producer (UI thread) / single consumer (audio thread)
    Command               queue[kQueue];
    std::atomic<uint32_t> head{ 0 };
    std::atomic<uint32_t> tail{ 0 };

    // audio thread only
    Voice    voices[kVoices];
    uint64_t serial = 0;

    // UI thread only
    double   now = 0.0;
    double   lastPlay = -1e9;
    uint32_t rng = 0x9E3779B9u;
};

State g;

uint16_t Rd16(const unsigned char* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t Rd32(const unsigned char* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// Minimal RIFF/WAVE reader: PCM 16/24 bit or float 32, any rate, mixed to mono.
bool ParseWav(const unsigned char* d, size_t size, Clip& out)
{
    if (size < 12 || std::memcmp(d, "RIFF", 4) != 0 || std::memcmp(d + 8, "WAVE", 4) != 0)
        return false;
    int format = 0, channels = 0, bits = 0;
    uint32_t rate = 0;
    const unsigned char* data = nullptr;
    size_t dataSize = 0;
    size_t pos = 12;
    while (pos + 8 <= size)
    {
        uint32_t len = Rd32(d + pos + 4);
        const unsigned char* body = d + pos + 8;
        size_t avail = size - (pos + 8);
        if (std::memcmp(d + pos, "fmt ", 4) == 0 && len >= 16 && avail >= 16)
        {
            format = Rd16(body);
            channels = Rd16(body + 2);
            rate = Rd32(body + 4);
            bits = Rd16(body + 14);
            if (format == 0xFFFE && len >= 26 && avail >= 26)
                format = Rd16(body + 24);   // WAVE_FORMAT_EXTENSIBLE: sub format
        }
        else if (std::memcmp(d + pos, "data", 4) == 0)
        {
            data = body;
            dataSize = len < avail ? len : avail;
        }
        pos += 8 + (size_t)len + (len & 1u);
    }
    if (!data || channels < 1 || rate == 0)
        return false;
    int bytes = bits / 8;
    if (!((format == 1 && (bits == 16 || bits == 24)) || (format == 3 && bits == 32)))
        return false;
    size_t frames = dataSize / (size_t)(bytes * channels);
    out.samples.assign(frames, 0.0f);
    out.rate = (double)rate;
    for (size_t i = 0; i < frames; i++)
    {
        float acc = 0.0f;
        for (int c = 0; c < channels; c++)
        {
            const unsigned char* s = data + (i * (size_t)channels + (size_t)c) * (size_t)bytes;
            float v = 0.0f;
            if (format == 3)
            {
                uint32_t u = Rd32(s);
                std::memcpy(&v, &u, 4);
            }
            else if (bits == 16)
                v = (float)(int16_t)Rd16(s) / 32768.0f;
            else
            {
                int32_t x = (int32_t)((uint32_t)s[0] << 8 | (uint32_t)s[1] << 16 | (uint32_t)s[2] << 24) >> 8;
                v = (float)x / 8388608.0f;
            }
            acc += v;
        }
        out.samples[i] = acc / (float)channels;
    }
    out.samples.push_back(0.0f);   // guard sample for interpolation
    return true;
}

void StartVoice(const Command& c, double deviceRate)
{
    if (c.sfx < 0 || c.sfx >= (int)Sfx::Count)
        return;
    const Clip& clip = g.clips[c.sfx];
    if (clip.samples.size() < 2)
        return;
    Voice* v = nullptr;
    for (Voice& candidate : g.voices)
        if (!candidate.clip)
        {
            v = &candidate;
            break;
        }
    if (!v)   // all busy: replace the oldest
    {
        v = &g.voices[0];
        for (Voice& candidate : g.voices)
            if (candidate.serial < v->serial)
                v = &candidate;
    }
    v->clip = &clip;
    v->pos = 0.0;
    v->step = clip.rate / deviceRate * (double)c.pitch;
    v->gain = c.gain;
    v->serial = ++g.serial;
}

void DataCallback(ma_device* device, void* output, const void*, ma_uint32 frameCount)
{
    const int ch = (int)device->playback.channels;
    float* out = static_cast<float*>(output);
    std::memset(out, 0, sizeof(float) * (size_t)frameCount * (size_t)ch);

    uint32_t t = g.tail.load(std::memory_order_relaxed);
    const uint32_t h = g.head.load(std::memory_order_acquire);
    while (t != h)
    {
        StartVoice(g.queue[t & (kQueue - 1)], (double)device->sampleRate);
        t++;
    }
    g.tail.store(t, std::memory_order_release);

    const float master = g.enabled.load(std::memory_order_relaxed) ? g.volume.load(std::memory_order_relaxed) : 0.0f;
    for (Voice& v : g.voices)
    {
        if (!v.clip)
            continue;
        const float* s = v.clip->samples.data();
        const size_t n = v.clip->samples.size() - 1;   // last one is the guard
        const float gain = v.gain * master;
        for (ma_uint32 i = 0; i < frameCount; i++)
        {
            size_t i0 = (size_t)v.pos;
            if (i0 >= n)
            {
                v.clip = nullptr;
                break;
            }
            float frac = (float)(v.pos - (double)i0);
            float x = (s[i0] + (s[i0 + 1] - s[i0]) * frac) * gain;
            for (int c = 0; c < ch; c++)
                out[(size_t)i * (size_t)ch + (size_t)c] += x;
            v.pos += v.step;
        }
    }

    // Gentle limiter so a pile of sounds never clips harshly.
    const size_t total = (size_t)frameCount * (size_t)ch;
    for (size_t k = 0; k < total; k++)
    {
        float x = out[k];
        float a = std::fabs(x);
        if (a > 0.8f)
        {
            float y = 0.8f + 0.2f * std::tanh((a - 0.8f) / 0.2f);
            out[k] = x < 0.0f ? -y : y;
        }
    }
}

} // namespace

bool Init()
{
    int loaded = 0;
    for (int i = 0; i < (int)Sfx::Count; i++)
    {
        const EmbeddedFile* f = FindEmbeddedFile(kFiles[i]);
        if (f && ParseWav(f->data, (size_t)f->size, g.clips[i]))
            loaded++;
    }
    if (loaded == 0)
        return false;

    ma_context_config cc = ma_context_config_init();
    cc.pulse.pApplicationName = "BluePug";
    if (ma_context_init(nullptr, 0, &cc, &g.context) != MA_SUCCESS)
        return false;
    g.contextOk = true;

    ma_device_config dc = ma_device_config_init(ma_device_type_playback);
    dc.playback.format = ma_format_f32;
    dc.playback.channels = 2;
    dc.sampleRate = 0;   // the device's own rate; clips are resampled while mixing
    dc.dataCallback = DataCallback;
    dc.performanceProfile = ma_performance_profile_low_latency;
    if (ma_device_init(&g.context, &dc, &g.device) != MA_SUCCESS)
    {
        ma_context_uninit(&g.context);
        g.contextOk = false;
        return false;
    }
    g.deviceOk = true;
    return true;
}

void Shutdown()
{
    if (g.deviceOk)
    {
        ma_device_uninit(&g.device);
        g.deviceOk = false;
        g.running = false;
    }
    if (g.contextOk)
    {
        ma_context_uninit(&g.context);
        g.contextOk = false;
    }
}

void Update(double now)
{
    g.now = now;
    // Let the sound card sleep when nothing has played for a while.
    if (g.running && now - g.lastPlay > kIdleStop)
    {
        ma_device_stop(&g.device);
        g.running = false;
    }
}

bool  Available() { return g.deviceOk; }
void  SetEnabled(bool on) { g.enabled.store(on); }
bool  Enabled() { return g.enabled.load(); }
void  SetVolume(float v) { g.volume.store(v < 0.0f ? 0.0f : (v > 1.0f ? 1.0f : v)); }
float Volume() { return g.volume.load(); }

void Play(Sfx s, float gain, float pitch)
{
    if (!g.deviceOk || !g.enabled.load(std::memory_order_relaxed) || g.volume.load(std::memory_order_relaxed) <= 0.0f)
        return;
    if (pitch <= 0.0f)
    {
        g.rng = g.rng * 1664525u + 1013904223u;
        pitch = 0.97f + (float)((g.rng >> 8) % 6001u) / 100000.0f;   // 0.97 .. 1.03
    }
    if (!g.running)
    {
        if (ma_device_start(&g.device) != MA_SUCCESS)
            return;
        g.running = true;
    }
    g.lastPlay = g.now;
    uint32_t h = g.head.load(std::memory_order_relaxed);
    uint32_t t = g.tail.load(std::memory_order_acquire);
    if (h - t >= kQueue)
        return;   // the audio thread is behind: drop this one
    g.queue[h & (kQueue - 1)] = Command{ (int)s, gain, pitch };
    g.head.store(h + 1, std::memory_order_release);
}

} // namespace sound
