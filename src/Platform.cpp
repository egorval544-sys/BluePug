#include "Platform.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <thread>

#if defined(_WIN32)
#include <windows.h>
#include <shellapi.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "user32.lib")
#else
#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
extern char** environ;
#endif

#if defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#include <mach-o/dyld.h>
#endif

namespace fs = std::filesystem;

namespace platform {

#if defined(_WIN32)
std::string Narrow(const wchar_t* w)
{
    if (!w || !*w)
        return std::string();
    int n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 0 ? n - 1 : 0), '\0');
    if (n > 1)
        WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}

std::wstring Widen(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
    std::wstring w((size_t)(n > 0 ? n - 1 : 0), L'\0');
    if (n > 1)
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
    return w;
}
#endif

static std::string EnsureDir(const fs::path& p)
{
    std::error_code ec;
    fs::create_directories(p, ec);
    return PathToUtf8(p);
}

std::string ConfigDir()
{
#if defined(_WIN32)
    const wchar_t* appdata = _wgetenv(L"APPDATA");
    fs::path base = appdata ? fs::path(appdata) : fs::current_path();
    return EnsureDir(base / L"BluePug");
#elif defined(__APPLE__)
    const char* home = std::getenv("HOME");
    fs::path base = home ? fs::path(home) / "Library" / "Application Support" : fs::current_path();
    return EnsureDir(base / "BluePug");
#else
    const char* xdg = std::getenv("XDG_CONFIG_HOME");
    const char* home = std::getenv("HOME");
    fs::path base = (xdg && *xdg) ? fs::path(xdg) : (home ? fs::path(home) / ".config" : fs::current_path());
    return EnsureDir(base / "bluepug");
#endif
}

std::string ExecutableDir()
{
#if defined(_WIN32)
    wchar_t buf[MAX_PATH * 2] = {};
    DWORD n = GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof(buf) / sizeof(buf[0])));
    if (n == 0)
        return std::string();
    return PathToUtf8(fs::path(buf).parent_path());
#elif defined(__APPLE__)
    char buf[4096];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) != 0)
        return std::string();
    std::error_code ec;
    fs::path p = fs::canonical(buf, ec);
    return PathToUtf8((ec ? fs::path(buf) : p).parent_path());
#else
    std::error_code ec;
    fs::path p = fs::read_symlink("/proc/self/exe", ec);
    return ec ? std::string() : PathToUtf8(p.parent_path());
#endif
}

static std::string Normalize(std::string s)
{
    // "ru_RU.UTF-8" / "ru-RU" / "zh-Hans" -> "ru", "zh"
    size_t cut = s.find_first_of("_-.@");
    if (cut != std::string::npos)
        s = s.substr(0, cut);
    for (char& c : s)
        c = (char)std::tolower((unsigned char)c);
    if (s == "c" || s == "posix")
        return std::string();
    return s;
}

std::string SystemLanguage()
{
#if defined(_WIN32)
    wchar_t name[LOCALE_NAME_MAX_LENGTH] = {};
    if (GetUserDefaultLocaleName(name, LOCALE_NAME_MAX_LENGTH) > 0)
        return Normalize(Narrow(name));
    return std::string();
#elif defined(__APPLE__)
    std::string result;
    CFArrayRef langs = CFLocaleCopyPreferredLanguages();
    if (langs)
    {
        if (CFArrayGetCount(langs) > 0)
        {
            CFStringRef first = (CFStringRef)CFArrayGetValueAtIndex(langs, 0);
            char buf[64] = {};
            if (CFStringGetCString(first, buf, sizeof(buf), kCFStringEncodingUTF8))
                result = Normalize(buf);
        }
        CFRelease(langs);
    }
    if (!result.empty())
        return result;
#endif
#if !defined(_WIN32)
    const char* vars[] = { "LC_ALL", "LC_MESSAGES", "LANGUAGE", "LANG" };
    for (const char* v : vars)
    {
        const char* val = std::getenv(v);
        if (val && *val)
        {
            std::string s = Normalize(val);
            if (!s.empty())
                return s;
        }
    }
    return std::string();
#endif
}

std::string OsName()
{
#if defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#else
    return "Linux";
#endif
}

bool CommandExists(const char* name)
{
#if defined(_WIN32)
    (void)name;
    return false;
#else
    const char* path = std::getenv("PATH");
    if (!path)
        return false;
    std::string p(path);
    size_t start = 0;
    while (start <= p.size())
    {
        size_t end = p.find(':', start);
        if (end == std::string::npos)
            end = p.size();
        std::string dir = p.substr(start, end - start);
        if (!dir.empty())
        {
            std::string full = dir + "/" + name;
            if (access(full.c_str(), X_OK) == 0)
                return true;
        }
        start = end + 1;
    }
    return false;
#endif
}

bool SpawnDetached(const std::vector<std::string>& args)
{
#if defined(_WIN32)
    (void)args;
    return false;
#else
    if (args.empty())
        return false;
    std::vector<char*> argv;
    for (const std::string& a : args)
        argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    pid_t pid = 0;
    posix_spawn_file_actions_t fa;
    posix_spawn_file_actions_init(&fa);
    posix_spawn_file_actions_addopen(&fa, 1, "/dev/null", O_WRONLY, 0);
    posix_spawn_file_actions_addopen(&fa, 2, "/dev/null", O_WRONLY, 0);
    int rc = posix_spawnp(&pid, argv[0], &fa, nullptr, argv.data(), environ);
    posix_spawn_file_actions_destroy(&fa);
    if (rc != 0)
        return false;
    // Reap the child in the background so it doesn't become a zombie.
    std::thread([pid]() {
        int status = 0;
        waitpid(pid, &status, 0);
    }).detach();
    return true;
#endif
}

bool OpenBluetoothSettings()
{
#if defined(_WIN32)
    HINSTANCE r = ShellExecuteW(nullptr, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL);
    return (INT_PTR)r > 32;
#elif defined(__APPLE__)
    if (SpawnDetached({ "open", "x-apple.systempreferences:com.apple.BluetoothSettings" }))
        return true;
    return SpawnDetached({ "open", "/System/Library/PreferencePanes/Bluetooth.prefPane" });
#else
    if (CommandExists("gnome-control-center"))
        return SpawnDetached({ "gnome-control-center", "bluetooth" });
    if (CommandExists("systemsettings"))
        return SpawnDetached({ "systemsettings", "kcm_bluetooth" });
    if (CommandExists("blueman-manager"))
        return SpawnDetached({ "blueman-manager" });
    if (CommandExists("blueberry"))
        return SpawnDetached({ "blueberry" });
    return false;
#endif
}

void ShowFatalError(const char* title, const char* message)
{
    std::fprintf(stderr, "[BluePug] %s: %s\n", title, message);
#if defined(_WIN32)
    MessageBoxW(nullptr, Widen(message).c_str(), Widen(title).c_str(), MB_OK | MB_ICONERROR);
#else
    if (CommandExists("zenity"))
        SpawnDetached({ "zenity", "--error", std::string("--title=") + title, std::string("--text=") + message });
#endif
}

} // namespace platform
