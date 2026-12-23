// Finding things by parts of their names, in both languages.
#include "ui/overlay/Pinyin.h"
#include "ui/overlay/Search.h"

#include <catch_amalgamated.hpp>

using namespace bitlody::ui;

namespace {

float match(const char* text, const char* typed) {
    const auto terms = searchTerms(typed);
    REQUIRE(terms.size() == 1);
    return SearchText(text).match(terms[0]);
}

// The characters that a term stands for, as a row of marks: "x..x".
std::string marks(const char* text, const char* typed) {
    std::vector<bool> used;
    if (SearchText(text).match(searchTerms(typed).at(0), &used) <= 0.0f) return "";
    std::string out;
    for (const bool u : used) out += u ? 'x' : '.';
    return out;
}

}  // namespace

TEST_CASE("Names are found by parts of them", "[overlay][search]") {
    CHECK(match("Quantize", "quantize") > 0.0f);
    CHECK(match("Quantize", "QUA") > 0.0f);
    CHECK(match("Quantize", "qntz") > 0.0f);
    CHECK(match("Quantize", "anti") > 0.0f);
    CHECK(match("Quantize", "x") == 0.0f);
    CHECK(match("Quantize", "zq") == 0.0f);             // the order counts
    CHECK(match("Export WAV", "ew") > 0.0f);
    CHECK(match("Stop and return to the start", "srs") > 0.0f);
    CHECK(match("", "a") == 0.0f);
    CHECK(match("Mixer", "bandwidth") == 0.0f);
    CHECK(marks("Export WAV", "ew") == "x......x..");
    CHECK(marks("Track 12", "t12") == "x.....xx");
}

TEST_CASE("The better match wins", "[overlay][search]") {
    CHECK(match("Save song", "save") > match("Save song as", "save"));      // the shorter one
    CHECK(match("Mute track", "mute") > match("Unmute all", "mute"));       // at the start of a word
    CHECK(match("Add track", "at") > match("Automation", "at"));            // initials
    CHECK(match("Piano roll", "piano") > match("Spin a noodle", "piano"));
    CHECK(match("Undo", "undo") > match("Sound on", "undo"));
}

TEST_CASE("Chinese names are found by characters, pinyin and initials", "[overlay][search]") {
    CHECK(match("添加轨道", "轨道") > 0.0f);
    CHECK(match("添加轨道", "tianjia") > 0.0f);
    CHECK(match("添加轨道", "tjgd") > 0.0f);
    CHECK(match("添加轨道", "tianjgd") > 0.0f);
    CHECK(match("添加轨道", "guidao") > 0.0f);
    CHECK(match("添加轨道", "xyz") == 0.0f);
    CHECK(match("量化", "lh") > match("音量自动化", "lh"));
    CHECK(match("音乐", "yinyue") > 0.0f);              // 乐 is read in two ways
    CHECK(match("快乐", "kuaile") > 0.0f);
    CHECK(match("绿色", "lv") > 0.0f);
    CHECK(match("主题：抹茶", "mocha") > 0.0f);
    CHECK(marks("添加轨道", "tjgd") == "xxxx");
    CHECK(marks("添加轨道", "guidao") == "..xx");
    CHECK(match("MIDI 导入", "daoru") > 0.0f);
}

TEST_CASE("Simplified texts are found by what they are in Traditional characters", "[overlay][search]") {
    CHECK(match("导出音频", "匯出") > 0.0f);
    CHECK(match("混响", "殘響") > 0.0f);
    CHECK(match("快捷键", "快速鍵") > 0.0f);
    CHECK(match("三角贝斯", "貝斯") > 0.0f);
    CHECK(match("导出音频", "導入") == 0.0f);
    CHECK(match("Export", "匯出") == 0.0f);
    CHECK(marks("整理内存", "記憶體") == "..xxx");       // of the text on the screen: 整理記憶體
    CHECK(marks("三角贝斯", "貝斯") == "..xx");
    CHECK(marks("三角贝斯", "贝斯") == "..xx");
    CHECK(beginsWithTyped("打开歌曲", "開"));
    CHECK_FALSE(beginsWithTyped("打开歌曲", "存"));
}

TEST_CASE("Terms are split at spaces, and what follows them can be taken as it was typed", "[overlay][search]") {
    CHECK(searchTerms("  Set   Tempo ") == std::vector<std::u32string>{U"set", U"tempo"});
    CHECK(searchTerms("音量\u3000轨道").size() == 2);   // the wide space of Chinese input methods
    CHECK(searchTerms("   ").empty());
    CHECK(textAfterTerms("Key A minor ", 1) == "A minor");
    CHECK(textAfterTerms("Key A minor", 0) == "Key A minor");
    CHECK(textAfterTerms("Key", 1).empty());
    CHECK(textAfterTerms("", 0).empty());
}

TEST_CASE("Choosing by the beginning of a word", "[overlay][search]") {
    CHECK(beginsWithTyped("Duplicate", "du"));
    CHECK(beginsWithTyped("Save as", "as"));
    CHECK(beginsWithTyped("Save as", "save a"));
    CHECK_FALSE(beginsWithTyped("Duplicate", "up"));
    CHECK(beginsWithTyped("复制", "fu"));
    CHECK(beginsWithTyped("复制", "fz"));
    CHECK(beginsWithTyped("静音所选", "jingy"));
    CHECK_FALSE(beginsWithTyped("复制", "z x"));
    CHECK_FALSE(beginsWithTyped("复制", ""));
}

TEST_CASE("Very long and broken texts are no problem", "[overlay][search]") {
    const std::string longText(5000, 'a'), longTerm(300, 'a');
    CHECK(SearchText(longText).match(searchTerms(longTerm).at(0)) >= 0.0f);
    CHECK(SearchText("\xff\xfe broken \xe4\xb8").match(U"broken") > 0.0f);
    CHECK(SearchText("abc").match(U"") == 0.0f);
}

TEST_CASE("Pinyin knows the characters of the interface", "[overlay][search]") {
    for (const auto& [character, syllable] : {std::pair{U'轨', "gui"}, {U'混', "hun"}, {U'弦', "xian"}, {U'频', "pin"}, {U'压', "ya"}, {U'缩', "suo"}, {U'滤', "lv"}, {U'波', "bo"}, {U'琶', "pa"}, {U'贝', "bei"}, {U'镲', "cha"}}) {
        const auto& readings = pinyinOf(static_cast<std::uint32_t>(character));
        INFO(syllable);
        REQUIRE(readings.count > 0);
        CHECK(readings.syllables[0] == syllable);
    }
    CHECK(pinyinOf('a').count == 0);
    CHECK(pinyinOf(0x1F600).count == 0);
}
