#pragma once
// Small helpers of the assistant module. All texts are UTF-8.
#include "core/Json.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <string>
#include <string_view>

namespace bitlody::assistant {

// A text of the interface in both languages. The assistant knows nothing about the window, so it hands over both.
struct Words {
    std::string en, zh;
    const std::string& in(bool chinese) const noexcept { return chinese ? zh : en; }
    bool empty() const noexcept { return en.empty(); }
};

inline juce::String toJuce(const std::string& s) { return juce::String::fromUTF8(s.data(), static_cast<int>(s.size())); }
inline std::string fromJuce(const juce::String& s) { return s.toStdString(); }

// One line. Never throws: names of files and answers of servers are not always valid UTF-8.
inline std::string dump(const Json& value) { return value.dump(-1, ' ', false, Json::error_handler_t::replace); }
// Text that somebody else has written. Null when it is no JSON, or nested so deeply that reading it would be risky.
Json parseJson(std::string_view text);

// Members of JSON from outside: missing or of another type gives "", null or the fallback.
std::string textOf(const Json& object, const char* key);
const Json& memberOf(const Json& object, const char* key);
double numberOf(const Json& object, const char* key, double fallback = 0.0);
inline std::int64_t countOf(const Json& object, const char* key) { return static_cast<std::int64_t>(numberOf(object, key)); }

std::string trimmed(std::string_view text);
bool startsWith(std::string_view text, std::string_view start) noexcept;
bool endsWith(std::string_view text, std::string_view end) noexcept;
std::string lowerCase(std::string_view text);                       // ASCII letters only
// At most `bytes` long, without cutting a character in half; "..." marks what is missing.
std::string shortened(const std::string& text, std::size_t bytes);
// The beginning of a text as one line, for titles and labels.
std::string firstLine(const std::string& text, std::size_t bytes);

std::string randomHex(int bytes);                                   // from the random generator of the system
double nowSeconds();                                                // since 1970

}  // namespace bitlody::assistant
