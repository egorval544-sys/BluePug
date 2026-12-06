#include "bt/DeviceInfo.h"

#include "ui/Icons.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace bt {

namespace {

std::string Lower(std::string s)
{
    for (char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

bool IsBaseUuid(const std::string& u)
{
    return u.size() == 36 && Lower(u.substr(8)) == "-0000-1000-8000-00805f9b34fb";
}

} // namespace

Kind KindFromIcon(const std::string& icon)
{
    if (icon == "input-keyboard") return Kind::Keyboard;
    if (icon == "input-mouse") return Kind::Mouse;
    if (icon == "input-gaming") return Kind::Gamepad;
    if (icon == "input-tablet") return Kind::Pen;
    if (icon == "audio-headphones") return Kind::Headphones;
    if (icon == "audio-headset") return Kind::Headset;
    if (icon == "audio-card" || icon == "audio-speakers") return Kind::Speaker;
    if (icon == "audio-input-microphone") return Kind::Microphone;
    if (icon == "multimedia-player") return Kind::Speaker;
    if (icon == "phone") return Kind::Phone;
    if (icon == "computer") return Kind::Computer;
    if (icon == "camera-photo" || icon == "camera-video" || icon == "camera-web") return Kind::Camera;
    if (icon == "printer" || icon == "scanner") return Kind::Printer;
    if (icon == "video-display") return Kind::Tv;
    if (icon == "network-wireless" || icon == "modem") return Kind::Network;
    return Kind::Unknown;
}

Kind KindFromClass(uint32_t cod)
{
    if (cod == 0)
        return Kind::Unknown;
    uint32_t major = (cod >> 8) & 0x1F;
    uint32_t minor = (cod >> 2) & 0x3F;
    switch (major)
    {
    case 0x01: // Computer
        if (minor == 0x06) return Kind::Watch;    // wearable computer
        if (minor == 0x07) return Kind::Tablet;
        return Kind::Computer;
    case 0x02: return Kind::Phone;
    case 0x03: return Kind::Network;
    case 0x04: // Audio / Video
        switch (minor)
        {
        case 0x01: case 0x02: return Kind::Headset;
        case 0x04: return Kind::Microphone;
        case 0x05: case 0x07: case 0x0A: return Kind::Speaker;
        case 0x06: return Kind::Headphones;
        case 0x08: return Kind::Car;
        case 0x0C: case 0x0D: return Kind::Camera;
        case 0x0E: case 0x0F: case 0x10: case 0x09: return Kind::Tv;
        case 0x12: return Kind::Gamepad;
        default: return Kind::Speaker;
        }
    case 0x05: // Peripheral
    {
        uint32_t kbdPtr = (minor >> 4) & 0x3;
        uint32_t type = minor & 0x0F;
        if (type == 0x01 || type == 0x02) return Kind::Gamepad;
        if (type == 0x03) return Kind::Remote;
        if (type == 0x05 || type == 0x07) return Kind::Pen;
        if (kbdPtr == 1) return Kind::Keyboard;
        if (kbdPtr == 2) return Kind::Mouse;
        if (kbdPtr == 3) return Kind::Combo;
        return Kind::Unknown;
    }
    case 0x06: return Kind::Printer;   // imaging (printer, scanner, camera, display)
    case 0x07: return Kind::Watch;     // wearable
    case 0x08: return Kind::Gamepad;   // toy
    case 0x09: return Kind::Health;
    default: return Kind::Unknown;
    }
}

Kind KindFromAppearance(uint16_t a)
{
    if (a == 0)
        return Kind::Unknown;
    uint16_t cat = a >> 6;
    switch (cat)
    {
    case 0x001: return Kind::Phone;
    case 0x002: return Kind::Computer;
    case 0x003: return Kind::Watch;
    case 0x005: return Kind::Tv;
    case 0x006: return Kind::Remote;
    case 0x00A: return Kind::Speaker;      // media player
    case 0x00C: case 0x00D: case 0x00E: case 0x010: case 0x011: case 0x012: return Kind::Health;
    case 0x00F: // HID
        switch (a & 0x3F)
        {
        case 0x01: return Kind::Keyboard;
        case 0x02: return Kind::Mouse;
        case 0x03: case 0x04: return Kind::Gamepad;
        case 0x05: case 0x07: return Kind::Pen;
        default: return Kind::Unknown;
        }
    case 0x021: return Kind::Speaker;      // audio sink
    case 0x022: return Kind::Microphone;   // audio source
    case 0x025:                            // wearable audio device
        switch (a & 0x3F)
        {
        case 0x02: return Kind::Headset;
        default: return Kind::Headphones;
        }
    case 0x029: return Kind::Headphones;   // hearing aid
    case 0x02A: return Kind::Gamepad;      // gaming
    default: return Kind::Unknown;
    }
}

Kind KindFromUuids(const std::vector<std::string>& uuids)
{
    bool hid = false, sink = false, headset = false;
    for (const std::string& u : uuids)
    {
        std::string s = ShortUuid(u);
        if (s == "1124" || s == "1812") hid = true;
        else if (s == "110B" || s == "110D") sink = true;
        else if (s == "1108" || s == "111E") headset = true;
    }
    if (headset) return Kind::Headset;
    if (sink) return Kind::Headphones;
    if (hid) return Kind::Keyboard;
    return Kind::Unknown;
}

Kind Classify(const Device& d)
{
    Kind k = KindFromIcon(d.icon);
    if (k == Kind::Unknown) k = KindFromAppearance(d.appearance);
    if (k == Kind::Unknown) k = KindFromClass(d.cod);
    if (k == Kind::Unknown) k = KindFromUuids(d.uuids);
    return k;
}

const char* KindKey(Kind k)
{
    switch (k)
    {
    case Kind::Keyboard: return "kind.keyboard";
    case Kind::Mouse: return "kind.mouse";
    case Kind::Combo: return "kind.combo";
    case Kind::Gamepad: return "kind.gamepad";
    case Kind::Headphones: return "kind.headphones";
    case Kind::Headset: return "kind.headset";
    case Kind::Speaker: return "kind.speaker";
    case Kind::Microphone: return "kind.microphone";
    case Kind::Phone: return "kind.phone";
    case Kind::Computer: return "kind.computer";
    case Kind::Tablet: return "kind.tablet";
    case Kind::Watch: return "kind.watch";
    case Kind::Tv: return "kind.tv";
    case Kind::Printer: return "kind.printer";
    case Kind::Camera: return "kind.camera";
    case Kind::Car: return "kind.car";
    case Kind::Pen: return "kind.pen";
    case Kind::Remote: return "kind.remote";
    case Kind::Health: return "kind.health";
    case Kind::Network: return "kind.network";
    default: return "kind.unknown";
    }
}

const char* KindIcon(Kind k)
{
    switch (k)
    {
    case Kind::Keyboard: case Kind::Combo: return ICON_KEYBOARD;
    case Kind::Mouse: return ICON_MOUSE;
    case Kind::Gamepad: return ICON_GAMEPAD_2;
    case Kind::Headphones: return ICON_HEADPHONES;
    case Kind::Headset: return ICON_HEADSET;
    case Kind::Speaker: return ICON_SPEAKER;
    case Kind::Microphone: return ICON_MIC;
    case Kind::Phone: return ICON_SMARTPHONE;
    case Kind::Computer: return ICON_LAPTOP;
    case Kind::Tablet: return ICON_TABLET;
    case Kind::Watch: return ICON_WATCH;
    case Kind::Tv: return ICON_TV;
    case Kind::Printer: return ICON_PRINTER;
    case Kind::Camera: return ICON_CAMERA;
    case Kind::Car: return ICON_CAR;
    case Kind::Pen: return ICON_PEN_TOOL;
    case Kind::Remote: return ICON_RADIO;
    case Kind::Health: return ICON_ACTIVITY;
    case Kind::Network: return ICON_ROUTER;
    default: return ICON_BLUETOOTH;
    }
}

bool IsInput(Kind k) { return k == Kind::Keyboard || k == Kind::Mouse || k == Kind::Combo || k == Kind::Gamepad || k == Kind::Pen || k == Kind::Remote; }
bool IsAudio(Kind k) { return k == Kind::Headphones || k == Kind::Headset || k == Kind::Speaker || k == Kind::Microphone || k == Kind::Car; }

std::string ShortUuid(const std::string& uuid)
{
    if (IsBaseUuid(uuid))
    {
        std::string s = uuid.substr(0, 8);
        size_t nz = s.find_first_not_of('0');
        s = (nz == std::string::npos) ? "0" : s.substr(nz);
        while (s.size() < 4)
            s = "0" + s;
        for (char& c : s)
            c = (char)std::toupper((unsigned char)c);
        return s;
    }
    return uuid;
}

std::string ServiceName(const std::string& uuid)
{
    struct Entry { const char* id; const char* name; };
    static const Entry kServices[] = {
        { "1101", "Serial Port" }, { "1103", "Dial-up Networking" }, { "1105", "OBEX Object Push" },
        { "1106", "OBEX File Transfer" }, { "1108", "Headset" }, { "110A", "Audio Source" },
        { "110B", "Audio Sink" }, { "110C", "A/V Remote Control Target" }, { "110D", "Advanced Audio" },
        { "110E", "A/V Remote Control" }, { "110F", "A/V Remote Control Controller" }, { "1112", "Headset Audio Gateway" },
        { "1115", "PAN User" }, { "1116", "Network Access Point" }, { "1117", "Group Network" },
        { "111E", "Hands-Free" }, { "111F", "Hands-Free Audio Gateway" }, { "1124", "Human Interface Device" },
        { "112D", "SIM Access" }, { "112F", "Phonebook Access" }, { "1132", "Message Access" },
        { "1133", "Message Notification" }, { "1200", "PnP Information" }, { "1203", "Generic Audio" },
        { "1800", "Generic Access" }, { "1801", "Generic Attribute" }, { "180A", "Device Information" },
        { "180D", "Heart Rate" }, { "180F", "Battery" }, { "1812", "HID over GATT" },
        { "1813", "Scan Parameters" }, { "1802", "Immediate Alert" }, { "1803", "Link Loss" },
        { "1804", "Tx Power" }, { "1805", "Current Time" }, { "1810", "Blood Pressure" },
        { "1816", "Cycling Speed and Cadence" }, { "181C", "User Data" }, { "1844", "Volume Control" },
        { "184E", "Audio Stream Control" }, { "1850", "Published Audio Capabilities" }, { "FE59", "Nordic DFU" },
        { "FD6F", "Exposure Notification" }, { "FE2C", "Google Fast Pair" },
    };
    std::string s = ShortUuid(uuid);
    for (const Entry& e : kServices)
        if (s == e.id)
            return std::string(e.name) + " (" + s + ")";
    return s;
}

std::string ClassDescription(uint32_t cod)
{
    if (cod == 0)
        return std::string();
    static const char* kMajor[] = { "Misc", "Computer", "Phone", "Network", "Audio/Video", "Peripheral", "Imaging", "Wearable", "Toy", "Health" };
    uint32_t major = (cod >> 8) & 0x1F;
    std::string out = major < 10 ? kMajor[major] : "Uncategorized";
    Kind k = KindFromClass(cod);
    if (k != Kind::Unknown)
    {
        static const char* kNames[] = { "", "Keyboard", "Mouse", "Keyboard + mouse", "Gamepad", "Headphones", "Headset", "Speaker",
                                        "Microphone", "Phone", "Computer", "Tablet", "Watch", "Display", "Printer", "Camera", "Car audio",
                                        "Pen / tablet", "Remote", "Health", "Network" };
        const char* n = kNames[(int)k];
        if (std::strcmp(n, out.c_str()) != 0)
            out += std::string(" · ") + n;
    }
    char hex[16];
    std::snprintf(hex, sizeof(hex), " (0x%06X)", cod & 0xFFFFFF);
    return out + hex;
}

std::string AppearanceDescription(uint16_t a)
{
    if (a == 0)
        return std::string();
    char buf[48];
    std::snprintf(buf, sizeof(buf), "0x%04X", a);
    return buf;
}

std::string ModaliasDescription(const std::string& m)
{
    // "usb:v046DpB33Dd0010" or "bluetooth:v004Cp0267d0123"
    if (m.empty())
        return std::string();
    size_t colon = m.find(':');
    size_t v = m.find('v', colon == std::string::npos ? 0 : colon);
    size_t p = m.find('p', v == std::string::npos ? 0 : v);
    if (colon == std::string::npos || v == std::string::npos || p == std::string::npos || p - v < 5)
        return m;
    std::string source = m.substr(0, colon);
    unsigned vendor = (unsigned)std::strtoul(m.substr(v + 1, 4).c_str(), nullptr, 16);
    std::string product = m.substr(p + 1, 4);
    struct Vendor { unsigned id; const char* name; };
    static const Vendor kUsb[] = {
        { 0x046D, "Logitech" }, { 0x05AC, "Apple" }, { 0x045E, "Microsoft" }, { 0x054C, "Sony" }, { 0x057E, "Nintendo" },
        { 0x04E8, "Samsung" }, { 0x1532, "Razer" }, { 0x0B05, "ASUS" }, { 0x17EF, "Lenovo" }, { 0x413C, "Dell" },
        { 0x03F0, "HP" }, { 0x2717, "Xiaomi" }, { 0x12D1, "Huawei" }, { 0x0A5C, "Broadcom" }, { 0x1915, "Nordic" },
        { 0x258A, "SINO WEALTH" }, { 0x04CA, "Lite-On" }, { 0x1EA7, "SHARKOON" }, { 0x3434, "Keychron" },
    };
    static const Vendor kBt[] = {
        { 0x004C, "Apple" }, { 0x0006, "Microsoft" }, { 0x000F, "Broadcom" }, { 0x0046, "MediaTek" }, { 0x0075, "Samsung" },
        { 0x00E0, "Google" }, { 0x0087, "Garmin" }, { 0x01DA, "Logitech" }, { 0x0059, "Nordic" }, { 0x012D, "Sony" },
        { 0x009E, "Bose" }, { 0x0057, "Harman" }, { 0x038F, "Xiaomi" }, { 0x027D, "Huawei" }, { 0x0002, "Intel" },
        { 0x000A, "Qualcomm" }, { 0x001D, "Qualcomm" }, { 0x0131, "Cypress" }, { 0x0310, "SG Wireless" },
    };
    const char* name = nullptr;
    const Vendor* table = (source == "usb") ? kUsb : kBt;
    size_t count = (source == "usb") ? sizeof(kUsb) / sizeof(kUsb[0]) : sizeof(kBt) / sizeof(kBt[0]);
    for (size_t i = 0; i < count; i++)
        if (table[i].id == vendor)
            name = table[i].name;
    char buf[160];
    if (name)
        std::snprintf(buf, sizeof(buf), "%s (%04X) · %s", name, vendor, product.c_str());
    else
        std::snprintf(buf, sizeof(buf), "%s %04X · %s", source.c_str(), vendor, product.c_str());
    return buf;
}

ErrorInfo ExplainError(const std::string& name, const std::string& message)
{
    struct Rule
    {
        const char* needles; // '|' separated, matched case-insensitively
        const char* title;
        const char* hint;
        bool forget, closer, cancelled;
    };
    // Most specific first: "page-timeout" must win over the generic "timeout".
    static const Rule kRules[] = {
        { "canceled|cancelled|pairingcanceled", "err.cancelled", "hint.cancelled", false, false, true },
        { "remotedevicehasassociation", "err.has_association", "hint.has_association", false, false, false },
        { "page-timeout|page timeout|host is down|connectionattemptfailed|abort-by-local|no route to host|connection timed out|le-connection-abort|notreadytopair",
          "err.unreachable", "hint.unreachable", false, true, false },
        { "rejected|rejectedbyhandler", "err.rejected", "hint.rejected", false, false, false },
        { "authenticationtimeout|authentication timeout", "err.auth_timeout", "hint.auth_timeout", false, false, false },
        { "authenticationfailed|authenticationfailure|authentication failed|key missing|invalidceremonydata|protectionlevelcouldnotbemet",
          "err.auth_failed", "hint.auth_failed", true, false, false },
        { "profile-unavailable|protocol not available|nosupportedprofile|notavailable|profile unavailable",
          "err.no_profile", "hint.no_profile", false, false, false },
        { "inprogress|in progress|busy", "err.busy", "hint.busy", false, false, false },
        { "alreadyexists|alreadypaired|already exists", "err.already_paired", "hint.already_paired", true, false, false },
        { "alreadyconnected|already connected", "err.already_connected", "hint.already_connected", false, false, false },
        { "notready|not ready|resource not ready", "err.not_ready", "hint.not_ready", false, false, false },
        { "doesnotexist|does not exist|unknownobject|not found", "err.gone", "hint.gone", false, true, false },
        { "accessdenied|notauthorized|permission denied|authenticationnotallowed|interactiveauthorization",
          "err.denied", "hint.denied", false, false, false },
        { "notsupported|not supported|notimplemented", "err.unsupported", "hint.unsupported", false, false, false },
        { "toomanyconnections", "err.too_many", "hint.too_many", false, false, false },
        { "hardwarefailure|input/output error", "err.hardware", "hint.hardware", false, false, false },
        { "requiredhandlernotregistered|noagent|no agent", "err.no_agent", "hint.no_agent", false, false, false },
        { "connection abort|connection reset|connection refused|software caused", "err.aborted", "hint.aborted", true, false, false },
        { "noreply|no reply|timeout was reached|timed out", "err.no_reply", "hint.no_reply", false, true, false },
    };
    std::string hay = Lower(name + " " + message);
    for (const Rule& r : kRules)
    {
        const char* p = r.needles;
        while (*p)
        {
            const char* e = std::strchr(p, '|');
            std::string needle = e ? std::string(p, (size_t)(e - p)) : std::string(p);
            if (!needle.empty() && hay.find(needle) != std::string::npos)
            {
                ErrorInfo info;
                info.titleKey = r.title;
                info.hintKey = r.hint;
                info.suggestForget = r.forget;
                info.suggestCloser = r.closer;
                info.cancelled = r.cancelled;
                return info;
            }
            if (!e)
                break;
            p = e + 1;
        }
    }
    return ErrorInfo();
}

int SignalLevel(int rssi)
{
    if (rssi == kNoRssi)
        return 0;
    if (rssi >= -55) return 4;
    if (rssi >= -67) return 3;
    if (rssi >= -78) return 2;
    if (rssi >= -90) return 1;
    return 1;
}

bool IsNameless(const Device& d)
{
    const std::string& n = !d.alias.empty() ? d.alias : d.name;
    if (n.empty())
        return true;
    // BlueZ uses the address (with dashes) as alias when there is no name.
    std::string dashed = d.address;
    std::replace(dashed.begin(), dashed.end(), ':', '-');
    return n == d.address || n == dashed;
}

std::string DisplayName(const Device& d)
{
    if (IsNameless(d))
        return std::string();
    return !d.alias.empty() ? d.alias : d.name;
}

} // namespace bt
