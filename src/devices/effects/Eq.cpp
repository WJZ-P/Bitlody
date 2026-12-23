// "eq": parametric equaliser with eight bands. The mathematics is in EqCurve.h.
//
// visuals.values[0] = gain in dB that "auto_gain" adds at the moment. The display computes the curve
// from the parameters with eqResponseDb() and the spectrum from visuals.output.
#include "devices/effects/EqCurve.h"
#include "devices/effects/Registry.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>

namespace bitlody::fx {

namespace {

class Eq final : public AudioEffect {
public:
    enum { kOn, kType, kFreq, kGain, kQ, kSlope, kPerBand, kOutput = kEqBands * kPerBand, kAutoGain, kCount };

private:
    // A section as the loop needs it: out = high * x + band * v1 + low * v2.
    struct Coefficients {
        double g = 0, k = 1, high = 1, band = 0, low = 0;
    };
    struct Section {
        Coefficients now, step, goal;
        double l1 = 0, l2 = 0, r1 = 0, r2 = 0;
    };
    struct Band {
        EqBand shape;                       // type and slope of this copy only change while the band is faded out
        Control freq, gain, q;              // octaves, dB, octaves
        float mix = 0, mixStep = 0, mixGoal = 0;
        int sections = 0;
        bool moving = false;
        std::array<Section, kEqMaxSections> section;
    };

    void start() override {
        for (auto& b : bands_)
            for (Control* c : {&b.freq, &b.gain, &b.q}) c->prepare(rate(), 15.0);
        level_.prepare(rate(), 15.0);
        fade_ = static_cast<float>(kChunk / (0.008 * rate()));
    }

    void clear() noexcept override {
        for (auto& b : bands_) forget(b);
    }

    void update(bool jump) noexcept override {
        for (int i = 0; i < kEqBands; ++i) {
            const int p = i * kPerBand;
            EqBand& w = wanted_.bands[static_cast<std::size_t>(i)];
            w.on = on(p + kOn);
            w.type = static_cast<EqType>(whole(p + kType));
            w.freq = param(p + kFreq);
            w.gain = param(p + kGain);
            w.q = param(p + kQ);
            w.slope = w.type == EqType::lowCut || w.type == EqType::highCut ? 12 << whole(p + kSlope) : 12;
            Band& b = bands_[static_cast<std::size_t>(i)];
            aim(b, w, jump);
            if (jump) {
                adopt(b, w);
                b.mix = b.mixGoal = w.on ? 1.0f : 0.0f;
            }
        }
        const float autoGain = on(kAutoGain) ? static_cast<float>(eqAutoGainDb(wanted_, rate())) : 0.0f;
        show(0, autoGain);
        level_.set(toGain(param(kOutput) + autoGain), jump);
    }

    void render(const ProcessInfo& info, float* left, float* right) noexcept override {
        inChunks(info.frames,
            [&](int) {
                for (std::size_t i = 0; i < bands_.size(); ++i) tick(bands_[i], wanted_.bands[i]);
                level_.tick();
            },
            [&](int from, int count) {
                std::array<double, kChunk> l, r;
                for (int i = 0; i < count; ++i) { l[idx(i)] = left[from + i]; r[idx(i)] = right[from + i]; }
                for (auto& b : bands_)
                    if (b.mix > 0.0f || b.mixGoal > 0.0f) run(b, l.data(), r.data(), count);
                for (int i = 0; i < count; ++i) {
                    const double g = level_.next();
                    left[from + i] = static_cast<float>(l[idx(i)] * g);
                    right[from + i] = static_cast<float>(r[idx(i)] * g);
                }
            });
    }

    static std::size_t idx(int i) noexcept { return static_cast<std::size_t>(i); }

    static void forget(Band& b) noexcept {
        for (auto& s : b.section) s.l1 = s.l2 = s.r1 = s.r2 = 0.0;
    }

    static void aim(Band& b, const EqBand& w, bool jump) noexcept {
        b.freq.set(static_cast<float>(std::log2(w.freq)), jump);
        b.gain.set(static_cast<float>(w.gain), jump);
        b.q.set(static_cast<float>(std::log2(w.q)), jump);
    }

    // Takes a band over as it is wanted, without gliding.
    void adopt(Band& b, const EqBand& w) noexcept {
        b.shape = w;
        aim(b, w, true);
        design(b);
        for (int i = 0; i < b.sections; ++i) b.section[idx(i)].now = b.section[idx(i)].goal;
        b.moving = false;
    }

    void design(Band& b) noexcept {
        b.shape.freq = std::exp2(static_cast<double>(b.freq.goal()));
        b.shape.gain = b.gain.goal();
        b.shape.q = std::exp2(static_cast<double>(b.q.goal()));
        std::array<EqSection, kEqMaxSections> sections;
        b.sections = designEqBand(b.shape, rate(), sections);
        for (int i = 0; i < b.sections; ++i) {
            const EqSection& s = sections[idx(i)];
            b.section[idx(i)].goal = {s.g, s.k, s.high, s.band - s.k * s.high, s.low - s.high};
        }
    }

    void tick(Band& b, const EqBand& w) noexcept {
        b.mix = b.mixGoal;
        if (b.mix == 0.0f && w.on) {
            forget(b);
            adopt(b, w);
        }
        const bool fits = w.on && w.type == b.shape.type && w.slope == b.shape.slope;
        b.mixGoal = std::clamp(b.mix + (fits ? fade_ : -fade_), 0.0f, 1.0f);
        b.mixStep = (b.mixGoal - b.mix) * (1.0f / kChunk);
        if (b.mix == 0.0f && b.mixGoal == 0.0f) return;

        if (b.moving)
            for (int i = 0; i < b.sections; ++i) b.section[idx(i)].now = b.section[idx(i)].goal;
        b.freq.tick();
        b.gain.tick();
        b.q.tick();
        b.moving = !(b.freq.still() && b.gain.still() && b.q.still());
        if (!b.moving) return;
        design(b);
        for (int i = 0; i < b.sections; ++i) {
            Section& s = b.section[idx(i)];
            constexpr double part = 1.0 / kChunk;
            s.step = {(s.goal.g - s.now.g) * part, (s.goal.k - s.now.k) * part, (s.goal.high - s.now.high) * part, (s.goal.band - s.now.band) * part, (s.goal.low - s.now.low) * part};
        }
    }

    void run(Band& b, double* l, double* r, int count) noexcept {
        std::array<double, kChunk> dryL, dryR;
        const bool fading = b.mix < 1.0f || b.mixGoal < 1.0f;
        if (fading) {
            std::copy(l, l + count, dryL.begin());
            std::copy(r, r + count, dryR.begin());
        }
        for (int i = 0; i < b.sections; ++i) b.moving ? glide(b.section[idx(i)], l, r, count) : hold(b.section[idx(i)], l, r, count);
        if (fading)
            for (int i = 0; i < count; ++i) {
                b.mix += b.mixStep;
                l[i] = dryL[idx(i)] + b.mix * (l[i] - dryL[idx(i)]);
                r[i] = dryR[idx(i)] + b.mix * (r[i] - dryR[idx(i)]);
            }
    }

    // Trapezoidal state variable filter (Simper): exact at rest, well behaved while it moves.
    static double pass(double x, double& s1, double& s2, double a1, double a2, double a3, const Coefficients& c) noexcept {
        const double v3 = x - s2, v1 = a1 * s1 + a2 * v3, v2 = s2 + a2 * s1 + a3 * v3;
        s1 = 2.0 * v1 - s1;
        s2 = 2.0 * v2 - s2;
        return c.high * x + c.band * v1 + c.low * v2;
    }
    static void hold(Section& s, double* l, double* r, int count) noexcept {
        const Coefficients c = s.now;
        const double a1 = 1.0 / (1.0 + c.g * (c.g + c.k)), a2 = c.g * a1, a3 = c.g * a2;
        double l1 = s.l1, l2 = s.l2, r1 = s.r1, r2 = s.r2;
        for (int i = 0; i < count; ++i) {
            l[i] = pass(l[i], l1, l2, a1, a2, a3, c);
            r[i] = pass(r[i], r1, r2, a1, a2, a3, c);
        }
        s.l1 = l1; s.l2 = l2; s.r1 = r1; s.r2 = r2;
    }
    static void glide(Section& s, double* l, double* r, int count) noexcept {
        Coefficients& c = s.now;
        for (int i = 0; i < count; ++i) {
            c.g += s.step.g; c.k += s.step.k; c.high += s.step.high; c.band += s.step.band; c.low += s.step.low;
            const double a1 = 1.0 / (1.0 + c.g * (c.g + c.k)), a2 = c.g * a1, a3 = c.g * a2;
            l[i] = pass(l[i], s.l1, s.l2, a1, a2, a3, c);
            r[i] = pass(r[i], s.r1, s.r2, a1, a2, a3, c);
        }
    }

    EqSettings wanted_;
    std::array<Band, kEqBands> bands_;
    Control level_;
    float fade_ = 0.04f;
};

}  // namespace

void addEq(std::vector<DeviceSpec>& list) {
    DeviceSpec s = makeSpec(DeviceKind::audioEffect, kEqAndFilter, "eq", "equalizer", "Equaliser", "均衡器",
        "Shapes the tone with eight freely movable bands: bells, shelves, cuts, notches. Use it to make room between instruments, "
        "remove rumble and harshness, or brighten a sound. Bands with 0 dB leave the sound untouched.");
    Params p(s, Eq::kCount);

    struct Start { bool on; EqType type; double freq; };
    static constexpr Start starts[kEqBands] = {{false, EqType::lowCut, 30}, {true, EqType::lowShelf, 100}, {true, EqType::bell, 250}, {true, EqType::bell, 700},
                                               {true, EqType::bell, 2000}, {true, EqType::bell, 5000}, {true, EqType::highShelf, 10000}, {false, EqType::highCut, 18000}};
    for (int i = 0; i < kEqBands; ++i) {
        const std::string n = std::to_string(i + 1), id = "b" + n + "_", group = "Band " + n, groupZh = "频段 " + n;
        const Start& d = starts[i];
        const int at = i * Eq::kPerBand;
        p[at + Eq::kOn] = ParamSpec::toggle(id + "on", "On", "开关", d.on).in(group, groupZh).tip("Switches the band on.");
        p[at + Eq::kType] = ParamSpec::choice(id + "type", "Type", "类型", {"bell", "low shelf", "high shelf", "low cut", "high cut", "notch", "band"}, static_cast<int>(d.type),
                                              {"钟形", "低架", "高架", "低切", "高切", "陷波", "带通"}).in(group, groupZh)
                                .tip("Bell and shelves use the gain; cuts remove everything beyond the frequency; notch removes a narrow band; band keeps only its surroundings.");
        p[at + Eq::kFreq] = ParamSpec::freq(id + "freq", "Freq", "频率", 20, 20000, d.freq).in(group, groupZh).tip("Centre of bells, notches and bands, corner of shelves and cuts.");
        p[at + Eq::kGain] = ParamSpec::db(id + "gain", "Gain", "增益", -24, 24, 0).in(group, groupZh).tip("Boost or cut of bells and shelves. 0 dB leaves the sound untouched.");
        ParamSpec q = ParamSpec::linear(id + "q", "Q", "Q 值", 0.1, 18, 0.71).in(group, groupZh).tip("Width: small values are broad, large ones narrow. For cuts 0.71 is flat and more adds a resonance.");
        q.curve = ParamSpec::Curve::log;
        p[at + Eq::kQ] = std::move(q);
        p[at + Eq::kSlope] = ParamSpec::choice(id + "slope", "Slope", "斜率", {"12 dB", "24 dB", "48 dB"}, 0).in(group, groupZh).tip("Steepness of low cut and high cut per octave.");
    }
    p[Eq::kOutput] = ParamSpec::db("output", "Output", "输出", -24, 24, 0).in("Output", "输出").tip("Level after all bands.");
    p[Eq::kAutoGain] = ParamSpec::toggle("auto_gain", "Auto gain", "自动增益", false).in("Output", "输出").tip("Compensates the loudness that the bands add or remove, for honest comparisons.");

    // Bands of the presets: number, type, frequency, gain, q, slope (0 = 12, 1 = 24, 2 = 48 dB)
    struct B { int number; EqType type; double freq, gain, q; int slope; };
    const auto preset = [&](const char* name, const char* zh, std::initializer_list<B> bands) {
        std::map<std::string, double> values;
        for (const B& b : bands) {
            const std::string id = "b" + std::to_string(b.number) + "_";
            values[id + "on"] = 1;
            values[id + "type"] = static_cast<double>(b.type);
            values[id + "freq"] = b.freq;
            values[id + "gain"] = b.gain;
            values[id + "q"] = b.q;
            values[id + "slope"] = b.slope;
        }
        addPreset(s, name, zh, kEqAndFilter, std::move(values));
    };
    using T = EqType;
    preset("Flat", "平直", {});
    preset("Rumble cut", "去低频噪声", {{1, T::lowCut, 80, 0, 0.71, 1}});
    preset("Vocal presence", "人声临场感", {{1, T::lowCut, 90, 0, 0.71, 1}, {3, T::bell, 280, -3, 1.1, 0}, {5, T::bell, 3200, 3, 0.9, 0}, {7, T::highShelf, 11000, 3, 0.71, 0}});
    preset("Warm", "温暖", {{2, T::lowShelf, 180, 3, 0.6, 0}, {5, T::bell, 3000, -2, 0.7, 0}, {7, T::highShelf, 9000, -2.5, 0.6, 0}});
    preset("Air", "空气感", {{7, T::highShelf, 12000, 5, 0.6, 0}});
    preset("Kick punch", "底鼓冲击", {{1, T::lowCut, 28, 0, 0.71, 0}, {2, T::bell, 60, 4, 1.2, 0}, {3, T::bell, 320, -5, 1.3, 0}, {6, T::bell, 4000, 4, 1.2, 0}});
    preset("Snare crack", "军鼓脆响", {{1, T::lowCut, 100, 0, 0.71, 0}, {3, T::bell, 200, 3, 1.4, 0}, {4, T::bell, 550, -3, 1.5, 0}, {6, T::bell, 5000, 5, 0.9, 0}});
    preset("Bass focus", "贝斯聚焦", {{1, T::lowCut, 32, 0, 0.71, 1}, {2, T::bell, 80, 3, 1.0, 0}, {3, T::bell, 250, -3, 1.0, 0}, {5, T::bell, 1200, 2.5, 1.0, 0}});
    preset("Clear the mud", "去浑浊", {{3, T::bell, 300, -4.5, 0.9, 0}});
    preset("Smile", "微笑曲线", {{2, T::lowShelf, 100, 4, 0.71, 0}, {4, T::bell, 700, -3, 0.5, 0}, {7, T::highShelf, 8000, 4, 0.71, 0}});
    preset("Telephone", "电话", {{1, T::lowCut, 400, 0, 0.9, 2}, {5, T::bell, 1800, 6, 1.0, 0}, {8, T::highCut, 3200, 0, 0.9, 2}});
    preset("Handheld speaker", "掌机喇叭", {{1, T::lowCut, 550, 0, 1.2, 1}, {5, T::bell, 2600, 5, 1.6, 0}, {8, T::highCut, 9000, 0, 0.71, 1}});
    addDevice<Eq>(list, std::move(s));
}

}  // namespace bitlody::fx
