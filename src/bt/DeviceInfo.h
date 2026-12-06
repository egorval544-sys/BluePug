#pragma once
// Decoding helpers: what kind of device is this, what services does it offer.

#include "bt/Bluetooth.h"

#include <string>

namespace bt {

Kind        KindFromIcon(const std::string& icon);
Kind        KindFromClass(uint32_t cod);
Kind        KindFromAppearance(uint16_t appearance);
Kind        KindFromUuids(const std::vector<std::string>& uuids);
Kind        Classify(const Device& d);          // combines all hints

const char* KindKey(Kind k);                    // i18n key, e.g. "kind.keyboard"
const char* KindIcon(Kind k);                   // Lucide icon (UTF-8)
bool        IsInput(Kind k);
bool        IsAudio(Kind k);

std::string ShortUuid(const std::string& uuid); // "0000110b-0000-1000-8000-00805f9b34fb" -> "110B"
std::string ServiceName(const std::string& uuid);
std::string ClassDescription(uint32_t cod);     // "Peripheral · Keyboard"
std::string AppearanceDescription(uint16_t appearance);
std::string ModaliasDescription(const std::string& modalias);   // "Logitech (046D) · product B33D"

// Friendly explanation of a backend error (BlueZ D-Bus error names and
// messages, WinRT pairing statuses). Keys point into the language files.
struct ErrorInfo
{
    const char* titleKey = "err.generic";
    const char* hintKey  = "hint.generic";
    bool        suggestForget = false;   // removing + re-pairing usually helps
    bool        suggestCloser = false;   // range / pairing mode problem
    bool        cancelled     = false;   // the user cancelled: no scary message
};
ErrorInfo   ExplainError(const std::string& name, const std::string& message);

int         SignalLevel(int rssi);              // 0..4 paws
std::string DisplayName(const Device& d);       // alias, name or "" when nameless
bool        IsNameless(const Device& d);

} // namespace bt
