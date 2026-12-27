#include "ui/Strings.h"

#include "BitlodyAssets.h"
#include "gfx/Words.h"

#include <sstream>
#include <utility>

namespace bitlody::ui {

Strings::Strings(std::string_view table) {
    std::istringstream input(std::string(table), std::ios::in);
    for (std::string row; std::getline(input, row);) {
        if (row.empty() || row.front() == '#') continue;
        if (row.back() == '\r') row.pop_back();
        std::istringstream fields(row);
        std::string key;
        Entry value;
        if (!std::getline(fields, key, '\t') || key.empty() || !std::getline(fields, value.en, '\t') || value.en.empty()) continue;
        std::getline(fields, value.zh, '\t');
        std::getline(fields, value.traditional, '\t');
        entries_.emplace(std::move(key), std::move(value));
    }
}

std::string Strings::get(std::string_view key, std::string_view language) const {
    const auto it = entries_.find(key);
    if (it == entries_.end()) return std::string(key);
    const auto& value = it->second;
    if (language == "zh-Hant") {
        if (!value.traditional.empty()) return value.traditional;
        if (!value.zh.empty()) return gfx::WordTable::traditional().convert(value.zh);
    }
    if (language == "zh" && !value.zh.empty()) return value.zh;
    return value.en;
}

const Strings& Strings::desktop() {
    static const Strings strings([]() -> std::string_view {
        for (int i = 0; i < bitlody_assets::namedResourceListSize; ++i) {
            if (std::string_view(bitlody_assets::originalFilenames[i]) != "desktop.txt") continue;
            int bytes = 0;
            const char* data = bitlody_assets::getNamedResource(bitlody_assets::namedResourceList[i], bytes);
            return {data, static_cast<std::size_t>(bytes)};
        }
        return {};
    }());
    return strings;
}

}  // namespace bitlody::ui
