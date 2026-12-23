#include "ui/Input.h"

#include <optional>
#include <utility>

namespace bitlody::ui {

namespace {

// "ctrl+shift+z", "escape", "esc", "numpad 1". Ctrl is the Command key on a Mac; the real one is called "control".
std::optional<juce::KeyPress> keyFrom(const std::string& text) {
    static constexpr std::pair<const char*, const char*> kOtherNames[] = {{"esc", "escape"},     {"enter", "return"},       {"space", "spacebar"}, {"del", "delete"},        {"ins", "insert"},   {"left", "cursor left"},
                                                                          {"right", "cursor right"}, {"up", "cursor up"}, {"down", "cursor down"}, {"pageup", "page up"}, {"pagedown", "page down"}};
    const juce::String all = toJuce(text).toLowerCase().trim();
    juce::String name = all.contains("numpad ") ? all.fromLastOccurrenceOf("numpad ", true, false) : all.endsWithChar('+') ? juce::String("+") : all.fromLastOccurrenceOf("+", false, false).trim();
    const juce::String before = all.dropLastCharacters(name.length());
    auto mods = parseModifiers(before.toStdString());
    if (before.contains("control")) mods = mods.withFlags(juce::ModifierKeys::ctrlModifier);
    for (const auto& [other, real] : kOtherNames)
        if (name == other) {
            name = real;
            break;
        }
    const int last = static_cast<int>(juce::CharacterFunctions::toUpperCase(name.getLastCharacter()));
    if (name.length() == 1) return juce::KeyPress(last, mods, 0);
    const int code = juce::KeyPress::createFromDescription(name).getKeyCode();
    if (code == last) return std::nullopt;                  // JUCE takes the last letter of a name that it does not know
    return juce::KeyPress(code, mods, 0);
}

}  // namespace

juce::ModifierKeys parseModifiers(const std::string& text) {
    const juce::String s = toJuce(text).toLowerCase();
    int flags = 0;
    if (s.contains("shift")) flags |= juce::ModifierKeys::shiftModifier;
    if (s.contains("alt") || s.contains("option")) flags |= juce::ModifierKeys::altModifier;
    if (s.contains("ctrl") || s.contains("cmd") || s.contains("command")) flags |= juce::ModifierKeys::commandModifier;
    if (s.contains("right")) flags |= juce::ModifierKeys::rightButtonModifier;
    if (s.contains("middle")) flags |= juce::ModifierKeys::middleButtonModifier;
    return juce::ModifierKeys(flags);
}

juce::Component* InputSimulator::at(float x, float y) const {
    return root_.getComponentAt(juce::Point<int>(static_cast<int>(std::floor(x)), static_cast<int>(std::floor(y))));
}

juce::MouseEvent InputSimulator::make(juce::Component& target, float x, float y, juce::ModifierKeys mods, int clicks, bool dragged) const {
    const auto pos = target.getLocalPoint(&root_, juce::Point<float>(x, y));
    const auto down = target.getLocalPoint(&root_, juce::Point<float>(downX_, downY_));
    const auto now = juce::Time::getCurrentTime();
    return juce::MouseEvent(juce::Desktop::getInstance().getMainMouseSource(), pos, mods, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, &target, &target, now, down, now, clicks, dragged);
}

void InputSimulator::move(float x, float y, juce::ModifierKeys mods) {
    auto* target = at(x, y);
    if (ui_.hovered != target) {
        if (auto* old = ui_.hovered.getComponent()) old->mouseExit(make(*old, x, y, mods, 0, false));
        ui_.hovered = target;
        if (target) target->mouseEnter(make(*target, x, y, mods, 0, false));
    }
    if (target) target->mouseMove(make(*target, x, y, mods, 0, false));
    ui_.requestFrame();
}

void InputSimulator::press(float x, float y, juce::ModifierKeys mods, int clicks) {
    move(x, y, mods);
    if (!mods.isAnyMouseButtonDown()) mods = mods.withFlags(juce::ModifierKeys::leftButtonModifier);
    buttons_ = juce::ModifierKeys(mods.getRawFlags() & juce::ModifierKeys::allMouseButtonModifiers);
    captured_ = at(x, y);
    downX_ = x;
    downY_ = y;
    clicks_ = clicks;
    moved_ = false;
    ui_.pressed = captured_;
    if (auto* c = captured_.getComponent()) c->mouseDown(make(*c, x, y, mods, clicks, false));
    ui_.requestFrame();
}

void InputSimulator::drag(float x, float y, juce::ModifierKeys mods) {
    if (std::abs(x - downX_) + std::abs(y - downY_) >= 2.0f) moved_ = true;
    if (auto* c = captured_.getComponent()) c->mouseDrag(make(*c, x, y, mods.withFlags(buttons_.getRawFlags()), clicks_, moved_));
    ui_.requestFrame();
}

void InputSimulator::release(float x, float y, juce::ModifierKeys mods) {
    ui_.pressed = nullptr;
    // As in JUCE, the button is still part of the modifiers during mouseUp.
    if (auto* c = captured_.getComponent()) {
        const auto e = make(*c, x, y, mods.withFlags(buttons_.getRawFlags()), clicks_, moved_);
        c->mouseUp(e);
        if (clicks_ >= 2 && captured_ != nullptr) captured_->mouseDoubleClick(e);
    }
    captured_ = nullptr;
    move(x, y, juce::ModifierKeys(mods.getRawFlags() & ~static_cast<int>(juce::ModifierKeys::allMouseButtonModifiers)));
}

void InputSimulator::click(float x, float y, juce::ModifierKeys mods, int clicks) {
    for (int i = 1; i <= std::max(1, clicks); ++i) {
        press(x, y, mods, i);
        release(x, y, mods);
    }
}

void InputSimulator::wheel(float x, float y, float dx, float dy, juce::ModifierKeys mods) {
    move(x, y, mods);
    juce::MouseWheelDetails d;
    d.deltaX = dx;
    d.deltaY = dy;
    d.isReversed = false;
    d.isSmooth = false;
    d.isInertial = false;
    // Like real wheel events: Component::mouseWheelMove passes them on to the parent by default.
    if (auto* c = at(x, y)) c->mouseWheelMove(make(*c, x, y, mods, 0, false), d);
    ui_.requestFrame();
}

bool InputSimulator::key(const juce::KeyPress& press) {
    juce::Component* c = ui_.focused != nullptr ? ui_.focused.getComponent() : &root_;
    ui_.requestFrame();
    for (; c != nullptr; c = c->getParentComponent()) {
        const juce::Component::SafePointer<juce::Component> alive(c);
        if (c->keyPressed(press)) return true;
        if (alive == nullptr || c == &root_) break;
    }
    return false;
}

void InputSimulator::type(const std::string& utf8) {
    if (auto* target = dynamic_cast<juce::TextInputTarget*>(ui_.focused.getComponent())) target->insertTextAtCaret(toJuce(utf8));
    ui_.requestFrame();
}

View* InputSimulator::findById(const std::string& id) const {
    std::function<View*(juce::Component&)> search = [&](juce::Component& c) -> View* {
        if (auto* v = dynamic_cast<View*>(&c); v && v->id == id && v->isVisible()) return v;
        for (auto* child : c.getChildren())
            if (child->isVisible())
                if (auto* found = search(*child)) return found;
        return nullptr;
    };
    return search(root_);
}

Result<void> InputSimulator::run(const Json& e, const std::function<void()>& between) {
    try {
        const auto type = e.value("type", std::string("click"));
        auto mods = parseModifiers(e.value("mods", std::string()));
        if (const auto button = e.value("button", std::string("left")); button != "left") mods = mods.withFlags(parseModifiers(button).getRawFlags());
        float x = 0, y = 0;
        const auto aim = [&]() -> Result<void> {
            if (const auto t = e.find("target"); t != e.end()) {
                auto* v = findById(t->get<std::string>());
                if (!v) return makeError("not_found", "There is no visible view with the id \"" + t->get<std::string>() + "\".", "ui_layout lists the ids.");
                const auto r = v->areaIn(root_);
                x = r.cx() + e.value("ox", 0.0f);
                y = r.cy() + e.value("oy", 0.0f);
                return {};
            }
            if (!e.contains("x") || !e.contains("y")) return makeError("invalid_params", "x and y (or target) are required");
            x = e.at("x").get<float>();
            y = e.at("y").get<float>();
            return {};
        };

        if (type == "key") {
            const auto text = e.at("key").get<std::string>();
            const auto k = keyFrom(text);
            if (!k) return makeError("invalid_params", "There is no key \"" + text + "\".", "One character, or: escape, return, tab, space, backspace, delete, insert, home, end, page up, page down, left, right, up, down, f1 to f12. In front of it ctrl+, shift+, alt+.");
            key(*k);
            return {};
        }
        if (type == "text") {
            this->type(e.at("text").get<std::string>());
            return {};
        }
        if (type == "drag") {
            const auto& from = e.at("from");
            const auto& to = e.at("to");
            const float x0 = from.at(0).get<float>(), y0 = from.at(1).get<float>(), x1 = to.at(0).get<float>(), y1 = to.at(1).get<float>();
            const int steps = std::clamp(e.value("steps", 8), 1, 200);
            press(x0, y0, mods);
            if (between) between();
            for (int i = 1; i <= steps; ++i) {
                const float t = static_cast<float>(i) / static_cast<float>(steps);
                drag(x0 + (x1 - x0) * t, y0 + (y1 - y0) * t, mods);
                if (between) between();
            }
            if (!e.value("hold", false)) release(x1, y1, mods);
            return {};
        }
        if (auto r = aim(); !r) return r;
        if (type == "click") click(x, y, mods, e.value("count", 1));
        else if (type == "move") { if (captured_ != nullptr) drag(x, y, mods); else move(x, y, mods); }
        else if (type == "down") press(x, y, mods, e.value("count", 1));
        else if (type == "up") release(x, y, mods);
        else if (type == "wheel") wheel(x, y, e.value("dx", 0.0f), e.value("dy", 0.0f), mods);
        else return makeError("invalid_params", "unknown event type \"" + type + "\"");
        return {};
    } catch (const std::exception& ex) {
        return makeError("invalid_params", std::string("malformed event: ") + ex.what());
    }
}

}  // namespace bitlody::ui
