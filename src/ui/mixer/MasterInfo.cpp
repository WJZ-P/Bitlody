#include "ui/mixer/MasterInfo.h"

#include "api/ErrorText.h"
#include "ui/controls/Paint.h"
#include "ui/mixer/Levels.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <string>
#include <utility>

namespace bitlody::ui::mixer {

namespace fonts = gfx::fonts;

namespace {

constexpr double kQuietest = -36.0, kLoudest = -4.0;     // ends of the loudness bar, LUFS
constexpr double kStreaming = -14.0;                     // where streaming services play
constexpr gfx::Font kLarge{gfx::Face::bold, 20.0f}, kMedium{gfx::Face::bold, 13.0f};

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }
float placeOf(double lufs) noexcept { return clamp01(static_cast<float>((lufs - kQuietest) / (kLoudest - kQuietest))); }

// Keeps a number as text and makes a new one only when it looks different.
void write(std::string& text, double& shown, double value) {
    const double rounded = value <= -69.95 ? kSilenceDb : std::round(value * 10.0) / 10.0;
    if (rounded == shown && !text.empty()) return;
    shown = rounded;
    text = rounded <= kSilenceDb ? "--" : levelText(rounded, false);
}

}  // namespace

MasterInfo::MasterInfo(UiContext& context)
    : View(context), scope_(&context.engine().masterScope()), samples_(ScopeBuffer::kSize), spectrum_(context, scope_, SpectrumDisplay::Style::bars, &Theme::meterLow), card_(*this),
      measure_(context, {"Measure song", "测量整首歌"}, "gauge", Button::Look::normal), spinner_(context) {
    id = "mixer.analysis";
    heard_ = scope_->written();
    spectrum_.id = "mixer.spectrum";
    card_.id = "mixer.loudness";
    measure_.id = "mixer.measure";
    measure_.font = fonts::small;
    measure_.setTip({"Listens to the whole song without playing it", "不用播放，直接计算整首歌的响度"});
    measure_.onClick = [this] { measureSong(); };
    spinner_.setSpinning(false);
    for (View* v : std::initializer_list<View*>{&spectrum_, &card_, &measure_, &spinner_}) addAndMakeVisible(*v);
}

void MasterInfo::setScope(const ScopeBuffer* scope) {
    scope_ = scope;
    heard_ = scope->written();
    spectrum_.setSource(scope);
}

void MasterInfo::resized() {
    auto r = getLocalBounds();
    measure_.setBounds(r.removeFromBottom(24));
    spinner_.setBounds(measure_.getBounds().withWidth(14).translated(8, 0).reduced(0, 5));
    r.removeFromBottom(6);
    card_.setBounds(r.removeFromBottom(std::min(118, r.getHeight())));
    r.removeFromBottom(6);
    // In a low panel the numbers matter more than the picture.
    spectrum_.setVisible(r.getHeight() >= 36);
    spectrum_.setBounds(r);
}

// ----------------------------------------------------------------------------------------- numbers
void MasterInfo::listen(double dt) {
    loudness_.setSampleRate(ui.engine().sampleRate());
    spectrum_.setSampleRate(ui.engine().sampleRate());
    const std::uint64_t written = scope_->written(), fresh = written - heard_;
    if (fresh == 0) {
        silence_ += dt;
        return;
    }
    heard_ = written;
    const int n = static_cast<int>(std::min<std::uint64_t>(fresh, ScopeBuffer::kSize));
    scope_->read(samples_.data(), n);
    double power = 0.0;
    for (int i = 0; i < n; ++i) power += static_cast<double>(samples_[static_cast<std::size_t>(i)]) * samples_[static_cast<std::size_t>(i)];
    power /= n;
    monoPower_ += (power - monoPower_) * (1.0 - std::exp(-n / (0.3 * std::max(1.0, ui.engine().sampleRate()))));
    silence_ = power > 1.0e-10 ? 0.0 : silence_ + dt;
    // The scope has the mean of left and right. What they have not in common is missing there, but the meter knows it.
    const MeterReading now = level ? level() : MeterReading{};
    const double both = static_cast<double>(now.rmsL) * now.rmsL + static_cast<double>(now.rmsR) * now.rmsR;
    loudness_.add(samples_.data(), n, monoPower_ > 1.0e-12 && both > 0.0 ? std::clamp(both / (2.0 * monoPower_), 1.0, 8.0) : 1.0);
}

void MasterInfo::tick(double dt) {
    listen(dt);
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        spectrum_.hint = ui.tr("Spectrum of the master, 20 Hz to 20 kHz", "主输出的频谱，20 Hz 到 20 kHz");
    }
    const bool sounding = silence_ < 3.5;        // until the window of three seconds is empty
    const double now = sounding ? loudness_.shortTerm() : kSilenceDb;
    write(now_, shownNow_, now);
    write(whole_, shownWhole_, loudness_.integrated());
    if (const double highest = peak ? peak() : kSilenceDb; highest != shownPeak_) {
        shownPeak_ = highest;
        room_ = highest <= kSilenceDb ? std::string("--") : levelText(highest, true);
    }
    bar_.set(placeOf(now));
    if (ui.reducedMotion) bar_.snap(bar_.target());
    else if (bar_.step(dt)) requestFrame();
    if (sounding) requestFrame();
    measure_.setEnabled(!measuring_ && ui.project().contentEnd() > 0);
}

// ---------------------------------------------------------------------------------------- measuring
void MasterInfo::measureSong() {
    if (measuring_) return;
    measuring_ = true;
    spinner_.setSpinning(true);
    measure_.setText({"Listening…", "测量中…"});
    CommandContext context{ui.session, ui.doc(), Actor::user()};
    const juce::Component::SafePointer<MasterInfo> self(this);
    ui.session.commands().execute(context, "analyze", Json::object(), [self, revision = ui.doc().revision()](CommandResult r) {
        if (self == nullptr) return;
        self->measuring_ = false;
        self->spinner_.setSpinning(false);
        self->measure_.setText({"Measure song", "测量整首歌"});
        self->requestFrame();
        if (!r) {
            if (self->ui.overlay != nullptr) self->ui.overlay->toast(errorText(r.error(), self->ui.chinese), Overlay::Tone::error);
            return;
        }
        const Json mix = r->data.value("mix", Json::object());
        self->measuredRevision_ = revision;
        self->showMeasured(mix.value("lufs", kSilenceDb), mix.value("true_peak", kSilenceDb));
    });
}

void MasterInfo::showMeasured(double lufs, double truePeak) {
    measured_ = lufs <= -70.0 ? std::string(ui.tr("silent", "没有声音")) : levelText(lufs, false) + " LUFS";
    if (ui.overlay == nullptr) return;
    std::string text = ui.tr("Whole song: ", "整首歌：") + measured_;
    if (lufs > -70.0) text += ui.tr(", true peak ", "，真峰值 ") + levelText(truePeak, true);
    ui.overlay->toast(std::move(text), truePeak > -1.0 ? Overlay::Tone::warning : Overlay::Tone::success);
}

// ------------------------------------------------------------------------------------------ picture
void MasterInfo::drawBar(Canvas& c, RectF r) const {
    const Theme& t = theme();
    const float scale = c.scale(), step = std::round(4.0f * scale) / scale, gap = std::max(1.0f, std::round(scale)) / scale;
    const int n = std::max(1, static_cast<int>((r.w + gap) / step));
    const float level = clamp01(bar_) * static_cast<float>(n), target = placeOf(kStreaming);
    const Color off = t.lcd.mix(t.lcdDim, 0.22f);           // the display is dark in every theme, the usual one may be light
    for (int i = 0; i < n; ++i) {
        const float at = (static_cast<float>(i) + 0.5f) / static_cast<float>(n);
        const Color on = at > placeOf(-8.0) ? t.meterHigh : at > target ? t.meterMid : t.meterLow;
        c.box({r.x + static_cast<float>(i) * step, r.y, step - gap, r.h}, off.mix(on, clamp01(level - static_cast<float>(i))), 0.8f);
    }
    const float mark = r.x + r.w * target;
    c.rect({mark - 0.5f, r.y - 2.0f, 1.0f, r.h + 4.0f}, t.lcdDim);
    c.text(fonts::tiny, mark, r.bottom() + 11.0f, "-14", t.lcdDim, Align::center);
    if (shownWhole_ > kSilenceDb) {
        const float x = r.x + r.w * placeOf(shownWhole_);
        c.circle(x, r.cy(), 3.2f, t.lcdText, t.lcd, 1.0f);
    }
}

void MasterInfo::Card::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF r = area().inset(press() * 0.6f);
    c.box(r, t.lcd, t.controlRadius * 1.5f);
    if (hover() > 0.01f) c.outline(r, t.lcdDim.fade(0.4f * hover()), t.controlRadius * 1.5f);
    const float left = r.x + 9.0f, right = r.right() - 9.0f;
    const bool tall = r.h >= 110.0f;

    // Now
    c.text(fonts::tiny, left, r.y + 14.0f, ui.tr("Short-term", "短期"), t.lcdDim);
    c.text(fonts::tiny, left, r.y + 26.0f, "LUFS", t.lcdDim.fade(0.7f));
    c.text(kLarge, right, r.y + 25.0f, info_.now_, t.lcdText, Align::right);
    // Since playback started
    c.text(fonts::tiny, left, r.y + 44.0f, ui.tr("Integrated", "整体"), t.lcdDim);
    c.text(kMedium, right, r.y + 45.0f, info_.whole_, paint::lcdInk(t), Align::right);
    if (tall) info_.drawBar(c, {left, r.y + 57.0f, right - left, 6.0f});

    // The room up to 0 dB
    const double peak = info_.shownPeak_;
    const bool heard = peak > kSilenceDb;
    const Color state = !heard ? t.lcdDim : peak >= 0.0 ? t.meterHigh : peak > -1.0 ? t.meterMid : t.meterLow;
    const float y = r.bottom() - 13.0f;
    c.rect({left, y - 17.0f, right - left, c.hairline()}, t.lcdDim.withAlpha(0.25f));
    if (heard) paint::led(c, t, left + 3.0f, y - 3.4f, 3.0f, state, 1.0f);
    else c.circle(left + 3.0f, y - 3.4f, 3.0f, t.lcd.mix(t.lcdDim, 0.22f));
    c.text(fonts::tiny, left + 11.0f, y, !heard ? ui.tr("Peak", "峰值") : peak >= 0.0 ? ui.tr("Clipping", "削波") : peak > -1.0 ? ui.tr("Nearly full", "快到顶了") : ui.tr("Peak", "峰值"), state);
    c.text(fonts::small, right, y + 0.5f, info_.room_, heard && peak >= 0.0 ? t.meterHigh : paint::lcdInk(t), Align::right);
    drawRipple(c, r, t.controlRadius * 1.5f, t.lcdText.fade(0.4f));
}

void MasterInfo::Card::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(mouseX(e), mouseY(e));
    fire(info_.onReset);
}

std::string MasterInfo::Card::hintText() {
    const double peak = info_.shownPeak_;
    std::string text;
    if (peak > kSilenceDb && peak < 0.0) {
        text = ui.tr("The master peaks at ", "主输出最高 ") + levelText(peak, true) + (peak > -1.0 ? ui.tr(", which leaves less than 1 dB. Streaming services want 1 dB", "，余量不到 1 dB，流媒体平台建议留 1 dB") : ui.tr(": there is room up to 0 dB", "，到 0 dB 还有余量"));
    } else if (peak >= 0.0) {
        text = ui.tr("The output clips at ", "输出已削波，最高 ") + levelText(peak, true) + ui.tr(". Lower the master or put a limiter on it", "。请调低主输出，或加一个限制器");
    } else {
        text = ui.tr("Loudness of the mix. Streaming services play at -14 LUFS", "混音的响度。流媒体平台按 -14 LUFS 播放");
    }
    if (!info_.measured_.empty()) text += ui.tr(" · Whole song ", " · 整首歌 ") + info_.measured_ + (info_.measuredRevision_ != ui.doc().revision() ? ui.tr(" (before the last change)", "（修改之前）") : "");
    return text + ui.tr(" · Click starts again", " · 点击重新开始");
}

}  // namespace bitlody::ui::mixer
