#include "Rig.h"

#include <cmath>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

using Range = juce::Range<int>;
using Selection = std::pair<int, int>;
using Texts = std::vector<std::string>;

#if JUCE_MAC
constexpr int kWord = juce::ModifierKeys::altModifier;
#else
constexpr int kWord = juce::ModifierKeys::ctrlModifier;
#endif
constexpr int kCmd = juce::ModifierKeys::commandModifier, kExtend = juce::ModifierKeys::shiftModifier;

// What a box tells, in order.
struct Diary {
    explicit Diary(TextBox& b) {
        b.onChange = [this](const std::string& t) { changes.push_back(t); };
        b.onCommit = [this](const std::string& t) { commits.push_back(t); };
        b.onCancel = [this] { ++cancels; };
    }
    Texts changes, commits;
    int cancels = 0;
};

TextField& field(Rig& r, const std::string& text = {}, int width = 200) {
    auto& f = r.add<TextField>(100, 100, width, 26, Caption{"Name", "名称"});
    f.setText(text);
    return f;
}

TextArea& area(Rig& r, const std::string& text = {}, int width = 200, int height = 80) {
    auto& a = r.add<TextArea>(100, 100, width, height, Caption{"Write something", "写点什么"});
    a.setText(text);
    return a;
}

// Where a character begins, in the view.
juce::Point<float> placeOf(const TextBox& b, int index) { return b.getCaretRectangleForCharIndex(index).toFloat().getCentre().withX(static_cast<float>(b.getCaretRectangleForCharIndex(index).getX()) + 0.6f); }

// The calls JUCE makes for an input method. macOS keeps the marked text as a range of its own, Windows
// selects it in between; both end up here in the same way.
struct InputMethod {
    explicit InputMethod(TextBox& b) : target(b) {}
    void compose(const std::string& text) {
        put(text);
        target.setTemporaryUnderlining({Range(from, from + length)});
        target.setHighlightedRegion(Range::emptyRange(from + length));
    }
    void accept(const std::string& text) {
        put(text);
        target.setTemporaryUnderlining({});
        from = -1;
        length = 0;
    }
    void put(const std::string& text) {
        const auto s = toJuce(text);
        if (from < 0) {
            from = target.getHighlightedRegion().getStart();
            length = target.getHighlightedRegion().getLength();
        }
        target.setHighlightedRegion({from, from + length});
        target.insertTextAtCaret(s);
        length = s.length();
    }
    juce::TextInputTarget& target;
    int from = -1, length = 0;
};

}  // namespace

// ---------------------------------------------------------------------------------------- typing
TEST_CASE("typing, Return and the callbacks") {
    Rig r;
    auto& f = field(r, "Lead");
    Diary d(f);
    f.startTyping();
    CHECK(f.hasFocus());
    CHECK(f.selection() == Selection{0, 4});
    r.type("Bass");
    CHECK(f.text() == "Bass");
    CHECK(d.changes == Texts{"B", "Ba", "Bas", "Bass"});
    CHECK(d.commits.empty());
    CHECK(r.key(juce::KeyPress::returnKey));
    CHECK(d.commits == Texts{"Bass"});
    CHECK_FALSE(f.hasFocus());
    r.run(0.1);
    CHECK(d.commits.size() == 1);                // leaving does not commit it again
}

TEST_CASE("Return commits an unchanged text, leaving does not") {
    Rig r;
    auto& f = field(r, "Lead");
    Diary d(f);
    f.startTyping();
    r.key(juce::KeyPress::returnKey);
    CHECK(d.commits == Texts{"Lead"});
    f.startTyping();
    f.leaveFocus();
    r.run(0.1);
    CHECK(d.commits.size() == 1);
    f.startTyping();
    r.type("X");
    f.leaveFocus();
    r.run(0.1);
    CHECK(d.commits == Texts{"Lead", "X"});
}

TEST_CASE("Esc brings the old text back") {
    Rig r;
    auto& f = field(r, "Lead");
    Diary d(f);
    f.startTyping();
    r.type("nonsense");
    CHECK(r.key(juce::KeyPress::escapeKey));
    CHECK(f.text() == "Lead");
    CHECK(d.cancels == 1);
    CHECK(d.commits.empty());
    CHECK(d.changes.back() == "Lead");
    CHECK_FALSE(f.hasFocus());
    r.run(0.1);
    CHECK(d.commits.empty());
}

TEST_CASE("a click elsewhere commits") {
    Rig r;
    auto& f = field(r, "Lead");
    auto& other = r.add<Button>(400, 100, 60, 26, Caption{"Save"});
    Diary d(f);
    std::string saved;
    other.onClick = [&] { saved = d.commits.empty() ? "nothing" : d.commits.back(); };
    r.click(f);
    CHECK(f.hasFocus());
    f.selectAll();
    r.type("Pad");
    r.click(other);
    CHECK(saved == "Pad");                       // it is in the song before the button does its work
    r.run(0.1);
    CHECK(d.commits.size() == 1);
    CHECK_FALSE(f.hasFocus());
}

TEST_CASE("a shortcut commits what has been typed") {
    Rig r;
    auto& f = field(r);
    Diary d(f);
    f.startTyping();
    r.type("Pad");
    CHECK_FALSE(r.key('S', kCmd));               // Save: for the main view
    CHECK(d.commits == Texts{"Pad"});
    CHECK(f.hasFocus());
    CHECK(r.root.keys.size() == 1);
}

TEST_CASE("text from outside") {
    Rig r;
    auto& f = field(r, "Lead");
    Diary d(f);
    f.setText("Piano");
    CHECK(f.text() == "Piano");
    f.startTyping();
    r.type("Str");
    f.setText("Renamed by the AI");              // does not tear the text out of the user's hands
    CHECK(f.text() == "Str");
    r.key(juce::KeyPress::escapeKey);
    CHECK(f.text() == "Renamed by the AI");
    CHECK(d.changes == Texts{"S", "St", "Str", "Renamed by the AI"});

    f.startTyping();                             // nothing typed yet: takes it at once
    f.setText("Again");
    CHECK(f.text() == "Again");
}

TEST_CASE("read only and disabled fields") {
    Rig r;
    auto& f = field(r, "License");
    Diary d(f);
    f.setReadOnly(true);
    f.startTyping();
    r.type("x");
    r.key(juce::KeyPress::backspaceKey);
    r.copied = "new";
    r.key('V', kCmd);
    r.key('X', kCmd);
    f.insertTextAtCaret("x");
    CHECK(f.text() == "License");
    r.key('C', kCmd);
    CHECK(r.copied == "License");
    CHECK_FALSE(f.isTextInputActive());

    f.setReadOnly(false);
    f.leaveFocus();
    f.setEnabled(false);
    r.click(f);
    CHECK_FALSE(f.hasFocus());
    CHECK(d.changes.empty());
}

TEST_CASE("only what is wanted") {
    Rig r;
    auto& f = field(r);
    f.accepts = [](char32_t c) { return c >= U'0' && c <= U'9'; };
    f.maxLength = 5;
    f.startTyping();
    r.type("1a2b3");
    CHECK(f.text() == "123");
    r.copied = "4 5\n6 7";
    r.key('V', kCmd);
    CHECK(f.text() == "12345");
    f.selectAll();
    r.type("9");
    CHECK(f.text() == "9");

    auto& g = field(r);
    g.startTyping();
    r.copied = "two\r\nlines\tand\x01 a tab";
    r.key('V', kCmd);
    CHECK(g.text() == "two lines and a tab");    // one line stays one line
}

TEST_CASE("keys that a list below the field wants") {
    Rig r;
    auto& f = field(r);
    int down = 0;
    f.onKey = [&](const juce::KeyPress& k) { return k.isKeyCode(juce::KeyPress::downKey) && ++down > 0; };
    f.startTyping();
    r.type("ab");
    f.select(0, 0);
    CHECK(r.key(juce::KeyPress::downKey));
    CHECK(down == 1);
    CHECK(f.caret() == 0);
}

// ---------------------------------------------------------------------------------------- caret
TEST_CASE("the caret moves by characters and by words") {
    Rig r;
    auto& f = field(r, "Deep sub bass", 300);
    f.startTyping(false);
    CHECK(f.caret() == 13);
    r.key(juce::KeyPress::leftKey);
    CHECK(f.caret() == 12);
    r.key(juce::KeyPress::leftKey, kWord);
    CHECK(f.caret() == 9);
    r.key(juce::KeyPress::leftKey, kWord | kExtend);
    CHECK(f.selection() == Selection{5, 9});
    CHECK(f.caret() == 5);
    r.key(juce::KeyPress::rightKey);             // a selection collapses to its end
    CHECK(f.selection() == Selection{9, 9});
    r.key(juce::KeyPress::homeKey);
    CHECK(f.caret() == 0);
    r.key(juce::KeyPress::rightKey, kWord);
#if JUCE_MAC
    CHECK(f.caret() == 4);
#else
    CHECK(f.caret() == 5);
#endif
    r.key(juce::KeyPress::endKey, kExtend);
    CHECK(f.selection().second == 13);
    r.key('A', kCmd);
    CHECK(f.selection() == Selection{0, 13});
}

TEST_CASE("erasing") {
    Rig r;
    auto& f = field(r, "one two three", 300);
    f.startTyping(false);
    r.key(juce::KeyPress::backspaceKey);
    CHECK(f.text() == "one two thre");
    r.key(juce::KeyPress::backspaceKey, kWord);
    CHECK(f.text() == "one two ");
    r.key(juce::KeyPress::homeKey);
    r.key(juce::KeyPress::deleteKey);
    CHECK(f.text() == "ne two ");
    r.key(juce::KeyPress::deleteKey, kWord);
    CHECK(f.text() == " two ");
    f.select(1, 4);
    r.key(juce::KeyPress::deleteKey);
    CHECK(f.text() == "  ");
    f.select(0, 0);
    r.key(juce::KeyPress::backspaceKey);         // nothing before it
    CHECK(f.text() == "  ");
}

TEST_CASE("the mouse places the caret and selects") {
    Rig r;
    auto& f = field(r, "Deep sub bass", 300);
    const auto at = [&](int i) { return placeOf(f, i); };
    r.click(f, at(5).x, at(5).y);
    CHECK(f.hasFocus());
    CHECK(f.caret() == 5);
    r.press(f, at(5).x, at(5).y);
    r.drag(f, at(8).x, at(8).y);
    CHECK(f.selection() == Selection{5, 8});
    r.drag(f, at(2).x, at(2).y);
    CHECK(f.selection() == Selection{2, 5});
    r.release(f, at(2).x, at(2).y);
    r.click(f, at(9).x, at(9).y, kShift);        // from where the last click was
    CHECK(f.selection() == Selection{5, 9});

    r.press(f, at(6).x, at(6).y, {}, 2);
    CHECK(f.selection() == Selection{5, 8});
    r.drag(f, at(11).x, at(11).y);               // whole words
    CHECK(f.selection() == Selection{5, 13});
    r.drag(f, at(1).x, at(1).y);
    CHECK(f.selection() == Selection{0, 8});
    r.release(f, at(1).x, at(1).y);
    r.click(f, at(6).x, at(6).y, {}, 3);
    CHECK(f.selection() == Selection{0, 13});
}

TEST_CASE("a long line scrolls with the caret") {
    Rig r;
    auto& f = field(r, "The quick brown fox jumps over the lazy dog", 120);
    f.startTyping(false);
    r.settle();
    auto end = f.getCaretRectangleForCharIndex(43);
    CHECK(end.getRight() <= 120);
    CHECK(end.getX() > 60);
    r.key(juce::KeyPress::homeKey);
    r.settle();
    CHECK(f.getCaretRectangleForCharIndex(0).getX() < 12);
    CHECK(f.getCaretRectangleForCharIndex(43).getX() > 120);
    r.key(juce::KeyPress::endKey);
    f.leaveFocus();
    r.settle();
    f.setText("Somebody else wrote this rather long line");
    r.settle();
    CHECK(f.getCaretRectangleForCharIndex(0).getX() < 12);      // unattended text shows its beginning
}

TEST_CASE("dragging past the edge scrolls on") {
    Rig r;
    auto& f = field(r, "The quick brown fox jumps over the lazy dog", 120);
    r.press(f, 10, 13);
    r.drag(f, 160, 13);
    const int before = f.caret();
    r.run(1.0);
    CHECK(f.caret() > before + 5);
    r.run(3.0);
    CHECK(f.selection() == Selection{0, 43});
    r.release(f, 160, 13);
    r.settle();
    CHECK(r.isIdle());
}

// ------------------------------------------------------------------------------ clipboard and undo
TEST_CASE("clipboard") {
    Rig r;
    auto& f = field(r, "副歌 Chorus", 300);
    Diary d(f);
    f.startTyping();
    r.key('C', kCmd);
    CHECK(r.copied == "副歌 Chorus");
    f.select(0, 3);
    r.key('X', kCmd);
    CHECK(r.copied == "副歌 ");
    CHECK(f.text() == "Chorus");
    r.key(juce::KeyPress::endKey);
    r.key('V', kCmd);
    CHECK(f.text() == "Chorus副歌 ");
    f.select(2, 2);
    r.key('C', kCmd);                            // nothing selected: keeps what is there
    CHECK(r.copied == "副歌 ");
    r.copied.clear();
    r.key('V', kCmd);
    CHECK(f.text() == "Chorus副歌 ");
    CHECK(d.changes.size() == 2);
}

TEST_CASE("undo inside of the field") {
    Rig r;
    auto& f = field(r, "Lead", 300);
    Diary d(f);
    f.startTyping(false);
    r.type("er one");
    r.copied = "!!";
    r.key('V', kCmd);
    CHECK(f.text() == "Leader one!!");
    r.key('Z', kCmd);
    CHECK(f.text() == "Leader one");
    r.key('Z', kCmd);
    CHECK(f.text() == "Leader ");                // word by word
    r.key('Z', kCmd);
    CHECK(f.text() == "Lead");
    r.key('Z', kCmd);
    CHECK(f.text() == "Lead");
    r.key('Z', kCmd | kExtend);
    r.key('Z', kCmd | kExtend);
    CHECK(f.text() == "Leader one");
    r.key('Y', kCmd);
    CHECK(f.text() == "Leader one!!");
    CHECK(d.changes.back() == "Leader one!!");
}

TEST_CASE("the menu of a field") {
    Rig r;
    auto& f = field(r, "Deep bass", 300);
    r.click(f, placeOf(f, 2).x, 13, kRight);
    CHECK(f.hasFocus());
    CHECK(f.caret() == 2);
    r.overlay.choose("Select all");
    CHECK(f.selection() == Selection{0, 9});
    r.click(f, placeOf(f, 2).x, 13, kRight);     // on the selection: it stays
    CHECK(f.selection() == Selection{0, 9});
    r.overlay.choose("Cut");
    CHECK(f.isEmpty());
    CHECK(r.copied == "Deep bass");
    r.click(f, 20, 13, kRight);
    r.overlay.choose("Paste");
    CHECK(f.text() == "Deep bass");
    r.click(f, 20, 13, kRight);
    r.overlay.choose("Undo");
    CHECK(f.isEmpty());
}

TEST_CASE("the open menu is not the end of typing") {
    Rig r;
    auto& f = field(r, "Deep bass", 300);
    Diary d(f);
    f.startTyping();
    r.type("Sub");
    r.click(f, 20, 13, kRight);
    r.overlay.takeFocus();                       // as a menu does that takes the keys
    r.run(0.2);
    CHECK(d.commits.empty());
    r.overlay.choose("Select all");
    CHECK(f.hasFocus());
    r.run(0.2);
    CHECK(d.commits.empty());
    r.click(f, 20, 13, kRight);
    r.overlay.takeFocus();
    r.overlay.close();                           // closed by a click into the void
    r.run(0.2);
    CHECK(d.commits == Texts{"Sub"});
}

TEST_CASE("passwords") {
    Rig r;
    auto& f = field(r);
    Diary d(f);
    f.setPassword(true);
    f.startTyping();
    r.type("open sesame");
    CHECK(f.text() == "open sesame");
    CHECK(d.changes.back() == "open sesame");
    CHECK(f.getTextInRange({0, 4}) == juce::String::fromUTF8("\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2\xE2\x80\xA2"));
    r.copied = "before";
    r.key('A', kCmd);
    r.key('C', kCmd);
    r.key('X', kCmd);
    CHECK(r.copied == "before");
    CHECK(f.text() == "open sesame");
    r.key(juce::KeyPress::homeKey);
    r.key(juce::KeyPress::rightKey, kWord);      // tells nothing about its words
    CHECK(f.caret() == 11);
    r.click(f, 30, 13, {}, 2);
    CHECK(f.selection() == Selection{0, 11});
    r.picture();
}

// --------------------------------------------------------------------------------- input methods
TEST_CASE("Chinese through an input method") {
    Rig r;
    auto& f = field(r, "Bass ", 300);
    f.startTyping(false);
    InputMethod ime(f);
    ime.compose("n");
    CHECK(f.isComposing());
    CHECK(f.text() == "Bass ");                  // a word in the making is not part of the text
    Diary d(f);
    ime.compose("ni");
    ime.compose("ni'hao");
    CHECK(f.getTotalNumChars() == 11);
    CHECK(f.getTextInRange({5, 11}) == "ni'hao");
    CHECK(f.caret() == 11);
    CHECK(d.changes.empty());
    r.picture();
    ime.accept("你好");
    CHECK_FALSE(f.isComposing());
    CHECK(f.text() == "Bass 你好");
    CHECK(f.caret() == 7);
    CHECK(d.changes == Texts{"Bass 你好"});
    r.key('Z', kCmd);                            // the whole word at once
    CHECK(f.text() == "Bass ");
    r.key('Z', kCmd | kExtend);
    CHECK(f.text() == "Bass 你好");
}

TEST_CASE("an input method replaces the selection") {
    Rig r;
    auto& f = field(r, "Lead one", 300);
    f.startTyping(false);
    f.select(0, 4);
    InputMethod ime(f);
    ime.compose("zhu");
    CHECK(f.text() == " one");
    ime.compose("zhu xuan");
    ime.accept("主旋");
    CHECK(f.text() == "主旋 one");
    ime.compose("lv");
    ime.accept("律");
    CHECK(f.text() == "主旋律 one");
    r.key('Z', kCmd);
    r.key('Z', kCmd);
    CHECK(f.text() == "Lead one");
}

TEST_CASE("giving up a composition leaves nothing behind") {
    Rig r;
    auto& f = field(r, "Bass", 300);
    f.startTyping(false);
    InputMethod ime(f);
    ime.compose("x");
    Diary d(f);
    ime.compose("xi");
    ime.accept("");                              // Esc inside of the input method
    CHECK(f.text() == "Bass");
    r.key(juce::KeyPress::returnKey);
    CHECK(d.commits == Texts{"Bass"});
}

TEST_CASE("limits hold for input methods as well") {
    Rig r;
    auto& f = field(r, {}, 300);
    f.maxLength = 3;
    f.accepts = [](char32_t c) { return c != U'！'; };
    f.startTyping();
    InputMethod ime(f);
    ime.compose("w");
    ime.compose("wo ai ni");                     // longer than allowed, but not text yet
    CHECK(f.getTotalNumChars() == 8);
    ime.accept("我爱你啊！");
    CHECK(f.text() == "我爱你");
    CHECK(f.caret() == 3);
}

TEST_CASE("leaving in the middle of a word keeps what is visible") {
    Rig r;
    auto& f = field(r, {}, 300);
    f.startTyping();
    InputMethod ime(f);
    ime.compose("n");
    Diary d(f);
    ime.compose("ni");
    auto& other = r.add<Button>(500, 100, 60, 26, Caption{"Other"});
    r.click(other);
    r.run(0.1);
    CHECK(f.text() == "ni");
    CHECK(d.commits == Texts{"ni"});
    CHECK_FALSE(f.isComposing());
}

TEST_CASE("where the candidates of the input method appear") {
    Rig r;
    auto& f = field(r, "Bass 你好", 300);
    f.startTyping(false);
    const auto first = f.getCaretRectangleForCharIndex(5), last = f.getCaretRectangleForCharIndex(7);
    CHECK(first.getX() > 30);
    CHECK(last.getX() > first.getX() + 20);
    CHECK(first.getY() >= 0);
    CHECK(first.getBottom() <= 26);
    CHECK(f.getCharIndexForPoint(last.getCentre()) == 7);
    CHECK(f.getCharIndexForPoint({-50, 13}) == 0);
    const auto bounds = f.getTextBounds({5, 7});
    REQUIRE(bounds.getNumRectangles() == 1);
    CHECK(bounds.getRectangle(0).getX() == first.getX());

    auto& a = area(r, "The quick brown fox jumps over the lazy dog", 120, 80);
    CHECK(a.getTextBounds({0, 43}).getNumRectangles() >= 3);
}

TEST_CASE("text that arrives as a whole") {
    Rig r;
    auto& f = field(r);
    Diary d(f);
    f.startTyping();
    r.input.type("新的贝斯");                    // InputSimulator, dictation, the emoji panel
    CHECK(f.text() == "新的贝斯");
    CHECK(d.changes == Texts{"新的贝斯"});
    r.input.type("🎹");
    CHECK(f.text() == "新的贝斯🎹");
    CHECK(f.caret() == 5);
    r.key(juce::KeyPress::backspaceKey);
    CHECK(f.text() == "新的贝斯");
}

TEST_CASE("characters in two halves") {
    Rig r;
    auto& f = field(r);
    f.startTyping();
    // The note in a clef, U+1D11E, the way Windows sends it.
    r.key('?', 0, 0xD834);
    CHECK(f.isEmpty());
    r.key('?', 0, 0xDD1E);
    CHECK(f.text() == "\xF0\x9D\x84\x9E");
    CHECK(f.caret() == 1);
}

// ------------------------------------------------------------------------------------ search field
TEST_CASE("a search field clears first and leaves second") {
    Rig r;
    auto& s = r.add<SearchField>(100, 100, 200, 26);
    Diary d(s);
    s.startTyping();
    r.type("kick");
    r.settle();
    CHECK(r.key(juce::KeyPress::escapeKey));
    CHECK(s.isEmpty());
    CHECK(s.hasFocus());
    CHECK(d.changes.back().empty());
    CHECK(d.cancels == 0);
    r.key(juce::KeyPress::escapeKey);
    CHECK_FALSE(s.hasFocus());
    CHECK(d.cancels == 1);

    s.startTyping();
    r.type("snare");
    r.settle();
    r.click(s, 200 - 13, 13);                    // the little cross
    CHECK(s.isEmpty());
    CHECK(s.hasFocus());
    CHECK(d.changes.back().empty());
    r.settle();
    r.click(s, 200 - 13, 13);                    // gone, this is the field
    CHECK(s.hasFocus());
}

// --------------------------------------------------------------------------------------- text area
TEST_CASE("several lines") {
    Rig r;
    auto& a = area(r, {}, 300, 100);
    Diary d(a);
    a.startTyping();
    r.type("Make it");
    CHECK(r.key(juce::KeyPress::returnKey));
    r.type("softer");
    CHECK(a.text() == "Make it\nsofter");
    CHECK(d.commits.empty());
    CHECK(r.key(juce::KeyPress::returnKey, kCmd));
    CHECK(d.commits == Texts{"Make it\nsofter"});

    a.returnCommits = true;                      // a chat box
    a.startTyping();
    r.type("Hi");
    CHECK(r.key(juce::KeyPress::returnKey, kExtend));
    r.type("there");
    r.key(juce::KeyPress::returnKey);
    CHECK(d.commits.back() == "Hi\nthere");
}

TEST_CASE("rows break at words and between Chinese characters") {
    Rig r;
    auto& a = area(r, "The quick brown fox jumps over the lazy dog", 120, 200);
    a.startTyping(false);
    r.settle();
    const int row = a.getCaretRectangleForCharIndex(0).getY();
    std::vector<int> starts;
    for (int i = 0, y = row - 1; i < 43; ++i)
        if (const int now = a.getCaretRectangleForCharIndex(i).getY(); now > y) {
            starts.push_back(i);
            y = now;
        }
    REQUIRE(starts.size() >= 3);
    for (const int s : starts) CHECK((s == 0 || a.text()[static_cast<std::size_t>(s - 1)] == ' '));

    a.leaveFocus();
    a.setText("把选中的音符在时间和力度上稍微打散，听起来更像人弹的。");
    CHECK(a.idealHeight() > 40);
    // No row begins with a comma or a full stop.
    int y = -1;
    for (int i = 0; i < a.getTotalNumChars(); ++i)
        if (const int now = a.getCaretRectangleForCharIndex(i).getY(); now > y) {
            y = now;
            const auto first = a.getTextInRange({i, i + 1});
            CHECK((first != juce::String::fromUTF8("，") && first != juce::String::fromUTF8("。")));
        }
}

TEST_CASE("up and down keep their column") {
    Rig r;
    auto& a = area(r, "a long first line\nshort\nanother long line", 300, 100);
    a.startTyping(false);
    a.select(12, 12);
    r.key(juce::KeyPress::downKey);
    CHECK(a.caret() == 18 + 5);                  // the end of the short one
    r.key(juce::KeyPress::downKey);
    const int below = a.caret() - 24;
    CHECK(std::abs(below - 12) <= 3);            // about the same place
    r.key(juce::KeyPress::upKey);
    r.key(juce::KeyPress::upKey);
    CHECK(a.caret() == 12);
    r.key(juce::KeyPress::upKey);
    CHECK(a.caret() == 0);
    r.key(juce::KeyPress::downKey, kExtend);
    CHECK(a.selection() == Selection{0, 18});
    a.select(20, 20);
    r.key(juce::KeyPress::homeKey);
    CHECK(a.caret() == 18);
    r.key(juce::KeyPress::endKey);
    CHECK(a.caret() == 23);
}

TEST_CASE("the end of a wrapped row and the start of the next are different places") {
    Rig r;
    auto& a = area(r, "The quick brown fox jumps over the lazy dog", 120, 200);
    a.startTyping(false);
    a.select(0, 0);
    r.key(juce::KeyPress::endKey);
    const int end = a.caret();
    CHECK(end > 5);
    CHECK(end < 25);
    CHECK(a.getCaretRectangleForCharIndex(end).getY() == a.getCaretRectangleForCharIndex(0).getY());
    r.key(juce::KeyPress::homeKey);
    CHECK(a.caret() == 0);
    a.select(end, end);
    CHECK(a.getCaretRectangleForCharIndex(end).getY() > a.getCaretRectangleForCharIndex(0).getY());
    r.key(juce::KeyPress::homeKey);
    CHECK(a.caret() == end);
}

TEST_CASE("an area grows with its text and scrolls beyond that") {
    Rig r;
    auto& a = area(r, "one", 200, 40);
    const int one = a.idealHeight();
    CHECK(a.idealHeight(3) > one + 20);
    a.setText("one\ntwo\nthree\nfour\nfive\nsix");
    CHECK(a.idealHeight() > a.idealHeight(1, 3));
    CHECK(a.idealHeight(1, 3) == a.idealHeight(3, 3));
    a.setSize(200, a.idealHeight(1, 3));
    a.startTyping(false);
    r.settle();
    auto last = a.getCaretRectangleForCharIndex(a.getTotalNumChars());
    CHECK(last.getY() >= 0);
    CHECK(last.getBottom() <= a.getHeight());
    r.wheel(a, 50, 20, 3.0f);
    r.settle();
    CHECK(a.getCaretRectangleForCharIndex(0).getY() >= 0);
    CHECK(a.getCaretRectangleForCharIndex(a.getTotalNumChars()).getY() > a.getHeight());
    CHECK(r.root.wheels == 0);
    CHECK(r.isIdle());
}

TEST_CASE("a page inside of a scrolled page gets the wheel only when it needs it") {
    Rig r;
    auto& a = area(r, "one", 200, 60);
    r.wheel(a, 50, 20, -1.0f);
    CHECK(r.root.wheels == 1);
    a.setText("one\ntwo\nthree\nfour\nfive\nsix");
    r.settle();
    r.wheel(a, 50, 20, -1.0f);
    CHECK(r.root.wheels == 1);
}
