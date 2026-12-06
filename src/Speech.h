#pragma once
// Best-effort text-to-speech through the operating system so the pug can
// literally say "Привет Мопс!". Never blocks; silently does nothing if no
// speech engine / voice for the language is available.

#include <string>

namespace speech {

bool Available();
// fallback: what to say with the default voice when there is no voice for
// langCode (e.g. "Privet Mops!" for "Привет Мопс!"); empty = stay quiet.
void Say(const std::string& utf8Text, const std::string& langCode, const std::string& fallback = std::string());

} // namespace speech
