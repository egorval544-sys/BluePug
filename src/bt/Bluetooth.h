#pragma once
// Bluetooth backend interface. A backend owns the connection to the OS Bluetooth
// stack (BlueZ over D-Bus on Linux, WinRT on Windows, or a simulated "demo" stack)
// and is polled from the UI thread once per frame.

#include <climits>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bt {

enum class Kind : uint8_t
{
    Unknown, Keyboard, Mouse, Combo, Gamepad, Headphones, Headset, Speaker, Microphone,
    Phone, Computer, Tablet, Watch, Tv, Printer, Camera, Car, Pen, Remote, Health, Network,
    Count
};

enum class Transport : uint8_t { Unknown, Classic, LE, Dual };

constexpr int kNoRssi = INT_MIN;

struct Adapter
{
    std::string id;        // backend specific (BlueZ: object path)
    std::string name;
    std::string address;
    bool powered = false;
    bool discovering = false;
    bool discoverable = false;
    bool pairable = false;
};

struct Device
{
    std::string id;            // backend specific, stable while the device is known
    std::string address;
    std::string addressType;   // "public" / "random" (LE)
    std::string name;          // may be empty: BluePug shows nameless devices too
    std::string alias;
    std::string icon;          // BlueZ icon hint ("input-keyboard", ...)
    Kind        kind = Kind::Unknown;
    Transport   transport = Transport::Unknown;
    uint32_t    cod = 0;       // Class of Device (Classic)
    uint16_t    appearance = 0;// GAP appearance (LE)
    int         rssi = kNoRssi;
    int         txPower = kNoRssi;
    int         battery = -1;  // percent, -1 unknown
    bool        paired = false, bonded = false, trusted = false, blocked = false, connected = false;
    bool        legacyPairing = false, servicesResolved = false;
    std::vector<std::string> uuids;
    std::string modalias;
    double      firstSeen = 0.0, lastSeen = 0.0;
};

enum class Op : uint8_t
{
    Power, Discovery, Pair, CancelPair, Connect, Disconnect, Remove, Trust, Block, Alias, Agent, Fix
};

struct Caps
{
    bool power = true;          // turn the adapter on / off
    bool trust = true;
    bool block = true;
    bool alias = true;          // rename device
    bool connect = true;
    bool disconnect = true;
    bool restartAdapter = true; // power cycle as a "fix"
};

enum class PromptKind : uint8_t
{
    DisplayPasskey,   // show a 6 digit code to type on the device (keyboards!)
    DisplayPin,       // show a PIN to type on the device
    ConfirmPasskey,   // "does this code match?"
    EnterPin,         // user types a PIN (legacy devices, e.g. 0000)
    EnterPasskey,     // user types the 6 digit code shown on the device
    Authorize,        // allow the device to pair / connect
    AuthorizeService  // allow a service
};

struct Prompt
{
    uint64_t    token = 0;
    PromptKind  kind = PromptKind::Authorize;
    std::string deviceId;
    uint32_t    passkey = 0;
    int         entered = -1;   // keys typed so far (DisplayPasskey), -1 = unknown
    std::string pin;
    std::string service;        // UUID (AuthorizeService)
    bool        needsAnswer = true;
};

enum class LogLevel : uint8_t { Info, Warn, Error };

struct Event
{
    enum class Type : uint8_t { Log, OpResult, PromptShow, PromptUpdate, PromptClose };
    Type        type = Type::Log;
    LogLevel    level = LogLevel::Info;
    std::string text;            // log text
    Op          op = Op::Pair;   // OpResult
    std::string deviceId;
    bool        ok = true;
    std::string errorName;       // e.g. org.bluez.Error.AuthenticationFailed
    std::string errorMessage;
    Prompt      prompt;          // Prompt*
};

enum class DiagState : uint8_t { Ok, Problem, Warning, Info };

struct DiagItem
{
    std::string id;
    std::string titleKey;      // i18n key
    DiagState   state = DiagState::Info;
    std::string detail;        // already human readable (may be technical)
    std::string detailKey;     // i18n key for a friendly explanation (optional)
    std::string fixId;         // empty = no automatic fix
    std::string fixLabelKey;
    std::string command;       // a shell command the user can copy
};

class Backend
{
public:
    virtual ~Backend() = default;

    virtual const char* Name() const = 0;
    virtual bool        IsDemo() const { return false; }
    virtual bool        Start() = 0;
    virtual void        Stop() {}
    virtual void        Poll(double now) = 0;
    virtual bool        Ready() const = 0;                 // stack reachable
    virtual std::string StatusError() const { return std::string(); }
    virtual Caps        Capabilities() const { return Caps(); }
    // The radio is switched off by rfkill / airplane mode (Linux) or disabled
    // (Windows). Hard = physical switch or firmware: software can't undo it.
    virtual bool        RadioBlocked() const { return false; }
    virtual bool        RadioHardBlocked() const { return false; }

    virtual const std::vector<Adapter>& Adapters() const = 0;
    virtual int         CurrentAdapter() const = 0;        // -1 = none
    virtual void        SelectAdapter(int index) = 0;
    virtual const std::vector<Device>& Devices() const = 0;
    virtual uint64_t    Revision() const = 0;              // bumps on any change

    virtual void SetPowered(bool on) = 0;
    virtual void StartDiscovery() = 0;
    virtual void StopDiscovery() = 0;
    virtual void Pair(const std::string& id) = 0;
    virtual void CancelPairing(const std::string& id) = 0;
    virtual void Connect(const std::string& id) = 0;
    virtual void Disconnect(const std::string& id) = 0;
    virtual void Remove(const std::string& id) = 0;
    virtual void SetTrusted(const std::string& id, bool trusted) = 0;
    virtual void SetBlocked(const std::string& id, bool blocked) = 0;
    virtual void SetAlias(const std::string& id, const std::string& alias) = 0;
    virtual void AnswerPrompt(uint64_t token, bool accept, const std::string& value) = 0;

    virtual std::vector<DiagItem> Diagnose() = 0;
    virtual void RunFix(const std::string& fixId) = 0;

    std::vector<Event> TakeEvents()
    {
        std::vector<Event> e;
        e.swap(m_events);
        return e;
    }

    const Device* FindDevice(const std::string& id) const
    {
        for (const Device& d : Devices())
            if (d.id == id)
                return &d;
        return nullptr;
    }
    const Device* FindByAddress(const std::string& address) const
    {
        for (const Device& d : Devices())
            if (d.address == address)
                return &d;
        return nullptr;
    }
    const Adapter* Current() const
    {
        int i = CurrentAdapter();
        return (i >= 0 && i < (int)Adapters().size()) ? &Adapters()[(size_t)i] : nullptr;
    }

protected:
    void Emit(Event e) { m_events.push_back(std::move(e)); }
    void Log(LogLevel level, std::string text)
    {
        Event e;
        e.type = Event::Type::Log;
        e.level = level;
        e.text = std::move(text);
        Emit(std::move(e));
    }
    void OpDone(Op op, const std::string& id, bool ok, std::string errName = std::string(), std::string errMsg = std::string())
    {
        Event e;
        e.type = Event::Type::OpResult;
        e.op = op;
        e.deviceId = id;
        e.ok = ok;
        e.errorName = std::move(errName);
        e.errorMessage = std::move(errMsg);
        Emit(std::move(e));
    }
    void PromptEvent(Event::Type type, const Prompt& p)
    {
        Event e;
        e.type = type;
        e.prompt = p;
        e.deviceId = p.deviceId;
        Emit(std::move(e));
    }

    std::vector<Event> m_events;
};

std::unique_ptr<Backend> CreatePlatformBackend();   // nullptr if this build has none
std::unique_ptr<Backend> CreateDemoBackend();
const char*              PlatformBackendName();     // "BlueZ", "WinRT" or nullptr

} // namespace bt
