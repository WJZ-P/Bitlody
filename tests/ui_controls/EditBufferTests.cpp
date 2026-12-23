#include "ui/controls/EditBuffer.h"

#include <catch_amalgamated.hpp>

#include <string>
#include <utility>
#include <vector>

using namespace bitlody::ui;
using Kind = EditBuffer::Kind;

namespace {

EditBuffer with(const std::u32string& text) {
    EditBuffer b;
    b.reset(text);
    return b;
}

void type(EditBuffer& b, const std::u32string& text) {
    for (const char32_t c : text) b.replace(b.from(), b.to(), std::u32string(1, c), Kind::typing);
}

void backspace(EditBuffer& b) { b.replace(b.previous(b.caret()), b.caret(), {}, Kind::erasing); }

}  // namespace

TEST_CASE("text survives the way to characters and back") {
    for (const std::string text : {"", "abc", "é", "你好，世界", "🎹🎶", "a\nb"}) CHECK(toUtf8(toUtf32(text)) == text);
    CHECK(toUtf32("a你🎹") == U"a你🎹");
    CHECK(toUtf32("a你🎹").size() == 3);
}

TEST_CASE("the caret stays inside of the text") {
    auto b = with(U"abc");
    CHECK(b.caret() == 3);
    b.select(-5, 99);
    CHECK(b.anchor() == 0);
    CHECK(b.caret() == 3);
    CHECK(b.selected() == U"abc");
    b.replace(-3, 1, U"X");
    CHECK(b.text() == U"Xbc");
    CHECK(b.caret() == 1);
    b.replace(50, 60, U"!");
    CHECK(b.text() == U"Xbc!");
    CHECK(with(U"").next(0) == 0);
    CHECK(with(U"").previous(0) == 0);
}

TEST_CASE("one step goes over a whole visible character") {
    // e + combining acute, thumbs up + skin tone, a family joined from three, a flag, and an ordinary letter
    const std::u32string text = U"e\u0301\U0001F44D\U0001F3FD\U0001F468\u200D\U0001F469\u200D\U0001F467\U0001F1F9\U0001F1FCx";
    const auto b = with(text);
    std::vector<int> stops;
    for (int i = 0; i < b.size(); i = b.next(i)) stops.push_back(i);
    CHECK(stops == std::vector<int>{0, 2, 4, 9, 11});
    std::vector<int> back;
    for (int i = b.size(); i > 0;) back.push_back(i = b.previous(i));
    CHECK(back == std::vector<int>{11, 9, 4, 2, 0});
}

TEST_CASE("flags are pairs counted from the left") {
    const auto b = with(U"\U0001F1F9\U0001F1FC\U0001F1EF\U0001F1F5");       // two flags
    CHECK(b.next(0) == 2);
    CHECK(b.next(2) == 4);
    CHECK(b.previous(4) == 2);
    CHECK(b.previous(2) == 0);
}

TEST_CASE("words") {
    const auto b = with(U"kick drum, 你好 808");
    //                    0    5   9  11   14
    CHECK(b.nextWordStart(0) == 5);
    CHECK(b.nextWordStart(5) == 9);              // the comma stands for itself
    CHECK(b.nextWordStart(9) == 11);
    CHECK(b.nextWordStart(11) == 14);
    CHECK(b.nextWordStart(17) == 17);
    CHECK(b.nextWordEnd(0) == 4);
    CHECK(b.nextWordEnd(4) == 9);
    CHECK(b.previousWord(17) == 14);
    CHECK(b.previousWord(14) == 11);
    CHECK(b.previousWord(11) == 9);
    CHECK(b.previousWord(5) == 0);
    CHECK(b.wordAt(6) == std::pair{5, 9});
    CHECK(b.wordAt(12) == std::pair{11, 13});
    CHECK(b.wordAt(17) == std::pair{14, 17});    // behind the end: the last one
    CHECK(with(U"").wordAt(3) == std::pair{0, 0});
}

TEST_CASE("lines") {
    const auto b = with(U"one\n\nthree");
    CHECK(b.lineStart(2) == 0);
    CHECK(b.lineEnd(1) == 3);
    CHECK(b.lineStart(4) == 4);
    CHECK(b.lineEnd(4) == 4);
    CHECK(b.lineStart(99) == 5);
    CHECK(b.lineEnd(6) == 10);
}

TEST_CASE("undo goes word by word") {
    EditBuffer b;
    type(b, U"soft kick");
    CHECK(b.undo());
    CHECK(b.text() == U"soft ");
    CHECK(b.undo());
    CHECK(b.text().empty());
    CHECK_FALSE(b.undo());
    CHECK(b.redo());
    CHECK(b.redo());
    CHECK(b.text() == U"soft kick");
    CHECK(b.caret() == 9);
    CHECK_FALSE(b.redo());
}

TEST_CASE("a moved caret, a deletion and a paste begin a new step") {
    EditBuffer b;
    type(b, U"abc");
    b.moveTo(1, false);
    type(b, U"X");
    CHECK(b.text() == U"aXbc");
    b.undo();
    CHECK(b.text() == U"abc");
    CHECK(b.caret() == 1);                       // back where it was

    b.moveTo(3, false);
    type(b, U"de");
    backspace(b);
    backspace(b);
    backspace(b);
    CHECK(b.text() == U"ab");
    b.undo();
    CHECK(b.text() == U"abcde");                 // the three deletions are one step
    b.replace(5, 5, U" pasted", Kind::other);
    type(b, U"!");
    b.undo();
    CHECK(b.text() == U"abcde pasted");
    b.undo();
    CHECK(b.text() == U"abcde");
}

TEST_CASE("typing over a selection brings it back with undo") {
    auto b = with(U"lead bass");
    b.select(0, 4);
    type(b, U"new");
    CHECK(b.text() == U"new bass");
    b.undo();
    CHECK(b.text() == U"lead bass");
    CHECK(b.selected() == U"lead");
}

TEST_CASE("something new forgets what was undone") {
    EditBuffer b;
    type(b, U"a b");
    b.undo();
    CHECK(b.canRedo());
    type(b, U"c");
    CHECK_FALSE(b.canRedo());
    CHECK(b.text() == U"a c");
    b.reset(U"other");
    CHECK_FALSE(b.canUndo());
}

TEST_CASE("a composed word is one step, however often it was rewritten") {
    auto b = with(U"鼓");
    // What an input method does for "ni hao" -> 你好
    b.replace(1, 1, U"n", Kind::typing);
    b.openComposition();
    b.replace(1, 2, U"ni", Kind::typing);
    b.replace(1, 3, U"ni h", Kind::typing);
    b.replace(1, 5, U"你好", Kind::typing);
    b.closeComposition();
    CHECK(b.text() == U"鼓你好");
    b.undo();
    CHECK(b.text() == U"鼓");
    b.redo();
    CHECK(b.text() == U"鼓你好");
}

TEST_CASE("a cancelled composition leaves nothing to undo") {
    auto b = with(U"鼓");
    b.replace(1, 1, U"n", Kind::typing);
    b.openComposition();
    b.replace(1, 2, U"", Kind::typing);
    b.closeComposition();
    CHECK(b.text() == U"鼓");
    CHECK_FALSE(b.canUndo());
}

TEST_CASE("the text may be a part of itself") {
    auto b = with(U"abcdef");
    b.replace(0, 0, b.slice(2, 5));
    CHECK(b.text() == U"cdeabcdef");
}

TEST_CASE("the history has an end") {
    EditBuffer b;
    for (int i = 0; i < 1000; ++i) b.replace(b.size(), b.size(), U"x", Kind::other);
    int n = 0;
    while (b.undo()) ++n;
    CHECK(n == 300);
    CHECK(b.size() == 700);
    while (b.redo()) {}
    CHECK(b.size() == 1000);
}
