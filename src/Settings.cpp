#include "Settings.h"

#include "Platform.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace {

std::string Trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}

bool ToBool(const std::string& v) { return v == "1" || v == "true" || v == "yes" || v == "on"; }

} // namespace

bool Settings::Load(const std::string& file)
{
    path = file;
    std::ifstream in(platform::PathFromUtf8(file), std::ios::binary);
    if (!in)
        return false;
    std::string line;
    while (std::getline(in, line))
    {
        line = Trim(line);
        if (line.empty() || line[0] == '#' || line[0] == ';' || line[0] == '[')
            continue;
        size_t eq = line.find('=');
        if (eq == std::string::npos)
            continue;
        std::string k = Trim(line.substr(0, eq));
        std::string v = Trim(line.substr(eq + 1));
        if (k == "first_run_done") firstRunDone = ToBool(v);
        else if (k == "language") language = v;
        else if (k == "theme") theme = std::atoi(v.c_str());
        else if (k == "reduce_motion") reduceMotion = ToBool(v);
        else if (k == "show_nameless") showNameless = ToBool(v);
        else if (k == "auto_trust") autoTrust = ToBool(v);
        else if (k == "demo_mode") demoMode = ToBool(v);
        else if (k == "voice_greeting") voiceGreeting = ToBool(v);
        else if (k == "sounds") sounds = ToBool(v);
        else if (k == "sound_volume")
        {
            float f = (float)std::atof(v.c_str());
            soundVolume = f < 0.0f ? 0.0f : (f > 1.0f ? 1.0f : f);
        }
    }
    // A language is required: without it the first-run flow must run again.
    if (language.empty())
        firstRunDone = false;
    return true;
}

bool Settings::Save() const
{
    if (path.empty())
        return false;
    std::error_code ec;
    fs::path p = platform::PathFromUtf8(path);
    fs::create_directories(p.parent_path(), ec);
    std::ostringstream out;
    out << "# BluePug settings\n";
    out << "[bluepug]\n";
    out << "first_run_done = " << (firstRunDone ? 1 : 0) << "\n";
    out << "language = " << language << "\n";
    out << "theme = " << theme << "\n";
    out << "reduce_motion = " << (reduceMotion ? 1 : 0) << "\n";
    out << "show_nameless = " << (showNameless ? 1 : 0) << "\n";
    out << "auto_trust = " << (autoTrust ? 1 : 0) << "\n";
    out << "demo_mode = " << (demoMode ? 1 : 0) << "\n";
    out << "voice_greeting = " << (voiceGreeting ? 1 : 0) << "\n";
    out << "sounds = " << (sounds ? 1 : 0) << "\n";
    {
        char vol[32];
        std::snprintf(vol, sizeof(vol), "%.2f", soundVolume);   // C locale: always a dot
        out << "sound_volume = " << vol << "\n";
    }
    // Write to a temp file first so a crash never leaves a half-written file.
    fs::path tmp = p;
    tmp += ".tmp";
    {
        std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
        if (!f)
            return false;
        f << out.str();
    }
    fs::rename(tmp, p, ec);
    if (ec)
    {
        fs::remove(p, ec);
        fs::rename(tmp, p, ec);
    }
    return !ec;
}
