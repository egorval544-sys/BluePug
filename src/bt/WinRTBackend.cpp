// WinRT backend: Bluetooth on Windows 10/11 through the Windows Runtime (C++/WinRT).
//
//  * device list: DeviceWatchers on Bluetooth association endpoints (Classic
//    and LE). Paired devices are watched all the time; nearby (unpaired) ones
//    only while scanning, because that watcher makes the radio inquire/scan;
//  * pairing: custom pairing (DeviceInformationCustomPairing), so the PIN /
//    passkey / "does this code match?" questions become BluePug dialogs;
//  * radio: Windows.Devices.Radios (on / off, airplane mode, disabled radio);
//  * connect: LE devices through a GATT session that keeps the link up,
//    Classic devices by paging them with an SDP query (Windows connects the
//    profiles of a paired device by itself once it answers);
//  * disconnect: IOCTL_BTH_DISCONNECT_DEVICE on the radio (Classic), or by
//    letting go of BluePug's GATT session (LE);
//  * diagnostics: adapter, radio, permission to switch the radio, Bluetooth
//    Support Service, with fixes (turn on, restart the radio, start / restart
//    the service through an elevated sc.exe / PowerShell, open Settings).
//
// WinRT operations finish on thread-pool threads. Their results are posted to
// an inbox that Poll() drains on the UI thread, so all state lives on that one
// thread, just like in the BlueZ backend. Callbacks never touch the backend
// directly: they only post closures, and a stopped backend's inbox drops them.

#include "bt/Bluetooth.h"
#include "bt/DeviceInfo.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <objbase.h>
#include <shellapi.h>
#include <winioctl.h>
#include <winsvc.h>
#include <bluetoothapis.h>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Devices.Bluetooth.h>
#include <winrt/Windows.Devices.Bluetooth.GenericAttributeProfile.h>
#include <winrt/Windows.Devices.Bluetooth.Rfcomm.h>
#include <winrt/Windows.Devices.Enumeration.h>
#include <winrt/Windows.Devices.Radios.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

#if defined(_MSC_VER)
#pragma comment(lib, "runtimeobject")
#pragma comment(lib, "oleaut32")
#pragma comment(lib, "bthprops")
#pragma comment(lib, "advapi32")
#pragma comment(lib, "ole32")
#pragma comment(lib, "shell32")
#endif

#ifndef IOCTL_BTH_DISCONNECT_DEVICE
// From bthioctl.h: BTH_CTL(BTH_IOCTL_BASE + 0x03) on FILE_DEVICE_BLUETOOTH (0x41).
#define IOCTL_BTH_DISCONNECT_DEVICE CTL_CODE(0x00000041, 0x03, METHOD_BUFFERED, FILE_ANY_ACCESS)
#endif

namespace bt {

namespace {

namespace wf   = winrt::Windows::Foundation;
namespace wfc  = winrt::Windows::Foundation::Collections;
namespace wdb  = winrt::Windows::Devices::Bluetooth;
namespace gatt = winrt::Windows::Devices::Bluetooth::GenericAttributeProfile;
namespace rfc  = winrt::Windows::Devices::Bluetooth::Rfcomm;
namespace wde  = winrt::Windows::Devices::Enumeration;
namespace wdr  = winrt::Windows::Devices::Radios;

// Bluetooth association endpoints: Classic {e0cbf06c-...} and LE {bb7bb05e-...}.
constexpr const wchar_t* kAqsPaired =
    L"(System.Devices.Aep.ProtocolId:=\"{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}\" OR "
    L"System.Devices.Aep.ProtocolId:=\"{bb7bb05e-5972-42b5-94fc-76eaa7084d49}\") AND "
    L"System.Devices.Aep.IsPaired:=System.StructuredQueryType.Boolean#True";
constexpr const wchar_t* kAqsNearby =
    L"(System.Devices.Aep.ProtocolId:=\"{e0cbf06c-cd8b-4647-bb8a-263b43f0f974}\" OR "
    L"System.Devices.Aep.ProtocolId:=\"{bb7bb05e-5972-42b5-94fc-76eaa7084d49}\") AND "
    L"System.Devices.Aep.IsPaired:=System.StructuredQueryType.Boolean#False";

constexpr const wchar_t* kPropName       = L"System.ItemNameDisplay";
constexpr const wchar_t* kPropAddress    = L"System.Devices.Aep.DeviceAddress";
constexpr const wchar_t* kPropConnected  = L"System.Devices.Aep.IsConnected";
constexpr const wchar_t* kPropPaired     = L"System.Devices.Aep.IsPaired";
constexpr const wchar_t* kPropSignal     = L"System.Devices.Aep.SignalStrength";
constexpr const wchar_t* kPropCodMajor   = L"System.Devices.Aep.Bluetooth.Cod.Major";
constexpr const wchar_t* kPropCodMinor   = L"System.Devices.Aep.Bluetooth.Cod.Minor";
constexpr const wchar_t* kPropAppearance = L"System.Devices.Aep.Bluetooth.Le.Appearance";
constexpr const wchar_t* kPropAddrType   = L"System.Devices.Aep.Bluetooth.Le.AddressType";

struct CodService
{
    const wchar_t* key;
    uint32_t       bit;   // position in the 24 bit Class of Device
};
constexpr CodService kCodServices[] = {
    { L"System.Devices.Aep.Bluetooth.Cod.Services.LimitedDiscovery", 1u << 13 },
    { L"System.Devices.Aep.Bluetooth.Cod.Services.Positioning", 1u << 16 },
    { L"System.Devices.Aep.Bluetooth.Cod.Services.Networking", 1u << 17 },
    { L"System.Devices.Aep.Bluetooth.Cod.Services.Rendering", 1u << 18 },
    { L"System.Devices.Aep.Bluetooth.Cod.Services.Capturing", 1u << 19 },
    { L"System.Devices.Aep.Bluetooth.Cod.Services.ObjectXfer", 1u << 20 },
    { L"System.Devices.Aep.Bluetooth.Cod.Services.Audio", 1u << 21 },
    { L"System.Devices.Aep.Bluetooth.Cod.Services.Telephony", 1u << 22 },
    { L"System.Devices.Aep.Bluetooth.Cod.Services.Information", 1u << 23 },
};

// Extra properties for the watchers. Windows refuses the whole watcher if it
// doesn't know one of them, so there are fallbacks with fewer.
std::vector<winrt::hstring> RequestedProperties(int level)
{
    std::vector<winrt::hstring> props;
    if (level >= 2)
        return props;
    for (const wchar_t* key : { kPropAddress, kPropConnected, kPropPaired, kPropSignal })
        props.emplace_back(key);
    if (level == 0)
    {
        for (const wchar_t* key : { kPropCodMajor, kPropCodMinor, kPropAppearance, kPropAddrType })
            props.emplace_back(key);
        for (const CodService& s : kCodServices)
            props.emplace_back(s.key);
    }
    return props;
}

// ---- small helpers ----------------------------------------------------------

std::string Narrow(std::wstring_view s)
{
    return winrt::to_string(s);
}

std::string TrimEnd(std::string s)
{
    while (!s.empty() && (s.back() == '\r' || s.back() == '\n' || s.back() == ' ' || s.back() == '.'))
        s.pop_back();
    return s;
}

std::string Upper(std::string s)
{
    for (char& c : s)
        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
    return s;
}

std::string Win32Message(DWORD code)
{
    wchar_t* buf = nullptr;
    DWORD n = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                             nullptr, code, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    std::string text = (n && buf) ? TrimEnd(Narrow(std::wstring_view(buf, n))) : std::string();
    if (buf)
        LocalFree(buf);
    std::string num = std::to_string(code);
    return text.empty() ? "error " + num : text + " (" + num + ")";
}

struct Failure
{
    std::string name;      // matched by ExplainError(), e.g. "AuthenticationFailure"
    std::string message;   // technical detail for the log / error dialog
};

// HRESULTs the Bluetooth APIs like to throw, named so ExplainError() understands them.
Failure FromHresult(int32_t hr, const std::string& message)
{
    const char* name = "Failed";
    switch ((uint32_t)hr)
    {
    case 0x80070005u: name = "AccessDenied"; break;              // E_ACCESSDENIED
    case 0x80004001u: name = "NotImplemented"; break;            // E_NOTIMPL
    case 0x80004004u:                                            // E_ABORT
    case 0x800704C7u: name = "Canceled"; break;                  // ERROR_CANCELLED
    case 0x80070002u:                                            // ERROR_FILE_NOT_FOUND
    case 0x80070490u: name = "DoesNotExist"; break;              // ERROR_NOT_FOUND
    case 0x8007048Fu: name = "ConnectionAttemptFailed"; break;   // ERROR_DEVICE_NOT_CONNECTED
    case 0x80070032u: name = "NotSupported"; break;              // ERROR_NOT_SUPPORTED
    case 0x80070079u:                                            // ERROR_SEM_TIMEOUT
    case 0x800705B4u: name = "NoReply"; break;                   // ERROR_TIMEOUT
    case 0x800700AAu: name = "InProgress"; break;                // ERROR_BUSY
    case 0x80070015u:                                            // ERROR_NOT_READY
    case 0x800710DFu:                                            // ERROR_DEVICE_NOT_AVAILABLE
    case 0x8007139Fu:                                            // ERROR_INVALID_STATE
    case 0x80070426u:                                            // ERROR_SERVICE_NOT_ACTIVE
    case 0x8000000Eu: name = "NotReady"; break;                  // E_ILLEGAL_METHOD_CALL
    case 0x8007001Fu:                                            // ERROR_GEN_FAILURE
    case 0x8007045Du: name = "HardwareFailure"; break;           // ERROR_IO_DEVICE
    default: break;
    }
    char code[16];
    std::snprintf(code, sizeof(code), "0x%08X", (unsigned)hr);
    return Failure{ name, message.empty() ? std::string(code) : message + " (" + code + ")" };
}

Failure FromError(winrt::hresult_error const& e)
{
    return FromHresult(e.code(), TrimEnd(Narrow(e.message())));
}

const char* PairingStatusName(wde::DevicePairingResultStatus st)
{
    using S = wde::DevicePairingResultStatus;
    switch (st)
    {
    case S::Paired: return "Paired";
    case S::NotReadyToPair: return "NotReadyToPair";
    case S::NotPaired: return "NotPaired";
    case S::AlreadyPaired: return "AlreadyPaired";
    case S::ConnectionRejected: return "ConnectionRejected";
    case S::TooManyConnections: return "TooManyConnections";
    case S::HardwareFailure: return "HardwareFailure";
    case S::AuthenticationTimeout: return "AuthenticationTimeout";
    case S::AuthenticationNotAllowed: return "AuthenticationNotAllowed";
    case S::AuthenticationFailure: return "AuthenticationFailure";
    case S::NoSupportedProfiles: return "NoSupportedProfiles";
    case S::ProtectionLevelCouldNotBeMet: return "ProtectionLevelCouldNotBeMet";
    case S::AccessDenied: return "AccessDenied";
    case S::InvalidCeremonyData: return "InvalidCeremonyData";
    case S::PairingCanceled: return "PairingCanceled";
    case S::OperationAlreadyInProgress: return "OperationAlreadyInProgress";
    case S::RequiredHandlerNotRegistered: return "RequiredHandlerNotRegistered";
    case S::RejectedByHandler: return "RejectedByHandler";
    case S::RemoteDeviceHasAssociation: return "RemoteDeviceHasAssociation";
    case S::Failed: return "Failed";
    }
    return "Failed";
}

const char* UnpairStatusName(wde::DeviceUnpairingResultStatus st)
{
    using S = wde::DeviceUnpairingResultStatus;
    switch (st)
    {
    case S::Unpaired: return "Unpaired";
    case S::AlreadyUnpaired: return "AlreadyUnpaired";
    case S::OperationAlreadyInProgress: return "OperationAlreadyInProgress";
    case S::AccessDenied: return "AccessDenied";
    case S::Failed: return "Failed";
    }
    return "Failed";
}

Failure FromBluetoothError(wdb::BluetoothError e)
{
    using E = wdb::BluetoothError;
    switch (e)
    {
    case E::RadioNotAvailable: return Failure{ "NotReady", "BluetoothError.RadioNotAvailable" };
    case E::ResourceInUse: return Failure{ "InProgress", "BluetoothError.ResourceInUse" };
    case E::DeviceNotConnected: return Failure{ "ConnectionAttemptFailed", "BluetoothError.DeviceNotConnected" };
    case E::DisabledByPolicy: return Failure{ "AccessDenied", "BluetoothError.DisabledByPolicy" };
    case E::DisabledByUser: return Failure{ "AccessDenied", "BluetoothError.DisabledByUser" };
    case E::ConsentRequired: return Failure{ "AccessDenied", "BluetoothError.ConsentRequired" };
    case E::NotSupported: return Failure{ "NotSupported", "BluetoothError.NotSupported" };
    case E::TransportNotSupported: return Failure{ "NotSupported", "BluetoothError.TransportNotSupported" };
    default: return Failure{ "Failed", "BluetoothError.OtherError" };
    }
}

const char* RadioStateName(wdr::RadioState st)
{
    switch (st)
    {
    case wdr::RadioState::On: return "on";
    case wdr::RadioState::Off: return "off";
    case wdr::RadioState::Disabled: return "disabled";
    default: return "unknown";
    }
}

const char* AccessName(wdr::RadioAccessStatus st)
{
    switch (st)
    {
    case wdr::RadioAccessStatus::Allowed: return "Allowed";
    case wdr::RadioAccessStatus::DeniedByUser: return "DeniedByUser";
    case wdr::RadioAccessStatus::DeniedBySystem: return "DeniedBySystem";
    default: return "Unspecified";
    }
}

std::string FormatAddress(uint64_t a)
{
    char buf[24];
    std::snprintf(buf, sizeof(buf), "%02X:%02X:%02X:%02X:%02X:%02X", (unsigned)((a >> 40) & 0xFF), (unsigned)((a >> 32) & 0xFF),
                  (unsigned)((a >> 24) & 0xFF), (unsigned)((a >> 16) & 0xFF), (unsigned)((a >> 8) & 0xFF), (unsigned)(a & 0xFF));
    return buf;
}

uint64_t ParseAddress(const std::string& s)
{
    uint64_t v = 0;
    int digits = 0;
    for (char c : s)
    {
        int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
        if (d < 0)
            continue;
        v = (v << 4) | (uint64_t)d;
        digits++;
    }
    return digits == 12 ? v : 0;
}

// "Bluetooth#Bluetooth00:1a:7d:da:71:13-c0:28:8d:12:34:56" -> "C0:28:8D:12:34:56"
std::string AddressFromId(const std::string& id)
{
    size_t dash = id.rfind('-');
    if (dash == std::string::npos || id.size() - dash - 1 != 17)
        return std::string();
    return Upper(id.substr(dash + 1));
}

bool IsLeId(const std::string& id)
{
    return id.compare(0, 12, "BluetoothLE#") == 0;
}

// Windows names some nameless devices after their address: BluePug shows
// those as nameless, like on Linux.
std::string CleanName(const std::string& name, const std::string& address)
{
    std::string n = name;
    while (!n.empty() && n.back() == ' ')
        n.pop_back();
    if (n.empty() || address.empty())
        return n;
    std::string up = Upper(n);
    std::string addr = Upper(address);
    std::string dashed = addr;
    std::replace(dashed.begin(), dashed.end(), ':', '-');
    std::string bare = addr;
    bare.erase(std::remove(bare.begin(), bare.end(), ':'), bare.end());
    for (const std::string& a : { addr, dashed, bare })
        if (up == a || up == "BLUETOOTH " + a || up == "BLUETOOTH LE " + a || up == "LE-" + a)
            return std::string();
    return n;
}

bool IsPasskey(const std::string& pin)
{
    return pin.size() == 6 && std::all_of(pin.begin(), pin.end(), [](char c) { return c >= '0' && c <= '9'; });
}

std::string GuidString(winrt::guid const& g)
{
    char buf[40];
    std::snprintf(buf, sizeof(buf), "%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x", (unsigned)g.Data1, (unsigned)g.Data2,
                  (unsigned)g.Data3, (unsigned)g.Data4[0], (unsigned)g.Data4[1], (unsigned)g.Data4[2], (unsigned)g.Data4[3],
                  (unsigned)g.Data4[4], (unsigned)g.Data4[5], (unsigned)g.Data4[6], (unsigned)g.Data4[7]);
    return buf;
}

// ---- reading device properties (on pool threads) ----------------------------

std::optional<int64_t> AsInt(wf::IInspectable const& v)
{
    if (!v)
        return std::nullopt;
    auto pv = v.try_as<wf::IPropertyValue>();
    if (!pv)
        return std::nullopt;
    switch (pv.Type())
    {
    case wf::PropertyType::UInt8: return (int64_t)pv.GetUInt8();
    case wf::PropertyType::Int16: return (int64_t)pv.GetInt16();
    case wf::PropertyType::UInt16: return (int64_t)pv.GetUInt16();
    case wf::PropertyType::Int32: return (int64_t)pv.GetInt32();
    case wf::PropertyType::UInt32: return (int64_t)pv.GetUInt32();
    case wf::PropertyType::Int64: return (int64_t)pv.GetInt64();
    case wf::PropertyType::UInt64: return (int64_t)pv.GetUInt64();
    case wf::PropertyType::Boolean: return (int64_t)(pv.GetBoolean() ? 1 : 0);
    default: return std::nullopt;
    }
}

std::optional<std::string> AsString(wf::IInspectable const& v)
{
    if (!v)
        return std::nullopt;
    auto pv = v.try_as<wf::IPropertyValue>();
    if (pv && pv.Type() == wf::PropertyType::String)
        return Narrow(pv.GetString());
    return std::nullopt;
}

// Plain data copied out of a DeviceInformation(Update), so the UI thread
// doesn't have to ask Windows again. Unset fields didn't change.
struct Snapshot
{
    std::string                id;
    std::optional<std::string> name, address;
    std::optional<bool>        paired, connected;
    std::optional<int>         rssi, codMajor, codMinor, appearance, addressType;
    uint32_t                   services = 0, servicesMask = 0;
};

void ReadProps(wfc::IMapView<winrt::hstring, wf::IInspectable> const& props, Snapshot& s)
{
    if (!props)
        return;
    for (auto const& kv : props)
    {
        winrt::hstring keyText = kv.Key();
        std::wstring_view key = keyText;
        wf::IInspectable v = kv.Value();
        if (!v)
            continue;
        if (key == kPropName)
        {
            if (auto t = AsString(v))
                s.name = *t;
        }
        else if (key == kPropAddress)
        {
            if (auto t = AsString(v))
                s.address = Upper(*t);
        }
        else if (key == kPropConnected)
        {
            if (auto n = AsInt(v))
                s.connected = *n != 0;
        }
        else if (key == kPropPaired)
        {
            if (auto n = AsInt(v))
                s.paired = *n != 0;
        }
        else if (key == kPropSignal)
        {
            if (auto n = AsInt(v))
                s.rssi = (int)*n;
        }
        else if (key == kPropCodMajor)
        {
            if (auto n = AsInt(v))
                s.codMajor = (int)*n;
        }
        else if (key == kPropCodMinor)
        {
            if (auto n = AsInt(v))
                s.codMinor = (int)*n;
        }
        else if (key == kPropAppearance)
        {
            if (auto n = AsInt(v))
                s.appearance = (int)*n;
        }
        else if (key == kPropAddrType)
        {
            if (auto n = AsInt(v))
                s.addressType = (int)*n;
        }
        else
        {
            for (const CodService& cs : kCodServices)
                if (key == cs.key)
                {
                    if (auto n = AsInt(v))
                    {
                        s.servicesMask |= cs.bit;
                        if (*n)
                            s.services |= cs.bit;
                    }
                    break;
                }
        }
    }
}

Snapshot Snap(wde::DeviceInformation const& info)
{
    Snapshot s;
    s.id = Narrow(info.Id());
    s.name = Narrow(info.Name());
    try
    {
        wde::DeviceInformationPairing pairing = info.Pairing();
        if (pairing)
            s.paired = pairing.IsPaired();
    }
    catch (...)
    {
    }
    ReadProps(info.Properties(), s);
    return s;
}

Snapshot Snap(wde::DeviceInformationUpdate const& update)
{
    Snapshot s;
    s.id = Narrow(update.Id());
    ReadProps(update.Properties(), s);
    return s;
}

// The 5 bit major / 6 bit minor class may come as plain numbers or already in
// place: accept both.
uint32_t MajorBits(int v)
{
    return v > 0x1F ? ((uint32_t)v & 0x1F00u) : (((uint32_t)v & 0x1Fu) << 8);
}

uint32_t MinorBits(int v)
{
    return v > 0x3F ? ((uint32_t)v & 0xFCu) : (((uint32_t)v & 0x3Fu) << 2);
}

// ---- inbox: pool threads -> UI thread ---------------------------------------

class Inbox
{
public:
    void Post(std::function<void()> fn)
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (!m_closed)
            m_items.push_back(std::move(fn));
    }

    std::vector<std::function<void()>> Take()
    {
        std::vector<std::function<void()>> out;
        std::lock_guard<std::mutex> lock(m_mutex);
        out.swap(m_items);
        return out;
    }

    void Close()
    {
        std::vector<std::function<void()>> drop;
        {
            std::lock_guard<std::mutex> lock(m_mutex);
            m_closed = true;
            drop.swap(m_items);
        }
        // `drop` dies here, outside the lock: closures may hold WinRT objects.
    }

private:
    std::mutex                         m_mutex;
    bool                               m_closed = false;
    std::vector<std::function<void()>> m_items;
};

struct ServiceInfo
{
    bool        found = false;
    bool        running = false;
    std::string state;
    std::string error;
};

ServiceInfo QueryService(const wchar_t* name)
{
    ServiceInfo info;
    SC_HANDLE scm = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!scm)
    {
        info.error = Win32Message(GetLastError());
        return info;
    }
    SC_HANDLE svc = OpenServiceW(scm, name, SERVICE_QUERY_STATUS);
    if (!svc)
    {
        info.error = Win32Message(GetLastError());
        CloseServiceHandle(scm);
        return info;
    }
    SERVICE_STATUS st = {};
    if (QueryServiceStatus(svc, &st))
    {
        info.found = true;
        info.running = st.dwCurrentState == SERVICE_RUNNING;
        switch (st.dwCurrentState)
        {
        case SERVICE_STOPPED: info.state = "stopped"; break;
        case SERVICE_START_PENDING: info.state = "starting"; break;
        case SERVICE_STOP_PENDING: info.state = "stopping"; break;
        case SERVICE_RUNNING: info.state = "running"; break;
        case SERVICE_CONTINUE_PENDING: info.state = "resuming"; break;
        case SERVICE_PAUSE_PENDING: info.state = "pausing"; break;
        case SERVICE_PAUSED: info.state = "paused"; break;
        default: info.state = "unknown"; break;
        }
    }
    else
        info.error = Win32Message(GetLastError());
    CloseServiceHandle(svc);
    CloseServiceHandle(scm);
    return info;
}

// Drops the baseband link to a Classic device (Windows has no WinRT call for it).
bool DisconnectAcl(uint64_t address, Failure& failure)
{
    BLUETOOTH_FIND_RADIO_PARAMS params = {};
    params.dwSize = sizeof(params);
    HANDLE radio = nullptr;
    HBLUETOOTH_RADIO_FIND find = BluetoothFindFirstRadio(&params, &radio);
    if (!find)
    {
        DWORD e = GetLastError();
        failure = Failure{ "NotReady", "BluetoothFindFirstRadio: " + Win32Message(e) };
        return false;
    }
    BluetoothFindRadioClose(find);
    ULONGLONG addr = address;
    DWORD bytes = 0;
    BOOL ok = DeviceIoControl(radio, IOCTL_BTH_DISCONNECT_DEVICE, &addr, sizeof(addr), nullptr, 0, &bytes, nullptr);
    DWORD e = GetLastError();
    CloseHandle(radio);
    if (!ok)
    {
        failure = FromHresult(HRESULT_FROM_WIN32(e), "IOCTL_BTH_DISCONNECT_DEVICE: " + Win32Message(e));
        return false;
    }
    return true;
}

// ---- the backend --------------------------------------------------------------

class WinRTBackend final : public Backend
{
public:
    ~WinRTBackend() override { Stop(); }

    const char* Name() const override { return "WinRT"; }

    bool Start() override
    {
        if (m_started)
            return true;
        m_inbox = std::make_shared<Inbox>();
        try
        {
            winrt::init_apartment(winrt::apartment_type::multi_threaded);
        }
        catch (winrt::hresult_error const& e)
        {
            // RPC_E_CHANGED_MODE: this thread is single-threaded already, which works too.
            Log(LogLevel::Info, "COM apartment: " + FromError(e).message);
        }
        m_started = true;
        try
        {
            InitialAdapterQuery();
            if (!StartWatcher(m_known, kAqsPaired, Source::Known))
                m_knownRetryAt = m_now + 5.0;
            StartAdapterWatcher();
            RequestRadioAccess();
        }
        catch (winrt::hresult_error const& e)
        {
            m_error = "WinRT: " + FromError(e).message;
            Log(LogLevel::Error, m_error);
        }
        return true;
    }

    void Stop() override
    {
        if (!m_started)
            return;
        m_started = false;
        m_inbox->Close();
        StopWatcher(m_nearby);
        StopWatcher(m_known);
        StopWatcher(m_adapterWatch);
        for (PendingPrompt& p : m_prompts)
            CompleteDeferral(p.deferral);
        m_prompts.clear();
        for (auto& kv : m_pairing)
        {
            try
            {
                kv.second.custom.PairingRequested(kv.second.token);
                if (kv.second.op)
                    kv.second.op.Cancel();
            }
            catch (...)
            {
            }
        }
        m_pairing.clear();
        for (auto& kv : m_links)
            CloseLink(kv.second);
        m_links.clear();
        for (auto& kv : m_holds)
            CloseDevice(kv.second);
        m_holds.clear();
        m_waits.clear();
        DropRadio();
        m_adapter = nullptr;
    }

    void Poll(double now) override
    {
        m_now = now;
        if (!m_started)
            return;
        for (auto& fn : m_inbox->Take())
        {
            try
            {
                fn();
            }
            catch (winrt::hresult_error const& e)
            {
                Log(LogLevel::Warn, "WinRT: " + FromError(e).message);
            }
            catch (const std::exception& e)
            {
                Log(LogLevel::Warn, e.what());
            }
        }
        if (m_adapterRetryAt > 0.0 && now >= m_adapterRetryAt)
        {
            m_adapterRetryAt = 0.0;
            RefreshAdapter();
        }
        if (m_knownRetryAt > 0.0 && now >= m_knownRetryAt)
        {
            m_knownRetryAt = 0.0;
            if (!StartWatcher(m_known, kAqsPaired, Source::Known))
                m_knownRetryAt = now + 10.0;
        }
        if (m_adapterWatchRetryAt > 0.0 && now >= m_adapterWatchRetryAt)
        {
            m_adapterWatchRetryAt = 0.0;
            StartAdapterWatcher();
        }
        if (m_radio && now - m_lastRadioCheck > 2.0)
        {
            // StateChanged should tell us, this is just a safety net.
            m_lastRadioCheck = now;
            try
            {
                wdr::RadioState st = m_radio.State();
                if (st != m_radioState)
                    OnRadioState(st);
            }
            catch (...)
            {
            }
        }
        if (now - m_lastPrune > 20.0)
        {
            m_lastPrune = now;
            Prune(300.0);
        }
        CheckWaits();
        // Signal strength updates can stream in: rebuild the list a few times a
        // second at most, unless something important changed.
        if (m_dirty && (m_urgent || now - m_lastRebuild > 0.4))
            RebuildView();
    }

    bool        Ready() const override { return m_started && m_error.empty(); }
    std::string StatusError() const override { return m_error; }
    bool        RadioBlocked() const override { return m_radioState == wdr::RadioState::Disabled; }
    bool        RadioHardBlocked() const override { return m_radioState == wdr::RadioState::Disabled; }

    Caps Capabilities() const override
    {
        Caps c;
        c.power = static_cast<bool>(m_radio);
        c.restartAdapter = static_cast<bool>(m_radio);
        c.trust = false;   // Windows trusts every paired device
        c.block = false;
        c.alias = false;
        return c;
    }

    const std::vector<Adapter>& Adapters() const override { return m_adapters; }
    int                         CurrentAdapter() const override { return m_adapters.empty() ? -1 : 0; }
    void                        SelectAdapter(int) override {}   // Windows uses one adapter
    const std::vector<Device>&  Devices() const override { return m_view; }
    uint64_t                    Revision() const override { return m_rev; }

    // ---- operations ---------------------------------------------------------

    void SetPowered(bool on) override
    {
        if (!m_radio)
            return OpDone(Op::Power, std::string(), false, "NotReady", "No Bluetooth radio");
        SetRadio(on, [this](bool ok, const Failure& f) { OpDone(Op::Power, std::string(), ok, f.name, f.message); });
    }

    void StartDiscovery() override
    {
        if (!m_adapter)
            return OpDone(Op::Discovery, std::string(), false, "NotReady", "No Bluetooth adapter");
        if (m_radioState != wdr::RadioState::On)
            return OpDone(Op::Discovery, std::string(), false, "NotReady", "Bluetooth is off");
        if (!m_nearby.watcher)
        {
            Prune(120.0);
            if (!StartWatcher(m_nearby, kAqsNearby, Source::Nearby))
                return OpDone(Op::Discovery, std::string(), false, "Failed", "DeviceWatcher: " + m_watchError);
            Log(LogLevel::Info, "Scanning for nearby devices");
        }
        if (!m_adapters.empty())
            m_adapters[0].discovering = true;
        m_rev++;
        OpDone(Op::Discovery, std::string(), true);
    }

    void StopDiscovery() override { StopNearby(); }

    void Pair(const std::string& id) override
    {
        auto it = m_devs.find(id);
        if (it == m_devs.end() || !it->second.info)
            return OpDone(Op::Pair, id, false, "DoesNotExist", "Windows doesn't know this device (scan again)");
        if (m_pairing.count(id))
            return OpDone(Op::Pair, id, false, "OperationAlreadyInProgress", "Already pairing");
        PairSession session;
        try
        {
            wde::DeviceInformationPairing pairing = it->second.info.Pairing();
            if (pairing.IsPaired())
            {
                MarkPaired(id, true);
                return OpDone(Op::Pair, id, true);
            }
            session.custom = pairing.Custom();
            auto inbox = m_inbox;
            WinRTBackend* self = this;
            session.token = session.custom.PairingRequested(
                [inbox, self, id](wde::DeviceInformationCustomPairing const&, wde::DevicePairingRequestedEventArgs const& args) {
                    OnPairingRequested(inbox, self, id, args);
                });
            const wde::DevicePairingKinds kinds = wde::DevicePairingKinds::ConfirmOnly | wde::DevicePairingKinds::DisplayPin |
                                                  wde::DevicePairingKinds::ProvidePin | wde::DevicePairingKinds::ConfirmPinMatch;
            session.op = session.custom.PairAsync(kinds, wde::DevicePairingProtectionLevel::Default);
        }
        catch (winrt::hresult_error const& e)
        {
            if (session.custom)
            {
                try
                {
                    session.custom.PairingRequested(session.token);
                }
                catch (...)
                {
                }
            }
            Failure f = FromError(e);
            return OpDone(Op::Pair, id, false, f.name, f.message);
        }
        Log(LogLevel::Info, "Pairing with " + Label(id));
        wf::IAsyncOperation<wde::DevicePairingResult> op = session.op;
        m_pairing[id] = session;
        Async([op] { return op; }, [this, id](auto const& result, const Failure* f) { FinishPairing(id, result, f); });
    }

    void CancelPairing(const std::string& id) override
    {
        auto it = m_pairing.find(id);
        if (it == m_pairing.end())
            return;
        it->second.userCancelled = true;
        ClosePromptsFor(id);   // completes the deferrals without an answer: "no"
        try
        {
            if (it->second.op)
                it->second.op.Cancel();
        }
        catch (...)
        {
        }
    }

    void Connect(const std::string& id) override
    {
        auto it = m_devs.find(id);
        if (it == m_devs.end())
            return OpDone(Op::Connect, id, false, "DoesNotExist", "Unknown device");
        if (it->second.dev.connected)
            return OpDone(Op::Connect, id, true);
        if (m_radioState != wdr::RadioState::On)
            return OpDone(Op::Connect, id, false, "NotReady", "Bluetooth is off");
        Log(LogLevel::Info, "Connecting to " + Label(id));
        // Windows connects paired Classic devices by itself (right after pairing
        // too), so they get a few seconds before BluePug pages them.
        bool le = IsLeId(id);
        AddWait(Op::Connect, id, true, 20.0, le ? 0.0 : 3.0);
    }

    void Disconnect(const std::string& id) override
    {
        auto it = m_devs.find(id);
        if (it == m_devs.end())
            return OpDone(Op::Disconnect, id, false, "DoesNotExist", "Unknown device");
        RemoveWait(Op::Connect, id);
        bool hadLink = DropLink(id);
        ReleaseHold(id);
        if (!it->second.dev.connected)
            return OpDone(Op::Disconnect, id, true);
        Log(LogLevel::Info, "Disconnecting " + Label(id));
        AddWait(Op::Disconnect, id, false, 10.0, -1.0);
        if (IsLeId(id) && hadLink && !it->second.dev.paired)
            return;   // only BluePug held this link: Windows drops it now
        uint64_t address = ParseAddress(it->second.dev.address);
        if (!address)
            return FailWait(Op::Disconnect, id, Failure{ "Failed", "Unknown address" });
        auto inbox = m_inbox;
        WinRTBackend* self = this;
        std::thread([inbox, self, id, address]() {
            Failure f;
            bool ok = DisconnectAcl(address, f);
            inbox->Post([self, id, ok, f]() {
                if (!ok)
                    self->FailWait(Op::Disconnect, id, f);
            });
        }).detach();
    }

    void Remove(const std::string& id) override
    {
        auto it = m_devs.find(id);
        if (it == m_devs.end())
            return OpDone(Op::Remove, id, false, "DoesNotExist", "Unknown device");
        Log(LogLevel::Info, "Forgetting " + Label(id));
        RemoveWait(Op::Connect, id);
        DropLink(id);
        ReleaseHold(id);
        if (!it->second.dev.paired || !it->second.info)
        {
            // Windows keeps nothing for an unpaired device: just forget it here.
            m_devs.erase(it);
            m_dirty = m_urgent = true;
            return OpDone(Op::Remove, id, true);
        }
        wde::DeviceInformation info = it->second.info;
        Async([info] { return info.Pairing().UnpairAsync(); }, [this, id](auto const& result, const Failure* f) {
            if (f)
                return OpDone(Op::Remove, id, false, f->name, f->message);
            wde::DeviceUnpairingResultStatus st = result->Status();
            if (st != wde::DeviceUnpairingResultStatus::Unpaired && st != wde::DeviceUnpairingResultStatus::AlreadyUnpaired)
                return OpDone(Op::Remove, id, false, UnpairStatusName(st), std::string("DeviceUnpairingResultStatus.") + UnpairStatusName(st));
            auto d = m_devs.find(id);
            if (d != m_devs.end())
            {
                d->second.known = false;
                if (d->second.nearby)
                {
                    MarkPaired(id, false);
                    d->second.dev.connected = false;
                }
                else
                    m_devs.erase(d);
                m_dirty = m_urgent = true;
            }
            OpDone(Op::Remove, id, true);
        });
    }

    void SetTrusted(const std::string& id, bool) override
    {
        OpDone(Op::Trust, id, false, "NotSupported", "Windows trusts every paired device");
    }

    void SetBlocked(const std::string& id, bool) override
    {
        OpDone(Op::Block, id, false, "NotSupported", "Windows can't block a single Bluetooth device");
    }

    void SetAlias(const std::string& id, const std::string&) override
    {
        OpDone(Op::Alias, id, false, "NotSupported", "Renaming isn't available on Windows");
    }

    void AnswerPrompt(uint64_t token, bool accept, const std::string& value) override
    {
        auto it = std::find_if(m_prompts.begin(), m_prompts.end(), [&](const PendingPrompt& p) { return p.prompt.token == token; });
        if (it == m_prompts.end())
            return;
        PendingPrompt p = *it;
        m_prompts.erase(it);
        if (p.prompt.needsAnswer)
        {
            try
            {
                if (!accept)
                {
                    auto s = m_pairing.find(p.prompt.deviceId);
                    if (s != m_pairing.end())
                        s->second.userCancelled = true;
                }
                else if (p.prompt.kind == PromptKind::EnterPin || p.prompt.kind == PromptKind::EnterPasskey)
                    p.args.Accept(winrt::to_hstring(value));
                else
                    p.args.Accept();
            }
            catch (winrt::hresult_error const& e)
            {
                Log(LogLevel::Warn, "Could not answer Windows: " + FromError(e).message);
            }
            CompleteDeferral(p.deferral);
        }
        else if (!accept)
            CancelPairing(p.prompt.deviceId);
        PromptEvent(Event::Type::PromptClose, p.prompt);
        m_rev++;
    }

    // ---- diagnostics --------------------------------------------------------

    std::vector<DiagItem> Diagnose() override
    {
        std::vector<DiagItem> out;
        // Note: a reference from item() is only valid until the next item() call.
        auto item = [&](const char* id, const char* title, DiagState st) -> DiagItem& {
            DiagItem d;
            d.id = id;
            d.titleKey = title;
            d.state = st;
            out.push_back(d);
            return out.back();
        };

        if (!m_error.empty())
        {
            DiagItem& d = item("winrt", "diag.service", DiagState::Problem);
            d.detail = m_error;
        }

        ServiceInfo svc = QueryService(L"bthserv");
        if (svc.running)
            item("service", "diag.winservice", DiagState::Ok).detail = "bthserv: running";
        else
        {
            DiagItem& d = item("service", "diag.winservice", DiagState::Warning);
            d.detailKey = "diag.winservice.down";
            d.detail = "bthserv: " + (svc.found ? svc.state : svc.error);
            d.fixId = "start_service";
            d.fixLabelKey = "fix.start_service";
            d.command = "sc start bthserv";
        }

        if (!m_adapter || m_adapters.empty())
        {
            DiagItem& d = item("adapter", "diag.adapter", DiagState::Problem);
            d.detailKey = "diag.adapter.none";
            d.detail = "BluetoothAdapter.GetDefaultAsync: none";
            d.command = "devmgmt.msc";
        }
        else
        {
            const Adapter& a = m_adapters.front();
            std::string modes;
            if (m_classicSupported)
                modes = "Classic";
            if (m_leSupported)
                modes += modes.empty() ? "LE" : " + LE";
            DiagItem& d = item("adapter", "diag.adapter", DiagState::Ok);
            d.detail = a.name + " (" + a.address + ")" + (modes.empty() ? std::string() : ", " + modes);

            if (!m_radio)
            {
                DiagItem& r = item("radio", "diag.radio", DiagState::Warning);
                r.detail = "BluetoothAdapter.GetRadioAsync: no radio";
                r.command = "devmgmt.msc";
            }
            else if (m_radioState == wdr::RadioState::Disabled)
            {
                DiagItem& r = item("radio", "diag.radio", DiagState::Problem);
                r.detailKey = "diag.rfkill.hard";
                r.detail = "Radio: disabled";
            }
            else if (m_radioState == wdr::RadioState::On)
                item("powered", "diag.powered", DiagState::Ok);
            else
            {
                DiagItem& p = item("powered", "diag.powered", DiagState::Problem);
                p.detailKey = "diag.powered.off";
                p.detail = std::string("Radio: ") + RadioStateName(m_radioState);
                p.fixId = "power_on";
                p.fixLabelKey = "fix.power_on";
                p.command = "start ms-settings:bluetooth";
            }
        }

        if (m_radioAccess == wdr::RadioAccessStatus::DeniedByUser || m_radioAccess == wdr::RadioAccessStatus::DeniedBySystem)
        {
            DiagItem& d = item("access", "diag.access", DiagState::Warning);
            d.detailKey = "diag.access.denied";
            d.detail = std::string("RadioAccessStatus: ") + AccessName(m_radioAccess);
            d.fixId = "open_privacy";
            d.fixLabelKey = "fix.open_settings";
            d.command = "start ms-settings:privacy-radios";
        }

        if (m_radio && m_radioState == wdr::RadioState::On)
        {
            DiagItem& r = item("restart", "diag.restart", DiagState::Info);
            r.detailKey = "diag.restart.detail";
            r.fixId = "restart_adapter";
            r.fixLabelKey = "fix.restart_adapter";
        }
        {
            DiagItem& s = item("restart_service", "diag.restart_service", DiagState::Info);
            s.detailKey = "diag.restart_service.detail";
            s.fixId = "restart_service";
            s.fixLabelKey = "fix.restart_service";
            s.command = "Restart-Service bthserv -Force   # PowerShell as administrator";
        }
        {
            DiagItem& o = item("settings", "diag.settings", DiagState::Info);
            o.detailKey = "diag.settings.detail";
            o.fixId = "open_settings";
            o.fixLabelKey = "fix.open_settings";
            o.command = "start ms-settings:bluetooth";
        }
        return out;
    }

    void RunFix(const std::string& fixId) override
    {
        Log(LogLevel::Info, "Running fix: " + fixId);
        if (fixId == "power_on")
        {
            if (!m_radio)
                return OpDone(Op::Fix, fixId, false, "NotReady", "No Bluetooth radio");
            SetRadio(true, [this, fixId](bool ok, const Failure& f) { FixDone(fixId, ok, f); });
        }
        else if (fixId == "restart_adapter")
        {
            if (!m_radio)
                return OpDone(Op::Fix, fixId, false, "NotReady", "No Bluetooth radio");
            SetRadio(false, [this, fixId](bool ok, const Failure& f) {
                if (!ok)
                    return FixDone(fixId, false, f);
                SetRadio(true, [this, fixId](bool ok2, const Failure& f2) { FixDone(fixId, ok2, f2); });
            });
        }
        else if (fixId == "start_service")
            ShellRun(fixId, L"runas", L"sc.exe", L"start bthserv", true);
        else if (fixId == "restart_service")
            ShellRun(fixId, L"runas", L"powershell.exe",
                     L"-NoProfile -NonInteractive -WindowStyle Hidden -Command \"Restart-Service -Name bthserv -Force\"", true);
        else if (fixId == "open_settings")
            ShellRun(fixId, L"open", L"ms-settings:bluetooth", L"", false);
        else if (fixId == "open_privacy")
            ShellRun(fixId, L"open", L"ms-settings:privacy-radios", L"", false);
        else
            OpDone(Op::Fix, fixId, false, "NotSupported", "Unknown fix: " + fixId);
    }

private:
    enum class Source : uint8_t { Known, Nearby, Adapters };

    struct WatcherSlot
    {
        wde::DeviceWatcher watcher{ nullptr };
        winrt::event_token added{}, updated{}, removed{}, completed{}, stopped{};
        uint32_t           gen = 0;
    };

    struct Entry
    {
        Device                 dev;
        wde::DeviceInformation info{ nullptr };
        bool                   known = false;    // listed by the paired-devices watcher
        bool                   nearby = false;   // listed by the scan watcher
    };

    struct PairSession
    {
        wde::DeviceInformationCustomPairing           custom{ nullptr };
        winrt::event_token                            token{};
        wf::IAsyncOperation<wde::DevicePairingResult> op{ nullptr };
        bool                                          userCancelled = false;
    };

    struct PendingPrompt
    {
        Prompt                                 prompt;
        wde::DevicePairingRequestedEventArgs   args{ nullptr };
        wf::Deferral                           deferral{ nullptr };
    };

    struct LeLink
    {
        wdb::BluetoothLEDevice device{ nullptr };
        gatt::GattSession      session{ nullptr };
        winrt::event_token     statusToken{};
    };

    // An operation that is done when the device is (dis)connected.
    struct Wait
    {
        Op          op = Op::Connect;
        std::string id;
        bool        wantConnected = true;
        double      deadline = 0.0;
        double      kickAt = -1.0;   // when to actively connect (< 0: never / done)
    };

    // ---- async helpers ------------------------------------------------------

    // start() returns an IAsyncOperation<T>; done(std::optional<T>, const Failure*)
    // runs later on the UI thread (or right away if start() throws).
    template <typename Start, typename Done>
    void Async(Start&& start, Done&& done)
    {
        using Operation = std::decay_t<decltype(start())>;
        using Result = std::decay_t<decltype(std::declval<Operation>().GetResults())>;
        Operation op{ nullptr };
        try
        {
            op = start();
        }
        catch (winrt::hresult_error const& e)
        {
            Failure f = FromError(e);
            done(std::optional<Result>(), &f);
            return;
        }
        if (!op)
        {
            Failure f{ "Failed", "Windows returned no operation" };
            done(std::optional<Result>(), &f);
            return;
        }
        auto inbox = m_inbox;
        op.Completed([inbox, done = std::forward<Done>(done)](Operation const& sender, wf::AsyncStatus status) mutable {
            std::optional<Result> result;
            Failure failure;
            bool failed = false;
            if (status == wf::AsyncStatus::Canceled)
            {
                failed = true;
                failure = Failure{ "Canceled", "Cancelled" };
            }
            else
            {
                try
                {
                    result.emplace(sender.GetResults());
                }
                catch (winrt::hresult_error const& e)
                {
                    failed = true;
                    failure = FromError(e);
                }
                catch (...)
                {
                    failed = true;
                    failure = Failure{ "Failed", "Unexpected error" };
                }
            }
            inbox->Post([done = std::move(done), result = std::move(result), failure = std::move(failure), failed]() mutable {
                done(result, failed ? &failure : nullptr);
            });
        });
    }

    // Blocks for at most `ms` (only used at start-up, so the first frame
    // already knows the adapter).
    template <typename Operation>
    static auto WaitFor(Operation const& op, DWORD ms) -> std::optional<std::decay_t<decltype(op.GetResults())>>
    {
        using Result = std::decay_t<decltype(op.GetResults())>;
        HANDLE raw = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (!raw)
            return std::nullopt;
        std::shared_ptr<void> event(raw, [](void* h) { CloseHandle(h); });
        try
        {
            op.Completed([event](Operation const&, wf::AsyncStatus) { SetEvent(event.get()); });
        }
        catch (...)
        {
            return std::nullopt;
        }
        if (WaitForSingleObject(raw, ms) != WAIT_OBJECT_0)
            return std::nullopt;
        try
        {
            if (op.Status() == wf::AsyncStatus::Completed)
                return std::optional<Result>(op.GetResults());
        }
        catch (...)
        {
        }
        return std::nullopt;
    }

    static void CompleteDeferral(wf::Deferral const& deferral)
    {
        if (!deferral)
            return;
        try
        {
            deferral.Complete();
        }
        catch (...)
        {
        }
    }

    static void CloseDevice(wdb::BluetoothDevice const& device)
    {
        try
        {
            if (device)
                device.Close();
        }
        catch (...)
        {
        }
    }

    static void CloseLink(LeLink& link)
    {
        try
        {
            if (link.session)
            {
                link.session.MaintainConnection(false);
                link.session.Close();
            }
        }
        catch (...)
        {
        }
        try
        {
            if (link.device)
            {
                link.device.ConnectionStatusChanged(link.statusToken);
                link.device.Close();
            }
        }
        catch (...)
        {
        }
        link.session = nullptr;
        link.device = nullptr;
    }

    // ---- adapter and radio --------------------------------------------------

    void InitialAdapterQuery()
    {
        std::optional<wdb::BluetoothAdapter> adapter;
        try
        {
            adapter = WaitFor(wdb::BluetoothAdapter::GetDefaultAsync(), 2500);
        }
        catch (winrt::hresult_error const& e)
        {
            Log(LogLevel::Warn, "BluetoothAdapter.GetDefaultAsync: " + FromError(e).message);
        }
        if (!adapter)
        {
            m_adapterRetryAt = m_now + 2.0;
            return;
        }
        UseAdapter(*adapter, true);
    }

    void RefreshAdapter()
    {
        if (m_adapterQuery)
            return;
        m_adapterQuery = true;
        Async([] { return wdb::BluetoothAdapter::GetDefaultAsync(); }, [this](auto const& adapter, const Failure* f) {
            m_adapterQuery = false;
            if (f)
            {
                Log(LogLevel::Warn, "BluetoothAdapter.GetDefaultAsync: " + f->message);
                m_adapterRetryAt = m_now + 5.0;
                return;
            }
            UseAdapter(*adapter, false);
        });
    }

    void ScheduleAdapterRefresh(double delay)
    {
        double at = m_now + delay;
        if (m_adapterRetryAt <= 0.0 || m_adapterRetryAt > at)
            m_adapterRetryAt = at;
    }

    void UseAdapter(wdb::BluetoothAdapter const& adapter, bool wait)
    {
        std::string oldId = m_adapters.empty() ? std::string() : m_adapters[0].id;
        std::string oldName = m_adapters.empty() ? std::string() : m_adapters[0].name;
        DropRadio();
        m_adapter = adapter;
        m_adapters.clear();
        m_radioState = wdr::RadioState::Unknown;
        m_dirty = m_urgent = true;
        m_rev++;
        if (!adapter)
        {
            if (!oldId.empty() || !m_noAdapterLogged)
                Log(LogLevel::Warn, "No Bluetooth adapter");
            m_noAdapterLogged = true;
            StopNearby();
            return;
        }
        m_noAdapterLogged = false;
        Adapter a;
        a.id = Narrow(adapter.DeviceId());
        a.address = FormatAddress(adapter.BluetoothAddress());
        a.name = (a.id == oldId && !oldName.empty()) ? oldName : std::string("Bluetooth");
        a.pairable = true;
        a.discovering = static_cast<bool>(m_nearby.watcher);
        m_adapters.push_back(a);
        m_classicSupported = adapter.IsClassicSupported();
        m_leSupported = adapter.IsLowEnergySupported();
        if (a.id != oldId)
            Log(LogLevel::Info, "Adapter " + a.address + (m_classicSupported ? " Classic" : "") + (m_leSupported ? " LE" : ""));

        std::string id = a.id;
        if (wait)
        {
            std::optional<wde::DeviceInformation> info;
            std::optional<wdr::Radio> radio;
            try
            {
                info = WaitFor(wde::DeviceInformation::CreateFromIdAsync(adapter.DeviceId()), 1500);
                radio = WaitFor(adapter.GetRadioAsync(), 2500);
            }
            catch (winrt::hresult_error const& e)
            {
                Log(LogLevel::Warn, "Adapter: " + FromError(e).message);
            }
            if (info && *info)
                SetAdapterName(id, Narrow(info->Name()));
            if (radio)
                UseRadio(*radio);
            else
                FetchRadio(adapter, id);
            return;
        }
        Async([adapter] { return wde::DeviceInformation::CreateFromIdAsync(adapter.DeviceId()); },
              [this, id](auto const& info, const Failure* f) {
                  if (!f && *info)
                      SetAdapterName(id, Narrow((*info).Name()));
              });
        FetchRadio(adapter, id);
    }

    void FetchRadio(wdb::BluetoothAdapter const& adapter, const std::string& id)
    {
        Async([adapter] { return adapter.GetRadioAsync(); }, [this, id](auto const& radio, const Failure* f) {
            if (m_adapters.empty() || m_adapters[0].id != id)
                return;
            if (f)
                return Log(LogLevel::Warn, "BluetoothAdapter.GetRadioAsync: " + f->message);
            UseRadio(*radio);
        });
    }

    void SetAdapterName(const std::string& id, const std::string& name)
    {
        if (m_adapters.empty() || m_adapters[0].id != id || name.empty())
            return;
        m_adapters[0].name = name;
        m_rev++;
    }

    void UseRadio(wdr::Radio const& radio)
    {
        DropRadio();
        m_radio = radio;
        if (!radio)
        {
            Log(LogLevel::Warn, "The Bluetooth adapter has no radio");
            m_rev++;
            return;
        }
        auto inbox = m_inbox;
        WinRTBackend* self = this;
        try
        {
            m_radioToken = radio.StateChanged([inbox, self](wdr::Radio const& r, wf::IInspectable const&) {
                wdr::RadioState st = wdr::RadioState::Unknown;
                try
                {
                    st = r.State();
                }
                catch (...)
                {
                    return;
                }
                inbox->Post([self, st]() { self->OnRadioState(st); });
            });
            OnRadioState(radio.State());
        }
        catch (winrt::hresult_error const& e)
        {
            Log(LogLevel::Warn, "Radio: " + FromError(e).message);
        }
        m_rev++;
    }

    void DropRadio()
    {
        if (m_radio)
        {
            try
            {
                m_radio.StateChanged(m_radioToken);
            }
            catch (...)
            {
            }
        }
        m_radio = nullptr;
        m_radioToken = {};
    }

    void OnRadioState(wdr::RadioState st)
    {
        if (st == m_radioState)
            return;
        m_radioState = st;
        bool on = st == wdr::RadioState::On;
        if (!m_adapters.empty())
            m_adapters[0].powered = on;
        Log(on ? LogLevel::Info : LogLevel::Warn, std::string("Bluetooth radio is ") + RadioStateName(st));
        if (!on)
            StopNearby();
        m_dirty = m_urgent = true;
        m_rev++;
    }

    void RequestRadioAccess()
    {
        Async([] { return wdr::Radio::RequestAccessAsync(); }, [this](auto const& status, const Failure* f) {
            if (f)
                return Log(LogLevel::Warn, "Radio access: " + f->message);
            m_radioAccess = *status;
            if (m_radioAccess != wdr::RadioAccessStatus::Allowed)
                Log(LogLevel::Warn, std::string("Radio access: ") + AccessName(m_radioAccess));
        });
    }

    // then(ok, failure) runs on the UI thread.
    template <typename Then>
    void SetRadio(bool on, Then then)
    {
        wdr::Radio radio = m_radio;
        Async([radio, on] { return radio.SetStateAsync(on ? wdr::RadioState::On : wdr::RadioState::Off); },
              [this, then](auto const& status, const Failure* f) mutable {
                  if (f)
                      return then(false, *f);
                  switch (*status)
                  {
                  case wdr::RadioAccessStatus::Allowed:
                      if (m_radio)
                      {
                          try
                          {
                              OnRadioState(m_radio.State());
                          }
                          catch (...)
                          {
                          }
                      }
                      return then(true, Failure{});
                  case wdr::RadioAccessStatus::DeniedByUser:
                      m_radioAccess = *status;
                      return then(false, Failure{ "AccessDenied", "Windows doesn't let apps switch the radio (privacy settings: radios)" });
                  case wdr::RadioAccessStatus::DeniedBySystem:
                      m_radioAccess = *status;
                      return then(false, Failure{ "NotAuthorized", "Windows doesn't let apps switch the radio right now" });
                  default:
                      return then(false, Failure{ "Failed", "The radio didn't change (RadioAccessStatus.Unspecified)" });
                  }
              });
    }

    // ---- watchers -----------------------------------------------------------

    WatcherSlot& Slot(Source s)
    {
        return s == Source::Known ? m_known : s == Source::Nearby ? m_nearby : m_adapterWatch;
    }

    bool IsCurrent(Source source, uint32_t gen)
    {
        return gen != 0 && Slot(source).gen == gen;
    }

    bool StartWatcher(WatcherSlot& slot, const wchar_t* aqs, Source source)
    {
        StopWatcher(slot);
        std::string lastError;
        for (int level = 0; level < 3 && !slot.watcher; level++)
        {
            try
            {
                auto props = winrt::single_threaded_vector<winrt::hstring>(RequestedProperties(level));
                slot.watcher = wde::DeviceInformation::CreateWatcher(aqs, props, wde::DeviceInformationKind::AssociationEndpoint);
            }
            catch (winrt::hresult_error const& e)
            {
                lastError = FromError(e).message;
                Log(LogLevel::Warn, "DeviceWatcher (level " + std::to_string(level) + "): " + lastError);
            }
        }
        if (!slot.watcher)
        {
            m_watchError = lastError;
            return false;
        }
        slot.gen = ++m_watcherGen;
        HookWatcher(slot, source);
        try
        {
            slot.watcher.Start();
        }
        catch (winrt::hresult_error const& e)
        {
            m_watchError = FromError(e).message;
            Log(LogLevel::Warn, "DeviceWatcher.Start: " + m_watchError);
            StopWatcher(slot);
            return false;
        }
        return true;
    }

    void StartAdapterWatcher()
    {
        StopWatcher(m_adapterWatch);
        m_adapterWatchReady = false;
        try
        {
            m_adapterWatch.watcher = wde::DeviceInformation::CreateWatcher(wdb::BluetoothAdapter::GetDeviceSelector());
        }
        catch (winrt::hresult_error const& e)
        {
            Log(LogLevel::Warn, "Adapter watcher: " + FromError(e).message);
            return;
        }
        m_adapterWatch.gen = ++m_watcherGen;
        HookWatcher(m_adapterWatch, Source::Adapters);
        try
        {
            m_adapterWatch.watcher.Start();
        }
        catch (winrt::hresult_error const& e)
        {
            Log(LogLevel::Warn, "Adapter watcher: " + FromError(e).message);
            StopWatcher(m_adapterWatch);
        }
    }

    void HookWatcher(WatcherSlot& slot, Source source)
    {
        auto inbox = m_inbox;
        WinRTBackend* self = this;
        uint32_t gen = slot.gen;
        slot.added = slot.watcher.Added([inbox, self, gen, source](wde::DeviceWatcher const&, wde::DeviceInformation const& info) {
            try
            {
                Snapshot s = Snap(info);
                inbox->Post([self, gen, source, s, info]() { self->OnAdded(source, gen, s, info); });
            }
            catch (...)
            {
            }
        });
        slot.updated = slot.watcher.Updated([inbox, self, gen, source](wde::DeviceWatcher const&, wde::DeviceInformationUpdate const& update) {
            try
            {
                Snapshot s = Snap(update);
                inbox->Post([self, gen, source, s, update]() { self->OnUpdated(source, gen, s, update); });
            }
            catch (...)
            {
            }
        });
        slot.removed = slot.watcher.Removed([inbox, self, gen, source](wde::DeviceWatcher const&, wde::DeviceInformationUpdate const& update) {
            try
            {
                std::string id = Narrow(update.Id());
                inbox->Post([self, gen, source, id]() { self->OnRemoved(source, gen, id); });
            }
            catch (...)
            {
            }
        });
        slot.completed = slot.watcher.EnumerationCompleted([inbox, self, gen, source](wde::DeviceWatcher const&, wf::IInspectable const&) {
            inbox->Post([self, gen, source]() { self->OnEnumerated(source, gen); });
        });
        slot.stopped = slot.watcher.Stopped([inbox, self, gen, source](wde::DeviceWatcher const& w, wf::IInspectable const&) {
            bool aborted = false;
            try
            {
                aborted = w.Status() == wde::DeviceWatcherStatus::Aborted;
            }
            catch (...)
            {
            }
            inbox->Post([self, gen, source, aborted]() { self->OnWatcherStopped(source, gen, aborted); });
        });
    }

    static void StopWatcher(WatcherSlot& slot)
    {
        if (!slot.watcher)
            return;
        try
        {
            slot.watcher.Added(slot.added);
            slot.watcher.Updated(slot.updated);
            slot.watcher.Removed(slot.removed);
            slot.watcher.EnumerationCompleted(slot.completed);
            slot.watcher.Stopped(slot.stopped);
            wde::DeviceWatcherStatus st = slot.watcher.Status();
            if (st == wde::DeviceWatcherStatus::Started || st == wde::DeviceWatcherStatus::EnumerationCompleted)
                slot.watcher.Stop();
        }
        catch (...)
        {
        }
        slot.watcher = nullptr;
        slot.gen = 0;
    }

    void StopNearby()
    {
        if (!m_nearby.watcher)
            return;
        StopWatcher(m_nearby);
        // Signal strengths only mean something while scanning (BlueZ drops them too).
        for (auto& kv : m_devs)
            if (!kv.second.dev.connected)
                kv.second.dev.rssi = kNoRssi;
        if (!m_adapters.empty())
            m_adapters[0].discovering = false;
        m_dirty = m_urgent = true;
        m_rev++;
    }

    void OnAdded(Source source, uint32_t gen, const Snapshot& s, wde::DeviceInformation const& info)
    {
        if (!IsCurrent(source, gen))
            return;
        if (source == Source::Adapters)
            return AdapterInterfaceChanged();
        Entry& e = Touch(s.id);
        e.info = info;
        if (source == Source::Known)
            e.known = true;
        else
            e.nearby = true;
        Apply(e, s);
        m_urgent = true;
    }

    void OnUpdated(Source source, uint32_t gen, const Snapshot& s, wde::DeviceInformationUpdate const& update)
    {
        if (!IsCurrent(source, gen))
            return;
        if (source == Source::Adapters)
            return AdapterInterfaceChanged();
        auto it = m_devs.find(s.id);
        if (it == m_devs.end())
            return;
        if (it->second.info)
        {
            try
            {
                it->second.info.Update(update);
            }
            catch (...)
            {
            }
        }
        Apply(it->second, s);
    }

    void OnRemoved(Source source, uint32_t gen, const std::string& id)
    {
        if (!IsCurrent(source, gen))
            return;
        if (source == Source::Adapters)
            return AdapterInterfaceChanged();
        auto it = m_devs.find(id);
        if (it == m_devs.end())
            return;
        Entry& e = it->second;
        if (source == Source::Known)
        {
            e.known = false;
            e.dev.paired = e.dev.bonded = e.dev.trusted = false;   // unpaired somewhere else
        }
        else
        {
            e.nearby = false;
            e.dev.rssi = kNoRssi;
        }
        if (!e.known && !e.nearby && !Busy(id))
            m_devs.erase(it);
        m_dirty = m_urgent = true;
    }

    void OnEnumerated(Source source, uint32_t gen)
    {
        if (!IsCurrent(source, gen))
            return;
        if (source == Source::Adapters)
            m_adapterWatchReady = true;
        else if (source == Source::Known)
        {
            size_t n = 0;
            for (auto& kv : m_devs)
                n += kv.second.known ? 1 : 0;
            Log(LogLevel::Info, std::to_string(n) + " paired device(s)");
        }
    }

    void OnWatcherStopped(Source source, uint32_t gen, bool aborted)
    {
        if (!IsCurrent(source, gen))
            return;
        if (aborted)
            Log(LogLevel::Warn, source == Source::Nearby ? "Windows stopped the scan" : "Windows stopped a device watcher");
        if (source == Source::Nearby)
            StopNearby();
        else if (source == Source::Known)
        {
            StopWatcher(m_known);
            m_knownRetryAt = m_now + 5.0;
        }
        else
        {
            StopWatcher(m_adapterWatch);
            m_adapterWatchRetryAt = m_now + 5.0;
        }
    }

    // A Bluetooth radio interface came, went or changed (USB dongle, Device
    // Manager, driver restart): ask Windows for the default adapter again.
    void AdapterInterfaceChanged()
    {
        if (m_adapterWatchReady)
            ScheduleAdapterRefresh(0.5);
    }

    Entry& Touch(const std::string& id)
    {
        Entry& e = m_devs[id];
        if (e.dev.id.empty())
        {
            e.dev.id = id;
            e.dev.address = AddressFromId(id);
            e.dev.transport = IsLeId(id) ? Transport::LE : Transport::Classic;
            e.dev.firstSeen = m_now;
            e.dev.lastSeen = m_now;
            m_urgent = true;
        }
        return e;
    }

    void Apply(Entry& e, const Snapshot& s)
    {
        Device& d = e.dev;
        d.lastSeen = m_now;
        if (s.address && !s.address->empty())
            d.address = *s.address;
        if (s.name)
        {
            std::string name = CleanName(*s.name, d.address);
            if (name != d.name)
            {
                d.name = name;
                m_urgent = true;
            }
        }
        if (s.paired && d.paired != *s.paired)
        {
            d.paired = d.bonded = d.trusted = *s.paired;
            m_urgent = true;
        }
        if (s.connected && d.connected != *s.connected)
        {
            d.connected = *s.connected;
            m_urgent = true;
        }
        if (s.rssi)
            d.rssi = (*s.rssi < 0 && *s.rssi > -127) ? *s.rssi : kNoRssi;
        if (s.codMajor)
            d.cod = (d.cod & ~0x1F00u) | MajorBits(*s.codMajor);
        if (s.codMinor)
            d.cod = (d.cod & ~0x00FCu) | MinorBits(*s.codMinor);
        if (s.servicesMask)
            d.cod = (d.cod & ~s.servicesMask) | (s.services & s.servicesMask);
        if (s.appearance)
            d.appearance = (uint16_t)*s.appearance;
        if (s.addressType)
            d.addressType = *s.addressType == 0 ? "public" : "random";
        d.kind = Classify(d);
        m_dirty = true;
        CheckWaits();
    }

    void MarkPaired(const std::string& id, bool paired)
    {
        auto it = m_devs.find(id);
        if (it == m_devs.end())
            return;
        Device& d = it->second.dev;
        d.paired = d.bonded = d.trusted = paired;
        m_dirty = m_urgent = true;
    }

    void SetConnected(const std::string& id, bool connected)
    {
        auto it = m_devs.find(id);
        if (it == m_devs.end())
            return;
        if (it->second.dev.connected != connected)
        {
            it->second.dev.connected = connected;
            m_dirty = m_urgent = true;
        }
        CheckWaits();
    }

    // Forget devices from old scans that weren't seen for a while.
    void Prune(double maxAge)
    {
        for (auto it = m_devs.begin(); it != m_devs.end();)
        {
            const Entry& e = it->second;
            bool stale = !e.known && !e.dev.paired && !e.dev.connected && m_now - e.dev.lastSeen > maxAge && !Busy(it->first) &&
                         !(e.nearby && m_nearby.watcher);
            if (stale)
            {
                it = m_devs.erase(it);
                m_dirty = true;
            }
            else
                ++it;
        }
    }

    bool Busy(const std::string& id) const
    {
        if (m_pairing.count(id) || m_links.count(id) || m_holds.count(id))
            return true;
        for (const Wait& w : m_waits)
            if (w.id == id)
                return true;
        return false;
    }

    void RebuildView()
    {
        m_dirty = false;
        m_urgent = false;
        m_lastRebuild = m_now;
        // A paired device may also show up as a second, unpaired endpoint with
        // the same address (e.g. the LE side of a dual-mode keyboard): show it once.
        std::set<std::string> pairedAddresses;
        for (auto& kv : m_devs)
            if (kv.second.dev.paired && !kv.second.dev.address.empty())
                pairedAddresses.insert(kv.second.dev.address);
        m_view.clear();
        for (auto& kv : m_devs)
        {
            const Device& d = kv.second.dev;
            if (!d.paired && !d.address.empty() && pairedAddresses.count(d.address))
                continue;
            m_view.push_back(d);
        }
        if (!m_adapters.empty())
            m_adapters[0].discovering = static_cast<bool>(m_nearby.watcher);
        m_rev++;
    }

    std::string Label(const std::string& id) const
    {
        auto it = m_devs.find(id);
        if (it == m_devs.end())
            return id;
        const Device& d = it->second.dev;
        return IsNameless(d) ? d.address : DisplayName(d);
    }

    // ---- pairing ------------------------------------------------------------

    // Runs on a pool thread: answers what needs no human, posts the rest.
    static void OnPairingRequested(const std::shared_ptr<Inbox>& inbox, WinRTBackend* self, const std::string& id,
                                   wde::DevicePairingRequestedEventArgs const& args)
    {
        wf::Deferral deferral{ nullptr };
        try
        {
            Prompt p;
            p.deviceId = id;
            std::string pin = Narrow(args.Pin());
            switch (args.PairingKind())
            {
            case wde::DevicePairingKinds::ConfirmOnly:
                args.Accept();   // "just works": pressing Pair in BluePug was the confirmation
                return;
            case wde::DevicePairingKinds::DisplayPin:
                // The code is typed on the device; Windows waits for that, not for us.
                args.Accept();
                if (IsPasskey(pin))
                {
                    p.kind = PromptKind::DisplayPasskey;
                    p.passkey = (uint32_t)std::strtoul(pin.c_str(), nullptr, 10);
                }
                else
                {
                    p.kind = PromptKind::DisplayPin;
                    p.pin = pin;
                }
                p.needsAnswer = false;
                break;
            case wde::DevicePairingKinds::ConfirmPinMatch:
                deferral = args.GetDeferral();
                p.kind = PromptKind::ConfirmPasskey;
                p.passkey = (uint32_t)std::strtoul(pin.c_str(), nullptr, 10);
                p.pin = pin;
                break;
            case wde::DevicePairingKinds::ProvidePin:
                deferral = args.GetDeferral();
                p.kind = PromptKind::EnterPin;
                break;
            default:
                return;   // a kind BluePug didn't offer: Windows fails the pairing
            }
            inbox->Post([self, p, args, deferral]() { self->ShowPrompt(p, args, deferral); });
        }
        catch (...)
        {
            CompleteDeferral(deferral);
        }
    }

    void ShowPrompt(Prompt p, wde::DevicePairingRequestedEventArgs const& args, wf::Deferral const& deferral)
    {
        if (!m_pairing.count(p.deviceId))
        {
            CompleteDeferral(deferral);   // the pairing already ended: "no"
            return;
        }
        if (!p.needsAnswer)
        {
            // A new code for the same device (Windows retried): update the open dialog.
            for (PendingPrompt& open : m_prompts)
                if (!open.prompt.needsAnswer && open.prompt.deviceId == p.deviceId)
                {
                    open.prompt.kind = p.kind;
                    open.prompt.passkey = p.passkey;
                    open.prompt.pin = p.pin;
                    PromptEvent(Event::Type::PromptUpdate, open.prompt);
                    m_rev++;
                    return;
                }
        }
        p.token = ++m_promptSeq;
        PendingPrompt pending;
        pending.prompt = p;
        pending.args = args;
        pending.deferral = deferral;
        m_prompts.push_back(pending);
        Log(LogLevel::Info, "Pairing question from " + Label(p.deviceId));
        PromptEvent(Event::Type::PromptShow, p);
        m_rev++;
    }

    void ClosePromptsFor(const std::string& id)
    {
        bool any = false;
        for (auto it = m_prompts.begin(); it != m_prompts.end();)
        {
            if (it->prompt.deviceId != id)
            {
                ++it;
                continue;
            }
            PendingPrompt p = *it;
            it = m_prompts.erase(it);
            CompleteDeferral(p.deferral);
            PromptEvent(Event::Type::PromptClose, p.prompt);
            any = true;
        }
        if (any)
            m_rev++;
    }

    void FinishPairing(const std::string& id, std::optional<wde::DevicePairingResult> const& result, const Failure* f)
    {
        bool cancelled = false;
        auto it = m_pairing.find(id);
        if (it != m_pairing.end())
        {
            cancelled = it->second.userCancelled;
            try
            {
                it->second.custom.PairingRequested(it->second.token);
            }
            catch (...)
            {
            }
            m_pairing.erase(it);
        }
        ClosePromptsFor(id);
        if (cancelled)
            return OpDone(Op::Pair, id, false, "PairingCanceled", "Cancelled in BluePug");
        if (f)
            return OpDone(Op::Pair, id, false, f->name, f->message);
        wde::DevicePairingResultStatus st = result->Status();
        if (st == wde::DevicePairingResultStatus::Paired || st == wde::DevicePairingResultStatus::AlreadyPaired)
        {
            Log(LogLevel::Info, "Paired with " + Label(id));
            MarkPaired(id, true);
            return OpDone(Op::Pair, id, true);
        }
        std::string name = PairingStatusName(st);
        std::string message = "DevicePairingResultStatus." + name;
        if (st == wde::DevicePairingResultStatus::NotReadyToPair)
            message += " (is the device in pairing mode?)";
        OpDone(Op::Pair, id, false, name, message);
    }

    // ---- connect / disconnect -----------------------------------------------

    void AddWait(Op op, const std::string& id, bool wantConnected, double seconds, double kickAfter)
    {
        RemoveWait(op, id);
        Wait w;
        w.op = op;
        w.id = id;
        w.wantConnected = wantConnected;
        w.deadline = m_now + seconds;
        w.kickAt = kickAfter < 0.0 ? -1.0 : m_now + kickAfter;
        m_waits.push_back(w);
        CheckWaits();
    }

    bool HasWait(Op op, const std::string& id) const
    {
        for (const Wait& w : m_waits)
            if (w.op == op && w.id == id)
                return true;
        return false;
    }

    bool RemoveWait(Op op, const std::string& id)
    {
        for (auto it = m_waits.begin(); it != m_waits.end(); ++it)
            if (it->op == op && it->id == id)
            {
                m_waits.erase(it);
                if (op == Op::Connect)
                    ReleaseHold(id);
                return true;
            }
        return false;
    }

    void FailWait(Op op, const std::string& id, const Failure& f)
    {
        if (!RemoveWait(op, id))
            return;   // already finished
        if (op == Op::Connect)
            DropLink(id);
        OpDone(op, id, false, f.name, f.message);
    }

    void CheckWaits()
    {
        for (size_t i = 0; i < m_waits.size();)
        {
            Wait w = m_waits[i];
            auto d = m_devs.find(w.id);
            bool gone = d == m_devs.end();
            bool connected = !gone && d->second.dev.connected;
            if (!gone && connected == w.wantConnected)
            {
                RemoveWait(w.op, w.id);
                OpDone(w.op, w.id, true);
                continue;
            }
            if (gone || m_now > w.deadline)
            {
                Failure f;
                if (gone)
                    f = Failure{ "DoesNotExist", "The device went away" };
                else if (w.op == Op::Connect)
                    f = Failure{ "page-timeout", "No connection after 20 seconds" };
                else
                    f = Failure{ "NoReply", "Still connected after 10 seconds" };
                FailWait(w.op, w.id, f);
                continue;
            }
            if (w.kickAt >= 0.0 && m_now >= w.kickAt)
            {
                m_waits[i].kickAt = -1.0;
                if (IsLeId(w.id))
                    ConnectLe(w.id);
                else
                    PageClassic(w.id);
                if (i >= m_waits.size() || m_waits[i].id != w.id || m_waits[i].op != w.op)
                    continue;   // the kick finished (or failed) the wait right away
            }
            i++;
        }
    }

    bool DropLink(const std::string& id)
    {
        auto it = m_links.find(id);
        if (it == m_links.end())
            return false;
        CloseLink(it->second);
        m_links.erase(it);
        return true;
    }

    void ReleaseHold(const std::string& id)
    {
        auto it = m_holds.find(id);
        if (it == m_holds.end())
            return;
        CloseDevice(it->second);
        m_holds.erase(it);
    }

    void ConnectLe(const std::string& id)
    {
        Async([id] { return wdb::BluetoothLEDevice::FromIdAsync(winrt::to_hstring(id)); }, [this, id](auto const& result, const Failure* f) {
            if (!HasWait(Op::Connect, id))
                return;
            if (f)
                return FailWait(Op::Connect, id, *f);
            wdb::BluetoothLEDevice device = *result;
            if (!device)
                return FailWait(Op::Connect, id, Failure{ "DoesNotExist", "Windows doesn't know this device any more" });
            DropLink(id);
            LeLink& link = m_links[id];
            link.device = device;
            auto inbox = m_inbox;
            WinRTBackend* self = this;
            link.statusToken = device.ConnectionStatusChanged([inbox, self, id](wdb::BluetoothLEDevice const& d, wf::IInspectable const&) {
                bool connected = false;
                try
                {
                    connected = d.ConnectionStatus() == wdb::BluetoothConnectionStatus::Connected;
                }
                catch (...)
                {
                    return;
                }
                inbox->Post([self, id, connected]() { self->SetConnected(id, connected); });
            });
            if (device.ConnectionStatus() == wdb::BluetoothConnectionStatus::Connected)
                SetConnected(id, true);
            // A GATT session that maintains the connection keeps the link up
            // while BluePug runs (that's what "connected" means for most LE gadgets).
            Async([device] { return gatt::GattSession::FromDeviceIdAsync(device.BluetoothDeviceId()); },
                  [this, id](auto const& session, const Failure* f2) {
                      if (f2)
                          return Log(LogLevel::Warn, "GattSession: " + f2->message);
                      gatt::GattSession s = *session;
                      if (!s)
                          return;
                      auto l = m_links.find(id);
                      if (l == m_links.end())
                      {
                          try
                          {
                              s.Close();
                          }
                          catch (...)
                          {
                          }
                          return;
                      }
                      l->second.session = s;
                      try
                      {
                          if (s.CanMaintainConnection())
                              s.MaintainConnection(true);
                      }
                      catch (...)
                      {
                      }
                  });
            // Reading the services (not from the cache) makes Windows connect right away.
            Async([device] { return device.GetGattServicesAsync(wdb::BluetoothCacheMode::Uncached); },
                  [this, id](auto const& services, const Failure* f3) {
                      if (f3)
                          return FailWait(Op::Connect, id, *f3);
                      gatt::GattDeviceServicesResult r = *services;
                      switch (r.Status())
                      {
                      case gatt::GattCommunicationStatus::Success:
                          StoreServices(id, r);
                          SetConnected(id, true);
                          break;
                      case gatt::GattCommunicationStatus::Unreachable:
                          FailWait(Op::Connect, id, Failure{ "ConnectionAttemptFailed", "GATT: the device is unreachable" });
                          break;
                      case gatt::GattCommunicationStatus::AccessDenied:
                          FailWait(Op::Connect, id, Failure{ "AccessDenied", "GATT: access denied" });
                          break;
                      default:
                          FailWait(Op::Connect, id, Failure{ "Failed", "GATT: protocol error" });
                          break;
                      }
                  });
        });
    }

    void StoreServices(const std::string& id, gatt::GattDeviceServicesResult const& r)
    {
        std::vector<std::string> uuids;
        try
        {
            for (auto const& service : r.Services())
            {
                uuids.push_back(GuidString(service.Uuid()));
                try
                {
                    service.Close();
                }
                catch (...)
                {
                }
            }
        }
        catch (...)
        {
        }
        auto it = m_devs.find(id);
        if (it == m_devs.end() || uuids.empty())
            return;
        Device& d = it->second.dev;
        d.uuids = uuids;
        d.servicesResolved = true;
        d.kind = Classify(d);
        m_dirty = true;
    }

    // Classic: an uncached SDP query pages the device. A paired device that
    // answers gets its profiles (keyboard, audio...) connected by Windows.
    void PageClassic(const std::string& id)
    {
        Async([id] { return wdb::BluetoothDevice::FromIdAsync(winrt::to_hstring(id)); }, [this, id](auto const& result, const Failure* f) {
            if (!HasWait(Op::Connect, id))
                return;
            if (f)
                return FailWait(Op::Connect, id, *f);
            wdb::BluetoothDevice device = *result;
            if (!device)
                return FailWait(Op::Connect, id, Failure{ "DoesNotExist", "Windows doesn't know this device any more" });
            ReleaseHold(id);
            m_holds.insert_or_assign(id, device);   // keeps the link while Windows connects the profiles
            if (device.ConnectionStatus() == wdb::BluetoothConnectionStatus::Connected)
                return SetConnected(id, true);
            Async([device] { return device.GetRfcommServicesAsync(wdb::BluetoothCacheMode::Uncached); },
                  [this, id](auto const& services, const Failure* f2) {
                      if (f2)
                          return FailWait(Op::Connect, id, *f2);
                      rfc::RfcommDeviceServicesResult r = *services;
                      wdb::BluetoothError err = r.Error();
                      if (err == wdb::BluetoothError::ResourceInUse)
                          return;   // Windows is busy with it (probably connecting): keep waiting
                      if (err != wdb::BluetoothError::Success)
                          return FailWait(Op::Connect, id, FromBluetoothError(err));
                      try
                      {
                          for (auto const& service : r.Services())
                              service.Close();
                      }
                      catch (...)
                      {
                      }
                      Log(LogLevel::Info, Label(id) + " answered, waiting for Windows to connect it");
                  });
        });
    }

    // ---- fixes --------------------------------------------------------------

    void FixDone(const std::string& fixId, bool ok, const Failure& f)
    {
        if (ok)
            OpDone(Op::Fix, fixId, true);
        else
            OpDone(Op::Fix, fixId, false, f.name, f.message);
        if (fixId == "start_service" || fixId == "restart_service" || fixId == "restart_adapter")
            ScheduleAdapterRefresh(1.5);
    }

    // ShellExecuteEx on a helper thread: "runas" shows the UAC prompt, which
    // must not freeze the UI.
    void ShellRun(const std::string& fixId, const wchar_t* verb, const wchar_t* file, const wchar_t* params, bool wait)
    {
        auto inbox = m_inbox;
        WinRTBackend* self = this;
        std::wstring v = verb, f = file, p = params;
        std::thread([inbox, self, fixId, v, f, p, wait]() {
            HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
            SHELLEXECUTEINFOW sei = {};
            sei.cbSize = sizeof(sei);
            sei.fMask = SEE_MASK_NOASYNC | (wait ? SEE_MASK_NOCLOSEPROCESS : 0);
            sei.lpVerb = v.c_str();
            sei.lpFile = f.c_str();
            sei.lpParameters = p.empty() ? nullptr : p.c_str();
            sei.nShow = wait ? SW_HIDE : SW_SHOWNORMAL;
            bool ok = false;
            Failure failure;
            if (ShellExecuteExW(&sei))
            {
                ok = true;
                if (wait && sei.hProcess)
                {
                    DWORD code = 0;
                    if (WaitForSingleObject(sei.hProcess, 120000) != WAIT_OBJECT_0)
                    {
                        ok = false;
                        failure = Failure{ "NoReply", "The command didn't finish within 2 minutes" };
                    }
                    else if (GetExitCodeProcess(sei.hProcess, &code) && code != 0 && code != 1056 /* already running */)
                    {
                        ok = false;
                        failure = Failure{ code == 5 ? "AccessDenied" : "Failed", Narrow(f) + " exit code " + std::to_string(code) };
                    }
                    CloseHandle(sei.hProcess);
                }
            }
            else
            {
                DWORD e = GetLastError();
                failure = e == ERROR_CANCELLED ? Failure{ "NotAuthorized", "The administrator prompt was declined" }
                                               : FromHresult(HRESULT_FROM_WIN32(e), Win32Message(e));
            }
            if (SUCCEEDED(co))
                CoUninitialize();
            inbox->Post([self, fixId, ok, failure]() { self->FixDone(fixId, ok, failure); });
        }).detach();
    }

    // ---- state --------------------------------------------------------------

    std::shared_ptr<Inbox> m_inbox = std::make_shared<Inbox>();
    bool                   m_started = false;
    std::string            m_error;        // WinRT itself failed (shown by the UI)
    std::string            m_watchError;   // last DeviceWatcher failure
    double                 m_now = 0.0;
    uint64_t               m_rev = 1;
    bool                   m_dirty = false, m_urgent = false;
    double                 m_lastRebuild = -1.0, m_lastRadioCheck = 0.0, m_lastPrune = 0.0;
    double                 m_adapterRetryAt = 0.0, m_knownRetryAt = 0.0, m_adapterWatchRetryAt = 0.0;
    bool                   m_adapterQuery = false, m_adapterWatchReady = false, m_noAdapterLogged = false;
    uint32_t               m_watcherGen = 0;
    uint64_t               m_promptSeq = 0;

    wdb::BluetoothAdapter  m_adapter{ nullptr };
    wdr::Radio             m_radio{ nullptr };
    winrt::event_token     m_radioToken{};
    wdr::RadioState        m_radioState = wdr::RadioState::Unknown;
    wdr::RadioAccessStatus m_radioAccess = wdr::RadioAccessStatus::Unspecified;
    bool                   m_classicSupported = false, m_leSupported = false;

    WatcherSlot                                 m_known, m_nearby, m_adapterWatch;
    std::map<std::string, Entry>                m_devs;
    std::vector<Device>                         m_view;
    std::vector<Adapter>                        m_adapters;
    std::map<std::string, PairSession>          m_pairing;
    std::vector<PendingPrompt>                  m_prompts;
    std::map<std::string, LeLink>               m_links;
    std::map<std::string, wdb::BluetoothDevice> m_holds;
    std::vector<Wait>                           m_waits;
};

} // namespace

std::unique_ptr<Backend> CreateWinRTBackend()
{
    return std::make_unique<WinRTBackend>();
}

} // namespace bt
