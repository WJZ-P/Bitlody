// The chip synth: two oscillators with a picture of their wave, the wave to draw, and the sequences that made
// the sound of early consoles.
#include "devices/chip/ChipInstruments.h"
#include "devices/chip/ChipOscillator.h"
#include "devices/effects/EffectCurves.h"
#include "ui/Overlay.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/devices/bodies/Sequence.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

constexpr std::array<double, 4> kDuties = {0.125, 0.25, 0.5, 0.75};

// One of the six sources, as the oscillator makes it.
float chipWave(int wave, double width, const std::array<int, 32>& table, double phase) {
    constexpr float kHigh = 0.86f;
    const double u = phase - std::floor(phase);
    const auto step = static_cast<std::size_t>(std::min(31, static_cast<int>(u * 32.0)));
    switch (static_cast<chip::ChipWave>(wave)) {
        case chip::ChipWave::pulse: return u < width ? kHigh : -kHigh;
        case chip::ChipWave::triangle: return chip::ChipOscillator::triangleTable()[step];
        case chip::ChipWave::saw: return kHigh * static_cast<float>(2.0 * u - 1.0);
        case chip::ChipWave::noise: return hashUnit(static_cast<std::uint64_t>(phase * 26.0), 5) > 0.5f ? kHigh : -kHigh;
        case chip::ChipWave::shortNoise: return hashUnit(static_cast<std::uint64_t>(u * 16.0), 2) > 0.5f ? kHigh : -kHigh;
        case chip::ChipWave::table: return static_cast<float>(table[step]) / 7.5f - 1.0f;
    }
    return 0.0f;
}

const std::vector<Caption>& waveIcons() {
    static const std::vector<Caption> icons = {"@wave-square", "@wave-triangle", "@wave-sawtooth", "@waveform", "@lightning", "@pencil-line"};
    return icons;
}

// Picture and wave selector of an oscillator.
void oscillator(DeviceLink& link, Section& s, const std::string& number) {
    DeviceLink* l = &link;
    const Param wave = link.param("wave" + number), duty = link.param("duty" + number), width = link.param("width" + number), sequence = link.param("duty_seq");
    const bool first = number == "1";
    const auto pulse = [=]() -> double {
        if (first && l->isActive() && l->visual(1) > 0.0f) return l->visual(1);      // the sequence and automation move it
        return duty.choice() < static_cast<int>(kDuties.size()) ? kDuties[static_cast<std::size_t>(duty.choice())] : width.shown() / 100.0;
    };
    auto picture = std::make_unique<WavePicture>(link, [=](double phase) { return chipWave(wave.choice(), pulse(), chipWaveSteps(l->state()), phase); }, 3.0);
    picture->moves = [=] { return first && l->isActive() && sequence.choice() != 0; };
    s.picture(std::move(picture), {48.0f, 92.0f, 150.0f});
    s.titleView(std::make_unique<ParamSegments>(link, wave, waveIcons(), Caption(), false), 138);
}

// The wave with 32 steps.
void waveEditor(DeviceLink& link, Section& s) {
    DeviceLink* l = &link;
    const StepBars::Range range{0.0f, 15.0f, 1.0f, 0.0f};
    auto bars = std::make_unique<StepBars>(link, range);
    StepBars* b = bars.get();
    bars->id = "device." + link.id.str() + ".wave";
    bars->read = [l] {
        const auto steps = chipWaveSteps(l->state());
        return std::vector<float>(steps.begin(), steps.end());
    };
    bars->write = [l](const std::vector<float>& v) {
        l->changeState(l->ui.tr("Draw wave", "绘制波形"), [&](Json& state) {
            Json list = Json::array();
            for (const float level : v) list.push_back(static_cast<int>(std::lround(level)));
            state["wave"] = std::move(list);
        });
    };
    bars->text = [](int, float v) { return std::to_string(static_cast<int>(std::lround(v))); };
    bars->group = 8;
    bars->onMenu = [l, b, range](float x, float y) {
        auto items = sequenceMenu(l->ui, *b, range, 8.0f);
        items.insert(items.begin(), item(l->ui.tr("Use in oscillator 1", "用于振荡器 1"), "wave-square", [l] { l->set(l->param("wave1"), 5.0); }));
        items.insert(items.begin() + 1, item(l->ui.tr("Use in oscillator 2", "用于振荡器 2"), "wave-square", [l] { l->set(l->param("wave2"), 5.0); }));
        items.insert(items.begin() + 2, MenuItem::line());
        l->ui.overlay->showContextMenu(std::move(items), *b, x, y);
    };
    s.picture(std::move(bars), {64.0f, 120.0f, 200.0f});

    std::vector<Dropdown::Option> names;
    for (const auto& w : chipWaves()) names.push_back({{w.name, w.nameZh}, {}, w.id});
    class Names final : public Dropdown {
    public:
        Names(DeviceLink& link, std::vector<Option> options) : Dropdown(link.ui, std::move(options), -1), link_(link) {
            flat = true;
            setText({"Drawn", "手绘"});
            setTip({"Ready-made waves", "现成的波形"});
            onChange = [this](int i) { link_.setState(ui.tr("Choose wave", "选择波形"), [&](Json& state) { state["wave"] = chipWaves()[static_cast<std::size_t>(i)].id; }); };
        }
        void tick(double dt) override {
            if (std::exchange(seen_, link_.shape()) != link_.shape()) {
                const auto now = chipWaveSteps(link_.state());
                int found = -1;
                for (std::size_t i = 0; i < chipWaves().size() && found < 0; ++i) {
                    Json named = Json::object();
                    named["wave"] = chipWaves()[i].id;
                    if (chipWaveSteps(named) == now) found = static_cast<int>(i);
                }
                setIndex(found);
                setText(found < 0 ? Caption{"Drawn", "手绘"} : Caption());
            }
            Dropdown::tick(dt);
        }

    private:
        DeviceLink& link_;
        std::uint64_t seen_ = 0;
    };
    s.titleView(std::make_unique<Names>(link, std::move(names)), 78);
}

}  // namespace

Body chip(DeviceLink& link) {
    DeviceLink* l = &link;
    auto body = std::make_unique<DeviceBody>(link);
    const auto isPulse = [l](const char* wave) { return [p = l->param(wave)] { return p.choice() == 0; }; };
    const auto isFree = [l](const char* wave, const char* duty) { return [w = l->param(wave), d = l->param(duty)] { return w.choice() == 0 && d.choice() == 4; }; };

    auto& one = body->section({"Oscillator 1", "振荡器 1"}, 12);
    oscillator(link, one, "1");
    one.choice("duty1", 4);
    one.usedWhile(isPulse("wave1"));
    one.knob("width1");
    one.usedWhile(isFree("wave1", "duty1"));
    one.knob("burst");
    one.knob("burst_time");
    one.usedWhile([p = link.param("burst")] { return p.live() > 0.0; });

    auto& two = body->section({"Oscillator 2", "振荡器 2"}, 12);
    oscillator(link, two, "2");
    const auto heard = [p = link.param("mix")] { return p.live() > 0.0; };
    two.choice("duty2", 4);
    two.usedWhile([heard, pulse = isPulse("wave2")] { return heard() && pulse(); });
    two.knob("width2");
    two.usedWhile([heard, free = isFree("wave2", "duty2")] { return heard() && free(); });
    two.knob("interval");
    two.usedWhile(heard);
    two.knob("detune");
    two.usedWhile(heard);
    two.knob("mix");

    waveEditor(link, body->section({"Drawn wave", "手绘波形"}, 8));

    auto& arp = body->section({"Arpeggio", "琶音"}, 9);
    auto& steps = addSequence(link, arp, {"arp", "arpLoop", {0.0f, 4.0f, 7.0f, 12.0f}, {-24.0f, 24.0f, 1.0f, 0.0f}, 64, {"Arpeggio", "琶音"}, [l](int, float v) { return (v > 0.0f ? "+" : "") + std::to_string(static_cast<int>(std::lround(v))) + l->ui.tr(" semitones", " 半音"); }, 0.0f}, {52.0f, 96.0f, 180.0f});
    steps.current = [l] { return static_cast<int>(l->visual(0)); };
    arp.choice("arp", 3);
    arp.choice("arp_sync", 4);
    arp.knob("arp_rate");
    arp.usedWhile([p = link.param("arp_sync")] { return p.choice() == 0; });

    auto& duty = body->section({"Duty sequence", "占空比序列"}, 8);
    addSequence(link, duty, {"duty", "dutyLoop", {12.5f, 25.0f, 50.0f, 25.0f}, {1.0f, 99.0f, 0.5f, 1.0f}, 64, {"Duty sequence", "占空比序列"}, [](int, float v) { return juce::String(v, 1).toStdString() + " %"; }, 50.0f}, {44.0f, 80.0f, 150.0f});
    duty.choice("duty_seq", 3);
    duty.knob("duty_rate");
    duty.usedWhile([p = link.param("duty_seq")] { return p.choice() != 0; });

    auto& envelope = body->section({"Envelope", "包络"}, 10);
    auto curve = std::make_unique<EnvelopePicture>(link);
    curve->level = [l] { return l->isActive() ? l->visual(2) : 0.0f; };
    envelope.picture(std::move(curve), {60.0f, 100.0f, 160.0f});
    for (const char* p : {"attack", "decay", "sustain", "release"}) envelope.knob(p);
    envelope.toggle("volume_steps");

    auto& pitch = body->section({"Pitch", "音高"}, 6);
    for (const char* p : {"octave", "tune", "bend_range", "glide", "sweep", "sweep_time", "vibrato", "vibrato_rate", "vibrato_delay"}) pitch.knob(p);

    auto& voice = body->section({"Voice", "声部"}, 6);
    voice.choice("mode", 4);
    for (const char* p : {"velocity", "unison", "unison_detune", "spread"}) voice.knob(p);

    auto& output = body->section({"Output", "输出"}, 4);
    output.picture(std::make_unique<ScopePicture>(link), {40.0f, 118.0f, 100.0f});
    for (const char* p : {"bits", "rate", "tone"}) output.knob(p);
    output.toggle("authentic");
    output.knob("volume");
    return body;
}

}  // namespace bitlody::ui::bodies
