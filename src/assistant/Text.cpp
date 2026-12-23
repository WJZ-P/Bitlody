#include "assistant/Text.h"

#include <algorithm>
#include <array>
#include <random>

namespace bitlody::assistant {

Json parseJson(std::string_view text) {
    static constexpr int kDeepest = 64;
    int depth = 0;
    bool inText = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (inText) {
            if (c == '\\') ++i;
            else if (c == '"') inText = false;
        } else if (c == '"') {
            inText = true;
        } else if (c == '{' || c == '[') {
            if (++depth > kDeepest) return {};
        } else if (c == '}' || c == ']') {
            --depth;
        }
    }
    Json value = Json::parse(text.begin(), text.end(), nullptr, false);
    return value.is_discarded() ? Json() : value;
}

const Json& memberOf(const Json& object, const char* key) {
    static const Json none;
    if (!object.is_object()) return none;
    const auto it = object.find(key);
    return it == object.end() ? none : *it;
}

std::string textOf(const Json& object, const char* key) {
    const Json& value = memberOf(object, key);
    return value.is_string() ? value.get<std::string>() : std::string();
}

double numberOf(const Json& object, const char* key, double fallback) {
    const Json& value = memberOf(object, key);
    return value.is_number() ? value.get<double>() : fallback;
}

std::string trimmed(std::string_view text) {
    static constexpr std::string_view kSpace = " \t\r\n\v\f";
    const auto first = text.find_first_not_of(kSpace);
    if (first == std::string_view::npos) return {};
    return std::string(text.substr(first, text.find_last_not_of(kSpace) - first + 1));
}

bool startsWith(std::string_view text, std::string_view start) noexcept { return text.substr(0, start.size()) == start; }
bool endsWith(std::string_view text, std::string_view end) noexcept { return text.size() >= end.size() && text.substr(text.size() - end.size()) == end; }

std::string lowerCase(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string shortened(const std::string& text, std::size_t bytes) {
    if (text.size() <= bytes) return text;
    std::size_t end = bytes > 3 ? bytes - 3 : 0;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0u) == 0x80u) --end;
    return text.substr(0, end) + "...";
}

std::string firstLine(const std::string& text, std::size_t bytes) {
    const std::string clean = trimmed(text);
    std::string line = clean.substr(0, clean.find_first_of("\r\n"));
    std::replace_if(line.begin(), line.end(), [](char c) { return static_cast<unsigned char>(c) < 32; }, ' ');
    return shortened(line, bytes);
}

std::string randomHex(int bytes) {
    std::random_device device;
    std::string out;
    static constexpr std::string_view kDigits = "0123456789abcdef";
    for (int i = 0; i < bytes; ++i) {
        const unsigned value = device() & 0xFFu;
        out += kDigits[value >> 4u];
        out += kDigits[value & 15u];
    }
    return out;
}

double nowSeconds() { return static_cast<double>(juce::Time::currentTimeMillis()) / 1000.0; }

}  // namespace bitlody::assistant
