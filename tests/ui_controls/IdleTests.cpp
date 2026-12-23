// Controls ask for frames only while something moves: an idle window costs nothing.
#include "Rig.h"

#include <algorithm>
#include <functional>
#include <string>
#include <utility>
#include <vector>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

ParamSpec mix() { return ParamSpec::percent("mix", "Mix", "混合", 30.0); }

// One of everything that can be used, with the size it usually has.
std::vector<std::pair<std::string, std::function<View&(Rig&)>>> everything() {
    using Items = std::vector<Segmented::Item>;
    const auto items = [] { return Items{{"a", "cursor", {"Select", "选择"}}, {"b", "pencil-simple", {"Draw", "绘制"}}}; };
    return {
        {"button", [](Rig& r) -> View& { return r.add<Button>(100, 100, 90, 26, Caption{"Export", "导出"}, "export"); }},
        {"primary", [](Rig& r) -> View& { return r.add<Button>(100, 100, 90, 26, Caption{"Export", "导出"}, "", Button::Look::primary); }},
        {"icon", [](Rig& r) -> View& { return r.add<IconButton>(100, 100, 30, 30, "repeat", Caption{"Loop", "循环"}); }},
        {"pill", [](Rig& r) -> View& { return r.add<TogglePill>(100, 100, 20, 20, "M", &Theme::mute, Caption{"Mute", "静音"}); }},
        {"switch", [](Rig& r) -> View& { return r.add<Switch>(100, 100, 120, 24, Caption{"Follow", "跟随"}); }},
        {"led", [](Rig& r) -> View& { auto& l = r.add<LedDot>(100, 100, 20, 20); l.onToggle = [](bool) {}; return l; }},
        {"segmented", [items](Rig& r) -> View& { return r.add<Segmented>(100, 100, 160, 26, items()); }},
        {"tabs", [items](Rig& r) -> View& { return r.add<Tabs>(100, 100, 200, 26, items()); }},
        {"dropdown", [](Rig& r) -> View& { return r.add<Dropdown>(100, 100, 100, 26, std::vector<Dropdown::Option>{{{"One", "一"}}, {{"Two", "二"}}}); }},
        {"knob", [](Rig& r) -> View& { return r.add<Knob>(100, 100, 48, 50, mix()); }},
        {"slider", [](Rig& r) -> View& { return r.add<Slider>(100, 100, 120, 20, *mixerParam("pan")); }},
        {"fader", [](Rig& r) -> View& { auto& f = r.add<Fader>(100, 100, 50, 160, *mixerParam("volume")); f.showsScale = true; return f; }},
        {"number", [](Rig& r) -> View& { return r.add<NumberField>(100, 100, 80, 26, mix()); }},
        {"text", [](Rig& r) -> View& { return r.add<TextField>(100, 100, 150, 26, Caption{"Name", "名称"}); }},
        {"search", [](Rig& r) -> View& { return r.add<SearchField>(100, 100, 150, 26); }},
        {"area", [](Rig& r) -> View& { return r.add<TextArea>(100, 100, 200, 80, Caption{"Ask", "提问"}); }},
        {"list", [](Rig& r) -> View& {
            auto& l = r.add<ListView>(100, 100, 150, 100);
            l.rowAt = [](int i) { ListRow row; row.text = std::to_string(i); return row; };
            l.setRowCount(100);
            return l;
        }},
        {"curve", [](Rig& r) -> View& { auto& c = r.add<CurveDisplay>(100, 100, 200, 100); c.setNodes({{0.1f, 0.8f, "1"}}); return c; }},
        {"waveform", [](Rig& r) -> View& { auto& w = r.add<WaveformDisplay>(100, 100, 200, 60); w.onSeek = [](float) {}; return w; }},
        {"scope", [](Rig& r) -> View& { return r.add<ScopeDisplay>(100, 100, 200, 60); }},
        {"spectrum", [](Rig& r) -> View& { return r.add<SpectrumDisplay>(100, 100, 200, 60); }},
        {"meter", [](Rig& r) -> View& { return r.add<LedMeter>(100, 100, 14, 100); }},
        {"keys", [](Rig& r) -> View& { return r.add<PianoKeys>(100, 100, 300, 80, false); }},
        {"chip", [](Rig& r) -> View& { return r.add<Chip>(100, 100, 80, 22, Caption{"Bass", "贝斯"}); }},
        {"badge", [](Rig& r) -> View& { return r.add<Badge>(100, 100, 30, 16, Caption{"3"}); }},
        {"progress", [](Rig& r) -> View& { return r.add<ProgressBar>(100, 100, 150, 20); }},
        {"splitter", [](Rig& r) -> View& { return r.add<Splitter>(100, 100, 8, 200, true); }},
        {"empty", [](Rig& r) -> View& { return r.add<EmptyState>(100, 100, 300, 250, "music-notes", Caption{"Nothing", "空"}); }},
    };
}

}  // namespace

TEST_CASE("every control comes to rest") {
    for (const auto& [name, make] : everything()) {
        INFO(name);
        Rig r;
        View& v = make(r);
        CHECK(r.settle() < 60);
        CHECK(r.isIdle());

        r.hover(v, 12, 12);
        CHECK(r.settle() < 60);                  // lit up, and that is all
        CHECK(r.isIdle());

        r.press(v, 12, 12);
        const int held = r.settle();
        CHECK(held < 90);
        CHECK(r.isIdle());
        r.release(v, 12, 12);
        CHECK(r.settle() < 150);
        CHECK(r.isIdle());

        r.input.move(800, 650);
        CHECK(r.settle() < 60);
        CHECK(r.isIdle());

        if (auto* control = dynamic_cast<Control*>(&v)) {
            control->enterFocus();
            CHECK(r.settle() < 90);
            CHECK(r.isIdle());
            control->setEnabled(false);
            r.settle();
            CHECK(r.isIdle());
        }
        r.ui.chinese = !r.ui.chinese;            // somebody else asks for the frame then
        r.ui.requestFrame();
        r.settle();
        CHECK(r.isIdle());
    }
}

TEST_CASE("less motion: everything is there at once") {
    for (const auto& [name, make] : everything()) {
        INFO(name);
        Rig r;
        r.ui.reducedMotion = true;
        View& v = make(r);
        r.settle();
        r.hover(v, 12, 12);
        CHECK(r.settle() <= 2);
        r.press(v, 12, 12);
        CHECK(r.settle() <= 2);
        r.release(v, 12, 12);
        CHECK(r.settle() <= 2);
        CHECK(r.particles.sparkles == 0);
    }
}

TEST_CASE("the action comes before the animation") {
    // Everything a click does has happened when the event returns, before any frame.
    Rig r;
    std::vector<std::string> done;
    auto& b = r.add<Button>(100, 100, 80, 26, Caption{"B"});
    b.onClick = [&] { done.push_back("button"); };
    auto& s = r.add<Switch>(200, 100, 60, 24);
    s.onToggle = [&](bool) { done.push_back("switch"); };
    auto& p = r.add<TogglePill>(300, 100, 20, 20, "M", &Theme::mute);
    p.onToggle = [&](bool) { done.push_back("pill"); };
    auto& k = r.add<Knob>(400, 100, 48, 50, mix());
    k.onChange = [&](double) { done.push_back("knob"); };
    r.click(b);
    r.press(s, 10, 12);
    CHECK(done == std::vector<std::string>{"button", "switch"});
    r.release(s, 10, 12);
    r.press(p, 10, 10);
    CHECK(done.back() == "pill");
    r.release(p, 10, 10);
    r.wheel(k, 24, 20, 1.0f, kAlt);
    CHECK(done.back() == "knob");
    CHECK(done.size() == 4);
}

TEST_CASE("everything can say what it is") {
    for (const auto& [name, make] : everything()) {
        INFO(name);
        Rig r;
        View& v = make(r);
        r.settle();
        const std::vector<std::string> silent{"led", "waveform", "scope", "spectrum", "meter", "badge", "empty", "list", "progress", "curve", "keys"};
        if (std::find(silent.begin(), silent.end(), name) != silent.end()) continue;      // their owner knows better
        CHECK_FALSE(v.hintText().empty());
        const std::string english = v.hintText();
        r.ui.chinese = true;
        r.ui.requestFrame();
        r.settle();
        CHECK(v.hintText() != english);
    }
}

namespace {

void drawEverythingAt(float scale) {
    for (const auto& [name, make] : everything()) {
        INFO(name);
        Rig r;
        r.scale = scale;
        View& v = make(r);
        r.settle();
        CHECK(r.picture().width == static_cast<int>(900.0f * scale));
        for (const auto& [w, h] : {std::pair{0, 0}, std::pair{1, 1}, std::pair{5, 40}, std::pair{40, 5}}) {
            v.setSize(w, h);
            r.settle();
            r.press(v, 0.4f, 0.4f);
            r.drag(v, 3.0f, 3.0f);
            r.release(v, 3.0f, 3.0f);
            r.settle();
        }
    }
}

}  // namespace

// These take a while, so each scale is a test of its own: they can run side by side.
TEST_CASE("every control can be drawn at every size, scale 1") { drawEverythingAt(1.0f); }
TEST_CASE("every control can be drawn at every size, scale 1.25") { drawEverythingAt(1.25f); }
TEST_CASE("every control can be drawn at every size, scale 1.5") { drawEverythingAt(1.5f); }
TEST_CASE("every control can be drawn at every size, scale 2") { drawEverythingAt(2.0f); }
TEST_CASE("every control can be drawn at every size, scale 3") { drawEverythingAt(3.0f); }
