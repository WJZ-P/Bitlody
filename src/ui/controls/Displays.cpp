#include "ui/controls/Displays.h"

#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

float faceRadius(const Theme& t, RectF r) noexcept { return r.h < 24.0f ? t.controlRadius : t.controlRadius * 1.75f; }

// Where the picture goes, with and without a face, so that displays fit when they lie on top of each other.
RectF plotOf(RectF area) noexcept { return area.inset(std::min(6.0f, area.w / 4.0f), std::min(5.0f, area.h / 4.0f)); }

}  // namespace

// ----------------------------------------------------------------------------------------- curve
CurveDisplay::CurveDisplay(UiContext& context, Tint tint) : Control(context), tint_(tint), shown_(kSamples, 0.0f), target_(kSamples, 0.0f) {
    focusable = false;
    line_.reserve(kSamples);
}

void CurveDisplay::setCurve(const std::function<float(float)>& curve) {
    std::vector<float> next(kSamples);
    for (int i = 0; i < kSamples; ++i) {
        const float y = curve(static_cast<float>(i) / (kSamples - 1));
        next[static_cast<std::size_t>(i)] = std::isfinite(y) ? std::clamp(y, -0.2f, 1.2f) : 0.0f;
    }
    take(next);
}

void CurveDisplay::setPoints(const std::vector<gfx::Point>& points) {
    std::vector<float> next(kSamples, points.empty() ? 0.0f : points.back().y);
    std::size_t k = 0;
    for (int i = 0; i < kSamples && !points.empty(); ++i) {
        const float x = static_cast<float>(i) / (kSamples - 1);
        while (k + 1 < points.size() && points[k + 1].x < x) ++k;
        const auto& a = points[k];
        const auto& b = points[std::min(k + 1, points.size() - 1)];
        next[static_cast<std::size_t>(i)] = x <= a.x || b.x <= a.x ? a.y : a.y + (b.y - a.y) * clamp01((x - a.x) / (b.x - a.x));
    }
    take(next);
}

void CurveDisplay::take(const std::vector<float>& target) {
    if (target == target_ && placed_) return;
    target_ = target;
    if (!placed_ || ui.reducedMotion) shown_ = target_;
    morphing_ = shown_ != target_;
    requestFrame();
}

void CurveDisplay::setMarker(std::optional<float> x) {
    if (marker_ == x) return;
    marker_ = x;
    requestFrame();
}

void CurveDisplay::setNodes(std::vector<Node> nodes) {
    nodes_ = std::move(nodes);
    const int n = static_cast<int>(nodes_.size());
    if (over_ >= n) over_ = -1;
    if (held_ >= n) held_ = -1;
    requestFrame();
}

float CurveDisplay::valueAt(float x) const noexcept {
    const float at = clamp01(x) * (kSamples - 1);
    const auto i = static_cast<std::size_t>(at), j = std::min<std::size_t>(i + 1, kSamples - 1);
    return shown_[i] + (shown_[j] - shown_[i]) * (at - static_cast<float>(i));
}

int CurveDisplay::nodeAt(float x, float y) const noexcept {
    const RectF p = plotOf(area());
    int best = -1;
    float nearest = 13.0f;
    for (std::size_t i = 0; i < nodes_.size(); ++i)
        if (const float d = std::hypot(p.x + nodes_[i].x * p.w - x, p.bottom() - nodes_[i].y * p.h - y); d < nearest) {
            nearest = d;
            best = static_cast<int>(i);
        }
    return best;
}

std::string CurveDisplay::describe() const {
    if (nodes_.empty()) return tooltip;
    return ui.tr("Drag the handles · Shift for fine steps · Double-click resets", "拖动控制点 · Shift 微调 · 双击复位");
}

void CurveDisplay::tick(double dt) {
    Control::tick(dt);
    placed_ = true;
    if (morphing_) {
        const auto k = static_cast<float>(1.0 - std::exp(-std::min(dt, 0.1) / 0.045));
        float rest = 0.0f;
        for (std::size_t i = 0; i < kSamples; ++i) {
            shown_[i] += (target_[i] - shown_[i]) * k;
            rest = std::max(rest, std::abs(target_[i] - shown_[i]));
        }
        if (rest < 0.0015f || ui.reducedMotion) {
            shown_ = target_;
            morphing_ = false;
        }
        requestFrame();
    }
    glow_.set(activeNode() >= 0 ? 1.0f : 0.0f);
    animate(glow_, dt);
}

void CurveDisplay::mouseMove(const juce::MouseEvent& e) {
    if (const int at = nodeAt(mouseX(e), mouseY(e)); at != over_) {
        over_ = at;
        setMouseCursor(at >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        requestFrame();
    }
}

void CurveDisplay::mouseExit(const juce::MouseEvent& e) {
    over_ = -1;
    Control::mouseExit(e);
}

void CurveDisplay::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    const RectF p = plotOf(area());
    const int at = nodeAt(mouseX(e), mouseY(e));
    if (e.getNumberOfClicks() == 2) {
        if (at >= 0) fire(onNodeReset, at);
        else fire(onBackground, clamp01((mouseX(e) - p.x) / p.w), clamp01((p.bottom() - mouseY(e)) / p.h));
        return;
    }
    if (at < 0) return;
    held_ = over_ = at;
    nodeX_ = nodes_[static_cast<std::size_t>(at)].x;
    nodeY_ = nodes_[static_cast<std::size_t>(at)].y;
    lastX_ = mouseX(e);
    lastY_ = mouseY(e);
    sinkWithoutRipple();
    fire(onNodeBegin, at);
}

void CurveDisplay::mouseDrag(const juce::MouseEvent& e) {
    if (held_ < 0) return;
    const RectF p = plotOf(area());
    const float k = e.mods.isShiftDown() ? 0.15f : 1.0f;
    nodeX_ += (mouseX(e) - lastX_) / p.w * k;
    nodeY_ -= (mouseY(e) - lastY_) / p.h * k;
    lastX_ = mouseX(e);
    lastY_ = mouseY(e);
    fire(onNodeDrag, held_, clamp01(nodeX_), clamp01(nodeY_));
}

void CurveDisplay::mouseUp(const juce::MouseEvent&) {
    const int node = std::exchange(held_, -1);
    if (node < 0) return;
    rise();
    fire(onNodeEnd, node);
}

void CurveDisplay::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    const auto* scrolled = findParentComponentOfClass<ScrollView>();
    const int at = activeNode();
    if (at < 0 || !onNodeWheel || !isEnabled() || (scrolled != nullptr && scrolled->isScrolling())) {
        Control::mouseWheelMove(e, wheel);
        return;
    }
    if (const float n = wheelNotches(wheel); n != 0.0f && !wheel.isInertial) fire(onNodeWheel, at, e.mods.isShiftDown() ? n * 0.2f : n);
}

void CurveDisplay::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const RectF r = area(), p = plotOf(r);
    const Color color = tint_.in(t);
    if (face) {
        c.box(r, paint::screen(t), faceRadius(t, r));
        const Color grid = paint::screenInk(t).withAlpha(0.14f);
        for (int i = 1; i < columns; ++i) c.rect({p.x + p.w * static_cast<float>(i) / static_cast<float>(columns), p.y, c.hairline(), p.h}, grid);
        for (int i = 1; i < rows; ++i) c.rect({p.x, p.y + p.h * static_cast<float>(i) / static_cast<float>(rows), p.w, c.hairline()}, grid);
    }
    line_.clear();
    for (int i = 0; i < kSamples; ++i) line_.push_back({p.x + p.w * static_cast<float>(i) / (kSamples - 1), p.bottom() - p.h * shown_[static_cast<std::size_t>(i)]});
    const float base = p.bottom() - p.h * zero;
    if (fills && zero <= 0.0f) {
        c.area(line_, p.bottom(), color.withAlpha(0.34f), color.withAlpha(0.05f));
    } else if (fills) {
        for (std::size_t i = 0; i + 1 < line_.size(); ++i) {
            const auto &a = line_[i], &b = line_[i + 1];
            c.trapezoid(a.x, b.x - a.x, std::min(a.y, base), std::min(b.y, base), std::max(a.y, base), std::max(b.y, base), color.withAlpha(0.22f));
        }
        c.rect({p.x, base - c.hairline() / 2.0f, p.w, c.hairline()}, color.withAlpha(0.4f));
    }
    c.polyline(line_, color.lighter(0.15f), 1.8f);

    if (marker_) {
        const float x = p.x + p.w * clamp01(*marker_), y = p.bottom() - p.h * valueAt(*marker_);
        c.glow({x - 2.0f, y - 2.0f, 4.0f, 4.0f}, 2.0f, 8.0f, color.withAlpha(0.8f * t.glow));
        c.circle(x, y, 2.8f, t.text, color, 1.0f);
    }
    for (std::size_t i = 0; i < nodes_.size(); ++i) {
        const Node& n = nodes_[i];
        const float g = static_cast<int>(i) == activeNode() ? glow_.value() : 0.0f, x = p.x + p.w * clamp01(n.x), y = p.bottom() - p.h * clamp01(n.y), rad = 5.0f + 1.2f * g;
        const Color fill = n.on ? n.tint.in(t) : t.raised;
        if (n.on) c.glow({x - rad, y - rad, rad * 2.0f, rad * 2.0f}, rad, 7.0f + 3.0f * g, fill.withAlpha((0.25f + 0.35f * g) * t.glow));
        c.circle(x, y, rad, fill, paint::gripColor(t).fade(0.85f), 1.2f);
        if (!n.label.empty()) c.text({gfx::Face::bold, 8.0f}, x, y + 2.8f, n.label, paint::onFill(t, fill), Align::center);
    }
}

// -------------------------------------------------------------------------------------- waveform
WaveformDisplay::WaveformDisplay(UiContext& context, Style style, Tint tint) : Control(context), style_(style), tint_(tint) { focusable = false; }

void WaveformDisplay::setPeaks(WaveformPeaksPtr peaks) {
    if (peaks == peaks_) return;
    peaks_ = std::move(peaks);
    stale_ = true;
    if (peaks_ != nullptr) loading_ = false;
    if (ui.reducedMotion) appear_.finish();
    else appear_.restart();
    requestFrame();
}

void WaveformDisplay::setLoading(bool loading) {
    if (loading_ == loading) return;
    loading_ = loading;
    requestFrame();
}

void WaveformDisplay::setRange(double startFrame, double endFrame) {
    if (start_ == startFrame && end_ == endFrame) return;
    start_ = startFrame;
    end_ = endFrame;
    stale_ = true;
    requestFrame();
}

void WaveformDisplay::setProgress(std::optional<float> position) {
    if (position == progress_) return;
    progress_ = position;
    requestFrame();
}

// Bars and the gaps between them are whole physical pixels, or some would look thicker than others.
WaveformDisplay::Bars WaveformDisplay::bars(float scale) noexcept {
    const float step = std::max(2.0f, std::round(2.1f * scale)), gap = std::max(1.0f, std::round(0.55f * scale));
    return {step / scale, (step - gap) / scale};
}

// One column per bar, or per pixel. Only again when the size, the range or the file changed.
void WaveformDisplay::measure(float scale) {
    stale_ = false;
    scale_ = scale;
    lanes_[0].clear();
    lanes_[1].clear();
    const RectF p = plot();
    if (peaks_ == nullptr || peaks_->frames <= 0 || p.w < 1.0f) return;
    const double from = end_ > start_ ? start_ : 0.0, to = end_ > start_ ? end_ : static_cast<double>(peaks_->frames), columns = std::max(1.0, std::floor(static_cast<double>(style_ == Style::bars ? p.w / bars(scale).step : p.w * std::min(scale, 2.0f)))), step = (to - from) / columns;
    const auto n = static_cast<std::size_t>(columns);
    const bool two = style_ == Style::solid && peaks_->channels == 2 && p.h >= 60.0f;
    float loudest = 0.0f;
    for (std::size_t i = 0; i < n; ++i) {
        const double a = from + step * static_cast<double>(i);
        const auto l = peaks_->read(0, a, a + step), r = peaks_->channels == 2 ? peaks_->read(1, a, a + step) : l;
        const auto column = [&loudest](int low, int high) {
            const Column c{static_cast<float>(low) / 127.0f, static_cast<float>(high) / 127.0f};
            loudest = std::max({loudest, -c.low, c.high});
            return c;
        };
        if (two) {
            lanes_[0].push_back(column(l.low, l.high));
            lanes_[1].push_back(column(r.low, r.high));
        } else {
            lanes_[0].push_back(column(std::min(l.low, r.low), std::max(l.high, r.high)));
        }
    }
    if (!normalized || loudest < 0.001f) return;
    for (auto& lane : lanes_)
        for (auto& c : lane) c = {c.low / loudest, c.high / loudest};
}

void WaveformDisplay::tick(double dt) {
    Control::tick(dt);
    animate(appear_, dt);
    if (loading_ && peaks_ == nullptr && !ui.reducedMotion) requestFrame();
}

void WaveformDisplay::seek(float x) {
    const RectF p = plot();
    if (p.w > 0.0f) fire(onSeek, clamp01((x - p.x) / p.w));
}

void WaveformDisplay::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e) || !onSeek) return;
    held_ = true;
    sink(mouseX(e), mouseY(e));
    seek(mouseX(e));
}

void WaveformDisplay::mouseDrag(const juce::MouseEvent& e) {
    if (held_) seek(mouseX(e));
}

void WaveformDisplay::mouseUp(const juce::MouseEvent&) {
    if (std::exchange(held_, false)) rise();
}

void WaveformDisplay::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const RectF r = area(), p = plot();
    if (face) {
        c.box(r, paint::screen(t).mix(t.raised, onSeek ? 0.12f * hover() : 0.0f), faceRadius(t, r));
        if (onSeek) drawRipple(c, r, faceRadius(t, r), t.text.fade(0.5f));
    }
    const Color on = tint_.in(t), off = style_ == Style::bars ? t.textFaint : progress_ ? t.textFaint : on;
    const float mid = p.cy(), at = progress_ ? p.x + p.w * clamp01(*progress_) : p.x;
    const Bars bar = bars(c.scale());
    if (stale_ || scale_ != c.scale()) measure(c.scale());
    if (lanes_[0].empty()) {
        // No sound known: a dotted line, with a wave running through it while the file is being read.
        const int n = std::max(1, static_cast<int>(p.w / bar.step));
        for (int i = 0; i < n; ++i) {
            const float wave = loading_ && !ui.reducedMotion ? std::max(0.0f, std::sin(static_cast<float>(std::fmod(c.time * 5.0, 2.0 * std::numbers::pi)) - static_cast<float>(i) * bar.step * 0.073f)) : 0.0f, h = bar.width + p.h * 0.3f * wave * wave;
            c.box({p.x + static_cast<float>(i) * bar.step, mid - h / 2.0f, bar.width, h}, t.textFaint.fade(0.6f + 0.4f * wave), bar.width / 2.0f);
        }
        return;
    }
    const auto grown = [&](std::size_t i, std::size_t n) {
        const float u = clamp01(appear_.linear() * 1.7f - 0.7f * static_cast<float>(i) / static_cast<float>(n));
        return 1.0f - (1.0f - u) * (1.0f - u) * (1.0f - u);
    };
    const int lanes = lanes_[1].empty() ? 1 : 2;
    for (int k = 0; k < lanes; ++k) {
        const auto& lane = lanes_[k];
        const std::size_t n = lane.size();
        const float h = p.h / static_cast<float>(lanes), y = p.y + h * (static_cast<float>(k) + 0.5f), step = style_ == Style::bars ? bar.step : p.w / static_cast<float>(n), half = h / 2.0f - 1.0f;
        for (std::size_t i = 0; i < n; ++i) {
            const float x = p.x + step * static_cast<float>(i), g = grown(i, n);
            if (style_ == Style::bars) {
                const float size = std::max(bar.width, std::max(lane[i].high, -lane[i].low) * 2.0f * half * g);
                c.box({x, y - size / 2.0f, bar.width, size}, x + bar.width / 2.0f <= at && progress_ ? on : off, bar.width / 2.0f);
                continue;
            }
            // Columns that touch each other: the shape stays closed when neighbours differ a lot.
            const Column a = lane[i], b = lane[std::min(i + 1, n - 1)];
            const float top = y - std::max(0.4f, a.high * half * g), bottom = y - std::min(-0.4f, a.low * half * g), top2 = y - std::max(0.4f, b.high * half * g), bottom2 = y - std::min(-0.4f, b.low * half * g);
            c.trapezoid(x, step, top, top2, bottom, bottom2, (progress_ && x < at ? on : off).fade(0.9f));
        }
    }
    if (!progress_) return;
    c.setSnap(false);
    c.box({at - 0.75f, p.y - 1.0f, 1.5f, p.h + 2.0f}, t.text.fade(0.9f), 0.75f);
    c.setSnap(true);
}

// ----------------------------------------------------------------------------------------- scope
ScopeDisplay::ScopeDisplay(UiContext& context, const ScopeBuffer* source, Tint tint) : Control(context), source_(source), tint_(tint) {
    focusable = false;
    setLength(1024);
}

void ScopeDisplay::setSource(const ScopeBuffer* source) {
    source_ = source;
    written_ = 0;
    requestFrame();
}

void ScopeDisplay::setLength(int samples) {
    length_ = std::clamp(samples, 64, 4096);
    samples_.assign(static_cast<std::size_t>(length_) * 2, 0.0f);
    shown_.assign(static_cast<std::size_t>(length_), 0.0f);
    line_.reserve(1024);
    requestFrame();
}

void ScopeDisplay::tick(double dt) {
    Control::tick(dt);
    const std::uint64_t now = source_ != nullptr ? source_->written() : 0;
    const bool fresh = now != written_;
    written_ = now;
    const float before = level_;
    if (fresh) {
        source_->read(samples_.data(), length_ * 2);
        float loudest = 0.0f;
        for (const float v : samples_) loudest = std::max(loudest, std::abs(v));
        level_ = std::isfinite(loudest) ? loudest : 0.0f;
        // Start at the latest point where the wave rises through zero after a real valley, so that it stands still.
        std::size_t start = static_cast<std::size_t>(length_);
        bool above = false;
        for (std::size_t i = static_cast<std::size_t>(length_); i > 0; --i) {
            if (samples_[i] > 0.0f && samples_[i - 1] <= 0.0f) {
                start = i;
                above = true;
            } else if (above && samples_[i - 1] < -0.15f * level_) {
                break;
            } else if (samples_[i - 1] > 0.0f) {
                above = false;
            }
        }
        std::copy_n(samples_.begin() + static_cast<std::ptrdiff_t>(start), length_, shown_.begin());
    } else if (level_ > 0.0f) {
        // The engine has stopped: the line comes to rest.
        const auto k = static_cast<float>(std::exp(-dt / 0.06));
        for (float& v : shown_) v *= k;
        level_ = level_ < 0.002f || ui.reducedMotion ? 0.0f : level_ * k;
        if (level_ == 0.0f) std::fill(shown_.begin(), shown_.end(), 0.0f);
    }
    if (level_ > 0.0005f || before > 0.0005f) requestFrame();
}

void ScopeDisplay::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const RectF r = area(), p = plotOf(r);
    if (face) c.box(r, paint::screen(t), faceRadius(t, r));
    if (p.w < 4.0f) return;
    const Color color = tint_.in(t);
    // A point every unit, and every one the strongest of its samples: peaks do not come and go.
    const int n = std::clamp(static_cast<int>(p.w), 2, std::min(1000, length_));
    line_.clear();
    for (int i = 0; i < n; ++i) {
        const auto from = static_cast<std::size_t>(i) * static_cast<std::size_t>(length_) / static_cast<std::size_t>(n), to = std::max(from + 1, static_cast<std::size_t>(i + 1) * static_cast<std::size_t>(length_) / static_cast<std::size_t>(n));
        float v = 0.0f;
        for (std::size_t k = from; k < to; ++k)
            if (std::abs(shown_[k]) > std::abs(v)) v = shown_[k];
        line_.push_back({p.x + p.w * static_cast<float>(i) / static_cast<float>(n - 1), p.cy() - std::clamp(v, -1.0f, 1.0f) * p.h * 0.5f});
    }
    c.polyline(line_, color.fade(0.16f), 4.0f);
    c.polyline(line_, color, 1.5f);
}

// -------------------------------------------------------------------------------------- spectrum
namespace {
constexpr double kLowHz = 20.0, kHighHz = 20000.0;
constexpr float kFloorDb = -84.0f, kTilt = 3.0f;           // dB per octave added, so that music looks level
constexpr float kFallPerSecond = 1.3f;
}  // namespace

float SpectrumDisplay::placeOf(double hz) noexcept { return static_cast<float>(std::log(std::max(1.0, hz) / kLowHz) / std::log(kHighHz / kLowHz)); }
double SpectrumDisplay::hzAt(float place) noexcept { return kLowHz * std::pow(kHighHz / kLowHz, static_cast<double>(place)); }

SpectrumDisplay::SpectrumDisplay(UiContext& context, const ScopeBuffer* source, Style style, Tint tint) : Control(context), source_(source), style_(style), tint_(tint) {
    focusable = false;
    samples_.assign(static_cast<std::size_t>(fft_.size()), 0.0f);
    bins_.assign(static_cast<std::size_t>(fft_.bins()), 0.0f);
}

void SpectrumDisplay::setSource(const ScopeBuffer* source) {
    source_ = source;
    written_ = 0;
    requestFrame();
}

void SpectrumDisplay::setSampleRate(double sampleRate) {
    if (sampleRate_ == sampleRate || sampleRate <= 0.0) return;
    sampleRate_ = sampleRate;
    prepare();
}

float SpectrumDisplay::bandWidth() const noexcept { return style_ == Style::bars ? 6.0f : 2.0f; }

void SpectrumDisplay::prepare() {
    const auto n = static_cast<std::size_t>(std::clamp(static_cast<int>(plotOf(area()).w / bandWidth()), 2, 1000));
    shown_.assign(n, 0.0f);
    peaks_.assign(n, 0.0f);
    bands_.clear();
    line_.reserve(n);
    const double hz = fft_.binHz(sampleRate_);
    for (std::size_t i = 0; i < n; ++i) {
        const double from = hzAt(static_cast<float>(i) / static_cast<float>(n)) / hz, to = hzAt(static_cast<float>(i + 1) / static_cast<float>(n)) / hz;
        Band b{static_cast<int>(std::ceil(from)), static_cast<int>(std::ceil(to)), -1.0f, kTilt * static_cast<float>(std::log2(hzAt((static_cast<float>(i) + 0.5f) / static_cast<float>(n)) / 1000.0))};
        // Low frequencies: several columns share one bin, and it takes both neighbours to draw a smooth line.
        if (b.to <= b.from) {
            const double centre = (from + to) / 2.0;
            b.from = static_cast<int>(centre);
            b.mix = static_cast<float>(centre - b.from);
        }
        b.from = std::clamp(b.from, 0, fft_.bins() - 2);
        b.to = std::clamp(b.to, b.from + 1, fft_.bins() - 1);
        bands_.push_back(b);
    }
    requestFrame();
}

float SpectrumDisplay::decibels(int bin) const noexcept {
    const float v = bins_[static_cast<std::size_t>(std::clamp(bin, 0, fft_.bins() - 1))];
    return v > 1.0e-9f && std::isfinite(v) ? 20.0f * std::log10(v) : -180.0f;
}

float SpectrumDisplay::loudness(const Band& b) const noexcept {
    if (b.mix >= 0.0f) {
        // A smooth curve through the bins around it (Catmull-Rom), in dB, as that is what is drawn.
        const float p0 = decibels(b.from - 1), p1 = decibels(b.from), p2 = decibels(b.from + 1), p3 = decibels(b.from + 2), u = b.mix;
        return p1 + 0.5f * u * (p2 - p0 + u * (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3 + u * (3.0f * (p1 - p2) + p3 - p0)));
    }
    float loudest = -180.0f;
    for (int k = b.from; k < b.to; ++k) loudest = std::max(loudest, decibels(k));
    return loudest;
}

void SpectrumDisplay::tick(double dt) {
    Control::tick(dt);
    if (bands_.empty()) return;
    const std::uint64_t now = source_ != nullptr ? source_->written() : 0;
    const bool fresh = now != written_;
    written_ = now;
    if (!fresh && !moving_) return;
    if (fresh) {
        source_->read(samples_.data(), fft_.size());
        fft_.spectrum(samples_.data(), bins_.data());
    }
    const float fall = kFallPerSecond * static_cast<float>(std::min(dt, 0.1));
    bool any = false;
    for (std::size_t i = 0; i < bands_.size(); ++i) {
        const float at = fresh ? clamp01((loudness(bands_[i]) + bands_[i].tilt - kFloorDb) / -kFloorDb) : 0.0f;
        float& s = shown_[i];
        s = at >= s ? s + (at - s) * 0.65f : std::max(at, s - fall);
        if (s < 0.002f && at <= 0.0f) s = 0.0f;
        peaks_[i] = std::max(s, peaks_[i] - fall * 0.3f);
        any = any || s > 0.0f || peaks_[i] > 0.0f;
    }
    if (any || moving_) requestFrame();
    moving_ = any;
}

void SpectrumDisplay::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const RectF r = area(), p = plotOf(r);
    const Color color = tint_.in(t);
    if (face) c.box(r, paint::screen(t), faceRadius(t, r));
    if (showsScale) {
        const Color ink = paint::screenInk(t), grid = ink.withAlpha(0.14f);
        for (const int hz : {50, 100, 200, 500, 1000, 2000, 5000, 10000}) {
            const float x = p.x + p.w * placeOf(hz);
            c.rect({x, p.y, c.hairline(), p.h}, grid);
            if (r.h >= 50.0f && (hz == 100 || hz == 1000 || hz == 10000)) c.text(fonts::tiny, x + 3.0f, p.y + 7.0f, hz == 100 ? "100" : hz == 1000 ? "1k" : "10k", ink.fade(0.8f));
        }
    }
    if (bands_.empty()) return;
    const float step = p.w / static_cast<float>(shown_.size());
    if (style_ == Style::curve) {
        // A little average rounds the tips.
        const std::size_t last = shown_.size() - 1;
        line_.clear();
        for (std::size_t i = 0; i <= last; ++i) line_.push_back({p.x + step * (static_cast<float>(i) + 0.5f), p.bottom() - p.h * (0.5f * shown_[i] + 0.25f * (shown_[i == 0 ? 0 : i - 1] + shown_[std::min(i + 1, last)]))});
        c.area(line_, p.bottom(), color.withAlpha(0.42f), color.withAlpha(0.08f));
        c.polyline(line_, color, 1.3f);                      // opaque, or its joints would show
        return;
    }
    const float unit = std::max(3.0f, std::round(3.5f * c.scale())) / c.scale(), light = unit - std::max(1.0f, std::round(c.scale())) / c.scale();
    const int n = std::max(1, static_cast<int>(p.h / unit));
    for (std::size_t i = 0; i < shown_.size(); ++i) {
        const float x = p.x + step * static_cast<float>(i), level = shown_[i] * static_cast<float>(n);
        const int top = peaks_[i] > 0.0f ? static_cast<int>(peaks_[i] * static_cast<float>(n - 1)) : -1;
        for (int k = 0; k < n; ++k) {
            const float lit = k == top ? 0.85f : clamp01(level - static_cast<float>(k)), u = static_cast<float>(k) / static_cast<float>(n);
            c.box({x, p.bottom() - unit * static_cast<float>(k) - light, step - 1.5f, light}, t.meterOff.fade(0.7f).mix(color.mix(t.text, 0.35f * u), lit), 0.8f);
        }
    }
}

}  // namespace bitlody::ui
