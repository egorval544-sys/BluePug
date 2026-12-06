#include "I18n.h"

#include "Embedded.h"
#include "Platform.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace {

std::string Trim(const std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\r' || s[a] == '\n'))
        a++;
    while (b > a && (s[b - 1] == ' ' || s[b - 1] == '\t' || s[b - 1] == '\r' || s[b - 1] == '\n'))
        b--;
    return s.substr(a, b - a);
}

std::string Unescape(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); i++)
    {
        if (s[i] == '\\' && i + 1 < s.size())
        {
            char n = s[i + 1];
            if (n == 'n') { out += '\n'; i++; continue; }
            if (n == 't') { out += '\t'; i++; continue; }
            if (n == '\\') { out += '\\'; i++; continue; }
        }
        out += s[i];
    }
    return out;
}

// UTF-8 decode / encode.
unsigned DecodeUtf8(const std::string& s, size_t& i)
{
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) { i += 1; return c; }
    if ((c >> 5) == 0x6 && i + 1 < s.size()) { unsigned cp = ((c & 0x1F) << 6) | (s[i + 1] & 0x3F); i += 2; return cp; }
    if ((c >> 4) == 0xE && i + 2 < s.size()) { unsigned cp = ((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) | (s[i + 2] & 0x3F); i += 3; return cp; }
    if ((c >> 3) == 0x1E && i + 3 < s.size()) { unsigned cp = ((c & 0x07) << 18) | ((s[i + 1] & 0x3F) << 12) | ((s[i + 2] & 0x3F) << 6) | (s[i + 3] & 0x3F); i += 4; return cp; }
    i += 1;
    return 0xFFFD;
}

void EncodeUtf8(unsigned cp, std::string& out)
{
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
    else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
    else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
}

// Base letters for U+00C0..U+00FF and U+0100..U+017F ('\0' = keep as is).
const char* kLatin1 = "aaaaaaeceeeeiiiidnooooo*ouuuuyts" "aaaaaaeceeeeiiiidnooooo/ouuuuyty";
const char* kLatinExtA =
    "aaaaaaccccccccddddeeeeeeeeeegggggggghhhhiiiiiiiiiiiijjkkkllllllllllnnnnnnnnnoooooooorrrrrrssssssssttttttuuuuuuuuuuuuwwyyyzzzzzzs";

void AppendFolded(unsigned cp, std::string& out)
{
    if (cp >= 'A' && cp <= 'Z') { out += (char)(cp + 32); return; }
    if (cp < 0x80) { out += (char)cp; return; }
    if (cp >= 0xC0 && cp <= 0xFF)
    {
        if (cp == 0xDF) { out += "ss"; return; }
        if (cp == 0xC6 || cp == 0xE6) { out += "ae"; return; }
        if (cp == 0xD7 || cp == 0xF7) { EncodeUtf8(cp, out); return; }
        out += kLatin1[cp - 0xC0];
        return;
    }
    if (cp >= 0x100 && cp <= 0x17F)
    {
        if (cp == 0x132 || cp == 0x133) { out += "ij"; return; }
        if (cp == 0x152 || cp == 0x153) { out += "oe"; return; }
        size_t idx = cp - 0x100;
        if (idx < std::strlen(kLatinExtA)) { out += kLatinExtA[idx]; return; }
    }
    if (cp == 0x218 || cp == 0x219) { out += 's'; return; }   // Romanian Ș ș
    if (cp == 0x21A || cp == 0x21B) { out += 't'; return; }   // Romanian Ț ț
    if (cp == 0x1A0 || cp == 0x1A1) { out += 'o'; return; }   // Vietnamese Ơ ơ
    if (cp == 0x1AF || cp == 0x1B0) { out += 'u'; return; }   // Vietnamese Ư ư
    if (cp == 0x2BB || cp == 0x2BC || cp == 0x2019 || cp == 0x60) { return; } // Uzbek oʻ/gʻ apostrophes
    if (cp >= 0x1EA0 && cp <= 0x1EF9)
    {
        if (cp <= 0x1EB7) out += 'a';
        else if (cp <= 0x1EC7) out += 'e';
        else if (cp <= 0x1ECB) out += 'i';
        else if (cp <= 0x1EE3) out += 'o';
        else if (cp <= 0x1EF1) out += 'u';
        else out += 'y';
        return;
    }
    // Cyrillic
    if (cp >= 0x410 && cp <= 0x42F) cp += 0x20;
    else if (cp >= 0x400 && cp <= 0x40F) cp += 0x50;
    else if ((cp >= 0x460 && cp <= 0x481) || (cp >= 0x48A && cp <= 0x4BF) || (cp >= 0x4D0 && cp <= 0x52F)) cp |= 1;
    else if (cp >= 0x4C1 && cp <= 0x4CE && (cp & 1)) cp += 1;
    else if (cp == 0x4C0) cp = 0x4CF;
    if (cp == 0x451) cp = 0x435; // ё -> е
    // Greek capitals
    if (cp >= 0x391 && cp <= 0x3A9) cp += 0x20;
    EncodeUtf8(cp, out);
}

std::vector<std::string> SplitWords(const std::string& s)
{
    std::vector<std::string> out;
    std::string cur;
    for (char c : s)
    {
        if (c == ' ' || c == ',' || c == '(' || c == ')' || c == '-' || c == '/' || c == '\t')
        {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        }
        else
        {
            cur += c;
        }
    }
    if (!cur.empty()) out.push_back(cur);
    return out;
}

bool StartsWith(const std::string& s, const std::string& p) { return s.size() >= p.size() && s.compare(0, p.size(), p) == 0; }

int MatchField(const std::string& field, const std::string& token, int prefixScore, int wordScore, int subScore)
{
    if (field.empty()) return 0;
    if (StartsWith(field, token)) return prefixScore;
    for (const std::string& w : SplitWords(field))
        if (StartsWith(w, token)) return wordScore;
    if (field.find(token) != std::string::npos) return subScore;
    return 0;
}

} // namespace

std::string I18n::Fold(const std::string& s)
{
    std::string out;
    out.reserve(s.size());
    size_t i = 0;
    while (i < s.size())
        AppendFolded(DecodeUtf8(s, i), out);
    return out;
}

I18n& I18n::Get()
{
    static I18n inst;
    return inst;
}

void I18n::Parse(const char* text, size_t size, const std::string& origin)
{
    std::string data(text, size);
    if (data.size() >= 3 && (unsigned char)data[0] == 0xEF && (unsigned char)data[1] == 0xBB && (unsigned char)data[2] == 0xBF)
        data.erase(0, 3);
    Language lang;
    std::istringstream in(data);
    std::string line;
    while (std::getline(in, line))
    {
        std::string t = Trim(line);
        if (t.empty() || t[0] == '#' || t[0] == ';')
            continue;
        size_t eq = t.find('=');
        if (eq == std::string::npos)
            continue;
        std::string key = Trim(t.substr(0, eq));
        std::string val = Unescape(Trim(t.substr(eq + 1)));
        if (key.empty())
            continue;
        if (key[0] == '@')
        {
            if (key == "@code") lang.code = val;
            else if (key == "@name") lang.name = val;
            else if (key == "@english") lang.english = val;
            else if (key == "@greeting") lang.greeting = val;
            else if (key == "@order") lang.order = std::atoi(val.c_str());
            else if (key == "@cjk") lang.cjk = (val == "1" || val == "true" || val == "yes");
            else if (key == "@aliases")
            {
                std::string cur;
                std::istringstream as(val);
                while (std::getline(as, cur, ','))
                {
                    cur = Trim(cur);
                    if (!cur.empty()) lang.aliases.push_back(cur);
                }
            }
            continue;
        }
        lang.strings[key] = val;
    }
    if (lang.code.empty())
    {
        std::fprintf(stderr, "[BluePug] language file without @code ignored: %s\n", origin.c_str());
        return;
    }
    if (lang.name.empty()) lang.name = lang.code;
    if (lang.english.empty()) lang.english = lang.name;
    lang.foldName = Fold(lang.name);
    lang.foldEnglish = Fold(lang.english);
    lang.foldCode = Fold(lang.code);
    for (const std::string& a : lang.aliases)
        lang.foldAliases.push_back(Fold(a));

    // A file with the same code replaces / extends the existing language.
    for (Language& existing : m_languages)
    {
        if (existing.code == lang.code)
        {
            for (auto& kv : lang.strings)
                existing.strings[kv.first] = kv.second;
            if (!lang.greeting.empty()) existing.greeting = lang.greeting;
            return;
        }
    }
    m_languages.push_back(std::move(lang));
}

void I18n::Sort()
{
    std::stable_sort(m_languages.begin(), m_languages.end(), [](const Language& a, const Language& b) {
        if (a.order != b.order) return a.order < b.order;
        return a.english < b.english;
    });
    m_englishIdx = -1;
    m_currentIdx = -1;
    for (size_t i = 0; i < m_languages.size(); i++)
    {
        if (m_languages[i].code == "en") m_englishIdx = (int)i;
        if (m_languages[i].code == m_current) m_currentIdx = (int)i;
    }
}

void I18n::LoadEmbedded()
{
    for (int i = 0; i < g_embeddedFileCount; i++)
    {
        const EmbeddedFile& f = g_embeddedFiles[i];
        if (std::strncmp(f.path, "lang/", 5) == 0)
            Parse((const char*)f.data, (size_t)f.size, f.path);
    }
    Sort();
}

void I18n::LoadDirectory(const std::string& dir)
{
    std::error_code ec;
    fs::path p = platform::PathFromUtf8(dir);
    if (!fs::is_directory(p, ec))
        return;
    for (const auto& entry : fs::directory_iterator(p, ec))
    {
        if (!entry.is_regular_file(ec) || entry.path().extension() != ".lang")
            continue;
        std::ifstream f(entry.path(), std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        std::string data = ss.str();
        Parse(data.data(), data.size(), platform::PathToUtf8(entry.path()));
    }
    Sort();
}

bool I18n::Set(const std::string& code)
{
    for (size_t i = 0; i < m_languages.size(); i++)
    {
        if (m_languages[i].code == code)
        {
            m_current = code;
            m_currentIdx = (int)i;
            return true;
        }
    }
    return false;
}

const Language* I18n::Current() const
{
    return m_currentIdx >= 0 ? &m_languages[(size_t)m_currentIdx] : nullptr;
}

const Language* I18n::Find(const std::string& code) const
{
    for (const Language& l : m_languages)
        if (l.code == code)
            return &l;
    return nullptr;
}

bool I18n::Has(const char* key) const
{
    if (m_currentIdx >= 0 && m_languages[(size_t)m_currentIdx].strings.count(key))
        return true;
    return m_englishIdx >= 0 && m_languages[(size_t)m_englishIdx].strings.count(key);
}

const char* I18n::Tr(const char* key) const
{
    if (m_currentIdx >= 0)
    {
        const auto& s = m_languages[(size_t)m_currentIdx].strings;
        auto it = s.find(key);
        if (it != s.end())
            return it->second.c_str();
    }
    if (m_englishIdx >= 0)
    {
        const auto& s = m_languages[(size_t)m_englishIdx].strings;
        auto it = s.find(key);
        if (it != s.end())
            return it->second.c_str();
    }
    return key;
}

std::vector<int> I18n::Search(const std::string& query, const std::string& preferFirst) const
{
    std::vector<std::pair<int, int>> scored; // (score, index)
    std::vector<std::string> tokens = SplitWords(Fold(query));
    for (size_t i = 0; i < m_languages.size(); i++)
    {
        const Language& l = m_languages[i];
        int total = 0;
        bool all = true;
        for (const std::string& tok : tokens)
        {
            int best = 0;
            if (l.foldCode == tok) best = 100;
            best = std::max(best, MatchField(l.foldName, tok, 90, 70, 40));
            best = std::max(best, MatchField(l.foldEnglish, tok, 85, 65, 35));
            for (const std::string& a : l.foldAliases)
                best = std::max(best, MatchField(a, tok, 75, 55, 25));
            if (best == 0) { all = false; break; }
            total += best;
        }
        if (!all)
            continue;
        if (tokens.empty() && !preferFirst.empty() && l.code == preferFirst)
            total += 1000;
        scored.push_back({ total, (int)i });
    }
    std::stable_sort(scored.begin(), scored.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<int> out;
    out.reserve(scored.size());
    for (auto& s : scored)
        out.push_back(s.second);
    return out;
}

std::string Fmt(const char* fmt, std::initializer_list<std::string> args)
{
    std::string out;
    std::vector<std::string> a(args);
    for (const char* p = fmt; *p; p++)
    {
        if (p[0] == '{' && p[1] >= '0' && p[1] <= '9' && p[2] == '}')
        {
            size_t idx = (size_t)(p[1] - '0');
            if (idx < a.size()) out += a[idx];
            p += 2;
            continue;
        }
        out += *p;
    }
    return out;
}
