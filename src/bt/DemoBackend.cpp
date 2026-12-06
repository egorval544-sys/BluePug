// A simulated Bluetooth stack. Used when the computer has no usable Bluetooth
// (or with --demo) so every screen of BluePug can be tried: a keyboard that
// wants a passkey typed, earbuds that want a code confirmed, a nameless device
// that only BluePug shows, a speaker that fails the first time, and so on.

#include "bt/Bluetooth.h"
#include "bt/DeviceInfo.h"

#include <algorithm>
#include <cstdio>
#include <functional>

namespace bt {

namespace {

enum class Script : uint8_t
{
    JustWorks,       // pairs after a moment
    SlowJustWorks,   // pairs after a few seconds
    DisplayPasskey,  // keyboard: type the shown 6 digits (typing is simulated)
    DisplayPin,      // legacy keyboard: type the shown PIN
    Confirm,         // earbuds: confirm the code matches
    EnterPin,        // car kit: the user types 0000
    FlakyConnect,    // pairs fine, the first connect fails with a page timeout
    Unreachable,     // always fails: out of range / not in pairing mode
};

struct Sim
{
    Device      d;
    Script      script = Script::JustWorks;
    double      appearAfter = 1.0;  // seconds after discovery starts
    int         baseRssi = -60;
    bool        visible = false;    // in range and listed
    int         connectFailures = 0;
    std::string revealName;         // nameless until paired
    int         batteryWhenOn = -1;
};

struct Task
{
    double                at = 0.0;
    uint64_t              id = 0;
    std::string           tag;      // "discovery", or a device id
    std::function<void()> fn;
};

class DemoBackend final : public Backend
{
public:
    const char* Name() const override { return "Demo"; }
    bool        IsDemo() const override { return true; }
    bool        Ready() const override { return true; }

    bool Start() override
    {
        Adapter a;
        a.id = "demo:hci0";
        a.name = "BluePug Demo Adapter";
        a.address = "B1:0E:9C:00:00:01";
        a.powered = true;
        a.pairable = true;
        m_adapters.push_back(a);

        auto add = [&](const char* name, const char* address, Transport t, uint32_t cod, uint16_t appearance,
                       Script script, double appear, int rssi) -> Sim& {
            Sim s;
            s.d.id = std::string("demo:") + address;
            s.d.address = address;
            s.d.addressType = (t == Transport::LE) ? "random" : "public";
            s.d.name = name;
            s.d.alias = name;
            s.d.transport = t;
            s.d.cod = cod;
            s.d.appearance = appearance;
            s.script = script;
            s.appearAfter = appear;
            s.baseRssi = rssi;
            m_sims.push_back(s);
            return m_sims.back();
        };

        // Already paired.
        {
            Sim& s = add("Office Pug Mouse", "C4:9D:ED:12:34:56", Transport::LE, 0, 0x03C2, Script::JustWorks, 0.0, -48);
            s.d.paired = s.d.bonded = true;
            s.d.connected = true;
            s.d.servicesResolved = true;
            s.d.trusted = false;          // Pug Doctor notices this one
            s.batteryWhenOn = 55;
            s.d.battery = 55;
            s.d.uuids = { "00001812-0000-1000-8000-00805f9b34fb", "0000180f-0000-1000-8000-00805f9b34fb" };
            s.d.modalias = "usb:v046DpB02Bd0012";
            s.visible = true;
        }
        {
            Sim& s = add("Pug Phone", "5C:F3:70:AA:01:02", Transport::Dual, 0x5A020C, 0, Script::JustWorks, 0.0, -66);
            s.d.paired = s.d.bonded = s.d.trusted = true;
            s.d.uuids = { "0000110a-0000-1000-8000-00805f9b34fb", "0000110c-0000-1000-8000-00805f9b34fb",
                          "00001112-0000-1000-8000-00805f9b34fb", "0000111f-0000-1000-8000-00805f9b34fb" };
            s.visible = true;
        }

        // Found by scanning.
        {
            Sim& s = add("Pug Keys K380", "34:88:5D:4B:0C:11", Transport::Classic, 0x002540, 0, Script::DisplayPasskey, 1.2, -52);
            s.d.icon = "input-keyboard";
            s.d.uuids = { "00001124-0000-1000-8000-00805f9b34fb", "00001200-0000-1000-8000-00805f9b34fb" };
            s.d.modalias = "usb:v046DpB342d4201";
            s.batteryWhenOn = 90;
        }
        {
            Sim& s = add("WoofBuds Pro", "F8:4E:17:C0:FF:EE", Transport::Dual, 0x240404, 0x0941, Script::Confirm, 2.0, -58);
            s.d.uuids = { "0000110b-0000-1000-8000-00805f9b34fb", "0000110e-0000-1000-8000-00805f9b34fb",
                          "0000111e-0000-1000-8000-00805f9b34fb" };
            s.batteryWhenOn = 73;
        }
        {
            Sim& s = add("", "7A:21:9F:3E:5D:08", Transport::LE, 0, 0x03C1, Script::JustWorks, 2.8, -63);
            s.d.alias = "7A-21-9F-3E-5D-08";   // what BlueZ reports for a device without a name
            s.revealName = "Hidden Pug Keypad";
            s.batteryWhenOn = 64;
        }
        {
            Sim& s = add("MopsMouse M720", "E1:0B:5A:72:0D:33", Transport::LE, 0, 0x03C2, Script::JustWorks, 3.5, -70);
            s.d.uuids = { "00001812-0000-1000-8000-00805f9b34fb" };
            s.batteryWhenOn = 81;
        }
        {
            Sim& s = add("Old Pug Keyboard 2009", "00:1F:20:09:BE:EF", Transport::Classic, 0x002540, 0, Script::DisplayPin, 4.6, -75);
            s.d.legacyPairing = true;
        }
        {
            Sim& s = add("Bark Speaker Mini", "40:EF:4C:8A:21:77", Transport::Classic, 0x240414, 0, Script::FlakyConnect, 5.4, -79);
            s.d.uuids = { "0000110b-0000-1000-8000-00805f9b34fb", "0000110c-0000-1000-8000-00805f9b34fb" };
        }
        {
            Sim& s = add("Pugstation Gamepad", "A0:5A:5C:61:9A:04", Transport::Classic, 0x002508, 0, Script::SlowJustWorks, 6.3, -61);
            s.d.uuids = { "00001124-0000-1000-8000-00805f9b34fb" };
            s.batteryWhenOn = 40;
        }
        {
            Sim& s = add("Pug Car Kit", "00:0D:18:A1:CA:12", Transport::Classic, 0x200420, 0, Script::EnterPin, 7.5, -83);
            s.d.legacyPairing = true;
            s.d.uuids = { "0000111e-0000-1000-8000-00805f9b34fb", "00001108-0000-1000-8000-00805f9b34fb" };
        }
        {
            Sim& s = add("", "6E:93:00:B2:47:C9", Transport::LE, 0, 0, Script::Unreachable, 8.5, -93);
            s.d.alias = "6E-93-00-B2-47-C9";
        }

        for (Sim& s : m_sims)
            s.d.kind = Classify(s.d);
        Log(LogLevel::Info, "Demo Bluetooth stack started (simulated, nothing is sent over the air)");
        Rebuild();
        return true;
    }

    void Poll(double now) override
    {
        if (m_now == 0.0)
            m_lastJitter = now;
        m_now = now;

        // Run due tasks. Tasks may schedule new tasks, so take them out first.
        for (int guard = 0; guard < 64; guard++)
        {
            auto it = std::find_if(m_tasks.begin(), m_tasks.end(), [&](const Task& t) { return t.at <= m_now; });
            if (it == m_tasks.end())
                break;
            std::function<void()> fn = std::move(it->fn);
            m_tasks.erase(it);
            fn();
        }

        // Signal strength wobbles while scanning, like real radio does.
        if (m_now - m_lastJitter > 0.9)
        {
            m_lastJitter = m_now;
            bool changed = false;
            for (Sim& s : m_sims)
            {
                if (!s.visible)
                    continue;
                int rssi = kNoRssi;
                if (Discovering() || s.d.connected)
                    rssi = s.baseRssi + (int)(Rand() % 9) - 4;
                if (rssi != s.d.rssi)
                {
                    s.d.rssi = rssi;
                    if (rssi != kNoRssi)
                        s.d.lastSeen = m_now;
                    changed = true;
                }
            }
            if (changed)
                Rebuild();
        }

        // Prompts time out like BlueZ's do.
        if (m_promptOpen && m_now - m_promptSince > 60.0)
        {
            std::string id = m_prompt.deviceId;
            ClosePrompt();
            FinishPair(id, false, "org.bluez.Error.AuthenticationTimeout", "Authentication Timeout");
        }
    }

    const std::vector<Adapter>& Adapters() const override { return m_adapters; }
    int                         CurrentAdapter() const override { return 0; }
    void                        SelectAdapter(int) override {}
    const std::vector<Device>&  Devices() const override { return m_view; }
    uint64_t                    Revision() const override { return m_rev; }

    void SetPowered(bool on) override
    {
        Log(LogLevel::Info, on ? "Powering adapter on" : "Powering adapter off");
        After(0.6, "", [this, on] {
            ApplyPower(on);
            OpDone(Op::Power, std::string(), true);
        });
    }

    void StartDiscovery() override
    {
        if (!m_adapters[0].powered)
        {
            OpDone(Op::Discovery, std::string(), false, "org.bluez.Error.NotReady", "Resource Not Ready");
            return;
        }
        if (Discovering())
            return;
        m_adapters[0].discovering = true;
        Log(LogLevel::Info, "Discovery started");
        for (size_t i = 0; i < m_sims.size(); i++)
        {
            Sim& s = m_sims[i];
            if (s.visible)
            {
                s.d.rssi = s.baseRssi;
                s.d.lastSeen = m_now;
                continue;
            }
            After(s.appearAfter, "discovery", [this, i] {
                Sim& t = m_sims[i];
                if (t.visible || !Discovering())
                    return;
                t.visible = true;
                t.d.rssi = t.baseRssi;
                t.d.firstSeen = t.d.lastSeen = m_now;
                std::string label = IsNameless(t.d) ? std::string("(no name)") : t.d.name;
                Log(LogLevel::Info, "Found " + label + " [" + t.d.address + "]");
                Rebuild();
            });
        }
        // Temporary (not paired) devices that were waiting to be forgotten stay.
        CancelTasks("forget");
        OpDone(Op::Discovery, std::string(), true);
        Rebuild();
    }

    void StopDiscovery() override
    {
        if (!Discovering())
            return;
        m_adapters[0].discovering = false;
        CancelTasks("discovery");
        for (Sim& s : m_sims)
            if (!s.d.connected)
                s.d.rssi = kNoRssi;
        Log(LogLevel::Info, "Discovery stopped");
        // BlueZ forgets unpaired devices a while after discovery ends.
        After(30.0, "forget", [this] {
            bool changed = false;
            for (Sim& s : m_sims)
                if (s.visible && !s.d.paired && !s.d.connected && !Discovering() && m_pairing != s.d.id)
                {
                    s.visible = false;
                    changed = true;
                }
            if (changed)
                Rebuild();
        });
        Rebuild();
    }

    void Pair(const std::string& id) override
    {
        Sim* s = Find(id);
        if (!s)
            return OpDone(Op::Pair, id, false, "org.bluez.Error.DoesNotExist", "Does Not Exist");
        if (!m_adapters[0].powered)
            return OpDone(Op::Pair, id, false, "org.bluez.Error.NotReady", "Resource Not Ready");
        if (s->d.paired)
            return OpDone(Op::Pair, id, false, "org.bluez.Error.AlreadyExists", "Already Exists");
        if (!m_pairing.empty())
            return OpDone(Op::Pair, id, false, "org.bluez.Error.InProgress", "Operation already in progress");
        m_pairing = id;
        Log(LogLevel::Info, "Pairing with " + Label(*s));

        switch (s->script)
        {
        case Script::JustWorks:
        case Script::FlakyConnect:
            After(1.3, id, [this, id] { FinishPair(id, true); });
            break;
        case Script::SlowJustWorks:
            After(3.2, id, [this, id] { FinishPair(id, true); });
            break;
        case Script::Unreachable:
            After(4.5, id, [this, id] { FinishPair(id, false, "org.bluez.Error.ConnectionAttemptFailed", "Page Timeout"); });
            break;
        case Script::DisplayPasskey:
            After(0.8, id, [this, id] {
                Prompt p = NewPrompt(PromptKind::DisplayPasskey, id);
                p.passkey = 100000 + Rand() % 900000;
                p.entered = 0;
                p.needsAnswer = false;
                OpenPrompt(p);
                SimulateTyping(id, 6, 2.8);
            });
            break;
        case Script::DisplayPin:
            After(0.8, id, [this, id] {
                Prompt p = NewPrompt(PromptKind::DisplayPin, id);
                char pin[8];
                std::snprintf(pin, sizeof(pin), "%04u", (unsigned)(Rand() % 10000));
                p.pin = pin;
                p.needsAnswer = false;
                OpenPrompt(p);
                After(6.0, id, [this, id] {
                    ClosePrompt();
                    FinishPair(id, true);
                });
            });
            break;
        case Script::Confirm:
            After(0.9, id, [this, id] {
                Prompt p = NewPrompt(PromptKind::ConfirmPasskey, id);
                p.passkey = 100000 + Rand() % 900000;
                OpenPrompt(p);
            });
            break;
        case Script::EnterPin:
            After(0.8, id, [this, id] { OpenPrompt(NewPrompt(PromptKind::EnterPin, id)); });
            break;
        }
    }

    void CancelPairing(const std::string& id) override
    {
        if (m_pairing != id)
            return;
        CancelTasks(id);
        if (m_promptOpen && m_prompt.deviceId == id)
            ClosePrompt();
        FinishPair(id, false, "org.bluez.Error.AuthenticationCanceled", "Authentication Canceled");
    }

    void Connect(const std::string& id) override
    {
        Sim* s = Find(id);
        if (!s)
            return OpDone(Op::Connect, id, false, "org.bluez.Error.DoesNotExist", "Does Not Exist");
        if (!m_adapters[0].powered)
            return OpDone(Op::Connect, id, false, "org.bluez.Error.NotReady", "Resource Not Ready");
        if (s->d.blocked)
            return OpDone(Op::Connect, id, false, "org.bluez.Error.Failed", "Device is blocked");
        if (s->d.connected)
            return OpDone(Op::Connect, id, false, "org.bluez.Error.AlreadyConnected", "Already Connected");
        Log(LogLevel::Info, "Connecting to " + Label(*s));
        if (s->script == Script::Unreachable)
        {
            After(4.0, id, [this, id] { OpDone(Op::Connect, id, false, "org.bluez.Error.Failed", "Page Timeout"); });
            return;
        }
        if (s->script == Script::FlakyConnect && s->connectFailures == 0)
        {
            After(2.4, id, [this, id] {
                if (Sim* t = Find(id))
                    t->connectFailures++;
                Log(LogLevel::Warn, "Connection failed: br-connection-page-timeout");
                OpDone(Op::Connect, id, false, "org.bluez.Error.Failed", "br-connection-page-timeout");
            });
            return;
        }
        After(1.1, id, [this, id] {
            Sim* t = Find(id);
            if (!t)
                return;
            t->d.connected = true;
            t->d.servicesResolved = true;
            t->d.battery = t->d.paired ? t->batteryWhenOn : -1;
            t->d.rssi = t->baseRssi;
            Log(LogLevel::Info, "Connected: " + Label(*t));
            Rebuild();
            OpDone(Op::Connect, id, true);
        });
    }

    void Disconnect(const std::string& id) override
    {
        After(0.5, id, [this, id] {
            Sim* t = Find(id);
            if (!t)
                return OpDone(Op::Disconnect, id, false, "org.bluez.Error.DoesNotExist", "Does Not Exist");
            t->d.connected = false;
            t->d.servicesResolved = false;
            t->d.battery = -1;
            if (!Discovering())
                t->d.rssi = kNoRssi;
            Log(LogLevel::Info, "Disconnected: " + Label(*t));
            Rebuild();
            OpDone(Op::Disconnect, id, true);
        });
    }

    void Remove(const std::string& id) override
    {
        After(0.4, id, [this, id] {
            Sim* t = Find(id);
            if (!t)
                return OpDone(Op::Remove, id, false, "org.bluez.Error.DoesNotExist", "Does Not Exist");
            t->d.paired = t->d.bonded = t->d.trusted = t->d.connected = t->d.servicesResolved = false;
            t->d.battery = -1;
            if (!t->revealName.empty())
            {
                t->d.name.clear();
                std::string dashed = t->d.address;
                std::replace(dashed.begin(), dashed.end(), ':', '-');
                t->d.alias = dashed;
            }
            t->visible = Discovering();
            Log(LogLevel::Info, "Removed " + t->d.address);
            Rebuild();
            OpDone(Op::Remove, id, true);
        });
    }

    void SetTrusted(const std::string& id, bool trusted) override
    {
        if (Sim* t = Find(id))
        {
            t->d.trusted = trusted;
            Rebuild();
            OpDone(Op::Trust, id, true);
        }
    }

    void SetBlocked(const std::string& id, bool blocked) override
    {
        if (Sim* t = Find(id))
        {
            t->d.blocked = blocked;
            if (blocked)
            {
                t->d.connected = false;
                t->d.battery = -1;
            }
            Rebuild();
            OpDone(Op::Block, id, true);
        }
    }

    void SetAlias(const std::string& id, const std::string& alias) override
    {
        if (Sim* t = Find(id))
        {
            if (alias.empty())
            {
                std::string dashed = t->d.address;
                std::replace(dashed.begin(), dashed.end(), ':', '-');
                t->d.alias = t->d.name.empty() ? dashed : t->d.name;
            }
            else
                t->d.alias = alias;
            Rebuild();
            OpDone(Op::Alias, id, true);
        }
    }

    void AnswerPrompt(uint64_t token, bool accept, const std::string& value) override
    {
        if (!m_promptOpen || m_prompt.token != token)
            return;
        Prompt p = m_prompt;
        ClosePrompt();
        if (!accept)
        {
            CancelTasks(p.deviceId);
            FinishPair(p.deviceId, false, "org.bluez.Error.AuthenticationRejected", "Authentication Rejected");
            return;
        }
        switch (p.kind)
        {
        case PromptKind::EnterPin:
            if (value == "0000")
                After(1.0, p.deviceId, [this, id = p.deviceId] { FinishPair(id, true); });
            else
                After(1.4, p.deviceId, [this, id = p.deviceId] {
                    FinishPair(id, false, "org.bluez.Error.AuthenticationFailed", "Authentication Failed");
                });
            break;
        default:
            After(0.8, p.deviceId, [this, id = p.deviceId] { FinishPair(id, true); });
            break;
        }
    }

    std::vector<DiagItem> Diagnose() override
    {
        std::vector<DiagItem> out;
        const Adapter& a = m_adapters[0];
        {
            DiagItem i;
            i.id = "service";
            i.titleKey = "diag.service";
            i.state = DiagState::Ok;
            i.detail = "bluepug-demo-stack 1.0 (simulated)";
            out.push_back(i);
        }
        {
            DiagItem i;
            i.id = "adapter";
            i.titleKey = "diag.adapter";
            i.state = DiagState::Ok;
            i.detail = a.name + " (" + a.address + ")";
            out.push_back(i);
        }
        {
            DiagItem i;
            i.id = "rfkill";
            i.titleKey = "diag.rfkill";
            i.state = DiagState::Ok;
            out.push_back(i);
        }
        {
            DiagItem i;
            i.id = "powered";
            i.titleKey = "diag.powered";
            i.state = a.powered ? DiagState::Ok : DiagState::Problem;
            if (!a.powered)
            {
                i.detailKey = "diag.powered.off";
                i.fixId = "power_on";
                i.fixLabelKey = "fix.power_on";
            }
            out.push_back(i);
        }
        {
            DiagItem i;
            i.id = "agent";
            i.titleKey = "diag.agent";
            i.state = DiagState::Ok;
            out.push_back(i);
        }
        std::string untrusted, blocked;
        for (const Sim& s : m_sims)
        {
            if (s.d.paired && !s.d.trusted && IsInput(s.d.kind))
                untrusted += (untrusted.empty() ? "" : ", ") + Label(s);
            if (s.d.blocked)
                blocked += (blocked.empty() ? "" : ", ") + Label(s);
        }
        if (!untrusted.empty())
        {
            DiagItem i;
            i.id = "untrusted_input";
            i.titleKey = "diag.untrusted";
            i.state = DiagState::Warning;
            i.detail = untrusted;
            i.detailKey = "diag.untrusted.detail";
            i.fixId = "trust_inputs";
            i.fixLabelKey = "fix.trust_inputs";
            out.push_back(i);
        }
        if (!blocked.empty())
        {
            DiagItem i;
            i.id = "blocked";
            i.titleKey = "diag.blocked";
            i.state = DiagState::Warning;
            i.detail = blocked;
            i.detailKey = "diag.blocked.detail";
            i.fixId = "unblock_all";
            i.fixLabelKey = "fix.unblock_all";
            out.push_back(i);
        }
        {
            DiagItem i;
            i.id = "restart";
            i.titleKey = "diag.restart";
            i.state = DiagState::Info;
            i.detailKey = "diag.restart.detail";
            i.fixId = "restart_adapter";
            i.fixLabelKey = "fix.restart_adapter";
            out.push_back(i);
        }
        return out;
    }

    void RunFix(const std::string& fixId) override
    {
        Log(LogLevel::Info, "Running fix: " + fixId);
        if (fixId == "power_on")
        {
            After(0.7, "", [this, fixId] {
                ApplyPower(true);
                OpDone(Op::Fix, fixId, true);
            });
        }
        else if (fixId == "trust_inputs" || fixId == "unblock_all")
        {
            After(0.5, "", [this, fixId] {
                for (Sim& s : m_sims)
                {
                    if (fixId == "trust_inputs" && s.d.paired && IsInput(s.d.kind))
                        s.d.trusted = true;
                    if (fixId == "unblock_all")
                        s.d.blocked = false;
                }
                Rebuild();
                OpDone(Op::Fix, fixId, true);
            });
        }
        else if (fixId == "restart_adapter")
        {
            After(0.4, "", [this] { ApplyPower(false); });
            After(1.8, "", [this, fixId] {
                ApplyPower(true);
                OpDone(Op::Fix, fixId, true);
            });
        }
        else
            OpDone(Op::Fix, fixId, false, "org.bluez.Error.NotSupported", "Not supported in demo mode");
    }

private:
    bool Discovering() const { return m_adapters[0].discovering; }

    uint32_t Rand()
    {
        m_rng ^= m_rng << 13;
        m_rng ^= m_rng >> 17;
        m_rng ^= m_rng << 5;
        return m_rng;
    }

    Sim* Find(const std::string& id)
    {
        for (Sim& s : m_sims)
            if (s.d.id == id)
                return &s;
        return nullptr;
    }

    static std::string Label(const Sim& s)
    {
        return IsNameless(s.d) ? s.d.address : DisplayName(s.d);
    }

    void After(double delay, const std::string& tag, std::function<void()> fn)
    {
        Task t;
        t.at = m_now + delay;
        t.id = ++m_taskSeq;
        t.tag = tag;
        t.fn = std::move(fn);
        m_tasks.push_back(std::move(t));
    }

    void CancelTasks(const std::string& tag)
    {
        m_tasks.erase(std::remove_if(m_tasks.begin(), m_tasks.end(), [&](const Task& t) { return t.tag == tag; }), m_tasks.end());
    }

    void Rebuild()
    {
        m_view.clear();
        for (const Sim& s : m_sims)
            if (s.visible && m_adapters[0].powered)
                m_view.push_back(s.d);
            else if (s.d.paired)
            {
                Device d = s.d;
                d.rssi = kNoRssi;
                m_view.push_back(d);
            }
        m_rev++;
    }

    void ApplyPower(bool on)
    {
        Adapter& a = m_adapters[0];
        if (a.powered == on)
            return;
        a.powered = on;
        if (!on)
        {
            a.discovering = false;
            CancelTasks("discovery");
            for (Sim& s : m_sims)
            {
                if (!s.d.id.empty() && s.d.id == m_pairing)
                {
                    CancelTasks(s.d.id);
                    if (m_promptOpen)
                        ClosePrompt();
                    FinishPair(s.d.id, false, "org.bluez.Error.AuthenticationCanceled", "Adapter powered off");
                }
                s.d.connected = false;
                s.d.servicesResolved = false;
                s.d.battery = -1;
                s.d.rssi = kNoRssi;
                s.visible = s.d.paired;
            }
        }
        else
        {
            // The mouse reconnects by itself when it is trusted or was connected before.
            for (Sim& s : m_sims)
                if (s.d.paired && s.d.kind == Kind::Mouse && s.d.address == "C4:9D:ED:12:34:56")
                {
                    std::string id = s.d.id;
                    After(1.5, "", [this, id] {
                        Sim* t = Find(id);
                        if (t && m_adapters[0].powered && !t->d.blocked)
                        {
                            t->d.connected = t->d.servicesResolved = true;
                            t->d.battery = t->batteryWhenOn;
                            Log(LogLevel::Info, "Reconnected: " + Label(*t));
                            Rebuild();
                        }
                    });
                }
        }
        Log(LogLevel::Info, on ? "Adapter powered on" : "Adapter powered off");
        Rebuild();
    }

    Prompt NewPrompt(PromptKind kind, const std::string& id)
    {
        Prompt p;
        p.token = ++m_promptSeq;
        p.kind = kind;
        p.deviceId = id;
        return p;
    }

    void OpenPrompt(const Prompt& p)
    {
        m_prompt = p;
        m_promptOpen = true;
        m_promptSince = m_now;
        PromptEvent(Event::Type::PromptShow, p);
    }

    void ClosePrompt()
    {
        if (!m_promptOpen)
            return;
        m_promptOpen = false;
        PromptEvent(Event::Type::PromptClose, m_prompt);
    }

    void SimulateTyping(const std::string& id, int digits, double startDelay)
    {
        double t = startDelay;
        for (int i = 1; i <= digits; i++)
        {
            t += 0.35 + (Rand() % 40) / 100.0;
            After(t, id, [this, i] {
                if (!m_promptOpen)
                    return;
                m_prompt.entered = i;
                PromptEvent(Event::Type::PromptUpdate, m_prompt);
            });
        }
        // ...and Enter.
        After(t + 0.9, id, [this, id] {
            ClosePrompt();
            FinishPair(id, true);
        });
    }

    void FinishPair(const std::string& id, bool ok, const char* errName = "", const char* errMsg = "")
    {
        if (m_pairing == id)
            m_pairing.clear();
        Sim* s = Find(id);
        if (ok && s)
        {
            s->d.paired = s->d.bonded = true;
            if (!s->revealName.empty())
            {
                s->d.name = s->revealName;
                s->d.alias = s->revealName;
                Log(LogLevel::Info, "Device told us its name: " + s->revealName);
            }
            Log(LogLevel::Info, "Paired with " + Label(*s));
        }
        else if (s)
            Log(LogLevel::Error, "Pairing with " + Label(*s) + " failed: " + errName + " (" + errMsg + ")");
        Rebuild();
        OpDone(Op::Pair, id, ok, ok ? std::string() : std::string(errName), ok ? std::string() : std::string(errMsg));
    }

    std::vector<Adapter> m_adapters;
    std::vector<Sim>     m_sims;
    std::vector<Device>  m_view;
    std::vector<Task>    m_tasks;
    uint64_t             m_rev = 1;
    uint64_t             m_taskSeq = 0;
    uint64_t             m_promptSeq = 0;
    uint32_t             m_rng = 0x9E3779B9u;
    double               m_now = 0.0;
    double               m_lastJitter = 0.0;
    std::string          m_pairing;
    Prompt               m_prompt;
    bool                 m_promptOpen = false;
    double               m_promptSince = 0.0;
};

} // namespace

std::unique_ptr<Backend> CreateDemoBackend()
{
    return std::unique_ptr<Backend>(new DemoBackend());
}

} // namespace bt
