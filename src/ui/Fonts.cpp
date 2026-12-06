#include "ui/Fonts.h"

#include "Embedded.h"
#include "ui/Icons.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

namespace ui::fonts {

ImFont* Regular = nullptr;
ImFont* Bold = nullptr;
ImFont* Black = nullptr;

namespace {

bool        s_cjkRequested = false;
bool        s_cjkTried = false;
bool        s_cjkLoaded = false;
std::string s_cjkPath;
std::vector<std::unique_ptr<std::vector<char>>> s_fontBlobs; // must outlive the atlas

ImFont* AddEmbedded(const char* path, float size, ImFont* mergeInto, const ImFontConfig* base = nullptr)
{
    const EmbeddedFile* f = FindEmbeddedFile(path);
    if (!f)
    {
        std::fprintf(stderr, "[BluePug] embedded font missing: %s\n", path);
        return nullptr;
    }
    ImFontConfig cfg = base ? *base : ImFontConfig();
    cfg.FontDataOwnedByAtlas = false;
    if (mergeInto)
    {
        cfg.MergeMode = true;
        cfg.DstFont = mergeInto;
    }
    std::snprintf(cfg.Name, sizeof(cfg.Name), "%s", path);
    return ImGui::GetIO().Fonts->AddFontFromMemoryTTF((void*)f->data, f->size, size, &cfg);
}

ImFont* AddFamily(const char* path)
{
    ImFont* font = AddEmbedded(path, kBody, nullptr);
    if (!font)
        return nullptr;
    ImFontConfig icons;
    icons.GlyphMinAdvanceX = kBody * 1.2f;
    icons.GlyphOffset = ImVec2(0.0f, 2.5f);
    AddEmbedded("fonts/lucide-subset.ttf", kBody, font, &icons);
    return font;
}

bool FileExists(const std::string& p)
{
    std::ifstream f(p, std::ios::binary);
    return f.good();
}

std::vector<std::string> CjkCandidates()
{
    std::vector<std::string> c;
#if defined(_WIN32)
    std::string windir = "C:\\Windows";
    if (const char* w = std::getenv("WINDIR"))
        windir = w;
    const char* names[] = { "msyh.ttc", "msyh.ttf", "YuGothM.ttc", "meiryo.ttc", "msgothic.ttc", "malgun.ttf", "simsun.ttc" };
    for (const char* n : names)
        c.push_back(windir + "\\Fonts\\" + n);
#elif defined(__APPLE__)
    c = {
        "/System/Library/Fonts/PingFang.ttc",
        "/System/Library/Fonts/Hiragino Sans GB.ttc",
        "/System/Library/Fonts/ヒラギノ角ゴシック W3.ttc",
        "/System/Library/Fonts/AppleSDGothicNeo.ttc",
        "/Library/Fonts/Arial Unicode.ttf",
        "/System/Library/Fonts/Supplemental/Arial Unicode.ttf",
    };
#else
    c = {
        "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/google-noto-cjk/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/opentype/noto/NotoSansCJKsc-Regular.otf",
        "/usr/share/fonts/noto-cjk/NotoSansCJKsc-Regular.otf",
        "/usr/share/fonts/google-noto-sans-cjk-fonts/NotoSansCJK-Regular.ttc",
        "/usr/share/fonts/truetype/wqy/wqy-microhei.ttc",
        "/usr/share/fonts/wenquanyi/wqy-microhei/wqy-microhei.ttc",
        "/usr/share/fonts/truetype/droid/DroidSansFallbackFull.ttf",
        "/usr/share/fonts/truetype/arphic/uming.ttc",
    };
#endif
    return c;
}

// stb_truetype reads CFF-based OpenType (.otf) only partially; prefer .ttc/.ttf.
bool LoadBlob(const std::string& path, std::vector<char>& out)
{
    std::ifstream f(path, std::ios::binary | std::ios::ate);
    if (!f)
        return false;
    std::streamsize n = f.tellg();
    if (n <= 0)
        return false;
    out.resize((size_t)n);
    f.seekg(0);
    return (bool)f.read(out.data(), n);
}

void MergeBlob(std::vector<char>& blob, const std::string& path)
{
    ImFont* targets[] = { Regular, Bold, Black };
    for (ImFont* t : targets)
    {
        if (!t)
            continue;
        ImFontConfig cfg;
        cfg.FontDataOwnedByAtlas = false;
        cfg.MergeMode = true;
        cfg.DstFont = t;
        std::snprintf(cfg.Name, sizeof(cfg.Name), "%s", path.c_str());
        ImGui::GetIO().Fonts->AddFontFromMemoryTTF(blob.data(), (int)blob.size(), kBody, &cfg);
    }
}

} // namespace

bool Load()
{
    ImGuiIO& io = ImGui::GetIO();
    Regular = AddFamily("fonts/Nunito-Regular.ttf");
    Bold = AddFamily("fonts/Nunito-Bold.ttf");
    Black = AddFamily("fonts/Nunito-Black.ttf");
    if (!Regular)
    {
        Regular = io.Fonts->AddFontDefault();
        Bold = Black = Regular;
        return false;
    }
    if (!Bold) Bold = Regular;
    if (!Black) Black = Bold;
    io.FontDefault = Regular;
    return true;
}

void RequestCjk() { s_cjkRequested = true; }

void ProcessRequests()
{
    if (!s_cjkRequested || s_cjkTried)
        return;
    s_cjkTried = true;
    // Merge the first usable font, plus a second one when the first one is
    // Chinese/Japanese only (Windows: Malgun Gothic covers Korean Hangul).
    int merged = 0;
    for (const std::string& path : CjkCandidates())
    {
        if (!FileExists(path))
            continue;
        auto blob = std::make_unique<std::vector<char>>();
        if (!LoadBlob(path, *blob))
            continue;
        MergeBlob(*blob, path);
        s_fontBlobs.push_back(std::move(blob));
        if (s_cjkPath.empty())
            s_cjkPath = path;
        s_cjkLoaded = true;
        merged++;
        bool coversAll = path.find("NotoSansCJK") != std::string::npos || path.find("Arial Unicode") != std::string::npos ||
                         path.find("wqy") != std::string::npos || path.find("Droid") != std::string::npos;
        if (coversAll || merged >= 2)
            break;
#if defined(_WIN32)
        // After a Chinese/Japanese font, jump straight to the Korean one.
        std::string korean = std::string(std::getenv("WINDIR") ? std::getenv("WINDIR") : "C:\\Windows") + "\\Fonts\\malgun.ttf";
        if (path != korean && FileExists(korean))
        {
            auto k = std::make_unique<std::vector<char>>();
            if (LoadBlob(korean, *k))
            {
                MergeBlob(*k, korean);
                s_fontBlobs.push_back(std::move(k));
            }
        }
        break;
#endif
    }
}

bool HasCjk() { return s_cjkLoaded; }
const char* CjkFontPath() { return s_cjkPath.c_str(); }

} // namespace ui::fonts
