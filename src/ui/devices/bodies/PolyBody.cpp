// The poly synth and what the sampler shares with it: filter, envelopes, voices.
#include "devices/analog/Lfo.h"
#include "ui/controls/Displays.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/devices/bodies/VoiceSections.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

// One of the five waves of an oscillator, as it looks before the filter.
float polyWave(int wave, double shape, double phase) {
    const auto saw = [](double p) { return static_cast<float>(1.0 - 2.0 * (p - std::floor(p))); };
    const double u = phase - std::floor(phase);
    switch (wave) {
        case 0: return 0.86f * saw(phase);
        case 1: return u < 0.05 + 0.90 * shape ? 0.86f : -0.86f;
        case 2: return 0.95f * static_cast<float>(u < 0.25 ? 4.0 * u : u < 0.75 ? 2.0 - 4.0 * u : 4.0 * u - 4.0);
        case 3: return 0.95f * std::sin(2.0f * std::numbers::pi_v<float> * static_cast<float>(u));
        default: {
            // Seven saws that drift apart from left to right.
            constexpr std::array<double, 7> kApart = {-1.0, -0.62, -0.21, 0.0, 0.21, 0.63, 1.0};
            float sum = 0.0f;
            for (std::size_t i = 0; i < kApart.size(); ++i) sum += saw(phase * (1.0 + 0.10 * shape * kApart[i]) + 0.13 * kApart[i] * shape);
            return 0.86f * sum / static_cast<float>(kApart.size());
        }
    }
}

// The shape of an LFO with a light that runs along it.
class LfoPicture final : public Picture {
public:
    LfoPicture(DeviceLink& link, const std::string& prefix, int visual) : Picture(link), shape_(link.param(prefix + "_shape")), amount_(link.param(prefix + "_amount")), visual_(visual) {}

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const auto shape = static_cast<analog::LfoShape>(shape_.choice());
        if (isStale()) sample(line_, plot, [&](float x) { return 0.5f + 0.42f * analog::lfoValue(shape, x * 2.0 * 0.9999, 7u + static_cast<std::uint32_t>(visual_)); }, 1.0f);
        const bool used = amount_.shown() != 0.0;
        c.rect({plot.x, plot.cy(), plot.w, c.hairline()}, theme().gridBeat);
        drawCurve(c, plot, line_, used ? ink() : ink().fade(0.45f), 0.5f, used ? 0.2f : 0.08f, 1.6f);
        if (link_.isActive()) drawDot(c, plot.right() - 2.0f, plot.cy() - 0.42f * plot.h * std::clamp(link_.visual(visual_), -1.0f, 1.0f), ink(), 2.4f);
    }
    RectF plotArea() const override { return area().inset(5.0f, 4.0f); }

private:
    const Param shape_, amount_;
    const int visual_;
    Line line_;
};

// Four connections: what moves what, and how far.
class Matrix final : public View {
public:
    explicit Matrix(DeviceLink& link) : View(link.ui) {
        setInterceptsMouseClicks(false, true);
        for (int i = 0; i < kRows; ++i) {
            const std::string id = "mod" + std::to_string(i + 1) + "_";
            auto& row = rows_[static_cast<std::size_t>(i)];
            row.source = std::make_unique<ParamTitleChoice>(link, link.param(id + "source"));
            row.target = std::make_unique<ParamTitleChoice>(link, link.param(id + "target"));
            row.amount = std::make_unique<ParamSlider>(link, link.param(id + "amount"));
            for (View* v : {static_cast<View*>(row.source.get()), static_cast<View*>(row.target.get()), static_cast<View*>(row.amount.get())}) addAndMakeVisible(v);
            row.used = [s = link.param(id + "source"), t = link.param(id + "target")] { return s.choice() != 0 && t.choice() != 0; };
        }
    }
    void resized() override {
        const float h = area().h / kRows, w = area().w, slider = std::min(64.0f, w * 0.28f), list = (w - slider - 14.0f) / 2.0f;
        for (int i = 0; i < kRows; ++i) {
            auto& row = rows_[static_cast<std::size_t>(i)];
            const int y = juce::roundToInt(h * static_cast<float>(i) + (h - 21.0f) / 2.0f);
            row.source->setBounds(0, y, juce::roundToInt(list), 21);
            row.target->setBounds(juce::roundToInt(list + 12.0f), y, juce::roundToInt(list), 21);
            row.amount->setBounds(juce::roundToInt(w - slider), y, juce::roundToInt(slider), 21);
        }
    }
    void draw(Canvas& c) override {
        const float h = area().h / kRows, w = area().w, slider = std::min(64.0f, w * 0.28f), list = (w - slider - 14.0f) / 2.0f;
        for (int i = 0; i < kRows; ++i) {
            const float y = h * static_cast<float>(i);
            c.box({0.0f, y + 1.0f, w, h - 3.0f}, theme().panelHeader.mix(theme().raised, 0.25f), theme().controlRadius);
            c.iconIn("caret-right", {list, y, 12.0f, h - 1.0f}, 9.0f, rows_[static_cast<std::size_t>(i)].used() ? theme().accent : theme().textFaint);
        }
    }

private:
    static constexpr int kRows = 4;
    struct Row { std::unique_ptr<ParamTitleChoice> source, target; std::unique_ptr<ParamSlider> amount; std::function<bool()> used; };
    std::array<Row, kRows> rows_;
};

void oscillator(DeviceLink& link, DeviceBody& body, int number) {
    const std::string id = "osc" + std::to_string(number) + "_";
    auto& s = body.section({"Osc " + std::to_string(number), "振荡器 " + std::to_string(number)}, 8);
    const Param wave = link.param(id + "wave"), shape = link.param(id + "shape");
    s.picture(std::make_unique<WavePicture>(link, [wave, shape](double phase) { return polyWave(wave.choice(), shape.shown() / 100.0, phase); }, 3.0), {48.0f, 100.0f, 160.0f});
    s.titleView(std::make_unique<ParamSegments>(link, wave, std::vector<Caption>{"@wave-sawtooth", "@wave-square", "@wave-triangle", "@wave-sine", "@stack-simple"}, Caption(), false), 122);
    for (const char* p : {"octave", "semi", "fine", "shape"}) s.knob(id + p);
    s.usedWhile([wave] { return wave.choice() == 1 || wave.choice() == 4; });
}

void lfo(DeviceLink& link, DeviceBody& body, int number) {
    const std::string id = "lfo" + std::to_string(number);
    auto& s = body.section({"LFO " + std::to_string(number)}, 8);
    s.titleView(std::make_unique<ParamTitleChoice>(link, link.param(id + "_shape")), 92);
    s.add<LfoPicture>(3, link, id, number - 1);
    s.add<SyncedRate>(3, link, link.param(id + "_sync"), link.param(id + "_beats"), link.param(id + "_rate"), Caption{"Rate", "速率"});
    s.knob(id + "_amount");
    const auto used = [amount = link.param(id + "_amount")] { return amount.live() != 0.0; };
    s.choice(id + "_target", 4);
    s.usedWhile(used);
    s.knob(id + "_fade");
    s.usedWhile(used);
    s.toggle(id + "_retrigger");
    s.usedWhile(used);
}

}  // namespace

// ------------------------------------------------------------------------------------ shared parts
void addFilterSection(DeviceLink& link, DeviceBody& body, int firstType, int liveCutoff) {
    auto& s = body.section({"Filter", "滤波"}, 8);
    s.picture(std::make_unique<VoiceFilterPicture>(link, firstType, liveCutoff), {48.0f, 100.0f, 170.0f});
    s.titleView(std::make_unique<ParamTitleChoice>(link, link.param("filter_type")), 76);
    const Param type = link.param("filter_type");
    const auto on = [type, firstType] { return type.choice() >= firstType; };
    for (const char* p : {"cutoff", "resonance", "drive", "filter_env", "filter_key", "filter_velocity"}) {
        s.knob(p);
        s.usedWhile(on);
    }
    s.add<ParamSegments>(4, link, link.param("filter_slope"), std::vector<Caption>{"12", "24"}, Caption{"dB / octave", "dB / 八度"});
    s.usedWhile([type, firstType] { return type.choice() >= firstType && type.choice() - firstType != 4; });
}

Section& addEnvelopeSection(DeviceLink& link, DeviceBody& body, Caption title, const std::string& prefix, std::function<float()> level) {
    auto& s = body.section(std::move(title), 8);
    auto picture = std::make_unique<EnvelopePicture>(link, prefix);
    picture->level = std::move(level);
    s.picture(std::move(picture), {48.0f, 92.0f, 170.0f});
    for (const char* p : {"attack", "decay", "sustain", "release"}) s.knob(prefix + p);
    return s;
}

Section& addVoiceSection(DeviceLink& link, DeviceBody& body, int columns, bool scope) {
    auto& s = body.section({"Voice and output", "演奏与输出"}, columns);
    if (scope) s.picture(std::make_unique<ScopePicture>(link), {36.0f, 70.0f, 110.0f});
    const auto mono = [mode = link.param("mode")] { return mode.choice() != 0; };
    s.choice("mode", 4);
    s.knob("voices");
    s.usedWhile([mono] { return !mono(); });
    for (const char* p : {"glide", "bend_range", "wheel_vibrato", "velocity", "width", "gain"})
        if (link.param(p).exists()) s.knob(p);
    return s;
}

// -------------------------------------------------------------------------------------------- poly
Body poly(DeviceLink& link) {
    DeviceLink* l = &link;
    auto body = std::make_unique<DeviceBody>(link);
    oscillator(link, *body, 1);
    oscillator(link, *body, 2);

    auto& mixer = body->section({"Mixer", "混合"}, 6);
    for (const char* p : {"osc_mix", "osc_level", "ring_mod"}) mixer.knob(p);
    mixer.knob("sub_level");
    const auto sub = [p = link.param("sub_level")] { return p.live() > 0.0; };
    mixer.choice("sub_wave", 4);
    mixer.usedWhile(sub);
    mixer.add<ParamSegments>(2, link, link.param("sub_octave"), std::vector<Caption>{"-1", "-2"}, Caption{"Sub oct.", "低八度"});
    mixer.usedWhile(sub);
    mixer.knob("noise_level");
    mixer.knob("noise_color", {"Color", "噪声色彩"});
    mixer.usedWhile([p = link.param("noise_level")] { return p.live() > 0.0; });

    auto& unison = body->section({"Unison", "齐奏"}, 6);
    const auto many = [p = link.param("unison")] { return p.live() > 1.0; };
    unison.knob("unison");
    unison.knob("uni_detune");
    unison.usedWhile(many);
    unison.knob("uni_spread");
    unison.knob("uni_phase");
    unison.knob("drift");
    unison.toggle("osc2_sync");

    addFilterSection(link, *body, 0, 3);
    addEnvelopeSection(link, *body, {"Filter envelope", "滤波包络"}, "filter_", [l] { return l->isActive() ? l->visual(2) : 0.0f; });
    addEnvelopeSection(link, *body, {"Volume envelope", "音量包络"}, "", {});
    auto& matrix = body->section({"Modulation", "调制"}, 8);
    matrix.picture(std::make_unique<Matrix>(link), {100.0f, 116.0f, 200.0f});
    lfo(link, *body, 1);
    lfo(link, *body, 2);
    addVoiceSection(link, *body, 6, true);
    return body;
}

}  // namespace bitlody::ui::bodies
