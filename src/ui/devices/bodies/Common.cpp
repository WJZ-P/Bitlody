#include "ui/devices/bodies/Common.h"

#include "devices/effects/EffectCurves.h"
#include "engine/Engine.h"
#include "ui/controls/Displays.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

// --------------------------------------------------------------------------------------- envelopes
namespace {
constexpr float kAttackPart = 0.27f, kDecayPart = 0.31f, kHoldPart = 0.13f, kReleasePart = 0.27f, kLeast = 0.012f;
constexpr float kBend = 4.0f;                               // how strongly the parts are curved

float fall(float u) noexcept { return (std::exp(-kBend * u) - std::exp(-kBend)) / (1.0f - std::exp(-kBend)); }        // 1 -> 0
}  // namespace

EnvelopePicture::EnvelopePicture(DeviceLink& link, const std::string& prefix) : HandlePicture(link) {
    setPrefix(prefix);
    setTip({"Envelope\nHow the sound rises and falls; drag the dots", "包络\n声音如何升起和落下，拖动圆点调整"});
}

void EnvelopePicture::setPrefix(const std::string& prefix) {
    attack_ = link_.param(prefix + "attack");
    decay_ = link_.param(prefix + "decay");
    sustain_ = link_.param(prefix + "sustain");
    release_ = link_.param(prefix + "release");
    resized();
    requestFrame();
}

EnvelopePicture::Shape EnvelopePicture::shape() const noexcept {
    Shape s;
    s.attack = kLeast + kAttackPart * attack_.place();
    s.decay = s.attack + kLeast + kDecayPart * decay_.place();
    s.sustain = sustain_.place();
    s.release = s.decay + kHoldPart + kLeast + kReleasePart * release_.place();
    return s;
}

void EnvelopePicture::drawPicture(Canvas& c, RectF plot) {
    const Shape s = shape();
    if (isStale()) {
        line_.clear();
        const auto point = [&](float x, float y) { line_.push_back({plot.x + plot.w * x, plot.bottom() - plot.h * y}); };
        const auto part = [&](float from, float to, float a, float b, bool rising) {
            const int n = std::max(3, static_cast<int>((to - from) * plot.w / 2.5f));
            for (int i = 1; i <= n; ++i) {
                const float u = static_cast<float>(i) / static_cast<float>(n);
                point(from + (to - from) * u, rising ? a + (b - a) * (1.0f - fall(u)) : b + (a - b) * fall(u));
            }
        };
        point(0.0f, 0.0f);
        part(0.0f, s.attack, 0.0f, 1.0f, true);
        part(s.attack, s.decay, 1.0f, s.sustain, false);
        point(s.release - kLeast - kReleasePart * release_.place(), s.sustain);
        part(s.decay + kHoldPart, s.release, s.sustain, 0.0f, false);
        if (s.release < 1.0f) point(1.0f, 0.0f);
    }
    drawGrid(c, plot, 4, 2);
    drawCurve(c, plot, line_, ink(), 0.0f, 0.28f);
    if (level) {
        if (const float now = std::clamp(level(), 0.0f, 1.0f); now > 0.004f) {
            const float y = plot.bottom() - plot.h * now;
            c.rect({plot.x, y, plot.w, c.hairline()}, theme().text.withAlpha(0.35f));
            drawDot(c, plot.right() - 2.0f, y, ink(), 2.4f);
        }
    }
    drawHandles(c, plot);
}

void EnvelopePicture::layHandles(std::vector<Handle>& all) {
    const Shape s = shape();
    all.push_back({s.attack, 1.0f, {attack_}});
    all.push_back({s.decay, s.sustain, {decay_, sustain_}, {"Decay and sustain", "衰减与延音"}});
    all.push_back({s.release, 0.0f, {release_}});
}

void EnvelopePicture::moveHandle(int handle, float x, float y) {
    const auto place = [](const Param& p, float n) { return p.spec().fromNormal(std::clamp<double>(n, 0.0, 1.0)); };
    const Shape s = shape();
    if (handle == 0) link_.change({{attack_, place(attack_, (x - kLeast) / kAttackPart)}});
    else if (handle == 1) link_.change({{decay_, place(decay_, (x - s.attack - kLeast) / kDecayPart)}, {sustain_, place(sustain_, y)}}, ui.tr("Decay and sustain", "衰减与延音"));
    else link_.change({{release_, place(release_, (x - s.decay - kHoldPart - kLeast) / kReleasePart)}});
}

// ------------------------------------------------------------------------------------------- waves
WavePicture::WavePicture(DeviceLink& link, std::function<float(double)> wave, double cycles) : Picture(link), wave_(std::move(wave)), cycles_(cycles) {}

void WavePicture::drawPicture(Canvas& c, RectF plot) {
    if (isStale() || (moves && moves())) sample(line_, plot, [&](float x) { return 0.5f + 0.5f * wave_(static_cast<double>(x) * cycles_ * 0.99999); }, 0.75f);
    drawGrid(c, plot, 4, 2);
    drawCurve(c, plot, line_, ink(), 0.5f, 0.22f);
    if (!marker) return;
    if (const float at = marker(); at >= 0.0f) {
        const float phase = at - std::floor(at);
        drawDot(c, plot.x + plot.w * phase / static_cast<float>(cycles_), plot.cy() - plot.h * 0.5f * wave_(phase), ink());
    }
}

// ------------------------------------------------------------------------------------------- scope
ScopePicture::ScopePicture(DeviceLink& link) : Picture(link), samples_(static_cast<std::size_t>(kLength) * 2), shown_(static_cast<std::size_t>(kLength), 0.0f) {
    setTip({"Output\nThe sound as a wave", "输出\n此刻的声音波形"});
}

void ScopePicture::tick(double dt) {
    Picture::tick(dt);
    const auto* v = link_.visuals();
    if (v == nullptr || v->output.written() == written_) {
        if (level_ > 0.001f) {                              // nothing comes any more: the line comes to rest
            level_ *= static_cast<float>(std::exp(-dt / 0.06));
            requestFrame();
        }
        return;
    }
    written_ = v->output.written();
    v->output.read(samples_.data(), static_cast<int>(samples_.size()));
    int start = 0;
    for (int i = 1; i < kLength; ++i)
        if (samples_[static_cast<std::size_t>(i - 1)] <= 0.0f && samples_[static_cast<std::size_t>(i)] > 0.0f) {
            start = i;
            break;
        }
    std::copy_n(samples_.begin() + start, kLength, shown_.begin());
    level_ = 1.0f;
}

void ScopePicture::drawPicture(Canvas& c, RectF plot) {
    drawGrid(c, plot, 4, 2);
    const int n = std::max(8, static_cast<int>(plot.w / 1.5f));
    line_.resize(static_cast<std::size_t>(n) + 1);
    for (int i = 0; i <= n; ++i) {
        const auto at = static_cast<std::size_t>(i * (kLength - 1) / n);
        line_[static_cast<std::size_t>(i)] = {plot.x + plot.w * static_cast<float>(i) / static_cast<float>(n), plot.cy() - std::clamp(shown_[at] * level_, -1.0f, 1.0f) * plot.h * 0.5f};
    }
    stroke(c, line_, ink(), 1.5f);
}

// ------------------------------------------------------------------------------------------ filter
float voiceFilterDb(int type, bool steep, double cutoff, double resonance, double hz, double sampleRate) noexcept {
    const auto warp = [&](double f) { return std::tan(std::numbers::pi * std::clamp(f, 10.0, sampleRate * 0.45) / sampleRate); };
    const double u = warp(hz) / warp(cutoff), level = 1.0 - 0.3 * resonance;
    const std::complex<double> s(0.0, u);
    double gain = 1.0;
    if (type == 4) {
        const std::complex<double> pole = 1.0 + s;
        gain = std::abs(1.0 / (pole * pole * pole * pole + 4.1 * resonance)) * (1.0 + 1.6 * resonance);
    } else {
        const auto stage = [&](double k) {
            const std::complex<double> below = 1.0 + s * k + s * s;
            const std::complex<double> above = type == 0 ? std::complex<double>(1.0) : type == 1 ? s * std::sqrt(k) : type == 2 ? s * s : 1.0 + s * s;
            return std::abs(above / below);
        };
        const double q = steep ? 1.3066 : 0.7071;
        gain = stage(1.0 / (q * std::exp2(resonance * std::log2(12.0 / q))));
        if (steep) gain *= stage(1.0 / 0.5412);
    }
    return static_cast<float>(20.0 * std::log10(std::max(1.0e-6, gain * level)));
}

namespace {
constexpr float kTopDb = 24.0f, kLowDb = -34.0f;
float placeOfDb(float db) noexcept { return (db - kLowDb) / (kTopDb - kLowDb); }
}  // namespace

VoiceFilterPicture::VoiceFilterPicture(DeviceLink& link, int firstType, int liveCutoff)
    : HandlePicture(link), firstType_(firstType), liveCutoff_(liveCutoff), type_(link.param("filter_type")), slope_(link.param("filter_slope")), cutoff_(link.param("cutoff")), resonance_(link.param("resonance")),
      envelope_(link.param("filter_env")) {
    handleReach = 16.0f;
    setTip({"Filter\nDrag the dot: sideways the cutoff, up and down the resonance", "滤波\n拖动圆点：左右是截止频率，上下是共振"});
}

void VoiceFilterPicture::drawPicture(Canvas& c, RectF plot) {
    const double rate = ui.engine().sampleRate();
    const int type = std::max(0, type_.choice() - firstType_);
    if (isStale()) sample(line_, plot, [&](float x) { return isOff() ? placeOfDb(0.0f) : placeOfDb(voiceFilterDb(type, slope_.choice() == 1, cutoff_.shown(), resonance_.place(), SpectrumDisplay::hzAt(x), rate)); });
    drawHzGrid(c, theme(), plot, plot.h > 62.0f);
    const float strength = isOff() ? 0.10f : 0.28f;
    drawCurve(c, plot, line_, isOff() ? ink().fade(0.45f) : ink(), 0.0f, strength);
    if (isOff()) {
        note(c, plot.inset(6.0f, 5.0f), ui.tr("Filter off", "滤波器已关闭"));
        return;
    }
    // How far the envelope opens or closes it.
    if (envelope_.exists() && std::abs(envelope_.shown()) > 0.5) {
        const float from = SpectrumDisplay::placeOf(cutoff_.shown()), to = std::clamp(SpectrumDisplay::placeOf(cutoff_.shown() * std::exp2(envelope_.shown() / 12.0)), 0.0f, 1.0f), y = plot.y + 5.0f;
        const float x0 = plot.x + plot.w * std::min(from, to), x1 = plot.x + plot.w * std::max(from, to);
        c.box({x0, y - 1.0f, std::max(2.0f, x1 - x0), 2.0f}, ink().withAlpha(0.45f), 1.0f);
        c.circle(plot.x + plot.w * to, y, 2.2f, ink().withAlpha(0.8f));
    }
    if (liveCutoff_ >= 0 && link_.isActive()) {
        if (const float hz = link_.visual(liveCutoff_); hz > 10.0f) {
            const float x = SpectrumDisplay::placeOf(hz), y = placeOfDb(voiceFilterDb(type, slope_.choice() == 1, cutoff_.shown(), resonance_.place(), cutoff_.shown(), rate));
            c.gradient({plot.x + plot.w * x - 0.75f, plot.y, 1.5f, plot.h}, theme().text.withAlpha(0.0f), theme().text.withAlpha(0.4f));
            drawDot(c, plot.x + plot.w * x, plot.bottom() - plot.h * std::clamp(y, 0.0f, 1.0f), ink(), 2.6f);
        }
    }
    drawHandles(c, plot);
}

void VoiceFilterPicture::layHandles(std::vector<Handle>& all) {
    if (!isOff()) all.push_back({SpectrumDisplay::placeOf(cutoff_.shown()), 0.52f + 0.42f * resonance_.place(), {cutoff_, resonance_}, {"Cutoff and resonance", "截止与共振"}});
}

void VoiceFilterPicture::moveHandle(int, float x, float y) { link_.change({{cutoff_, SpectrumDisplay::hzAt(x)}, {resonance_, resonance_.spec().fromNormal(std::clamp((y - 0.52f) / 0.42f, 0.0f, 1.0f))}}, ui.tr("Cutoff and resonance", "截止与共振")); }

// ---------------------------------------------------------------------------------------------- LFO
LfoWavePicture::LfoWavePicture(DeviceLink& link, Param shape, Param phase, Param depth, std::function<float()> now)
    : Picture(link), shape_(shape), phase_(phase), depth_(depth), now_(std::move(now)) {}

void LfoWavePicture::drawPicture(Canvas& c, RectF plot) {
    const bool used = !depth_.exists() || depth_.shown() != 0.0;
    if (isStale()) {
        const auto wave = [this](double cycles) {
            const double whole = std::floor(cycles);
            return 0.5f + 0.44f * lfoShape(static_cast<LfoShape>(shape_.choice()), cycles - whole, static_cast<std::int64_t>(whole) + 3);
        };
        sample(left_, plot, [&](float x) { return wave(static_cast<double>(x) * 1.9999); }, 1.0f);
        const double apart = phase_.exists() ? phase_.shown() / 360.0 : 0.0;
        right_.clear();
        if (apart > 0.001) sample(right_, plot, [&](float x) { return wave(static_cast<double>(x) * 1.9999 + apart); }, 1.0f);
    }
    c.rect({plot.x, plot.cy(), plot.w, c.hairline()}, theme().gridBeat);
    const Color color = used ? ink() : ink().fade(0.45f);
    if (right_.size() > 1) stroke(c, right_, color.fade(0.45f), 1.3f);
    drawCurve(c, plot, left_, color, 0.5f, used ? 0.18f : 0.07f, 1.7f);
    if (used && now_ && link_.isActive()) drawDot(c, plot.right() - 2.0f, plot.cy() - 0.44f * plot.h * std::clamp(now_(), -1.0f, 1.0f), ink(), 2.6f);
}

void addRate(DeviceLink& link, Section& section, const std::string& sync, const std::string& rate) {
    section.choice(sync, 3);
    section.knob(rate);
    section.usedWhile([p = link.param(sync)] { return p.choice() == 0; });
}

// --------------------------------------------------------------------------------------------- pair
PicturePair::PicturePair(UiContext& context, std::unique_ptr<View> left, std::unique_ptr<View> right, float leftPart) : View(context), left_(std::move(left)), right_(std::move(right)), leftPart_(leftPart) {
    setInterceptsMouseClicks(false, true);
    addAndMakeVisible(*left_);
    addAndMakeVisible(*right_);
}

void PicturePair::resized() {
    const int w = getWidth(), h = getHeight(), left = leftPart_ > 0.0f ? juce::roundToInt(static_cast<float>(w) * leftPart_) : std::min(h, w * 6 / 10);
    left_->setBounds(0, 0, left - 2, h);
    right_->setBounds(left + 2, 0, w - left - 2, h);
}

// ------------------------------------------------------------------------------------------ levels
LevelPicture::LevelPicture(DeviceLink& link, Look look) : HandlePicture(link), look_(std::move(look)), levels_(200), seconds_(200), reductions_(200), opens_(200) {
    levels_.fill(-100.0f);
    seconds_.fill(-100.0f);
    handleReach = 9.0f;
}

void LevelPicture::tick(double dt) {
    HandlePicture::tick(dt);
    // After the last sound the picture runs empty, then it rests.
    const bool active = link_.isActive();
    if (active) quiet_ = 0;
    if (quiet_ > static_cast<int>(levels_.size())) return;
    if (active) {
        level_ = std::max(level_, look_.level ? look_.level() : -100.0f);
        second_ = std::max(second_, look_.second ? look_.second() : -100.0f);
        reduction_ = std::max(reduction_, look_.reduction ? look_.reduction() : 0.0f);
        open_ = std::max(open_, !look_.open || look_.open() ? 1.0f : 0.0f);
    }
    constexpr double kEntry = 1.0 / 50.0;                   // the same speed on every screen
    waited_ = std::min(waited_ + dt, 0.25);
    while (waited_ >= kEntry) {
        waited_ -= kEntry;
        // Falls no faster than a meter does, or the gaps between two beats of a wave would make a comb of it.
        constexpr float kFall = 2.5f;
        lastLevel_ = std::max(level_, lastLevel_ - kFall);
        lastSecond_ = std::max(second_, lastSecond_ - kFall);
        levels_.push(lastLevel_);
        seconds_.push(lastSecond_);
        reductions_.push(reduction_);
        opens_.push(open_);
        ++quiet_;
        if (waited_ < kEntry) {
            level_ = second_ = -100.0f;
            reduction_ = open_ = 0.0f;
        }
    }
    requestFrame();
}

void LevelPicture::curve(Line& line, RectF plot, const History& values, const std::function<float(float)>& y) const {
    line.resize(values.size());
    const float step = plot.w / static_cast<float>(values.size() - 1);
    for (std::size_t i = 0; i < values.size(); ++i) line[i] = {plot.x + step * static_cast<float>(i), y(values[i])};
}

void LevelPicture::drawPicture(Canvas& c, RectF plot) {
    const Theme& t = theme();
    const auto yOf = [&](float db) { return plot.bottom() - plot.h * std::clamp(place(db), 0.0f, 1.0f); };
    for (float db = look_.top; db > look_.bottom; db -= 12.0f) {
        const float y = yOf(db);
        c.rect({plot.x, y, plot.w, c.hairline()}, t.gridBeat.fade(db == 0.0f ? 0.9f : 0.4f));
        if (plot.h > 70.0f && y > plot.y + 6.0f && y < plot.bottom() - 4.0f) c.text(fonts::tiny, plot.x + 4.0f, y - 2.0f, std::to_string(static_cast<int>(db)), t.lcdDim.mix(t.textDim, 0.35f));
    }
    if (quiet_ <= static_cast<int>(levels_.size())) {
        curve(drawn_, plot, levels_, yOf);
        const bool plain = !look_.open && !look_.second;
        const Color hill = ink();
        c.area(drawn_, plot.bottom(), hill.withAlpha(plain ? 0.42f : 0.20f), hill.withAlpha(0.06f));
        stroke(c, drawn_, hill.withAlpha(plain ? 0.9f : 0.45f), 1.3f);
        if (look_.second) {
            curve(drawn_, plot, seconds_, yOf);
            c.area(drawn_, plot.bottom(), hill.withAlpha(0.45f), hill.withAlpha(0.10f));
            stroke(c, drawn_, hill, 1.4f);
        }
        if (look_.open) {
            // Bright where the sound was let through.
            for (std::size_t from = 0; from < drawn_.size();) {
                if (opens_[from] < 0.5f) {
                    ++from;
                    continue;
                }
                std::size_t to = from;
                while (to + 1 < drawn_.size() && opens_[to + 1] >= 0.5f) ++to;
                if (to > from) {
                    part_.assign(drawn_.begin() + static_cast<std::ptrdiff_t>(from), drawn_.begin() + static_cast<std::ptrdiff_t>(to) + 1);
                    c.area(part_, plot.bottom(), hill.withAlpha(0.45f), hill.withAlpha(0.12f));
                    stroke(c, part_, hill, 1.4f);
                }
                from = to + 1;
            }
        }
        if (look_.reduction) {
            const float perDb = plot.h / (look_.top - look_.bottom);
            curve(drawn_, plot, reductions_, [&](float db) { return plot.y + std::min(db * perDb, plot.h * 0.9f); });
            fillTo(c, drawn_, plot.y, t.warn.withAlpha(0.28f));
            if (std::any_of(drawn_.begin(), drawn_.end(), [&](const auto& p) { return p.y > plot.y + 0.5f; })) stroke(c, drawn_, t.warn.withAlpha(0.9f), 1.3f);
        }
    }
    if (!line_.exists()) return;
    const auto& all = handles();
    for (std::size_t i = 0; i < all.size(); ++i) {
        const float y = plot.bottom() - plot.h * all[i].y, over = glow(static_cast<int>(i));
        c.rect({plot.x, y - 0.5f - 0.25f * over, plot.w, 1.0f + 0.5f * over}, t.accent.withAlpha((i == 0 ? 0.75f : 0.45f) + 0.25f * over));
    }
    drawHandles(c, plot);
}

void LevelPicture::layHandles(std::vector<Handle>& all) {
    if (!line_.exists()) return;
    all.push_back({0.94f, std::clamp(place(line_.shown()), 0.0f, 1.0f), {line_}, {}, true, false});
    if (below_.exists() && below_.shown() > 0.05) all.push_back({0.88f, std::clamp(place(line_.shown() - below_.shown()), 0.0f, 1.0f), {below_}, {}, true, false});
}

void LevelPicture::moveHandle(int handle, float, float y) {
    if (handle == 0) link_.change({{line_, static_cast<double>(db(y))}});
    else link_.change({{below_, line_.value() - static_cast<double>(db(y))}});
}

// ------------------------------------------------------------------------------------------ helpers
std::string shortHz(double hz) {
    const auto digits = [](double v, int places) { return juce::String(v, places).toStdString(); };
    if (hz >= 10000.0) return digits(hz / 1000.0, 0) + "k";
    if (hz >= 1000.0) return digits(hz / 1000.0, std::abs(hz / 1000.0 - std::round(hz / 1000.0)) < 0.05 ? 0 : 1) + "k";
    return digits(hz, 0);
}

void drawHzGrid(Canvas& c, const Theme& t, RectF plot, bool named) {
    for (const int hz : {50, 100, 200, 500, 1000, 2000, 5000, 10000}) {
        const float x = plot.x + plot.w * SpectrumDisplay::placeOf(hz);
        const bool strong = hz == 100 || hz == 1000 || hz == 10000;
        c.rect({x, plot.y, c.hairline(), plot.h}, t.gridBeat.fade(strong ? 0.85f : 0.35f));
        if (named && strong && x + 24.0f < plot.right()) c.text(fonts::tiny, x + 3.0f, plot.bottom() - 4.0f, shortHz(hz), t.lcdDim.mix(t.textDim, 0.35f));
    }
}

}  // namespace bitlody::ui
