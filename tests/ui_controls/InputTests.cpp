// The simulated keyboard, as scripts and AIs use it: what a key is called.
#include "Rig.h"

#include <string>
#include <utility>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

class Listener final : public View {
public:
    using View::View;
    bool keyPressed(const juce::KeyPress& key) override {
        last = key;
        ++count;
        return true;
    }
    juce::KeyPress last;
    int count = 0;
};

}  // namespace

TEST_CASE("simulated keys have the names that people give them") {
    Rig r;
    auto& listener = r.add<Listener>(0, 0, 100, 100);
    r.ui.focused = &listener;
    InputSimulator input(r.ui, r.root);
    const auto press = [&](const std::string& name) { return input.run(Json{{"type", "key"}, {"key", name}}); };
    const std::pair<const char*, int> names[] = {{"escape", juce::KeyPress::escapeKey}, {"esc", juce::KeyPress::escapeKey}, {"Enter", juce::KeyPress::returnKey}, {"return", juce::KeyPress::returnKey}, {"space", juce::KeyPress::spaceKey},
                                                 {"tab", juce::KeyPress::tabKey}, {"del", juce::KeyPress::deleteKey}, {"left", juce::KeyPress::leftKey}, {"cursor left", juce::KeyPress::leftKey}, {"page up", juce::KeyPress::pageUpKey},
                                                 {"f5", juce::KeyPress::F5Key}, {"f12", juce::KeyPress::F12Key}, {"a", 'A'}, {"/", '/'}, {"+", '+'}, {"0", '0'}};
    for (const auto& [name, code] : names) {
        INFO(name);
        REQUIRE(press(name).ok());
        CHECK(listener.last.getKeyCode() == code);
        CHECK_FALSE(listener.last.getModifiers().isAnyModifierKeyDown());
    }
    REQUIRE(press("ctrl+shift+z").ok());
    CHECK(listener.last == juce::KeyPress('Z', juce::ModifierKeys::commandModifier | juce::ModifierKeys::shiftModifier, 0));
    REQUIRE(press("ctrl++").ok());
    CHECK(listener.last == juce::KeyPress('+', juce::ModifierKeys::commandModifier, 0));
    REQUIRE(press("alt + right").ok());
    CHECK(listener.last == juce::KeyPress(juce::KeyPress::rightKey, juce::ModifierKeys::altModifier, 0));

    // A name that nobody knows presses nothing, instead of its last letter.
    const int before = listener.count;
    for (const char* name : {"escap", "ctrl+entr", "banana", ""}) {
        INFO(name);
        CHECK_FALSE(press(name).ok());
    }
    CHECK(listener.count == before);
}
