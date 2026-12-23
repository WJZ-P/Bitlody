#include "ui/devices/bodies/Sequence.h"

#include "dsp/Oscillator.h"
#include "ui/Overlay.h"
#include "ui/controls/Value.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>

namespace bitlody::ui {

namespace {

class StepCount final : public NumberField {
public:
    StepCount(DeviceLink& link, int most, std::function<int()> count, std::function<void(int)> resize)
        : NumberField(link.ui, ParamSpec::whole("steps", "Steps", "步数", 1, most, count())), link_(link), count_(std::move(count)) {
        bare = true;
        align = Align::right;
        font = gfx::fonts::small;
        ink = &Theme::textDim;
        format = [this](double v) { return std::to_string(static_cast<int>(v)) + ui.tr(" steps", " 步"); };
        parse = [](const std::string& text) -> std::optional<double> {
            const int n = juce::String(text).getIntValue();
            return n > 0 ? std::optional<double>(n) : std::nullopt;
        };
        onChange = [resize = std::move(resize)](double v) { resize(static_cast<int>(std::lround(v))); };
        onEnd = [this] { link_.release(); };
        setMouseCursor(juce::MouseCursor::UpDownResizeCursor);
    }
    void tick(double dt) override {
        if (std::exchange(seen_, link_.shape()) != link_.shape()) setValue(count_());
        NumberField::tick(dt);
    }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        if (e.mods.isAltDown()) NumberField::mouseWheelMove(e, wheel);
        else View::mouseWheelMove(e, wheel);
    }

private:
    DeviceLink& link_;
    std::function<int()> count_;
    std::uint64_t seen_ = 0;
};

}  // namespace

std::vector<float> readList(const Json& state, const char* key, const std::vector<float>& standard, int most) {
    if (!state.is_object()) return standard;
    const auto it = state.find(key);
    if (it == state.end() || !it->is_array() || it->empty()) return standard;
    std::vector<float> list;
    for (const auto& v : *it) {
        if (static_cast<int>(list.size()) == most) break;
        list.push_back(v.is_number() ? v.get<float>() : 0.0f);
    }
    return list;
}

double numberIn(const Json& state, const char* key, double fallback) {
    if (!state.is_object()) return fallback;
    const auto it = state.find(key);
    return it != state.end() && it->is_number() ? it->get<double>() : fallback;
}

Json listToJson(const std::vector<float>& values) {
    Json list = Json::array();
    for (const float v : values) {
        if (std::abs(v - std::round(v)) < 1.0e-4f) list.push_back(static_cast<int>(std::lround(v)));
        else list.push_back(roundTo(v, 3));
    }
    return list;
}

std::vector<MenuItem> sequenceMenu(UiContext& ui, StepBars& bars, StepBars::Range range, float standard) {
    std::vector<MenuItem> items;
    const juce::Component::SafePointer<StepBars> safe(&bars);
    const auto add = [&](const char* text, const char* zh, const char* icon, std::function<void(std::vector<float>&)> fn) {
        items.push_back(item(ui.tr(text, zh), icon, [safe, range, fn = std::move(fn)] {
            if (safe == nullptr) return;
            auto values = safe->values();
            fn(values);
            for (float& v : values) v = std::clamp(range.step > 0.0f ? std::round(v / range.step) * range.step : v, range.min, range.max);
            safe->change(std::move(values));
        }));
    };
    add("Reverse", "首尾颠倒", "arrows-left-right", [](std::vector<float>& v) { std::reverse(v.begin(), v.end()); });
    add("Upside down", "上下翻转", "arrows-down-up", [range](std::vector<float>& v) { for (float& x : v) x = range.base > range.min ? 2.0f * range.base - x : range.max + range.min - x; });
    add("Shift to the left", "左移一步", "arrow-left", [](std::vector<float>& v) { std::rotate(v.begin(), v.begin() + 1, v.end()); });
    add("Shift to the right", "右移一步", "arrow-right", [](std::vector<float>& v) { std::rotate(v.begin(), v.end() - 1, v.end()); });
    add("Smooth", "平滑", "wave-sine", [](std::vector<float>& v) {
        const auto old = v;
        const std::size_t n = v.size();
        for (std::size_t i = 0; i < n; ++i) v[i] = 0.25f * old[(i + n - 1) % n] + 0.5f * old[i] + 0.25f * old[(i + 1) % n];
    });
    add("Random", "随机", "dice-five", [range](std::vector<float>& v) {
        dsp::Random random(static_cast<std::uint32_t>(juce::Time::getHighResolutionTicks()));
        for (float& x : v) x = range.min + (range.max - range.min) * random.unit();
    });
    items.push_back(MenuItem::line());
    add("Clear", "清空", "eraser", [standard](std::vector<float>& v) { std::fill(v.begin(), v.end(), standard); });
    return items;
}

std::unique_ptr<View> createStepCount(DeviceLink& link, int most, std::function<int()> count, std::function<void(int)> resize) {
    return std::make_unique<StepCount>(link, most, std::move(count), std::move(resize));
}

StepBars& addSequence(DeviceLink& link, Section& section, SequenceSpec spec, Section::PictureSize size) {
    auto bars = std::make_unique<StepBars>(link, spec.range);
    StepBars& out = *bars;
    DeviceLink* l = &link;
    out.id = "device." + link.id.str() + "." + spec.key;
    out.read = [l, spec] { return readList(l->state(), spec.key, spec.standard, spec.most); };
    out.write = [l, spec](const std::vector<float>& values) { l->changeState(spec.name.in(l->ui), [&](Json& state) { state[spec.key] = listToJson(values); }); };
    out.text = spec.text;
    out.standard = spec.range.base;
    if (spec.loopKey != nullptr) {
        out.loopStart = [l, spec] { return static_cast<int>(numberIn(l->state(), spec.loopKey, 0.0)); };
        out.moveLoop = [l, spec](int step) { l->changeState(spec.name.in(l->ui), [&](Json& state) { state[spec.loopKey] = step; }); };
    }
    StepBars* b = &out;
    out.onMenu = [l, b, spec](float x, float y) { l->ui.overlay->showContextMenu(sequenceMenu(l->ui, *b, spec.range, spec.fresh), *b, x, y); };
    section.picture(std::move(bars), size);
    section.titleView(createStepCount(link, spec.most, [l, spec] { return static_cast<int>(readList(l->state(), spec.key, spec.standard, spec.most).size()); }, [l, spec](int count) {
        auto list = readList(l->state(), spec.key, spec.standard, spec.most);
        // More steps go on with the pattern from its beginning, which is what a longer arpeggio usually wants.
        for (std::size_t i = list.size(), n = std::max<std::size_t>(1, list.size()); i < static_cast<std::size_t>(count); ++i) list.push_back(list.empty() ? spec.fresh : list[i % n]);
        list.resize(static_cast<std::size_t>(count), spec.fresh);
        l->changeState(spec.name.in(l->ui) + l->ui.tr(": number of steps", "：步数"), [&](Json& state) { state[spec.key] = listToJson(list); });
    }), 62);
    return out;
}

}  // namespace bitlody::ui
