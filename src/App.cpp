// App state, the glue between the UI and the Bluetooth backend, and the
// sounds that go with what happens.

#include "App.h"

#include "AppCommon.h"
#include "I18n.h"
#include "Platform.h"
#include "Sound.h"
#include "Speech.h"
#include "bt/DeviceInfo.h"
#include "ui/Anim.h"
#include "ui/Fonts.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "ui/Widgets.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace ui;
using sound::Sfx;

namespace {

constexpr size_t kMaxLog = 500;
constexpr double kStuckFlow = 150.0;   // a backend that never answers: give up on the spinner

bool ParseScreen(const std::string& name, Screen& out)
{
    if (name == "hello") out = Screen::Hello;
    else if (name == "language") out = Screen::Language;
    else if (name == "devices") out = Screen::Devices;
    else if (name == "doctor") out = Screen::Doctor;
    else if (name == "settings") out = Screen::Settings;
    else return false;
    return true;
}

std::string Lower(std::string s)
{
    for (char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

} // namespace

// ---------------------------------------------------------------------------
// Life cycle
// ---------------------------------------------------------------------------

bool App::Init(GLFWwindow* window, const AppOptions& opts)
{
    m_window = window;
    m_opts = opts;
    m_t0 = m_now = glfwGetTime();

    std::string configDir = opts.configDir.empty() ? platform::ConfigDir() : opts.configDir;
    m_settings.Load(configDir + "/settings.ini");
    if (opts.reset)
        m_settings.firstRunDone = false;

    I18n& i18n = I18n::Get();
    i18n.LoadEmbedded();
#if defined(__APPLE__)
    i18n.LoadDirectory(platform::ExecutableDir() + "/../Resources/lang");   // inside BluePug.app
#else
    i18n.LoadDirectory(platform::ExecutableDir() + "/lang");
#endif
    i18n.LoadDirectory(configDir + "/lang");

    // The language to use, or to start the first-run picker on: --lang, the
    // saved one, the system's, English.
    std::string lang = !opts.lang.empty() ? opts.lang : m_settings.language;
    if (lang.empty() || !i18n.Find(lang))
        lang = platform::SystemLanguage();
    if (lang.empty() || !i18n.Find(lang))
        lang = "en";
    SetLanguage(lang);
    m_langPick = I18n::Get().CurrentCode();

    SetTheme((PugTheme)(opts.theme >= 0 ? opts.theme : m_settings.theme));
    SetReducedMotion(m_settings.reduceMotion);

    if (!opts.mute)
        sound::Init();
    sound::SetEnabled(m_settings.sounds && !opts.mute);
    sound::SetVolume(m_settings.soundVolume);

    m_screen = m_settings.firstRunDone ? Screen::Devices : Screen::Hello;
    Screen forced;
    if (!opts.screen.empty() && ParseScreen(opts.screen, forced))
        m_screen = forced;
    m_screenSince = m_helloSince = m_now;
    if (m_screen == Screen::Language)
        fonts::RequestCjk();

    m_heroPug.seed = 7;
    m_sidePug.seed = 23;

    AddLog(bt::LogLevel::Info, std::string("BluePug ") + BLUEPUG_VERSION + " on " + platform::OsName());
    StartBackend();
    return true;
}

void App::Shutdown()
{
    StopBackend();
    sound::Shutdown();
}

float App::WallpaperTime() const
{
    return (float)m_wallClock;
}

bool App::WantsFrames() const
{
    if (AnimationsActive() || !m_toasts.empty() || !m_hearts.empty() || !m_flows.empty())
        return true;
    if (m_screen == Screen::Hello || m_screen == Screen::Language)
        return true;
    if (m_now - m_screenSince < 0.8 || (m_dialog != Dialog::None && m_now - m_dialogSince < 0.6))
        return true;
    if (m_speakAt > 0.0 || m_promptOpen || Scanning())
        return true;
    return false;
}

bool App::Poll(double now)
{
    m_now = now;
    bool changed = false;
    sound::Update(now);

    if (m_speakAt > 0.0 && now >= m_speakAt)
    {
        m_speakAt = 0.0;
        // The greeting is Russian on purpose: it's what the pug says.
        speech::Say("Привет Мопс!", "ru", "Privet Mops!");
    }

    if (!m_bt)
        return false;
    m_bt->Poll(now);
    std::vector<bt::Event> events = m_bt->TakeEvents();
    changed = !events.empty();
    for (const bt::Event& e : events)
        HandleEvent(e);
    if (m_bt->Revision() != m_btRev)
    {
        m_btRev = m_bt->Revision();
        m_diagDirty = true;
        changed = true;
        DetectNewDevices();
    }

    if (m_scanUntil > 0.0 && now > m_scanUntil)
    {
        StopScan();
        changed = true;
    }

    // Scan once by itself when the devices screen first shows up.
    if (!m_autoScanDone && m_screen == Screen::Devices && m_bt->Ready() && Powered() && m_dialog == Dialog::None)
    {
        m_autoScanDone = true;
        StartScan(40.0);
        changed = true;
    }

    for (auto it = m_flows.begin(); it != m_flows.end();)
    {
        if (now - it->second.since > kStuckFlow)
        {
            AddLog(bt::LogLevel::Warn, "No answer from the Bluetooth stack for " + it->second.name);
            it = m_flows.erase(it);
            changed = true;
        }
        else
            ++it;
    }
    return changed;
}

// ---------------------------------------------------------------------------
// Backend
// ---------------------------------------------------------------------------

void App::StartBackend()
{
    bool demo = m_opts.demo || m_settings.demoMode;
    m_bt = demo ? bt::CreateDemoBackend() : bt::CreatePlatformBackend();
    m_flows.clear();
    m_errors.clear();
    m_seen.clear();
    m_seenInit = false;
    m_promptOpen = false;
    m_btRev = 0;
    m_diag.clear();
    m_diagDirty = true;
    m_fixRunning.clear();
    m_scanUntil = 0.0;
    m_autoScanDone = false;
    if (!m_bt)
    {
        AddLog(bt::LogLevel::Warn, "This build has no Bluetooth backend for " + platform::OsName() + ", demo mode is available");
        return;
    }
    AddLog(bt::LogLevel::Info, std::string("Bluetooth backend: ") + m_bt->Name());
    m_bt->Start();
}

void App::StopBackend()
{
    if (!m_bt)
        return;
    if (Scanning())
        m_bt->StopDiscovery();
    m_bt->Stop();
    m_bt.reset();
}

void App::SwitchDemo(bool demo)
{
    m_settings.demoMode = demo;
    if (!demo)
        m_opts.demo = false;
    SaveSettings();
    if (m_dialog == Dialog::Prompt || m_dialog == Dialog::Device || m_dialog == Dialog::Forget)
        CloseDialog(true);
    StopBackend();
    StartBackend();
    AddToast(Toast::Kind::Info, T(demo ? "toast.demo_on" : "toast.demo_off"), T(demo ? "toast.demo_on.text" : "toast.demo_off.text"));
}

bool App::Scanning() const
{
    const bt::Adapter* a = m_bt ? m_bt->Current() : nullptr;
    return a && a->discovering;
}

bool App::Powered() const
{
    const bt::Adapter* a = m_bt ? m_bt->Current() : nullptr;
    return a && a->powered;
}

App::Flow App::FlowOf(const std::string& id) const
{
    auto it = m_flows.find(id);
    return it == m_flows.end() ? Flow::None : it->second.flow;
}

const bt::Device* App::Dev(const std::string& id) const
{
    return (m_bt && !id.empty()) ? m_bt->FindDevice(id) : nullptr;
}

const bt::Device* App::FindByName(const std::string& text) const
{
    if (!m_bt)
        return nullptr;
    std::string needle = Lower(text);
    for (const bt::Device& d : m_bt->Devices())
        if (Lower(DeviceName(d)).find(needle) != std::string::npos || Lower(d.address) == needle)
            return &d;
    return nullptr;
}

void App::HandleEvent(const bt::Event& e)
{
    switch (e.type)
    {
    case bt::Event::Type::Log:
        AddLog(e.level, e.text);
        break;
    case bt::Event::Type::OpResult:
        HandleResult(e);
        break;
    case bt::Event::Type::PromptShow:
        m_prompt = e.prompt;
        m_promptOpen = true;
        m_promptSince = m_now;
        m_promptInput[0] = 0;
        m_promptFocus = true;
        if (m_dialog != Dialog::Prompt || m_dialogClosing)
        {
            bool open = m_dialog != Dialog::None && !m_dialogClosing;
            m_dialogBeforePrompt = open ? m_dialog : Dialog::None;
            m_deviceBeforePrompt = open ? m_dialogDevice : std::string();
            OpenDialog(Dialog::Prompt, e.prompt.deviceId, true);
        }
        sound::Play(Sfx::Notify);
        // The question may come while BluePug is behind other windows.
        if (m_window)
            glfwRequestWindowAttention(m_window);
        break;
    case bt::Event::Type::PromptUpdate:
        if (m_promptOpen && e.prompt.token == m_prompt.token)
        {
            int before = m_prompt.entered;
            m_prompt = e.prompt;
            // A key typed on the keyboard being paired: click along with it.
            if (e.prompt.entered > before)
                sound::Play(Sfx::Key, 0.9f);
            else if (e.prompt.entered >= 0 && e.prompt.entered < before)
                sound::Play(Sfx::Key, 0.6f, 0.85f);   // backspace
        }
        break;
    case bt::Event::Type::PromptClose:
        if (m_promptOpen && e.prompt.token == m_prompt.token)
        {
            m_promptOpen = false;
            if (m_dialog == Dialog::Prompt && !m_dialogClosing)
            {
                if (m_dialogBeforePrompt != Dialog::None && Dev(m_deviceBeforePrompt))
                    OpenDialog(m_dialogBeforePrompt, m_deviceBeforePrompt, true);
                else
                    CloseDialog(true);
            }
            m_dialogBeforePrompt = Dialog::None;
        }
        break;
    }
}

void App::HandleResult(const bt::Event& e)
{
    const std::string& id = e.deviceId;
    const bt::Device* d = id.empty() ? nullptr : Dev(id);
    auto fit = m_flows.find(id);
    DeviceFlow flow = fit != m_flows.end() ? fit->second : DeviceFlow();
    std::string name = d ? DeviceName(*d) : (!flow.name.empty() ? flow.name : id);
    auto errIs = [&](const char* s) { return e.errorName.find(s) != std::string::npos; };
    m_diagDirty = true;

    switch (e.op)
    {
    case bt::Op::Pair:
        if (m_promptOpen && m_prompt.deviceId == id)
        {
            m_promptOpen = false;
            if (m_dialog == Dialog::Prompt)
                CloseDialog(true);
        }
        if (e.ok || errIs("AlreadyExists"))
        {
            m_errors.erase(id);
            // Trusted devices may reconnect by themselves (keyboards after a reboot!).
            if (m_settings.autoTrust && d && !d->trusted && m_bt->Capabilities().trust)
                m_bt->SetTrusted(id, true);
            if (flow.connectAfter && !(d && d->connected))
            {
                DeviceFlow& f = m_flows[id];
                f.flow = Flow::Connecting;
                f.since = m_now;
                f.connectAfter = false;
                f.name = name;
                sound::Play(Sfx::Success, 0.7f);
                m_bt->Connect(id);
            }
            else
            {
                m_flows.erase(id);
                bool connected = d && d->connected;
                sound::Play(connected ? Sfx::Connected : Sfx::Success);
                m_happyUntil = m_now + 3.0;
                AddToast(Toast::Kind::Good, Fmt(T(connected ? "toast.connected" : "toast.paired"), { name }),
                         T(connected ? "toast.connected.text" : "toast.paired.text"), id);
            }
        }
        else
        {
            m_flows.erase(id);
            ReportFailure(e.op, id, name, e.errorName, e.errorMessage);
        }
        break;

    case bt::Op::Connect:
        m_flows.erase(id);
        if (e.ok || errIs("AlreadyConnected"))
        {
            m_errors.erase(id);
            sound::Play(Sfx::Connected);
            m_happyUntil = m_now + 3.5;
            const char* text = "toast.connected.text";
            if (d && bt::IsInput(d->kind))
                text = "toast.connected.input";
            else if (d && bt::IsAudio(d->kind))
                text = "toast.connected.audio";
            AddToast(Toast::Kind::Good, Fmt(T("toast.connected"), { name }), T(text), id);
        }
        else
            ReportFailure(e.op, id, name, e.errorName, e.errorMessage);
        break;

    case bt::Op::Disconnect:
        m_flows.erase(id);
        if (e.ok)
            AddToast(Toast::Kind::Info, Fmt(T("toast.disconnected"), { name }), "", id);
        else
            ReportFailure(e.op, id, name, e.errorName, e.errorMessage);
        break;

    case bt::Op::Remove:
        m_flows.erase(id);
        m_errors.erase(id);
        if (e.ok)
        {
            AddToast(Toast::Kind::Info, Fmt(T("toast.forgotten"), { name }), T("toast.forgotten.text"), id);
            if ((m_dialog == Dialog::Device || m_dialog == Dialog::Forget) && m_dialogDevice == id)
                CloseDialog(true);
        }
        else
            ReportFailure(e.op, id, name, e.errorName, e.errorMessage);
        break;

    case bt::Op::Fix:
        m_fixRunning.clear();
        RunDiagnose();
        if (e.ok)
        {
            sound::Play(Sfx::Success);
            m_happyUntil = m_now + 2.5;
            AddToast(Toast::Kind::Good, T("toast.fixed"), T("toast.fixed.text"));
        }
        else
        {
            sound::Play(Sfx::Error);
            m_sadUntil = m_now + 3.0;
            AddToast(Toast::Kind::Bad, T("toast.fix_failed"), T(bt::ExplainError(e.errorName, e.errorMessage).titleKey), "",
                     e.errorName, e.errorMessage, false, e.op);
        }
        break;

    case bt::Op::CancelPair:
        break;

    default:
        // Power, discovery, trust, block, rename, agent: the new state speaks
        // for itself, only failures need words.
        if (!e.ok)
        {
            const char* what = "toast.failed_generic";
            switch (e.op)
            {
            case bt::Op::Power: what = "toast.power_failed"; break;
            case bt::Op::Discovery: what = "toast.scan_failed"; m_scanUntil = 0.0; break;
            case bt::Op::Trust: what = "toast.trust_failed"; break;
            case bt::Op::Block: what = "toast.block_failed"; break;
            case bt::Op::Alias: what = "toast.rename_failed"; break;
            default: break;
            }
            sound::Play(Sfx::Error);
            m_sadUntil = m_now + 3.0;
            AddToast(Toast::Kind::Bad, T(what), T(bt::ExplainError(e.errorName, e.errorMessage).titleKey), id, e.errorName,
                     e.errorMessage, false, e.op);
        }
        else if (e.op == bt::Op::Alias)
            sound::Play(Sfx::Success, 0.6f);
        break;
    }
}

void App::ReportFailure(bt::Op op, const std::string& id, const std::string& name, const std::string& errName,
                        const std::string& errMsg)
{
    bt::ErrorInfo info = bt::ExplainError(errName, errMsg);
    if (info.cancelled)
    {
        AddToast(Toast::Kind::Info, Fmt(T("toast.cancelled"), { name }), "", id);
        return;
    }
    DeviceError& de = m_errors[id];
    de.name = name;
    de.errName = errName;
    de.errMsg = errMsg;
    de.time = m_now;
    de.op = op;
    sound::Play(Sfx::Error);
    m_sadUntil = m_now + 3.5;
    const char* titleKey = "toast.failed";
    switch (op)
    {
    case bt::Op::Pair: titleKey = "toast.pair_failed"; break;
    case bt::Op::Connect: titleKey = "toast.connect_failed"; break;
    case bt::Op::Disconnect: titleKey = "toast.disconnect_failed"; break;
    case bt::Op::Remove: titleKey = "toast.forget_failed"; break;
    default: break;
    }
    AddToast(Toast::Kind::Bad, Fmt(T(titleKey), { name }), T(info.titleKey), id, errName, errMsg,
             op == bt::Op::Pair || op == bt::Op::Connect, op);
}

void App::ConnectDevice(const std::string& id)
{
    const bt::Device* d = Dev(id);
    if (!d)
        return;
    if (!d->paired)
    {
        // Unknown devices are paired first, then connected.
        PairDevice(id, true);
        return;
    }
    DeviceFlow& f = m_flows[id];
    f.flow = Flow::Connecting;
    f.since = m_now;
    f.connectAfter = false;
    f.name = DeviceName(*d);
    m_errors.erase(id);
    if (d->blocked)
        m_bt->SetBlocked(id, false);
    m_bt->Connect(id);
}

void App::PairDevice(const std::string& id, bool connectAfter)
{
    const bt::Device* d = Dev(id);
    if (!d)
        return;
    // Discovery makes pairing slower and flakier on many adapters (Android
    // even requires stopping it), so the radio gets a break while pairing.
    if (Scanning())
        StopScan();
    DeviceFlow& f = m_flows[id];
    f.flow = Flow::Pairing;
    f.since = m_now;
    f.connectAfter = connectAfter;
    f.name = DeviceName(*d);
    m_errors.erase(id);
    if (d->blocked)
        m_bt->SetBlocked(id, false);
    m_bt->Pair(id);
}

void App::CancelPairing(const std::string& id)
{
    if (m_bt)
        m_bt->CancelPairing(id);
}

void App::DisconnectDevice(const std::string& id)
{
    const bt::Device* d = Dev(id);
    if (!d)
        return;
    DeviceFlow& f = m_flows[id];
    f.flow = Flow::Disconnecting;
    f.since = m_now;
    f.name = DeviceName(*d);
    m_bt->Disconnect(id);
}

void App::ForgetDevice(const std::string& id)
{
    const bt::Device* d = Dev(id);
    if (!d)
        return;
    DeviceFlow& f = m_flows[id];
    f.flow = Flow::Removing;
    f.since = m_now;
    f.name = DeviceName(*d);
    m_bt->Remove(id);
}

void App::StartScan(double seconds)
{
    if (!m_bt || !Powered())
        return;
    m_scanUntil = m_now + seconds;
    if (!Scanning())
    {
        m_bt->StartDiscovery();
        sound::Play(Sfx::Scan);
    }
}

void App::StopScan()
{
    m_scanUntil = 0.0;
    if (m_bt && Scanning())
        m_bt->StopDiscovery();
}

void App::SetPowered(bool on)
{
    if (!m_bt)
        return;
    if (!on)
        m_scanUntil = 0.0;
    m_bt->SetPowered(on);
    if (on)
        m_autoScanDone = false;   // look around again once the radio is up
}

void App::RunDiagnose()
{
    if (!m_bt)
    {
        m_diag.clear();
        return;
    }
    m_diag = m_bt->Diagnose();
    m_diagTime = m_now;
    m_diagDirty = false;
}

void App::RunFix(const std::string& fixId)
{
    if (!m_bt || !m_fixRunning.empty())
        return;
    m_fixRunning = fixId;
    m_bt->RunFix(fixId);
}

void App::DetectNewDevices()
{
    std::set<std::string> visible;
    bool fresh = false;
    for (const bt::Device& d : m_bt->Devices())
    {
        if (d.paired || d.rssi == bt::kNoRssi)
            continue;
        if (!m_settings.showNameless && bt::IsNameless(d))
            continue;
        visible.insert(d.id);
        if (m_seenInit && !m_seen.count(d.id))
            fresh = true;
    }
    m_seen.swap(visible);
    m_seenInit = true;
    // A soft bubble pop for every new device the radio finds (not a
    // machine gun of them when ten show up at once).
    if (fresh && Scanning() && m_now - m_lastFoundSound > 0.35)
    {
        sound::Play(Sfx::Found, 0.8f);
        m_lastFoundSound = m_now;
        m_sidePug.earVel += 4.0f;
    }
}

// ---------------------------------------------------------------------------
// Helpers
// ---------------------------------------------------------------------------

void App::AddLog(bt::LogLevel level, const std::string& text)
{
    if (text.empty())
        return;
    m_log.push_back({ m_now - m_t0, level, text });
    while (m_log.size() > kMaxLog)
        m_log.pop_front();
    static const bool verbose = std::getenv("BLUEPUG_VERBOSE") != nullptr;
    if (verbose || level == bt::LogLevel::Error)
        std::fprintf(stderr, "[BluePug] %s\n", text.c_str());
}

void App::AddToast(Toast::Kind kind, const std::string& title, const std::string& text, const std::string& deviceId,
                   const std::string& errName, const std::string& errMsg, bool retry, bt::Op op)
{
    // A newer toast about the same device replaces the older one.
    if (!deviceId.empty())
        for (Toast& t : m_toasts)
            if (t.deviceId == deviceId && !t.closing)
            {
                t.closing = true;
                t.closedAt = m_now;
            }
    Toast t;
    t.kind = kind;
    t.id = ++m_toastSeq;
    t.title = title;
    t.text = text;
    t.deviceId = deviceId;
    t.errName = errName;
    t.errMsg = errMsg;
    t.retry = retry;
    t.op = op;
    t.born = m_now;
    t.life = kind == Toast::Kind::Bad ? 10.0 : 4.5;
    m_toasts.push_back(t);
    int open = 0;
    for (auto it = m_toasts.rbegin(); it != m_toasts.rend(); ++it)
        if (!it->closing && ++open > 4)
        {
            it->closing = true;
            it->closedAt = m_now;
        }
}

void App::SetLanguage(const std::string& code)
{
    I18n& i18n = I18n::Get();
    if (!i18n.Set(code))
        i18n.Set("en");
    const Language* l = i18n.Current();
    if (l && l->cjk)
        fonts::RequestCjk();
}

void App::SaveSettings()
{
    if (!m_settings.Save())
        AddLog(bt::LogLevel::Warn, "Could not save settings to " + m_settings.path);
}

void App::GoTo(Screen s)
{
    if (m_screen == s)
        return;
    m_screen = s;
    m_screenSince = m_now;
    if (s == Screen::Doctor && (m_diagDirty || m_diag.empty()))
        RunDiagnose();
    if (s == Screen::Language)
    {
        fonts::RequestCjk();   // the list shows 日本語, 中文, 한국어
        m_langFocus = true;
        m_langScrollToPick = 3;
    }
    if (s == Screen::Hello)
    {
        m_helloSince = m_now;
        m_spoke = false;
    }
}

std::string App::DeviceName(const bt::Device& d) const
{
    std::string n = bt::DisplayName(d);
    return n.empty() ? std::string(T("dev.nameless")) : n;
}

std::string App::DeviceStatus(const bt::Device& d) const
{
    std::string s = T(bt::KindKey(d.kind));
    const char* state = nullptr;
    switch (FlowOf(d.id))
    {
    case Flow::Pairing: state = "flow.pairing"; break;
    case Flow::Connecting: state = "flow.connecting"; break;
    case Flow::Disconnecting: state = "flow.disconnecting"; break;
    case Flow::Removing: state = "flow.removing"; break;
    default:
        if (d.blocked) state = "dev.state.blocked";
        else if (d.connected) state = "dev.state.connected";
        else if (d.paired) state = "dev.state.paired";
        break;
    }
    if (state)
        s += std::string(" · ") + T(state);
    else if (bt::IsNameless(d))
        s += " · " + d.address;
    return s;
}

PugMood App::DeviceMood(const bt::Device& d) const
{
    Flow f = FlowOf(d.id);
    if (f == Flow::Pairing || f == Flow::Connecting)
        return PugMood::Sniff;
    auto e = m_errors.find(d.id);
    if (e != m_errors.end() && m_now - e->second.time < 30.0)
        return PugMood::Sad;
    if (d.blocked)
        return PugMood::Sleep;
    if (d.connected)
        return PugMood::Happy;
    if (bt::IsNameless(d))
        return PugMood::Surprised;
    return PugMood::Idle;
}

void App::DrawDeviceAvatar(ImDrawList* dl, ImVec2 c, float size, const bt::Device& d, PugMood mood, float alpha)
{
    uint32_t h = appui::Hash(d.address.empty() ? d.id : d.address);
    PugParams p;
    p.mood = mood;
    p.colors = AvatarColors(h);
    p.alpha = alpha;
    p.shadow = false;
    p.time = Time() + (float)(h % 97u) * 0.37f;
    if (d.kind == bt::Kind::Headphones || d.kind == bt::Kind::Headset || d.kind == bt::Kind::Speaker)
        p.accessory = PugAccessory::Headphones;
    // Avatars blink now and then, each on its own rhythm.
    float ph = std::fmod(Time() * 0.31f + (float)(h % 1000u) * 0.0137f, 4.3f);
    if (ph < 0.16f)
    {
        p.blink = std::sin(ph / 0.16f * 3.14159f);
        MarkAnimating();
    }
    p.tongue = mood == PugMood::Happy ? 0.7f : 0.0f;
    DrawPug(dl, c, size, p);

    // What kind of device it is, in a little glass bubble.
    float br = size * 0.21f;
    ImVec2 bc(c.x + size * 0.36f, c.y + size * 0.33f);
    glass::Material m = ControlMaterial(alpha);
    m.rim = br * 0.7f;
    m.shadowSize = S(4);
    m.tint = P().dark ? ImVec4(0.20f, 0.20f, 0.26f, 0.75f) : ImVec4(1, 1, 1, 0.82f);
    glass::Panel(dl, ImVec2(bc.x - br, bc.y - br), ImVec2(bc.x + br, bc.y + br), br, m);
    DrawTextCentered(dl, fonts::Regular, size * 0.22f / UiScale(), ImVec2(bc.x, bc.y + 1.0f), Col(P().text, alpha), bt::KindIcon(d.kind));
    if (d.connected)
    {
        ImVec2 dc(c.x - size * 0.36f, c.y + size * 0.33f);
        dl->AddCircleFilled(dc, size * 0.10f, Col(ImVec4(1, 1, 1, 1), alpha * 0.9f));
        dl->AddCircleFilled(dc, size * 0.07f, Col(P().good, alpha));
    }
}

void App::OpenDialog(Dialog d, const std::string& deviceId, bool quiet)
{
    bool wasOpen = m_dialog != Dialog::None && !m_dialogClosing;
    if (!wasOpen)
    {
        m_dialogSince = m_now;
        m_dialogH = 0.0f;
    }
    m_dialog = d;
    m_dialogDevice = deviceId;
    m_dialogClosing = false;
    m_renaming = false;
    if (d == Dialog::Language)
    {
        fonts::RequestCjk();
        m_langBefore = I18n::Get().CurrentCode();
        m_langPick = m_langBefore;
        m_langSearch[0] = 0;
        m_langFocus = true;
        m_langScrollToPick = 3;
    }
    if (!quiet)
        sound::Play(Sfx::Open);
}

void App::CloseDialog(bool quiet)
{
    if (m_dialog == Dialog::None || m_dialogClosing)
        return;
    if (m_dialog == Dialog::Language && !m_langBefore.empty())
    {
        SetLanguage(m_langBefore);   // cancelled: back to what it was
        m_langBefore.clear();
    }
    m_dialogClosing = true;
    m_dialogSince = m_now;
    if (!quiet)
        sound::Play(Sfx::Close);
}

void App::ShowError(const std::string& title, const std::string& errName, const std::string& errMsg, const std::string& deviceId,
                    bt::Op op)
{
    m_errorTitle = title;
    m_errorName = errName;
    m_errorMsg = errMsg;
    m_errorDevice = deviceId;
    m_errorOp = op;
    OpenDialog(Dialog::Error, deviceId);
}

void App::SayHello()
{
    if (m_now - m_lastSpeak < 2.0)
        return;
    m_lastSpeak = m_now;
    m_heroPug.Poke();
    sound::Play(Sfx::Hello, 1.0f, 1.0f);
    // The woof first, then the words.
    if (m_settings.voiceGreeting && !m_opts.mute)
        m_speakAt = m_now + ((sound::Available() && sound::Enabled()) ? 0.85 : 0.05);
}

void App::FinishFirstRun()
{
    m_settings.language = I18n::Get().CurrentCode();
    m_settings.firstRunDone = true;
    SaveSettings();
    sound::Play(Sfx::Success);
    m_happyUntil = m_now + 3.0;
    GoTo(Screen::Devices);
}

void App::PokePug(PugMascot& pug, ImVec2 center, float size, bool sleeping)
{
    pug.Poke();
    static double lastWoof = -10.0;
    if (m_now - lastWoof > 0.22)
    {
        sound::Play(sleeping ? Sfx::Snore : Sfx::Woof);
        lastWoof = m_now;
    }
    if (sleeping)
        return;
    uint32_t r = (uint32_t)(m_now * 1000.0);
    for (int i = 0; i < 5; i++)
    {
        r = r * 1664525u + 1013904223u;
        float rx = (float)((r >> 8) % 1000u) / 1000.0f - 0.5f;
        m_hearts.push_back({ ImVec2(center.x + rx * size * 0.9f, center.y - size * 0.25f), m_now + i * 0.07, (float)(r % 628u) / 100.0f });
    }
}

void App::DrawHearts()
{
    if (m_hearts.empty())
        return;
    ImDrawList* dl = ImGui::GetForegroundDrawList();
    for (size_t i = 0; i < m_hearts.size();)
    {
        const Heart& h = m_hearts[i];
        float t = (float)(m_now - h.born) / 1.6f;
        if (t >= 1.0f)
        {
            m_hearts.erase(m_hearts.begin() + (std::ptrdiff_t)i);
            continue;
        }
        if (t >= 0.0f)
        {
            float x = h.pos.x + std::sin(t * 7.0f + h.seed) * S(12) * t;
            float y = h.pos.y - EaseOutCubic(t) * S(120);
            float s = S(16) * (0.5f + 0.6f * EaseOutBack(Saturate(t * 3.0f)));
            DrawHeart(dl, ImVec2(x, y), s, Col(ImVec4(1.0f, 0.36f, 0.50f, 1.0f), 1.0f - t * t));
        }
        i++;
    }
    MarkAnimating();
}

PugMood App::MascotMood() const
{
    if (m_now < m_sadUntil)
        return PugMood::Sad;
    if (m_now < m_happyUntil)
        return PugMood::Love;
    for (const auto& kv : m_flows)
        if (kv.second.flow == Flow::Pairing || kv.second.flow == Flow::Connecting)
            return PugMood::Sniff;
    if (Scanning())
        return PugMood::Sniff;
    if (m_bt && m_bt->Ready() && !Powered())
        return PugMood::Sleep;
    return PugMood::Happy;
}

// ---------------------------------------------------------------------------
// Scripted steps (screenshots, tests)
// ---------------------------------------------------------------------------

void App::RunScriptStep(const std::string& action, const std::string& arg)
{
    auto device = [&]() -> std::string {
        const bt::Device* d = FindByName(arg);
        if (!d)
            std::fprintf(stderr, "[BluePug] script: no device matches '%s'\n", arg.c_str());
        return d ? d->id : std::string();
    };
    Screen s;
    if (action == "screen" && ParseScreen(arg, s))
        GoTo(s);
    else if (action == "scan")
        StartScan(arg.empty() ? 60.0 : std::atof(arg.c_str()));
    else if (action == "stopscan")
        StopScan();
    else if (action == "pair" || action == "connect")
    {
        std::string id = device();
        if (!id.empty())
            action == "pair" ? PairDevice(id, true) : ConnectDevice(id);
    }
    else if (action == "disconnect")
    {
        std::string id = device();
        if (!id.empty())
            DisconnectDevice(id);
    }
    else if (action == "device" || action == "forget")
    {
        std::string id = device();
        if (!id.empty())
            OpenDialog(action == "device" ? Dialog::Device : Dialog::Forget, id);
    }
    else if (action == "error")
    {
        std::string id = device();
        auto it = m_errors.find(id);
        if (it != m_errors.end())
            ShowError(Fmt(T("toast.connect_failed"), { it->second.name }), it->second.errName, it->second.errMsg, id, it->second.op);
    }
    else if (action == "answer")
    {
        if (m_promptOpen && m_bt)
        {
            m_bt->AnswerPrompt(m_prompt.token, arg != "no", arg == "yes" ? std::string() : arg);
            m_promptOpen = false;
            CloseDialog(true);
        }
    }
    else if (action == "about")
        OpenDialog(Dialog::About);
    else if (action == "langdialog")
        OpenDialog(Dialog::Language);
    else if (action == "close")
        CloseDialog();
    else if (action == "theme")
    {
        m_settings.theme = std::atoi(arg.c_str());
        SetTheme((PugTheme)m_settings.theme);
    }
    else if (action == "lang")
    {
        SetLanguage(arg);
        m_langPick = I18n::Get().CurrentCode();
    }
    else if (action == "search")
    {
        std::snprintf(m_langSearch, sizeof(m_langSearch), "%s", arg.c_str());
        m_langSearchSet = true;
        m_langScrollToPick = 3;
    }
    else if (action == "confirm" && m_screen == Screen::Language)
        FinishFirstRun();
    else if (action == "power")
        SetPowered(arg != "off");
    else if (action == "diagnose")
        RunDiagnose();
    else if (action == "fix")
        RunFix(arg);
    else if (action == "log")
        m_showLog = arg != "off";
    else if (action == "faq")
        m_openFaq = std::atoi(arg.c_str());
    else if (action == "hello")
        SayHello();
    else if (action == "woof")
    {
        ImVec2 c = ImGui::GetMainViewport()->GetCenter();
        PokePug(m_sidePug, c, S(80));
    }
    else
        std::fprintf(stderr, "[BluePug] script: unknown step '%s %s'\n", action.c_str(), arg.c_str());
}
