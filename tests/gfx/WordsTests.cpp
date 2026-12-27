// Traditional Chinese, made from the Simplified texts when they are drawn.
#include "gfx/Canvas.h"
#include "gfx/Words.h"

#include <catch_amalgamated.hpp>

#include <string>

using namespace bitlody::gfx;

TEST_CASE("the longest word wins", "[words]") {
    const WordTable t("# comment\n文件\t檔案\n文件夹\t資料夾\r\n夹\t夾\n坏行\n\t空\n");
    CHECK(t.size() == 3);
    CHECK(t.convert("文件夹里的文件") == "資料夾里的檔案");
    CHECK(t.convert("夹") == "夾");
    CHECK(t.convert("Bass 1 · é 文") == "Bass 1 · é 文");
    CHECK(t.convert("") == "");
    CHECK(t.convert("文\xE4\xBB") == "文\xE4\xBB");             // cut off in the middle of a character
    CHECK(WordTable("").convert("文件") == "文件");
}

TEST_CASE("words that are usual in Taiwan", "[words]") {
    const auto& t = WordTable::traditional();
    CHECK(t.size() > 3000);
    for (const auto& [simplified, traditional] : {std::pair{"保存工程文件", "儲存專案檔案"}, std::pair{"音频轨道和插件", "音訊音軌和外掛"}, std::pair{"钢琴卷帘 · 双击新建片段", "鋼琴捲軸 · 按兩下新增片段"},
                                                  std::pair{"撤销", "復原"}, std::pair{"跟着和弦走", "跟著和弦走"}, std::pair{"这台电脑", "這台電腦"}, std::pair{"弦乐", "弦樂"}, std::pair{"繁體中文", "繁體中文"}}) {
        CHECK(t.convert(simplified) == traditional);
        CHECK(t.convert(traditional) == traditional);           // twice does no harm
    }
}

TEST_CASE("what is shown is measured, not what is written", "[words]") {
    Resources r;
    const std::string text = "这里没有内存";                     // six characters become seven
    const float before = r.text.measure(fonts::body, text);
    r.text.setWords(&WordTable::traditional());
    CHECK(r.text.shown(text) == "這裡沒有記憶體");
    CHECK(r.text.measure(fonts::body, text) > before);
    CHECK(r.text.measure(fonts::body, text) == r.text.measureAsIs(fonts::body, "這裡沒有記憶體"));
    CHECK(r.text.elide(fonts::body, text, 1000.0f) == "這裡沒有記憶體");
    CHECK(r.text.wrap(fonts::body, text, 1000.0f).front() == "這裡沒有記憶體");
    r.text.setWords(nullptr);
    CHECK(r.text.shown(text) == text);

    const auto quads = [&](bool verbatim) {
        DrawList list;
        list.reset(400, 100, 1.0f, Color(0, 0, 0));
        Canvas c(list, r);
        r.text.setWords(&WordTable::traditional());
        c.setVerbatim(verbatim);
        c.text(fonts::body, 10.0f, 50.0f, text, Color(255, 255, 255));
        return list.quads.size();
    };
    CHECK(quads(false) == 7);
    CHECK(quads(true) == 6);
}

TEST_CASE("names and paths keep their literal glyphs even while fitting a narrow label", "[words]") {
    Resources r;
    r.text.setWords(&WordTable::traditional());
    const std::string path = "保存工程文件/音频轨道和插件.wav";
    const float w = r.text.measureAsIs(fonts::body, "保存工程文件…");
    CHECK(r.text.elide(fonts::body, path, w, true) == "保存工程文件…");
    DrawList list;
    list.reset(400, 100, 1.0f, Color(0, 0, 0));
    Canvas c(list, r);
    {
        const ScopedVerbatim literal(c);
        CHECK(c.measure(fonts::body, "这里没有内存") == r.text.measureAsIs(fonts::body, "这里没有内存"));
        c.textIn(fonts::body, {0, 0, 300, 24}, "这里没有内存", Color(255, 255, 255));
    }
    CHECK(list.quads.size() == 6);
    CHECK_FALSE(c.verbatim());
}
