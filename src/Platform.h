#pragma once
// Small OS helpers.

#include <string>
#include <vector>

namespace platform {

std::string ConfigDir();                       // e.g. %APPDATA%\BluePug, ~/.config/bluepug
std::string ExecutableDir();
std::string SystemLanguage();                  // two-letter code, e.g. "ru" (lowercase), "" if unknown
std::string OsName();                          // "Windows", "Linux", "macOS"
bool        OpenBluetoothSettings();           // the OS's own Bluetooth settings
bool        CommandExists(const char* name);   // is an executable in PATH (POSIX)
bool        SpawnDetached(const std::vector<std::string>& argv);  // POSIX: run without waiting
void        ShowFatalError(const char* title, const char* message);

#if defined(_WIN32)
std::string  Narrow(const wchar_t* w);
std::wstring Widen(const std::string& s);
#endif

} // namespace platform
