#pragma once
// Translations. Languages live in assets/lang/*.lang (compiled into the binary);
// extra or updated .lang files can be dropped into a "lang" folder next to the
// executable or in the config folder without rebuilding.
//
// File format (UTF-8):
//   # comment
//   @code     = ru
//   @name     = Русский          (name of the language in itself)
//   @english  = Russian
//   @greeting = Привет, мопс!    (what the pug says in the language picker)
//   @aliases  = russian, русский, rus, ru-RU
//   @order    = 1
//   key = value                  (\n = new line)

#include <initializer_list>
#include <string>
#include <unordered_map>
#include <vector>

struct Language
{
    std::string code;
    std::string name;
    std::string english;
    std::string greeting;
    std::vector<std::string> aliases;
    int  order = 1000;
    bool cjk = false;
    std::unordered_map<std::string, std::string> strings;

    // Pre-folded strings for searching.
    std::string foldName, foldEnglish, foldCode;
    std::vector<std::string> foldAliases;
};

class I18n
{
public:
    static I18n& Get();

    void LoadEmbedded();
    void LoadDirectory(const std::string& dir);

    bool  Set(const std::string& code);
    const std::string& CurrentCode() const { return m_current; }
    const Language* Current() const;
    const Language* Find(const std::string& code) const;
    const std::vector<Language>& Languages() const { return m_languages; }

    const char* Tr(const char* key) const;
    bool Has(const char* key) const;

    // Returns indices into Languages() matching the query, best first.
    std::vector<int> Search(const std::string& query, const std::string& preferFirst = "") const;

    static std::string Fold(const std::string& s);   // lowercase + strip accents (for search)

private:
    void Parse(const char* text, size_t size, const std::string& origin);
    void Sort();

    std::vector<Language> m_languages;
    std::string m_current = "en";
    int m_currentIdx = -1;
    int m_englishIdx = -1;
};

inline const char* T(const char* key) { return I18n::Get().Tr(key); }
// Replaces {0}, {1}, ... with the given arguments.
std::string Fmt(const char* fmt, std::initializer_list<std::string> args);
