#include "Speech.h"

#include "Platform.h"

#include <string>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace speech {

#if defined(_WIN32)
namespace {

std::string Base64(const unsigned char* data, size_t n)
{
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < n; i += 3)
    {
        unsigned v = (unsigned)data[i] << 16;
        if (i + 1 < n) v |= (unsigned)data[i + 1] << 8;
        if (i + 2 < n) v |= data[i + 2];
        out += t[(v >> 18) & 63];
        out += t[(v >> 12) & 63];
        out += (i + 1 < n) ? t[(v >> 6) & 63] : '=';
        out += (i + 2 < n) ? t[v & 63] : '=';
    }
    return out;
}

} // namespace
#endif

bool Available()
{
#if defined(_WIN32) || defined(__APPLE__)
    return true;
#else
    return platform::CommandExists("spd-say") || platform::CommandExists("espeak-ng") || platform::CommandExists("espeak");
#endif
}

void Say(const std::string& text, const std::string& lang, const std::string& fallback)
{
#if defined(_WIN32)
    // PowerShell + System.Speech with a voice for the requested language; an
    // English voice reading Cyrillic sounds like a sneezing pug, so without one
    // the default voice says the transliterated fallback instead.
    auto quote = [](const std::string& in) {
        std::string out;
        for (char c : in)
        {
            if (c == '\'') out += "''";
            else out += c;
        }
        return out;
    };
    std::string script =
        "Add-Type -AssemblyName System.Speech;"
        "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer;"
        "$s.Rate = 1;"
        "$v = $s.GetInstalledVoices() | Where-Object { $_.Enabled -and $_.VoiceInfo.Culture.TwoLetterISOLanguageName -eq '" + quote(lang) + "' } | Select-Object -First 1;"
        "if ($v) { $s.SelectVoice($v.VoiceInfo.Name); $s.Speak('" + quote(text) + "') }"
        "elseif ('" + quote(fallback) + "' -ne '') { $s.Speak('" + quote(fallback) + "') }";
    std::wstring wscript = platform::Widen(script);
    std::string encoded = Base64((const unsigned char*)wscript.data(), wscript.size() * sizeof(wchar_t));
    std::wstring cmd = L"powershell.exe -NoProfile -NonInteractive -WindowStyle Hidden -EncodedCommand " + platform::Widen(encoded);
    STARTUPINFOW si = {};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi = {};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    if (CreateProcessW(nullptr, buf.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
    {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
#elif defined(__APPLE__)
    if (lang == "ru")
    {
        // Milena is the Russian voice; without it, say the fallback instead.
        std::string alt = fallback.empty() ? std::string("true") : std::string("say \"$2\"");
        platform::SpawnDetached({ "/bin/sh", "-c", "say -v Milena \"$1\" 2>/dev/null || " + alt, "bluepug", text, fallback });
    }
    else
        platform::SpawnDetached({ "say", text });
#else
    (void)fallback;   // espeak-ng and speech-dispatcher ship Russian voices
    if (platform::CommandExists("spd-say"))
        platform::SpawnDetached({ "spd-say", "-l", lang, "--", text });
    else if (platform::CommandExists("espeak-ng"))
        platform::SpawnDetached({ "espeak-ng", "-v", lang, text });
    else if (platform::CommandExists("espeak"))
        platform::SpawnDetached({ "espeak", "-v", lang, text });
#endif
}

} // namespace speech
