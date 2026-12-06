#pragma once
// Small OS helpers.

#include <filesystem>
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

// UTF-8 text <-> file system path. The same in C++17 and C++20, where
// path::u8string() returns std::u8string instead of std::string.
inline std::filesystem::path PathFromUtf8(const std::string& s)
{
#if defined(__cpp_lib_char8_t)
    return std::filesystem::path(std::u8string(s.begin(), s.end()));
#else
    return std::filesystem::u8path(s);
#endif
}

inline std::string PathToUtf8(const std::filesystem::path& p)
{
#if defined(__cpp_lib_char8_t)
    const std::u8string s = p.u8string();
    return std::string(s.begin(), s.end());
#else
    return p.u8string();
#endif
}

#if defined(_WIN32)
std::string  Narrow(const wchar_t* w);
std::wstring Widen(const std::string& s);
#endif

} // namespace platform
