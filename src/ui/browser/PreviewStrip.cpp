#include "ui/browser/PreviewStrip.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui::browser {

namespace fonts = gfx::fonts;

namespace {

constexpr int kSide = 7, kTop = 23, kWaveHeight = 32, kButton = 20;
constexpr double kSpinAfter = 0.25;                 // seconds; what is quicker needs no ring

}  // namespace

PreviewStrip::PreviewStrip(UiContext& context, Audition& audition)
    : View(context), audition_(audition), wave_(context, WaveformDisplay::Style::bars),
      play_(context, "play.fill", {"Listen", "试听"}), tempo_(context, "metronome", {"Loops in the tempo of the song", "循环跟随歌曲速度"}, Button::Look::flat),
      auto_(context, "ear", {"Listen as soon as something is selected", "选中就自动试听"}, Button::Look::flat),
      volume_(context, ParamSpec::db("volume", "Preview volume", "试听音量", -36.0, 6.0, -6.0)), wait_(context) {
    id = "browser.preview";
    wave_.id = "browser.wave";
    wave_.face = false;
    wave_.focusable = false;
    wave_.hint = context.tr("Click to listen from there", "点击从这里开始试听");
    wave_.onSeek = [this](float position) {
        if (!subject_.canPlay) return;
        if (isMine() && audition_.seconds() > 0.0) audition_.seek(position);
        else if (onPlay) onPlay();
    };
    play_.id = "browser.play";
    play_.iconSize = 11.0f;
    play_.setEnabled(false);            // nothing is selected yet
    play_.onClick = [this] { if (onPlay) onPlay(); };
    tempo_.id = "browser.in_tempo";
    tempo_.toggles = true;
    tempo_.onToggle = [this](bool on) { if (onInTempo) onInTempo(on); };
    auto_.id = "browser.auto";
    auto_.toggles = true;
    auto_.onToggle = [this](bool on) { if (onAuto) onAuto(on); };
    volume_.id = "browser.volume";
    volume_.gripRadius = 4.0f;
    volume_.setValue(audition_.volume());
    volume_.onEnd = [this] { if (onVolume) onVolume(volume_.value()); };
    wait_.setSpinning(false);
    for (View* v : {static_cast<View*>(&wave_), static_cast<View*>(&play_), static_cast<View*>(&auto_), static_cast<View*>(&volume_)}) addAndMakeVisible(v);
    addChildComponent(tempo_);
    addChildComponent(wait_);           // it would begin with fading out
}

void PreviewStrip::show(Subject subject) {
    const bool other = subject.key != subject_.key;
    subject_ = std::move(subject);
    if (other) {
        shown_ = nullptr;
        wave_.setPeaks(nullptr);
        wave_.setProgress(std::nullopt);
    }
    play_.setEnabled(subject_.canPlay);
    if (tempo_.isVisible() != subject_.isLoop) {
        tempo_.setVisible(subject_.isLoop);
        resized();
    }
    requestFrame();
}

void PreviewStrip::resized() {
    const int x = static_cast<int>(box().x) + kSide, w = getWidth() - 2 * x, right = x + w;
    wave_.setBounds(x + 1, kTop, w - 2, kWaveHeight);
    const int y = kTop + kWaveHeight + 5;
    play_.setBounds(x, y, 28, kButton);
    wait_.setBounds(x + 35, y + 2, 16, 16);
    const int slider = std::clamp(w - 150, 44, 92);
    volume_.setBounds(right - slider, y, slider, kButton);
    auto_.setBounds(right - slider - 44, y, 22, kButton);
    tempo_.setBounds(right - slider - 68, y, 22, kButton);
}

void PreviewStrip::tick(double) {
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        wave_.hint = ui.tr("Click to listen from there", "点击从这里开始试听");
        auto_.hint = ui.tr("Listen automatically · Click to switch", "自动试听 · 点击开关 · 开启后选中即播放");
    }
    audition_.tick();
    const bool mine = isMine(), busy = mine && audition_.isBusy();
    if (std::exchange(playing_, busy) != busy) {
        play_.setIcon(busy ? "stop.fill" : "play.fill");
        play_.setTip(busy ? Caption{"Stop", "停止试听"} : Caption{"Listen", "试听"});
    }
    const bool waits = mine && audition_.waitingFor() > kSpinAfter;
    if (waits) wait_.setVisible(true);
    wait_.setSpinning(waits);

    // Files have a picture of their own; everything else has one after it was rendered.
    WaveformPeaksPtr peaks = shown_;
    if (subject_.audio != juce::File()) {
        if (peaks == nullptr) peaks = ui.engine().media().peaksForFile(subject_.audio);
    } else {
        peaks = mine ? audition_.peaks() : nullptr;
    }
    if (peaks != shown_) {
        shown_ = peaks;
        wave_.setPeaks(peaks);
    }
    wave_.setLoading(shown_ == nullptr && subject_.canPlay && (subject_.audio != juce::File() || (mine && audition_.waitingFor() > kSpinAfter)));
    wave_.setProgress(mine ? audition_.progress() : std::nullopt);
    wave_.setVisible(subject_.whyNot.empty() && !(mine && audition_.state() == Audition::State::failed));
}

void PreviewStrip::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF b = box();
    c.box(b, t.inset, t.panelRadius);
    const float x = b.x + static_cast<float>(kSide) + 1.0f, right = b.right() - static_cast<float>(kSide) - 1.0f;
    const RectF line{x, 5.0f, right - x, 16.0f};
    if (subject_.key.empty()) {
        c.textIn(fonts::small, line, ui.tr("Select something to hear it", "选中一个声音试听"), t.textFaint);
    } else {
        // The name matters more, so what follows it gets what is left.
        const float note = subject_.note.empty() ? 0.0f : std::min(c.measure(fonts::small, subject_.note), line.w * 0.5f);
        {
            const auto kind = Entry::kindOf(subject_.key);
            const gfx::ScopedVerbatim literal(c, kind == Entry::Kind::file || kind == Entry::Kind::plugin ||
                                                 kind == Entry::Kind::media || kind == Entry::Kind::clip);
            c.textIn(fonts::small, {line.x, line.y, line.w - note - (note > 0.0f ? 8.0f : 0.0f), line.h}, subject_.title, t.text);
        }
        if (note > 0.0f) c.textIn(fonts::small, {right - note, line.y, note + 0.5f, line.h}, subject_.note, t.textFaint, Align::right);
    }
    const bool failed = isMine() && audition_.state() == Audition::State::failed;
    if (failed || !subject_.whyNot.empty())
        c.textBlock(fonts::small, {x, static_cast<float>(kTop) + 1.0f, right - x, static_cast<float>(kWaveHeight)}, failed ? audition_.problem() : subject_.whyNot, failed ? t.warn : t.textDim);
    c.icon(volume_.value() <= -36.0 ? "speaker-none" : "speaker-low", static_cast<float>(volume_.getX()) - 17.0f, static_cast<float>(volume_.getY()) + 4.0f, 12.0f, t.textFaint);
}

}  // namespace bitlody::ui::browser
