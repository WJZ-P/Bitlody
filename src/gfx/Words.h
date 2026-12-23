#pragma once
// Shows Simplified Chinese texts in Traditional characters, with the words that are usual in Taiwan. The table
// is assets/lang/zh-Hant.txt, made by tools/lang/make_traditional.py; the longest entry that fits is replaced.
// Texts may pass through here twice without harm.
#include <cstddef>
#include <string>
#include <string_view>
#include <unordered_map>

namespace bitlody::gfx {

class WordTable {
public:
    explicit WordTable(std::string_view file);      // lines of "from<tab>to", "#" starts a comment
    std::string convert(std::string_view text) const;
    std::size_t size() const noexcept { return words_.size(); }

    static const WordTable& traditional();          // the embedded one

private:
    WordTable(const WordTable&) = delete;
    WordTable& operator=(const WordTable&) = delete;
    std::string file_;
    std::unordered_map<std::string_view, std::string_view> words_;      // into file_
    std::size_t longest_ = 0;                       // bytes
};

}  // namespace bitlody::gfx
