#include "api/server/Text.h"

#include <algorithm>
#include <random>

namespace bitlody::server {

std::string textOf(const Json& object, const char* key) {
    const Json& v = memberOf(object, key);
    return v.is_string() ? v.get<std::string>() : std::string();
}

const Json& memberOf(const Json& object, const char* key) {
    static const Json none;
    if (!object.is_object()) return none;
    const auto it = object.find(key);
    return it == object.end() ? none : *it;
}

std::string lowerCase(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return out;
}

std::string trimmed(std::string_view text) {
    const auto blank = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!text.empty() && blank(text.front())) text.remove_prefix(1);
    while (!text.empty() && blank(text.back())) text.remove_suffix(1);
    return std::string(text);
}

bool startsWith(std::string_view text, std::string_view start) noexcept { return text.size() >= start.size() && text.substr(0, start.size()) == start; }
bool endsWith(std::string_view text, std::string_view end) noexcept { return text.size() >= end.size() && text.substr(text.size() - end.size()) == end; }

std::string joined(const std::vector<std::string>& parts, std::string_view separator) {
    std::string out;
    for (const auto& p : parts) {
        if (!out.empty()) out += separator;
        out += p;
    }
    return out;
}

std::string counted(std::int64_t count, const std::string& noun) { return std::to_string(count) + " " + noun + (count == 1 ? "" : "s"); }

std::string sayingNothingChanged(std::string message) {
    if (message.find("othing was changed") != std::string::npos) return message;
    if (!endsWith(message, ".") && !endsWith(message, "?") && !endsWith(message, "!")) message += ".";
    return message + " Nothing was changed.";
}

std::string shortened(const std::string& text, std::size_t bytes) {
    if (text.size() <= bytes) return text;
    std::size_t end = bytes > 3 ? bytes - 3 : 0;
    while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80) --end;     // not inside a character
    return text.substr(0, end) + "...";
}

std::string withoutControls(std::string_view text) {
    std::string out(text);
    for (char& c : out)
        if (static_cast<unsigned char>(c) < 0x20 || c == 0x7F) c = ' ';
    return out;
}

std::string randomHex(int bytes) {
    static constexpr char digits[] = "0123456789abcdef";
    std::random_device source;
    std::string out;
    for (int i = 0; i < bytes; ++i) {
        const unsigned v = source() & 0xFFu;
        out += digits[v >> 4];
        out += digits[v & 15u];
    }
    return out;
}

std::string percentEncoded(std::string_view text) {
    static constexpr char digits[] = "0123456789ABCDEF";
    std::string out;
    for (const char c : text) {
        const auto v = static_cast<unsigned char>(c);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_') {
            out += c;
        } else {
            out += '%';
            out += digits[v >> 4];
            out += digits[v & 15];
        }
    }
    return out;
}

std::string percentDecoded(std::string_view text) {
    const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; };
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '%' && i + 2 < text.size() && digit(text[i + 1]) >= 0 && digit(text[i + 2]) >= 0) {
            out += static_cast<char>(digit(text[i + 1]) * 16 + digit(text[i + 2]));
            i += 2;
        } else {
            out += text[i];
        }
    }
    return out;
}

std::string base64(const std::vector<std::uint8_t>& bytes) { return juce::Base64::toBase64(bytes.data(), bytes.size()).toStdString(); }

int nestingDepth(std::string_view json) noexcept {
    int depth = 0, deepest = 0;
    bool inText = false;
    for (std::size_t i = 0; i < json.size(); ++i) {
        const char c = json[i];
        if (inText) {
            if (c == '\\') ++i;
            else if (c == '"') inText = false;
        } else if (c == '"') {
            inText = true;
        } else if (c == '[' || c == '{') {
            deepest = std::max(deepest, ++depth);
        } else if (c == ']' || c == '}') {
            --depth;
        }
    }
    return deepest;
}

double nowSeconds() { return static_cast<double>(juce::Time::currentTimeMillis()) / 1000.0; }

std::string clockTime(double seconds) { return juce::Time(static_cast<juce::int64>(seconds * 1000.0)).formatted("%H:%M:%S").toStdString(); }

}  // namespace bitlody::server
