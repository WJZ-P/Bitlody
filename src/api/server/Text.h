#pragma once
// Small text helpers of the server module. All texts are UTF-8.
#include "core/Json.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::server {

inline juce::String toJuce(const std::string& s) { return juce::String::fromUTF8(s.data(), static_cast<int>(s.size())); }
inline std::string fromJuce(const juce::String& s) { return s.toStdString(); }

// One line. Never throws: names of plug-ins and files are not always valid UTF-8.
inline std::string dump(const Json& value) { return value.dump(-1, ' ', false, Json::error_handler_t::replace); }

// Members of JSON that somebody else has written: missing or of another type gives "" or null.
std::string textOf(const Json& object, const char* key);
const Json& memberOf(const Json& object, const char* key);

std::string lowerCase(std::string_view text);                       // ASCII letters only
std::string trimmed(std::string_view text);
bool startsWith(std::string_view text, std::string_view start) noexcept;
bool endsWith(std::string_view text, std::string_view end) noexcept;
std::string joined(const std::vector<std::string>& parts, std::string_view separator = ", ");
std::string counted(std::int64_t count, const std::string& noun);   // "1 note", "3 notes"
// Every failed edit says that nothing has happened. Adds the sentence to messages that lack it.
std::string sayingNothingChanged(std::string message);

// At most `bytes` long, without cutting a character in half; "..." marks what is missing.
std::string shortened(const std::string& text, std::size_t bytes);
std::string withoutControls(std::string_view text);                 // control characters become spaces

std::string randomHex(int bytes);                                   // from the random generator of the system
std::string percentEncoded(std::string_view text);                  // everything but letters, digits, '-' and '_'
std::string percentDecoded(std::string_view text);
std::string base64(const std::vector<std::uint8_t>& bytes);
// How deep arrays and objects are nested in JSON text. Deeper than a few dozen is an attack on the stack:
// copying and printing JSON are recursive.
int nestingDepth(std::string_view json) noexcept;
inline constexpr int kDeepestJson = 64;

double nowSeconds();                                                // since 1970
std::string clockTime(double seconds);                              // "14:03:21", local time

}  // namespace bitlody::server
