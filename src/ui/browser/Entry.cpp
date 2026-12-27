#include "ui/browser/Entry.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui::browser {

namespace {

constexpr char kPlaceEnd = '\x1f', kPresetStart = '\t';     // neither can be part of a name or path that people type
constexpr std::pair<std::string_view, Entry::Kind> kKinds[] = {
    {"group", Entry::Kind::group}, {"device", Entry::Kind::device}, {"preset", Entry::Kind::preset}, {"plugin", Entry::Kind::plugin}, {"failed", Entry::Kind::failed},
    {"file", Entry::Kind::file},   {"folder", Entry::Kind::folder}, {"media", Entry::Kind::media},   {"clip", Entry::Kind::clip}};

}  // namespace

bool isInstrumentFile(std::string_view path) noexcept {
    const auto dot = path.rfind('.');
    if (dot == std::string_view::npos) return false;
    const auto ext = path.substr(dot);
    const auto matches = [ext](std::string_view expected) {
        return std::equal(ext.begin(), ext.end(), expected.begin(), expected.end(), [](char a, char b) {
            return (a >= 'A' && a <= 'Z' ? a + 32 : a) == b;
        });
    };
    return matches(".nki") || matches(".vstpreset") || matches(".sf2");
}

bool Entry::instrumentFile() const noexcept { return kind == Kind::file && isInstrumentFile(id); }

std::string_view bareKey(std::string_view key) noexcept {
    const auto end = key.rfind(kPlaceEnd);
    return end == std::string_view::npos ? key : key.substr(end + 1);
}

std::string placed(std::string_view place, std::string_view key) {
    std::string out(place);
    out += kPlaceEnd;
    out += key;
    return out;
}

Entry::Kind Entry::kindOf(std::string_view key) noexcept {
    key = bareKey(key);
    const auto colon = key.find(':');
    if (colon == std::string_view::npos) return Kind::none;
    for (const auto& [name, kind] : kKinds)
        if (key.substr(0, colon) == name) return kind;
    return Kind::none;
}

Entry Entry::parse(std::string_view key) {
    Entry e;
    e.kind = kindOf(key);
    if (e.kind == Kind::none) return e;
    key = bareKey(key);
    key.remove_prefix(key.find(':') + 1);
    if (e.kind == Kind::preset) {
        const auto split = key.find(kPresetStart);
        if (split == std::string_view::npos) return {};
        e.preset = std::string(key.substr(split + 1));
        key = key.substr(0, split);
    }
    e.id = std::string(key);
    return e;
}

std::string Entry::key() const {
    for (const auto& [name, k] : kKinds) {
        if (k != kind) continue;
        std::string out(name);
        out += ':';
        out += id;
        if (kind == Kind::preset) {
            out += kPresetStart;
            out += preset;
        }
        return out;
    }
    return {};
}

}  // namespace bitlody::ui::browser
