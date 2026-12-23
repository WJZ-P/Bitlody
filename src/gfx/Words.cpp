#include "gfx/Words.h"

#include "BitlodyAssets.h"

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace bitlody::gfx {

WordTable::WordTable(std::string_view file) : file_(file) {
    const std::string_view all = file_;
    for (std::size_t at = 0; at < all.size();) {
        const auto end = std::min(all.find('\n', at), all.size());
        auto line = all.substr(at, end - at);
        at = end + 1;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        const auto tab = line.find('\t');
        if (tab == std::string_view::npos || tab == 0 || line.front() == '#') continue;
        words_.emplace(line.substr(0, tab), line.substr(tab + 1));
        longest_ = std::max(longest_, tab);
    }
}

std::string WordTable::convert(std::string_view text) const {
    std::string out;
    out.reserve(text.size() + 8);
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<std::uint8_t>(text[i]);
        if (lead < 0xE0) {                          // Chinese characters have three bytes
            out.push_back(text[i++]);
            continue;
        }
        const std::size_t character = lead >= 0xF0 ? 4 : 3;
        bool found = false;
        for (std::size_t n = std::min(longest_, text.size() - i); n >= character && !found; --n)
            if (const auto word = words_.find(text.substr(i, n)); word != words_.end()) {
                out += word->second;
                i += n;
                found = true;
            }
        if (found) continue;
        const auto n = std::min(character, text.size() - i);
        out += text.substr(i, n);
        i += n;
    }
    return out;
}

const WordTable& WordTable::traditional() {
    static const WordTable table([]() -> std::string_view {
        for (int i = 0; i < bitlody_assets::namedResourceListSize; ++i)
            if (std::strcmp(bitlody_assets::originalFilenames[i], "zh-Hant.txt") == 0) {
                int size = 0;
                const char* data = bitlody_assets::getNamedResource(bitlody_assets::namedResourceList[i], size);
                return {data, static_cast<std::size_t>(size)};
            }
        return {};
    }());
    return table;
}

}  // namespace bitlody::gfx
