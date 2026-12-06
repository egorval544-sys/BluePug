// BlueZ backend: talks to bluetoothd (org.bluez) over D-Bus using sd-bus.
//
//  * device list: ObjectManager.GetManagedObjects, then InterfacesAdded /
//    InterfacesRemoved / PropertiesChanged signals (no polling);
//  * pairing: BluePug registers itself as the default pairing agent, so the
//    passkey / PIN / "does this code match?" questions become BluePug dialogs;
//  * diagnostics: D-Bus, bluetoothd, rfkill, adapter power, agent, half-paired
//    devices, Bluetooth audio support... with one-click fixes where possible.
//
// Everything runs on the UI thread: Poll() drains the bus without blocking.
// For tests, BLUEPUG_DBUS=session (or BLUEPUG_DBUS_ADDRESS=...) points it at
// another bus, where tools/mock_bluez.py pretends to be bluetoothd.

#include "bt/Bluetooth.h"
#include "bt/DeviceInfo.h"

#include <systemd/sd-bus.h>

#include <dirent.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/rfkill.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>

namespace bt {

namespace {

constexpr const char* kBlueZ = "org.bluez";
constexpr const char* kAgentPath = "/org/bluepug/agent";
constexpr uint64_t    kSec = 1000000ull;

std::string Trim(std::string s)
{
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ' || s.back() == '\t'))
        s.pop_back();
    size_t b = s.find_first_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b);
}

std::string ReadSmallFile(const std::string& path)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return std::string();
    char buf[512];
    size_t n = std::fread(buf, 1, sizeof(buf), f);
    std::fclose(f);
    return Trim(std::string(buf, n));
}

std::string CommandOutput(const char* cmd)
{
    FILE* p = popen(cmd, "r");
    if (!p)
        return std::string();
    std::string out;
    char buf[256];
    while (std::fgets(buf, sizeof(buf), p))
        out += buf;
    pclose(p);
    return Trim(out);
}

struct Rfkill
{
    int  count = 0;     // Bluetooth rfkill switches
    bool soft = false;
    bool hard = false;
    bool operator!=(const Rfkill& o) const { return count != o.count || soft != o.soft || hard != o.hard; }
};

Rfkill ReadRfkill()
{
    Rfkill info;
    DIR* dir = opendir("/sys/class/rfkill");
    if (!dir)
        return info;
    while (dirent* e = readdir(dir))
    {
        if (std::strncmp(e->d_name, "rfkill", 6) != 0)
            continue;
        std::string base = std::string("/sys/class/rfkill/") + e->d_name + "/";
        if (ReadSmallFile(base + "type") != "bluetooth")
            continue;
        info.count++;
        if (ReadSmallFile(base + "soft") == "1")
            info.soft = true;
        if (ReadSmallFile(base + "hard") == "1")
            info.hard = true;
    }
    closedir(dir);
    return info;
}

bool UnblockRfkill(std::string* error)
{
    int fd = open("/dev/rfkill", O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (fd < 0)
    {
        if (error)
            *error = std::strerror(errno);
        return false;
    }
    struct rfkill_event ev;
    std::memset(&ev, 0, sizeof(ev));
    ev.type = RFKILL_TYPE_BLUETOOTH;
    ev.op = RFKILL_OP_CHANGE_ALL;
    ev.soft = 0;
    ssize_t n = write(fd, &ev, RFKILL_EVENT_SIZE_V1);
    int saved = errno;
    close(fd);
    if (n < 0)
    {
        if (error)
            *error = std::strerror(saved);
        return false;
    }
    return true;
}

bool AnyGlob(const char* pattern)
{
    glob_t g;
    std::memset(&g, 0, sizeof(g));
    int r = glob(pattern, GLOB_NOSORT, nullptr, &g);
    bool found = (r == 0 && g.gl_pathc > 0);
    globfree(&g);
    return found;
}

// Is there a sound server plugin that can play to Bluetooth headphones?
// Missing it is the classic cause of "br-connection-profile-unavailable".
bool HaveBluetoothAudio()
{
    static const char* kPatterns[] = {
        "/usr/lib/*/spa-0.2/bluez5/libspa-bluez5.so",
        "/usr/lib/spa-0.2/bluez5/libspa-bluez5.so",
        "/usr/lib64/spa-0.2/bluez5/libspa-bluez5.so",
        "/usr/lib/*/pulse-*/modules/module-bluetooth-discover.so",
        "/usr/lib/pulse-*/modules/module-bluetooth-discover.so",
        "/usr/lib64/pulse-*/modules/module-bluetooth-discover.so",
        "/usr/lib/*/pulseaudio/modules/module-bluetooth-discover.so",
        "/usr/lib/pulseaudio/modules/module-bluetooth-discover.so",
        "/usr/lib64/pulseaudio/modules/module-bluetooth-discover.so",
    };
    for (const char* p : kPatterns)
        if (AnyGlob(p))
            return true;
    return false;
}

std::string ErrText(const sd_bus_error* e)
{
    if (!e)
        return std::string();
    std::string s = e->name ? e->name : "error";
    if (e->message && *e->message)
        s += std::string(": ") + e->message;
    return s;
}

const char* OpName(Op op)
{
    switch (op)
    {
    case Op::Power: return "Power";
    case Op::Discovery: return "Discovery";
    case Op::Pair: return "Pair";
    case Op::CancelPair: return "CancelPairing";
    case Op::Connect: return "Connect";
    case Op::Disconnect: return "Disconnect";
    case Op::Remove: return "Remove";
    case Op::Trust: return "Trust";
    case Op::Block: return "Block";
    case Op::Alias: return "Rename";
    case Op::Agent: return "Agent";
    case Op::Fix: return "Fix";
    }
    return "?";
}

// --- variant readers: each consumes one "v" or returns false (nothing read) --

bool PeekVariant(sd_bus_message* m, const char* sig)
{
    char type = 0;
    const char* contents = nullptr;
    if (sd_bus_message_peek_type(m, &type, &contents) <= 0 || type != SD_BUS_TYPE_VARIANT || !contents)
        return false;
    return std::strcmp(contents, sig) == 0;
}

bool VarString(sd_bus_message* m, std::string& out)
{
    const char* sig = PeekVariant(m, "s") ? "s" : PeekVariant(m, "o") ? "o" : nullptr;
    if (!sig)
        return false;
    const char* v = nullptr;
    if (sd_bus_message_read(m, "v", sig, &v) < 0)
        return false;
    out = v ? v : "";
    return true;
}

bool VarBool(sd_bus_message* m, bool& out)
{
    if (!PeekVariant(m, "b"))
        return false;
    int v = 0;
    if (sd_bus_message_read(m, "v", "b", &v) < 0)
        return false;
    out = v != 0;
    return true;
}

bool VarU32(sd_bus_message* m, uint32_t& out)
{
    if (!PeekVariant(m, "u"))
        return false;
    return sd_bus_message_read(m, "v", "u", &out) >= 0;
}

bool VarU16(sd_bus_message* m, uint16_t& out)
{
    if (!PeekVariant(m, "q"))
        return false;
    return sd_bus_message_read(m, "v", "q", &out) >= 0;
}

bool VarI16(sd_bus_message* m, int& out)
{
    if (!PeekVariant(m, "n"))
        return false;
    int16_t v = 0;
    if (sd_bus_message_read(m, "v", "n", &v) < 0)
        return false;
    out = v;
    return true;
}

bool VarByte(sd_bus_message* m, int& out)
{
    if (!PeekVariant(m, "y"))
        return false;
    uint8_t v = 0;
    if (sd_bus_message_read(m, "v", "y", &v) < 0)
        return false;
    out = v;
    return true;
}

bool VarStrv(sd_bus_message* m, std::vector<std::string>& out)
{
    if (!PeekVariant(m, "as"))
        return false;
    if (sd_bus_message_enter_container(m, SD_BUS_TYPE_VARIANT, "as") < 0)
        return false;
    char** l = nullptr;
    int r = sd_bus_message_read_strv(m, &l);
    out.clear();
    if (r >= 0 && l)
    {
        for (char** i = l; *i; i++)
        {
            out.push_back(*i);
            std::free(*i);
        }
        std::free(l);
    }
    sd_bus_message_exit_container(m);
    return r >= 0;
}

// Iterates an a{sv} dictionary. fn(key, m) must read the variant and return
// true, or return false to have it skipped.
template <class F>
int ReadProps(sd_bus_message* m, F&& fn)
{
    int r = sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sv}");
    if (r < 0)
        return r;
    while ((r = sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sv")) > 0)
    {
        const char* key = nullptr;
        r = sd_bus_message_read(m, "s", &key);
        if (r < 0)
            return r;
        if (!fn(key, m))
        {
            r = sd_bus_message_skip(m, "v");
            if (r < 0)
                return r;
        }
        r = sd_bus_message_exit_container(m);
        if (r < 0)
            return r;
    }
    if (r < 0)
        return r;
    return sd_bus_message_exit_container(m);
}

std::vector<std::string> ReadStrv(sd_bus_message* m)
{
    std::vector<std::string> out;
    char** l = nullptr;
    if (sd_bus_message_read_strv(m, &l) >= 0 && l)
    {
        for (char** i = l; *i; i++)
        {
            out.push_back(*i);
            std::free(*i);
        }
        std::free(l);
    }
    return out;
}

} // namespace

class BlueZBackend final : public Backend
{
public:
    ~BlueZBackend() override { Stop(); }

    const char* Name() const override { return "BlueZ"; }

    bool Start() override
    {
        m_rfkill = ReadRfkill();
        OpenBus();   // failures are kept in m_error and explained by the UI / Pug Doctor
        return true;
    }

    void Stop() override
    {
        if (!m_bus)
            return;
        DropPrompts(true, false);
        if (m_agentRegistered)
        {
            // Give pairing back to the desktop's own agent right away.
            sd_bus_message* m = nullptr;
            if (sd_bus_message_new_method_call(m_bus, &m, kBlueZ, "/org/bluez", "org.bluez.AgentManager1", "UnregisterAgent") >= 0 &&
                sd_bus_message_append(m, "o", kAgentPath) >= 0)
            {
                sd_bus_error e{};
                sd_bus_call(m_bus, m, 2 * kSec, &e, nullptr);
                sd_bus_error_free(&e);
            }
            sd_bus_message_unref(m);
            m_agentRegistered = false;
        }
        m_bus = sd_bus_flush_close_unref(m_bus);
        m_calls.clear();
    }

    void Poll(double now) override
    {
        m_now = now;
        if (!m_bus && now >= m_retryAt)
            OpenBus();
        if (m_bus)
        {
            for (int i = 0; i < 2000; i++)
            {
                int r = sd_bus_process(m_bus, nullptr);
                if (r == 0)
                    break;
                if (r < 0)
                {
                    BusLost(r);
                    break;
                }
            }
        }
        if (now - m_lastRfkill > 1.0)
        {
            m_lastRfkill = now;
            Rfkill rk = ReadRfkill();
            if (rk != m_rfkill)
            {
                if (rk.soft != m_rfkill.soft || rk.hard != m_rfkill.hard)
                    Log(rk.soft || rk.hard ? LogLevel::Warn : LogLevel::Info,
                        std::string("rfkill: Bluetooth is ") + (rk.hard ? "hard blocked" : rk.soft ? "soft blocked" : "unblocked"));
                m_rfkill = rk;
                m_rev++;
            }
        }
        if (m_dirty)
            RebuildView();
    }

    bool        Ready() const override { return m_bus && m_serviceUp; }
    bool        RadioBlocked() const override { return m_rfkill.soft || m_rfkill.hard; }
    bool        RadioHardBlocked() const override { return m_rfkill.hard; }
    std::string StatusError() const override
    {
        if (!m_bus)
            return m_error;
        if (!m_serviceUp)
            return m_serviceError.empty() ? std::string("org.bluez is not on the bus") : m_serviceError;
        return std::string();
    }

    const std::vector<Adapter>& Adapters() const override { return m_adapters; }
    int                         CurrentAdapter() const override { return m_current; }
    const std::vector<Device>&  Devices() const override { return m_view; }
    uint64_t                    Revision() const override { return m_rev; }

    void SelectAdapter(int index) override
    {
        if (index < 0 || index >= (int)m_adapters.size())
            return;
        m_currentPath = m_adapters[(size_t)index].id;
        m_dirty = true;
        RebuildView();
    }

    // ---- operations ---------------------------------------------------------

    void SetPowered(bool on) override
    {
        const Adapter* a = Current();
        if (!a)
            return OpDone(Op::Power, std::string(), false, "org.bluez.Error.NotReady", "No Bluetooth adapter");
        if (on && m_rfkill.soft && !m_rfkill.hard)
        {
            std::string err;
            if (UnblockRfkill(&err))
                Log(LogLevel::Info, "rfkill: unblocked Bluetooth");
            else
                Log(LogLevel::Warn, "rfkill: could not unblock (" + err + ")");
        }
        SetBoolProp(a->id, "org.bluez.Adapter1", "Powered", on, [this](const sd_bus_error* e) { Done(Op::Power, std::string(), e); });
    }

    void StartDiscovery() override
    {
        const Adapter* a = Current();
        if (!a)
            return OpDone(Op::Discovery, std::string(), false, "org.bluez.Error.NotReady", "No Bluetooth adapter");
        Async(kBlueZ, a->id.c_str(), "org.bluez.Adapter1", "StartDiscovery", [this](sd_bus_message*, const sd_bus_error* e) {
            if (e && e->name && std::strstr(e->name, "InProgress"))
                e = nullptr;   // someone else is already scanning: fine
            Done(Op::Discovery, std::string(), e);
        });
    }

    void StopDiscovery() override
    {
        const Adapter* a = Current();
        if (!a)
            return;
        Async(kBlueZ, a->id.c_str(), "org.bluez.Adapter1", "StopDiscovery", [](sd_bus_message*, const sd_bus_error*) {});
    }

    void Pair(const std::string& id) override
    {
        Log(LogLevel::Info, "Pairing with " + Label(id));
        Async(kBlueZ, id.c_str(), "org.bluez.Device1", "Pair", [this, id](sd_bus_message*, const sd_bus_error* e) {
            ClosePromptsFor(id);
            if (!e)
                Log(LogLevel::Info, "Paired with " + Label(id));
            Done(Op::Pair, id, e);
        }, nullptr, 120 * kSec);
    }

    void CancelPairing(const std::string& id) override
    {
        Async(kBlueZ, id.c_str(), "org.bluez.Device1", "CancelPairing", [](sd_bus_message*, const sd_bus_error*) {});
    }

    void Connect(const std::string& id) override
    {
        Log(LogLevel::Info, "Connecting to " + Label(id));
        Async(kBlueZ, id.c_str(), "org.bluez.Device1", "Connect",
              [this, id](sd_bus_message*, const sd_bus_error* e) { Done(Op::Connect, id, e); }, nullptr, 60 * kSec);
    }

    void Disconnect(const std::string& id) override
    {
        Async(kBlueZ, id.c_str(), "org.bluez.Device1", "Disconnect",
              [this, id](sd_bus_message*, const sd_bus_error* e) { Done(Op::Disconnect, id, e); }, nullptr, 30 * kSec);
    }

    void Remove(const std::string& id) override
    {
        auto it = m_devs.find(id);
        std::string adapter = (it != m_devs.end() && !it->second.adapter.empty()) ? it->second.adapter : m_currentPath;
        if (adapter.empty())
            return OpDone(Op::Remove, id, false, "org.bluez.Error.DoesNotExist", "Unknown device");
        Log(LogLevel::Info, "Forgetting " + Label(id));
        Async(kBlueZ, adapter.c_str(), "org.bluez.Adapter1", "RemoveDevice",
              [this, id](sd_bus_message*, const sd_bus_error* e) { Done(Op::Remove, id, e); },
              [id](sd_bus_message* m) { return sd_bus_message_append(m, "o", id.c_str()); });
    }

    void SetTrusted(const std::string& id, bool trusted) override
    {
        SetBoolProp(id, "org.bluez.Device1", "Trusted", trusted, [this, id](const sd_bus_error* e) { Done(Op::Trust, id, e); });
    }

    void SetBlocked(const std::string& id, bool blocked) override
    {
        SetBoolProp(id, "org.bluez.Device1", "Blocked", blocked, [this, id](const sd_bus_error* e) { Done(Op::Block, id, e); });
    }

    void SetAlias(const std::string& id, const std::string& alias) override
    {
        // An empty alias makes BlueZ fall back to the device's own name.
        std::string value = alias;
        Async(kBlueZ, id.c_str(), "org.freedesktop.DBus.Properties", "Set",
              [this, id](sd_bus_message*, const sd_bus_error* e) { Done(Op::Alias, id, e); },
              [value](sd_bus_message* m) { return sd_bus_message_append(m, "ssv", "org.bluez.Device1", "Alias", "s", value.c_str()); });
    }

    void AnswerPrompt(uint64_t token, bool accept, const std::string& value) override
    {
        auto it = std::find_if(m_prompts.begin(), m_prompts.end(), [&](const Pending& p) { return p.prompt.token == token; });
        if (it == m_prompts.end())
            return;
        Pending p = *it;
        m_prompts.erase(it);
        if (p.msg)
        {
            int r = 0;
            if (!accept)
            {
                bool entry = p.prompt.kind == PromptKind::EnterPin || p.prompt.kind == PromptKind::EnterPasskey;
                r = sd_bus_reply_method_errorf(p.msg, entry ? "org.bluez.Error.Canceled" : "org.bluez.Error.Rejected",
                                               "%s", "Declined in BluePug");
            }
            else if (p.prompt.kind == PromptKind::EnterPin)
                r = sd_bus_reply_method_return(p.msg, "s", value.c_str());
            else if (p.prompt.kind == PromptKind::EnterPasskey)
                r = sd_bus_reply_method_return(p.msg, "u", (uint32_t)std::strtoul(value.c_str(), nullptr, 10));
            else
                r = sd_bus_reply_method_return(p.msg, nullptr);
            if (r < 0)
                Log(LogLevel::Warn, std::string("Could not answer bluetoothd: ") + std::strerror(-r));
            sd_bus_message_unref(p.msg);
        }
        PromptEvent(Event::Type::PromptClose, p.prompt);
        m_rev++;
    }

    // ---- diagnostics --------------------------------------------------------

    std::vector<DiagItem> Diagnose() override
    {
        std::vector<DiagItem> out;
        auto item = [&](const char* id, const char* title, DiagState st) -> DiagItem& {
            DiagItem d;
            d.id = id;
            d.titleKey = title;
            d.state = st;
            out.push_back(d);
            return out.back();
        };

        if (!m_bus)
        {
            DiagItem& d = item("dbus", "diag.dbus", DiagState::Problem);
            d.detail = m_error;
            d.detailKey = "diag.dbus.detail";
            d.command = "systemctl status dbus";
        }

        if (m_bus)
        {
            if (m_serviceUp)
            {
                DiagItem& d = item("service", "diag.service", DiagState::Ok);
                if (m_version.empty())
                    m_version = CommandOutput("bluetoothctl --version 2>/dev/null");
                d.detail = m_version.empty() ? std::string("bluetoothd") : m_version;
            }
            else
            {
                DiagItem& d = item("service", "diag.service", DiagState::Problem);
                d.detail = m_serviceError;
                d.detailKey = "diag.service.down";
                d.fixId = "start_service";
                d.fixLabelKey = "fix.start_service";
                d.command = "sudo systemctl enable --now bluetooth";
            }
        }

        {
            Rfkill rk = ReadRfkill();
            if (rk.hard)
            {
                DiagItem& d = item("rfkill", "diag.rfkill", DiagState::Problem);
                d.detailKey = "diag.rfkill.hard";
                d.detail = "rfkill: hard blocked";
                d.command = "rfkill list bluetooth";
            }
            else if (rk.soft)
            {
                DiagItem& d = item("rfkill", "diag.rfkill", DiagState::Problem);
                d.detailKey = "diag.rfkill.soft";
                d.detail = "rfkill: soft blocked";
                d.fixId = "rfkill_unblock";
                d.fixLabelKey = "fix.rfkill_unblock";
                d.command = "rfkill unblock bluetooth";
            }
            else
            {
                DiagItem& d = item("rfkill", "diag.rfkill", DiagState::Ok);
                d.detail = rk.count ? "rfkill: unblocked" : "rfkill: no Bluetooth switch";
            }
        }

        if (m_bus && m_serviceUp)
        {
            if (m_adapters.empty())
            {
                DiagItem& d = item("adapter", "diag.adapter", DiagState::Problem);
                d.detailKey = "diag.adapter.none";
                bool btusb = access("/sys/module/btusb", F_OK) == 0;
                d.detail = std::string("btusb driver: ") + (btusb ? "loaded" : "not loaded");
                d.command = btusb ? "sudo dmesg | grep -i blue" : "sudo modprobe btusb";
            }
            else
            {
                const Adapter* a = Current();
                DiagItem& d = item("adapter", "diag.adapter", DiagState::Ok);
                if (a)
                    d.detail = a->name + " (" + a->address + ")";
                if (m_adapters.size() > 1)
                    d.detail += " +" + std::to_string(m_adapters.size() - 1);

                if (a)
                {
                    auto st = m_adapterState.find(a->id);
                    std::string powerState = st != m_adapterState.end() ? st->second.powerState : std::string();
                    if (a->powered)
                        item("powered", "diag.powered", DiagState::Ok);
                    else
                    {
                        DiagItem& p = item("powered", "diag.powered", DiagState::Problem);
                        p.detailKey = "diag.powered.off";
                        p.detail = powerState.empty() ? std::string("Powered: no") : "PowerState: " + powerState;
                        p.fixId = "power_on";
                        p.fixLabelKey = "fix.power_on";
                        p.command = "bluetoothctl power on";
                    }
                    if (!a->pairable)
                    {
                        DiagItem& p = item("pairable", "diag.pairable", DiagState::Warning);
                        p.detailKey = "diag.pairable.off";
                        p.fixId = "pairable_on";
                        p.fixLabelKey = "fix.pairable_on";
                        p.command = "bluetoothctl pairable on";
                    }
                }
            }

            if (m_agentRegistered)
            {
                DiagItem& d = item("agent", "diag.agent", m_agentDefault ? DiagState::Ok : DiagState::Warning);
                if (!m_agentDefault)
                {
                    d.detail = m_agentError;
                    d.detailKey = "diag.agent.notdefault";
                    d.fixId = "register_agent";
                    d.fixLabelKey = "fix.register_agent";
                }
            }
            else
            {
                DiagItem& d = item("agent", "diag.agent", DiagState::Warning);
                d.detail = m_agentError;
                d.detailKey = "diag.agent.missing";
                d.fixId = "register_agent";
                d.fixLabelKey = "fix.register_agent";
            }

            std::string untrusted, blocked, stale;
            bool audio = false;
            for (const Device& dev : m_view)
            {
                std::string label = Label(dev.id);
                if (dev.paired && !dev.trusted && IsInput(dev.kind))
                    untrusted += (untrusted.empty() ? "" : ", ") + label;
                if (dev.blocked)
                    blocked += (blocked.empty() ? "" : ", ") + label;
                if (dev.paired && !dev.bonded && (IsInput(dev.kind) || IsAudio(dev.kind)))
                    stale += (stale.empty() ? "" : ", ") + label;
                if (dev.paired && IsAudio(dev.kind))
                    audio = true;
            }
            if (!untrusted.empty())
            {
                DiagItem& d = item("untrusted_input", "diag.untrusted", DiagState::Warning);
                d.detail = untrusted;
                d.detailKey = "diag.untrusted.detail";
                d.fixId = "trust_inputs";
                d.fixLabelKey = "fix.trust_inputs";
            }
            if (!blocked.empty())
            {
                DiagItem& d = item("blocked", "diag.blocked", DiagState::Warning);
                d.detail = blocked;
                d.detailKey = "diag.blocked.detail";
                d.fixId = "unblock_all";
                d.fixLabelKey = "fix.unblock_all";
            }
            if (!stale.empty())
            {
                DiagItem& d = item("stale", "diag.stale", DiagState::Warning);
                d.detail = stale;
                d.detailKey = "diag.stale.detail";
                d.fixId = "repair_stale";
                d.fixLabelKey = "fix.repair_stale";
            }
            if (audio && !HaveBluetoothAudio())
            {
                DiagItem& d = item("audio", "diag.audio", DiagState::Warning);
                d.detailKey = "diag.audio.detail";
                d.command = "sudo apt install libspa-0.2-bluetooth   # Fedora: pipewire, Arch: pipewire-pulse";
            }

            DiagItem& r = item("restart", "diag.restart", DiagState::Info);
            r.detailKey = "diag.restart.detail";
            r.fixId = "restart_adapter";
            r.fixLabelKey = "fix.restart_adapter";

            DiagItem& s = item("restart_service", "diag.restart_service", DiagState::Info);
            s.detailKey = "diag.restart_service.detail";
            s.fixId = "restart_service";
            s.fixLabelKey = "fix.restart_service";
            s.command = "sudo systemctl restart bluetooth";
        }
        return out;
    }

    void RunFix(const std::string& fixId) override
    {
        Log(LogLevel::Info, "Running fix: " + fixId);
        const Adapter* a = Current();
        std::string adapter = a ? a->id : std::string();

        if (fixId == "rfkill_unblock")
        {
            std::string err;
            if (UnblockRfkill(&err))
            {
                m_rfkill = ReadRfkill();
                m_rev++;
                OpDone(Op::Fix, fixId, true);
            }
            else
                OpDone(Op::Fix, fixId, false, "org.freedesktop.DBus.Error.AccessDenied", "/dev/rfkill: " + err);
        }
        else if (fixId == "power_on")
        {
            if (adapter.empty())
                return OpDone(Op::Fix, fixId, false, "org.bluez.Error.NotReady", "No Bluetooth adapter");
            if (m_rfkill.soft && !m_rfkill.hard)
                UnblockRfkill(nullptr);
            SetBoolProp(adapter, "org.bluez.Adapter1", "Powered", true, [this, fixId](const sd_bus_error* e) { Done(Op::Fix, fixId, e); });
        }
        else if (fixId == "pairable_on")
        {
            if (adapter.empty())
                return OpDone(Op::Fix, fixId, false, "org.bluez.Error.NotReady", "No Bluetooth adapter");
            SetBoolProp(adapter, "org.bluez.Adapter1", "Pairable", true, [this, fixId](const sd_bus_error* e) { Done(Op::Fix, fixId, e); });
        }
        else if (fixId == "restart_adapter")
        {
            if (adapter.empty())
                return OpDone(Op::Fix, fixId, false, "org.bluez.Error.NotReady", "No Bluetooth adapter");
            SetBoolProp(adapter, "org.bluez.Adapter1", "Powered", false, [this, fixId, adapter](const sd_bus_error* e) {
                if (e)
                    return Done(Op::Fix, fixId, e);
                SetBoolProp(adapter, "org.bluez.Adapter1", "Powered", true, [this, fixId](const sd_bus_error* e2) { Done(Op::Fix, fixId, e2); });
            });
        }
        else if (fixId == "start_service" || fixId == "restart_service")
        {
            // Ask systemd directly; polkit shows the admin password dialog if needed.
            Async("org.freedesktop.systemd1", "/org/freedesktop/systemd1", "org.freedesktop.systemd1.Manager",
                  fixId == "start_service" ? "StartUnit" : "RestartUnit",
                  [this, fixId](sd_bus_message*, const sd_bus_error* e) { Done(Op::Fix, fixId, e); },
                  [](sd_bus_message* m) { return sd_bus_message_append(m, "ss", "bluetooth.service", "replace"); },
                  120 * kSec, true);
        }
        else if (fixId == "register_agent")
        {
            RegisterAgent([this, fixId](const sd_bus_error* e) { Done(Op::Fix, fixId, e); });
        }
        else if (fixId == "trust_inputs" || fixId == "unblock_all" || fixId == "repair_stale")
        {
            std::vector<std::string> ids;
            for (const Device& d : m_view)
            {
                if (fixId == "trust_inputs" && d.paired && !d.trusted && IsInput(d.kind))
                    ids.push_back(d.id);
                if (fixId == "unblock_all" && d.blocked)
                    ids.push_back(d.id);
                if (fixId == "repair_stale" && d.paired && !d.bonded && (IsInput(d.kind) || IsAudio(d.kind)))
                    ids.push_back(d.id);
            }
            if (ids.empty())
                return OpDone(Op::Fix, fixId, true);
            struct BatchState
            {
                int         left = 0;
                std::string errName, errMsg;
            };
            auto st = std::make_shared<BatchState>();
            st->left = (int)ids.size();
            auto finish = [this, st, fixId](const sd_bus_error* e) {
                if (e && st->errName.empty())
                {
                    st->errName = e->name ? e->name : "error";
                    st->errMsg = e->message ? e->message : "";
                }
                if (--st->left == 0)
                    OpDone(Op::Fix, fixId, st->errName.empty(), st->errName, st->errMsg);
            };
            for (const std::string& id : ids)
            {
                if (fixId == "trust_inputs")
                    SetBoolProp(id, "org.bluez.Device1", "Trusted", true, finish);
                else if (fixId == "unblock_all")
                    SetBoolProp(id, "org.bluez.Device1", "Blocked", false, finish);
                else
                {
                    auto it = m_devs.find(id);
                    std::string ad = (it != m_devs.end() && !it->second.adapter.empty()) ? it->second.adapter : adapter;
                    Async(kBlueZ, ad.c_str(), "org.bluez.Adapter1", "RemoveDevice",
                          [finish](sd_bus_message*, const sd_bus_error* e) { finish(e); },
                          [id](sd_bus_message* m) { return sd_bus_message_append(m, "o", id.c_str()); });
                }
            }
        }
        else
            OpDone(Op::Fix, fixId, false, "org.bluez.Error.NotSupported", "Unknown fix");
    }

private:
    using ReplyFn = std::function<void(sd_bus_message*, const sd_bus_error*)>;
    using AppendFn = std::function<int(sd_bus_message*)>;
    using DoneFn = std::function<void(const sd_bus_error*)>;

    struct Call
    {
        BlueZBackend* self = nullptr;
        uint64_t      id = 0;
        ReplyFn       fn;
    };

    struct DevState
    {
        Device      d;
        std::string adapter;        // object path
        bool        hasDevice = false;
        bool        sawBonded = false;
    };

    struct AdapterState
    {
        std::string name, alias, powerState;
    };

    struct Pending
    {
        Prompt          prompt;
        sd_bus_message* msg = nullptr;   // method call waiting for our answer (nullptr: display only)
    };

    // ---- bus plumbing -------------------------------------------------------

    void OpenBus()
    {
        m_retryAt = m_now + 5.0;
        sd_bus* bus = nullptr;
        int r = 0;
        const char* address = std::getenv("BLUEPUG_DBUS_ADDRESS");
        const char* which = std::getenv("BLUEPUG_DBUS");
        const char* what = "system";
        if (address && *address)
        {
            what = address;
            r = sd_bus_new(&bus);
            if (r >= 0) r = sd_bus_set_address(bus, address);
            if (r >= 0) r = sd_bus_set_bus_client(bus, 1);
            if (r >= 0) r = sd_bus_start(bus);
        }
        else if (which && std::strcmp(which, "session") == 0)
        {
            what = "session";
            r = sd_bus_open_user(&bus);
        }
        else
            r = sd_bus_open_system(&bus);

        if (r < 0)
        {
            if (bus)
                sd_bus_unref(bus);
            std::string err = std::string("Cannot connect to the D-Bus ") + what + " bus: " + std::strerror(-r);
            if (err != m_error)
                Log(LogLevel::Error, err);
            m_error = err;
            m_rev++;
            return;
        }
        m_bus = bus;
        m_error.clear();
        Log(LogLevel::Info, std::string("Connected to the D-Bus ") + what + " bus");

        AddMatch("type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager',member='InterfacesAdded'",
                 &BlueZBackend::OnInterfacesAdded);
        AddMatch("type='signal',sender='org.bluez',interface='org.freedesktop.DBus.ObjectManager',member='InterfacesRemoved'",
                 &BlueZBackend::OnInterfacesRemoved);
        AddMatch("type='signal',sender='org.bluez',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged',"
                 "path_namespace='/org/bluez'",
                 &BlueZBackend::OnPropertiesChanged);
        AddMatch("type='signal',sender='org.freedesktop.DBus',path='/org/freedesktop/DBus',interface='org.freedesktop.DBus',"
                 "member='NameOwnerChanged',arg0='org.bluez'",
                 &BlueZBackend::OnNameOwnerChanged);

        r = sd_bus_add_object_vtable(m_bus, nullptr, kAgentPath, "org.bluez.Agent1", AgentVtable(), this);
        if (r < 0)
            Log(LogLevel::Error, std::string("Cannot export the pairing agent: ") + std::strerror(-r));

        LoadObjects();
    }

    void AddMatch(const char* rule, sd_bus_message_handler_t fn)
    {
        int r = sd_bus_add_match(m_bus, nullptr, rule, fn, this);
        if (r < 0)
            Log(LogLevel::Warn, std::string("D-Bus match failed: ") + std::strerror(-r));
    }

    void BusLost(int r)
    {
        std::string err = std::string("Lost the D-Bus connection: ") + std::strerror(-r);
        Log(LogLevel::Error, err);
        DropPrompts(false, true);
        m_bus = sd_bus_flush_close_unref(m_bus);
        m_calls.clear();
        ClearObjects();
        m_serviceUp = false;
        m_agentRegistered = m_agentDefault = false;
        m_bluezOwner.clear();
        m_error = err;
        m_retryAt = m_now + 3.0;
        m_dirty = true;
        RebuildView();
    }

    void Async(const char* dest, const char* path, const char* iface, const char* member, ReplyFn fn,
               const AppendFn& append = nullptr, uint64_t timeout = 0, bool interactive = false)
    {
        if (!m_bus)
        {
            sd_bus_error e{};
            sd_bus_error_set(&e, "org.freedesktop.DBus.Error.Disconnected", m_error.empty() ? "Not connected" : m_error.c_str());
            fn(nullptr, &e);
            sd_bus_error_free(&e);
            return;
        }
        sd_bus_message* m = nullptr;
        int r = sd_bus_message_new_method_call(m_bus, &m, dest, path, iface, member);
        if (r >= 0 && append)
            r = append(m);
        if (r >= 0 && interactive)
            r = sd_bus_message_set_allow_interactive_authorization(m, 1);
        std::unique_ptr<Call> call;
        if (r >= 0)
        {
            call.reset(new Call());
            call->self = this;
            call->id = ++m_callSeq;
            call->fn = fn;
            r = sd_bus_call_async(m_bus, nullptr, m, &BlueZBackend::OnReply, call.get(), timeout);
        }
        sd_bus_message_unref(m);
        if (r < 0)
        {
            sd_bus_error e{};
            sd_bus_error_set_errno(&e, r);
            fn(nullptr, &e);
            sd_bus_error_free(&e);
            return;
        }
        uint64_t id = call->id;
        m_calls[id] = std::move(call);
    }

    static int OnReply(sd_bus_message* m, void* userdata, sd_bus_error*)
    {
        Call* c = static_cast<Call*>(userdata);
        BlueZBackend* self = c->self;
        ReplyFn fn = std::move(c->fn);
        uint64_t id = c->id;
        self->m_calls.erase(id);   // frees c
        const sd_bus_error* e = sd_bus_message_is_method_error(m, nullptr) ? sd_bus_message_get_error(m) : nullptr;
        fn(m, e);
        self->m_rev++;
        return 0;
    }

    void SetBoolProp(const std::string& path, const char* iface, const char* name, bool value, DoneFn done)
    {
        std::string i = iface, n = name;
        Async(kBlueZ, path.c_str(), "org.freedesktop.DBus.Properties", "Set",
              [done](sd_bus_message*, const sd_bus_error* e) {
                  if (done)
                      done(e);
              },
              [i, n, value](sd_bus_message* m) { return sd_bus_message_append(m, "ssv", i.c_str(), n.c_str(), "b", (int)value); });
    }

    void Done(Op op, const std::string& id, const sd_bus_error* e)
    {
        if (e)
        {
            Log(LogLevel::Error, std::string(OpName(op)) + (id.empty() ? std::string() : " " + Label(id)) + " failed: " + ErrText(e));
            OpDone(op, id, false, e->name ? e->name : "error", e->message ? e->message : "");
        }
        else
            OpDone(op, id, true);
        m_rev++;
    }

    // ---- object tree --------------------------------------------------------

    void LoadObjects()
    {
        Async(kBlueZ, "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects",
              [this](sd_bus_message* reply, const sd_bus_error* e) {
                  if (e)
                  {
                      m_serviceUp = false;
                      m_serviceError = ErrText(e);
                      Log(LogLevel::Warn, "bluetoothd is not reachable: " + m_serviceError);
                      m_dirty = true;
                      return;
                  }
                  ClearObjects();
                  ParseManagedObjects(reply);
                  m_serviceUp = true;
                  m_serviceError.clear();
                  size_t devices = 0;
                  for (auto& kv : m_devs)
                      devices += kv.second.hasDevice ? 1 : 0;
                  Log(LogLevel::Info, "bluetoothd: " + std::to_string(m_adapterState.size()) + " adapter(s), " +
                                          std::to_string(devices) + " known device(s)");
                  FetchOwner();
                  RegisterAgent(nullptr);
                  m_dirty = true;
              },
              nullptr, 20 * kSec);
    }

    void FetchOwner()
    {
        Async("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner",
              [this](sd_bus_message* reply, const sd_bus_error* e) {
                  const char* owner = nullptr;
                  if (!e && reply && sd_bus_message_read(reply, "s", &owner) >= 0 && owner)
                      m_bluezOwner = owner;
              },
              [](sd_bus_message* m) { return sd_bus_message_append(m, "s", kBlueZ); });
    }

    void RegisterAgent(DoneFn done)
    {
        Async(kBlueZ, "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent",
              [this, done](sd_bus_message*, const sd_bus_error* e) {
                  if (e && !(e->name && std::strstr(e->name, "AlreadyExists")))
                  {
                      m_agentRegistered = m_agentDefault = false;
                      m_agentError = ErrText(e);
                      Log(LogLevel::Warn, "Could not register the pairing agent: " + m_agentError);
                      if (done)
                          done(e);
                      return;
                  }
                  m_agentRegistered = true;
                  Async(kBlueZ, "/org/bluez", "org.bluez.AgentManager1", "RequestDefaultAgent",
                        [this, done](sd_bus_message*, const sd_bus_error* e2) {
                            m_agentDefault = !e2;
                            m_agentError = ErrText(e2);
                            Log(e2 ? LogLevel::Warn : LogLevel::Info,
                                e2 ? "Pairing agent registered, but not as default: " + m_agentError
                                   : std::string("Pairing agent registered (BluePug answers pairing questions)"));
                            if (done)
                                done(nullptr);
                        },
                        [](sd_bus_message* m) { return sd_bus_message_append(m, "o", kAgentPath); });
              },
              [](sd_bus_message* m) { return sd_bus_message_append(m, "os", kAgentPath, "KeyboardDisplay"); });
    }

    void ClearObjects()
    {
        m_adapterMap.clear();
        m_adapterState.clear();
        m_devs.clear();
        m_dirty = true;
    }

    void ParseManagedObjects(sd_bus_message* m)
    {
        if (sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{oa{sa{sv}}}") < 0)
            return;
        while (sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "oa{sa{sv}}") > 0)
        {
            const char* path = nullptr;
            if (sd_bus_message_read(m, "o", &path) < 0)
                break;
            ParseInterfaces(path, m);
            if (sd_bus_message_exit_container(m) < 0)
                break;
        }
        sd_bus_message_exit_container(m);
    }

    void ParseInterfaces(const std::string& path, sd_bus_message* m)
    {
        if (sd_bus_message_enter_container(m, SD_BUS_TYPE_ARRAY, "{sa{sv}}") < 0)
            return;
        while (sd_bus_message_enter_container(m, SD_BUS_TYPE_DICT_ENTRY, "sa{sv}") > 0)
        {
            const char* iface = nullptr;
            if (sd_bus_message_read(m, "s", &iface) < 0)
                break;
            if (!ApplyInterface(path, iface, m))
                sd_bus_message_skip(m, "a{sv}");
            if (sd_bus_message_exit_container(m) < 0)
                break;
        }
        sd_bus_message_exit_container(m);
    }

    // Reads an a{sv} for a known interface; returns false if not consumed.
    bool ApplyInterface(const std::string& path, const char* iface, sd_bus_message* m)
    {
        if (std::strcmp(iface, "org.bluez.Adapter1") == 0)
        {
            bool isNew = m_adapterMap.find(path) == m_adapterMap.end();
            Adapter& a = m_adapterMap[path];
            AdapterState& st = m_adapterState[path];
            a.id = path;
            ReadProps(m, [&](const char* k, sd_bus_message* mm) { return ApplyAdapterProp(a, st, k, mm); });
            a.name = st.alias.empty() ? st.name : st.alias;
            if (a.name.empty())
                a.name = path.substr(path.rfind('/') + 1);
            if (isNew && m_serviceUp)
                Log(LogLevel::Info, "Adapter added: " + a.name + " (" + a.address + ")");
            m_dirty = true;
            return true;
        }
        if (std::strcmp(iface, "org.bluez.Device1") == 0)
        {
            DevState& s = m_devs[path];
            bool isNew = !s.hasDevice;
            s.d.id = path;
            s.hasDevice = true;
            ReadProps(m, [&](const char* k, sd_bus_message* mm) { return ApplyDeviceProp(s, k, mm); });
            Finalize(s);
            if (isNew && m_serviceUp)
                Log(LogLevel::Info, "Found " + (IsNameless(s.d) ? std::string("(no name)") : DisplayName(s.d)) + " [" + s.d.address + "]");
            m_dirty = true;
            return true;
        }
        if (std::strcmp(iface, "org.bluez.Battery1") == 0)
        {
            DevState& s = m_devs[path];
            s.d.id = path;
            ReadProps(m, [&](const char* k, sd_bus_message* mm) {
                return std::strcmp(k, "Percentage") == 0 && VarByte(mm, s.d.battery);
            });
            m_dirty = true;
            return true;
        }
        return false;
    }

    bool ApplyAdapterProp(Adapter& a, AdapterState& st, const char* k, sd_bus_message* m)
    {
        if (!std::strcmp(k, "Address")) return VarString(m, a.address);
        if (!std::strcmp(k, "Name")) return VarString(m, st.name);
        if (!std::strcmp(k, "Alias")) return VarString(m, st.alias);
        if (!std::strcmp(k, "Powered")) return VarBool(m, a.powered);
        if (!std::strcmp(k, "Discovering")) return VarBool(m, a.discovering);
        if (!std::strcmp(k, "Discoverable")) return VarBool(m, a.discoverable);
        if (!std::strcmp(k, "Pairable")) return VarBool(m, a.pairable);
        if (!std::strcmp(k, "PowerState")) return VarString(m, st.powerState);
        return false;
    }

    bool ApplyDeviceProp(DevState& s, const char* k, sd_bus_message* m)
    {
        Device& d = s.d;
        if (!std::strcmp(k, "Address")) return VarString(m, d.address);
        if (!std::strcmp(k, "AddressType")) return VarString(m, d.addressType);
        if (!std::strcmp(k, "Name")) return VarString(m, d.name);
        if (!std::strcmp(k, "Alias")) return VarString(m, d.alias);
        if (!std::strcmp(k, "Icon")) return VarString(m, d.icon);
        if (!std::strcmp(k, "Class")) return VarU32(m, d.cod);
        if (!std::strcmp(k, "Appearance")) return VarU16(m, d.appearance);
        if (!std::strcmp(k, "RSSI"))
        {
            if (!VarI16(m, d.rssi))
                return false;
            d.lastSeen = m_now;
            return true;
        }
        if (!std::strcmp(k, "TxPower")) return VarI16(m, d.txPower);
        if (!std::strcmp(k, "Paired")) return VarBool(m, d.paired);
        if (!std::strcmp(k, "Bonded"))
        {
            s.sawBonded = true;
            return VarBool(m, d.bonded);
        }
        if (!std::strcmp(k, "Trusted")) return VarBool(m, d.trusted);
        if (!std::strcmp(k, "Blocked")) return VarBool(m, d.blocked);
        if (!std::strcmp(k, "Connected")) return VarBool(m, d.connected);
        if (!std::strcmp(k, "LegacyPairing")) return VarBool(m, d.legacyPairing);
        if (!std::strcmp(k, "ServicesResolved")) return VarBool(m, d.servicesResolved);
        if (!std::strcmp(k, "UUIDs")) return VarStrv(m, d.uuids);
        if (!std::strcmp(k, "Modalias")) return VarString(m, d.modalias);
        if (!std::strcmp(k, "Adapter")) return VarString(m, s.adapter);
        return false;
    }

    void Finalize(DevState& s)
    {
        Device& d = s.d;
        if (!s.sawBonded)
            d.bonded = d.paired;   // BlueZ < 5.67 has no "Bonded"
        if (s.adapter.empty())
        {
            size_t slash = s.d.id.rfind('/');
            if (slash != std::string::npos)
                s.adapter = s.d.id.substr(0, slash);
        }
        d.kind = Classify(d);
        bool gatt = false;
        for (const std::string& u : d.uuids)
        {
            std::string su = ShortUuid(u);
            if (su.size() == 4 && su[0] == '1' && su[1] == '8')
                gatt = true;
        }
        if (d.addressType == "random")
            d.transport = Transport::LE;
        else if (d.cod != 0 && (d.appearance != 0 || gatt))
            d.transport = Transport::Dual;
        else if (d.cod != 0)
            d.transport = Transport::Classic;
        else if (d.appearance != 0 || gatt)
            d.transport = Transport::LE;
        if (d.firstSeen == 0.0)
            d.firstSeen = m_now;
        if (d.lastSeen == 0.0)
            d.lastSeen = m_now;
    }

    void RebuildView()
    {
        m_dirty = false;
        m_adapters.clear();
        for (auto& kv : m_adapterMap)
            m_adapters.push_back(kv.second);
        m_current = -1;
        for (size_t i = 0; i < m_adapters.size(); i++)
            if (m_adapters[i].id == m_currentPath)
                m_current = (int)i;
        if (m_current < 0 && !m_adapters.empty())
        {
            m_current = 0;
            for (size_t i = 0; i < m_adapters.size(); i++)
                if (m_adapters[i].powered)
                {
                    m_current = (int)i;
                    break;
                }
            m_currentPath = m_adapters[(size_t)m_current].id;
        }
        m_view.clear();
        for (auto& kv : m_devs)
            if (kv.second.hasDevice && kv.second.adapter == m_currentPath)
                m_view.push_back(kv.second.d);
        m_rev++;
    }

    std::string Label(const std::string& id) const
    {
        auto it = m_devs.find(id);
        if (it == m_devs.end())
            return id;
        const Device& d = it->second.d;
        return IsNameless(d) ? d.address : DisplayName(d);
    }

    // ---- signals ------------------------------------------------------------

    static int OnInterfacesAdded(sd_bus_message* m, void* userdata, sd_bus_error*)
    {
        auto* self = static_cast<BlueZBackend*>(userdata);
        const char* path = nullptr;
        if (sd_bus_message_read(m, "o", &path) < 0 || !path)
            return 0;
        self->ParseInterfaces(path, m);
        return 0;
    }

    static int OnInterfacesRemoved(sd_bus_message* m, void* userdata, sd_bus_error*)
    {
        auto* self = static_cast<BlueZBackend*>(userdata);
        const char* p = nullptr;
        if (sd_bus_message_read(m, "o", &p) < 0 || !p)
            return 0;
        std::string path = p;
        for (const std::string& iface : ReadStrv(m))
        {
            if (iface == "org.bluez.Device1")
            {
                auto it = self->m_devs.find(path);
                if (it != self->m_devs.end())
                {
                    self->Log(LogLevel::Info, "Device gone: " + it->second.d.address);
                    self->ClosePromptsFor(path);
                    self->m_devs.erase(it);
                }
            }
            else if (iface == "org.bluez.Battery1")
            {
                auto it = self->m_devs.find(path);
                if (it != self->m_devs.end())
                    it->second.d.battery = -1;
            }
            else if (iface == "org.bluez.Adapter1")
            {
                self->Log(LogLevel::Warn, "Adapter removed: " + path);
                self->m_adapterMap.erase(path);
                self->m_adapterState.erase(path);
                for (auto it = self->m_devs.begin(); it != self->m_devs.end();)
                    it = (it->second.adapter == path) ? self->m_devs.erase(it) : std::next(it);
            }
        }
        self->m_dirty = true;
        return 0;
    }

    static int OnPropertiesChanged(sd_bus_message* m, void* userdata, sd_bus_error*)
    {
        auto* self = static_cast<BlueZBackend*>(userdata);
        const char* p = sd_bus_message_get_path(m);
        const char* iface = nullptr;
        if (!p || sd_bus_message_read(m, "s", &iface) < 0 || !iface)
            return 0;
        std::string path = p;

        if (!std::strcmp(iface, "org.bluez.Device1"))
        {
            auto it = self->m_devs.find(path);
            if (it == self->m_devs.end() || !it->second.hasDevice)
                return 0;   // InterfacesAdded brings it
            DevState& s = it->second;
            Device before = s.d;
            ReadProps(m, [&](const char* k, sd_bus_message* mm) { return self->ApplyDeviceProp(s, k, mm); });
            for (const std::string& gone : ReadStrv(m))
            {
                if (gone == "RSSI")
                    s.d.rssi = kNoRssi;
                else if (gone == "TxPower")
                    s.d.txPower = kNoRssi;
            }
            self->Finalize(s);
            std::string label = self->Label(path);
            if (before.connected != s.d.connected)
                self->Log(LogLevel::Info, (s.d.connected ? "Connected: " : "Disconnected: ") + label);
            if (before.paired != s.d.paired)
                self->Log(LogLevel::Info, (s.d.paired ? "Paired: " : "Unpaired: ") + label);
            if (IsNameless(before) && !IsNameless(s.d))
                self->Log(LogLevel::Info, "Device told us its name: " + label);
        }
        else if (!std::strcmp(iface, "org.bluez.Adapter1"))
        {
            auto it = self->m_adapterMap.find(path);
            if (it == self->m_adapterMap.end())
                return 0;
            Adapter& a = it->second;
            AdapterState& st = self->m_adapterState[path];
            bool wasPowered = a.powered, wasDiscovering = a.discovering;
            ReadProps(m, [&](const char* k, sd_bus_message* mm) { return self->ApplyAdapterProp(a, st, k, mm); });
            a.name = st.alias.empty() ? st.name : st.alias;
            if (wasPowered != a.powered)
                self->Log(LogLevel::Info, std::string("Adapter powered ") + (a.powered ? "on" : "off"));
            if (wasDiscovering != a.discovering)
                self->Log(LogLevel::Info, a.discovering ? "Discovery started" : "Discovery stopped");
        }
        else if (!std::strcmp(iface, "org.bluez.Battery1"))
        {
            auto it = self->m_devs.find(path);
            if (it == self->m_devs.end())
                return 0;
            int& battery = it->second.d.battery;
            ReadProps(m, [&](const char* k, sd_bus_message* mm) { return std::strcmp(k, "Percentage") == 0 && VarByte(mm, battery); });
        }
        else
            return 0;
        self->m_dirty = true;
        return 0;
    }

    static int OnNameOwnerChanged(sd_bus_message* m, void* userdata, sd_bus_error*)
    {
        auto* self = static_cast<BlueZBackend*>(userdata);
        const char *name = nullptr, *oldOwner = nullptr, *newOwner = nullptr;
        if (sd_bus_message_read(m, "sss", &name, &oldOwner, &newOwner) < 0 || !name || std::strcmp(name, kBlueZ) != 0)
            return 0;
        if (!newOwner || !*newOwner)
        {
            self->Log(LogLevel::Warn, "bluetoothd stopped");
            self->DropPrompts(false, true);
            self->ClearObjects();
            self->m_serviceUp = false;
            self->m_serviceError = "bluetoothd stopped";
            self->m_agentRegistered = self->m_agentDefault = false;
            self->m_bluezOwner.clear();
        }
        else
        {
            self->Log(LogLevel::Info, "bluetoothd started");
            self->m_bluezOwner = newOwner;
            self->LoadObjects();
        }
        self->m_dirty = true;
        return 0;
    }

    // ---- pairing agent (org.bluez.Agent1) ----------------------------------

    static const sd_bus_vtable* AgentVtable()
    {
        // Unprivileged: bluetoothd runs without CAP_SYS_ADMIN on most distros, so
        // sd-bus's default check would refuse it. FromBlueZ() checks the caller.
        static const sd_bus_vtable kVtable[] = {
            SD_BUS_VTABLE_START(0),
            SD_BUS_METHOD("Release", "", "", &BlueZBackend::AgentRelease, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("RequestPinCode", "o", "s", &BlueZBackend::AgentRequestPinCode, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("DisplayPinCode", "os", "", &BlueZBackend::AgentDisplayPinCode, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("RequestPasskey", "o", "u", &BlueZBackend::AgentRequestPasskey, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("DisplayPasskey", "ouq", "", &BlueZBackend::AgentDisplayPasskey, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("RequestConfirmation", "ou", "", &BlueZBackend::AgentRequestConfirmation, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("RequestAuthorization", "o", "", &BlueZBackend::AgentRequestAuthorization, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("AuthorizeService", "os", "", &BlueZBackend::AgentAuthorizeService, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_METHOD("Cancel", "", "", &BlueZBackend::AgentCancel, SD_BUS_VTABLE_UNPRIVILEGED),
            SD_BUS_VTABLE_END
        };
        return kVtable;
    }

    bool FromBlueZ(sd_bus_message* m)
    {
        const char* sender = sd_bus_message_get_sender(m);
        if (!sender)
            return true;   // peer-to-peer connection
        if (m_bluezOwner.empty())
        {
            sd_bus_error e{};
            sd_bus_message* reply = nullptr;
            if (sd_bus_call_method(m_bus, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner",
                                   &e, &reply, "s", kBlueZ) >= 0)
            {
                const char* owner = nullptr;
                if (sd_bus_message_read(reply, "s", &owner) >= 0 && owner)
                    m_bluezOwner = owner;
            }
            sd_bus_message_unref(reply);
            sd_bus_error_free(&e);
        }
        return m_bluezOwner == sender;
    }

    static BlueZBackend* AgentSelf(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        auto* self = static_cast<BlueZBackend*>(userdata);
        if (!self->FromBlueZ(m))
        {
            sd_bus_error_set(err, "org.bluez.Error.Rejected", "Only bluetoothd may talk to this agent");
            return nullptr;
        }
        return self;
    }

    int Defer(sd_bus_message* m, Prompt p)
    {
        p.token = ++m_promptSeq;
        p.needsAnswer = true;
        Pending pend;
        pend.prompt = p;
        pend.msg = sd_bus_message_ref(m);
        m_prompts.push_back(pend);
        Log(LogLevel::Info, "Pairing question from " + Label(p.deviceId));
        PromptEvent(Event::Type::PromptShow, p);
        m_rev++;
        return 1;   // handled: the reply is sent later by AnswerPrompt()
    }

    void ShowDisplay(Prompt p)
    {
        for (Pending& pend : m_prompts)
            if (!pend.msg && pend.prompt.deviceId == p.deviceId && pend.prompt.kind == p.kind)
            {
                pend.prompt.passkey = p.passkey;
                pend.prompt.pin = p.pin;
                pend.prompt.entered = p.entered;
                PromptEvent(Event::Type::PromptUpdate, pend.prompt);
                m_rev++;
                return;
            }
        p.token = ++m_promptSeq;
        p.needsAnswer = false;
        Pending pend;
        pend.prompt = p;
        m_prompts.push_back(pend);
        PromptEvent(Event::Type::PromptShow, p);
        m_rev++;
    }

    void ClosePromptsFor(const std::string& deviceId)
    {
        for (auto it = m_prompts.begin(); it != m_prompts.end();)
        {
            if (it->prompt.deviceId != deviceId)
            {
                ++it;
                continue;
            }
            if (it->msg)
            {
                sd_bus_reply_method_errorf(it->msg, "org.bluez.Error.Canceled", "%s", "Pairing finished");
                sd_bus_message_unref(it->msg);
            }
            PromptEvent(Event::Type::PromptClose, it->prompt);
            it = m_prompts.erase(it);
        }
    }

    // reply: send "Canceled" to questions still waiting (when we go away).
    void DropPrompts(bool reply, bool emit)
    {
        for (Pending& p : m_prompts)
        {
            if (p.msg)
            {
                if (reply && m_bus)
                    sd_bus_reply_method_errorf(p.msg, "org.bluez.Error.Canceled", "%s", "BluePug closed");
                sd_bus_message_unref(p.msg);
            }
            if (emit)
                PromptEvent(Event::Type::PromptClose, p.prompt);
        }
        m_prompts.clear();
    }

    static int AgentRelease(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        BlueZBackend* self = AgentSelf(m, userdata, err);
        if (!self)
            return -EPERM;
        self->m_agentRegistered = self->m_agentDefault = false;
        self->DropPrompts(false, true);
        self->Log(LogLevel::Warn, "bluetoothd released the BluePug pairing agent");
        self->m_rev++;
        return 0;
    }

    static int AgentRequestPinCode(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        BlueZBackend* self = AgentSelf(m, userdata, err);
        const char* dev = nullptr;
        if (!self)
            return -EPERM;
        int r = sd_bus_message_read(m, "o", &dev);
        if (r < 0)
            return r;
        Prompt p;
        p.kind = PromptKind::EnterPin;
        p.deviceId = dev;
        return self->Defer(m, p);
    }

    static int AgentDisplayPinCode(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        BlueZBackend* self = AgentSelf(m, userdata, err);
        const char *dev = nullptr, *pin = nullptr;
        if (!self)
            return -EPERM;
        int r = sd_bus_message_read(m, "os", &dev, &pin);
        if (r < 0)
            return r;
        Prompt p;
        p.kind = PromptKind::DisplayPin;
        p.deviceId = dev;
        p.pin = pin ? pin : "";
        self->ShowDisplay(p);
        return 0;   // empty reply
    }

    static int AgentRequestPasskey(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        BlueZBackend* self = AgentSelf(m, userdata, err);
        const char* dev = nullptr;
        if (!self)
            return -EPERM;
        int r = sd_bus_message_read(m, "o", &dev);
        if (r < 0)
            return r;
        Prompt p;
        p.kind = PromptKind::EnterPasskey;
        p.deviceId = dev;
        return self->Defer(m, p);
    }

    static int AgentDisplayPasskey(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        BlueZBackend* self = AgentSelf(m, userdata, err);
        const char* dev = nullptr;
        uint32_t passkey = 0;
        uint16_t entered = 0;
        if (!self)
            return -EPERM;
        int r = sd_bus_message_read(m, "ouq", &dev, &passkey, &entered);
        if (r < 0)
            return r;
        Prompt p;
        p.kind = PromptKind::DisplayPasskey;
        p.deviceId = dev;
        p.passkey = passkey;
        p.entered = entered;
        self->ShowDisplay(p);
        return 0;
    }

    static int AgentRequestConfirmation(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        BlueZBackend* self = AgentSelf(m, userdata, err);
        const char* dev = nullptr;
        uint32_t passkey = 0;
        if (!self)
            return -EPERM;
        int r = sd_bus_message_read(m, "ou", &dev, &passkey);
        if (r < 0)
            return r;
        Prompt p;
        p.kind = PromptKind::ConfirmPasskey;
        p.deviceId = dev;
        p.passkey = passkey;
        return self->Defer(m, p);
    }

    static int AgentRequestAuthorization(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        BlueZBackend* self = AgentSelf(m, userdata, err);
        const char* dev = nullptr;
        if (!self)
            return -EPERM;
        int r = sd_bus_message_read(m, "o", &dev);
        if (r < 0)
            return r;
        Prompt p;
        p.kind = PromptKind::Authorize;
        p.deviceId = dev;
        return self->Defer(m, p);
    }

    static int AgentAuthorizeService(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        BlueZBackend* self = AgentSelf(m, userdata, err);
        const char *dev = nullptr, *uuid = nullptr;
        if (!self)
            return -EPERM;
        int r = sd_bus_message_read(m, "os", &dev, &uuid);
        if (r < 0)
            return r;
        Prompt p;
        p.kind = PromptKind::AuthorizeService;
        p.deviceId = dev;
        p.service = uuid ? uuid : "";
        return self->Defer(m, p);
    }

    static int AgentCancel(sd_bus_message* m, void* userdata, sd_bus_error* err)
    {
        BlueZBackend* self = AgentSelf(m, userdata, err);
        if (!self)
            return -EPERM;
        self->Log(LogLevel::Info, "bluetoothd cancelled the pairing question");
        self->DropPrompts(false, true);
        self->m_rev++;
        return 0;
    }

    // ---- state ----------------------------------------------------------------

    sd_bus*                                   m_bus = nullptr;
    std::string                               m_error;
    std::string                               m_serviceError;
    std::string                               m_bluezOwner;
    std::string                               m_agentError;
    std::string                               m_version;
    bool                                      m_serviceUp = false;
    bool                                      m_agentRegistered = false;
    bool                                      m_agentDefault = false;
    bool                                      m_dirty = true;
    double                                    m_now = 0.0;
    double                                    m_retryAt = 0.0;
    double                                    m_lastRfkill = 0.0;
    Rfkill                                    m_rfkill;

    std::map<std::string, Adapter>            m_adapterMap;
    std::map<std::string, AdapterState>       m_adapterState;
    std::map<std::string, DevState>           m_devs;
    std::vector<Adapter>                      m_adapters;
    std::vector<Device>                       m_view;
    std::string                               m_currentPath;
    int                                       m_current = -1;
    uint64_t                                  m_rev = 1;

    std::map<uint64_t, std::unique_ptr<Call>> m_calls;
    uint64_t                                  m_callSeq = 0;
    std::vector<Pending>                      m_prompts;
    uint64_t                                  m_promptSeq = 0;
};

std::unique_ptr<Backend> CreateBlueZBackend()
{
    return std::unique_ptr<Backend>(new BlueZBackend());
}

} // namespace bt
