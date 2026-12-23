#include "ui/topbar/Master.h"

#include "ui/controls/Button.h"
#include "ui/controls/Paint.h"
#include "ui/song/SongMenus.h"
#include "ui/topbar/Text.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

namespace {

constexpr const char* kSpectrumSetting = "topbar.spectrum";
constexpr float kRadius = 7.0f;
constexpr double kBusy = 0.70, kTooBusy = 0.90;             // of the time that the computer has

double toDb(float gain) noexcept { return gain > 0.0f ? 20.0 * std::log10(static_cast<double>(gain)) : -200.0; }

Color loadColor(const Theme& t, double load, Color calm) noexcept { return load >= kTooBusy ? t.danger : load >= kBusy ? t.warn : calm; }

// ------------------------------------------------------------------------------------- performance
// Opened by a click on the load. Lives no longer than the panel it belongs to.
class PerformanceView final : public View {
public:
    PerformanceView(UiContext& context, const LoadHistory& history, std::function<int()> dropouts, std::function<void()> forget)
        : View(context), history_(history), dropouts_(std::move(dropouts)), forget_(context, {"Reset", "清零"}), settings_(context, {"Audio settings", "音频设置"}, "gear-six") {
        id = "performance";
        forget_.id = "performance.reset";
        forget_.font = fonts::small;
        forget_.onClick = std::move(forget);
        settings_.id = "performance.settings";
        settings_.setEnabled(ui.window.onSettings != nullptr);
        settings_.onClick = [&context] {
            if (context.overlay != nullptr) context.overlay->close();
            context.window.showSettings("audio");
        };
        addAndMakeVisible(forget_);
        addAndMakeVisible(settings_);
        setSize(272, 196);
    }
    void resized() override {
        forget_.setBounds(getWidth() - 8 - 56, 96, 56, 20);
        settings_.setBounds(8, getHeight() - 36, getWidth() - 16, 28);
    }
    void tick(double) override { forget_.setVisible(dropouts_() > 0); }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const RectF plot{8.0f, 8.0f, area().w - 16.0f, 62.0f};
        c.box(plot, paint::screen(t), kRadius);
        const float step = (plot.w - 12.0f) / static_cast<float>(LoadHistory::kSize), high = plot.h - 12.0f;
        for (const double limit : {kBusy, 0.35}) c.rect({plot.x + 6.0f, plot.bottom() - 6.0f - high * static_cast<float>(limit), plot.w - 12.0f, c.hairline()}, paint::screenInk(t).withAlpha(0.22f));
        for (std::size_t i = 0; i < LoadHistory::kSize; ++i) {
            const float load = history_.ago(i), h = std::max(1.0f, high * std::clamp(load, 0.0f, 1.0f));
            c.box({plot.right() - 6.0f - step * static_cast<float>(i + 1), plot.bottom() - 6.0f - h, step - 0.6f, h}, loadColor(t, load, t.meterLow).fade(i < history_.count ? 1.0f : 0.25f), 0.6f);
        }
        const Engine& engine = ui.engine();
        const double rate = engine.sampleRate(), block = rate > 0.0 ? engine.blockSize() / rate * 1000.0 : 0.0;
        const int dropouts = dropouts_();
        row(c, 0, ui.tr("Load", "音频负荷"), ShortText().number(std::lround(engine.cpuLoad() * 100.0)).add("%"), loadColor(t, engine.cpuLoad(), t.text));
        row(c, 1, ui.tr("Dropouts", "爆音断音"), ShortText().number(dropouts), dropouts > 0 ? t.warn : t.text, dropouts > 0 ? 64.0f : 0.0f);
        row(c, 2, ui.tr("Buffer", "缓冲"), ShortText().number(engine.blockSize()).add(" / ").number(std::lround(rate)).add(" Hz (").decimal(block, 1).add(" ms)"), t.text);
        row(c, 3, ui.tr("Latency", "输出延迟"), ShortText().decimal(engine.latencyMs(), 1).add(" ms"), t.text);
    }

private:
    void row(Canvas& c, int index, const char* name, const ShortText& value, Color ink, float room = 0.0f) const {
        const RectF r{12.0f, 76.0f + 20.0f * static_cast<float>(index), area().w - 24.0f, 20.0f};
        c.textIn(fonts::small, r, name, theme().textDim);
        c.textIn(fonts::small, {r.x, r.y, r.w - room, r.h}, value.view(), ink, Align::right);
    }
    const LoadHistory& history_;
    std::function<int()> dropouts_;
    Button forget_, settings_;
};

}  // namespace

SoundSource::SoundSource(Engine& engine)
    : level([&engine] { return engine.masterMeter(); }), load([&engine] { return engine.cpuLoad(); }), sampleRate([&engine] { return engine.sampleRate(); }),
      dropouts([&engine] { return engine.dropouts(); }), problem([&engine] { return engine.audioError(); }), scope(&engine.masterScope()) {}

// ------------------------------------------------------------------------------------ the picture
SoundDisplay::SoundDisplay(UiContext& context, const SoundSource& source)
    : Control(context), source_(source), samples_(ScopeBuffer::kSize), wave_(context, &amplified_, Tint(&Theme::play)), spectrum_(context, source.scope, SpectrumDisplay::Style::bars, Tint(&Theme::play)) {
    id = "topbar.scope";
    focusable = false;
    for (Control* display : {static_cast<Control*>(&wave_), static_cast<Control*>(&spectrum_)}) {
        display->setInterceptsMouseClicks(false, false);
        addChildComponent(*display);
    }
    wave_.face = spectrum_.face = false;
    spectrum_.setVisible(ui.session.settings().get(kSpectrumSetting, false));
    wave_.setVisible(!spectrum_.isVisible());
}

void SoundDisplay::resized() {
    wave_.setBounds(getLocalBounds().reduced(6, 4));
    spectrum_.setBounds(getLocalBounds().reduced(6, 5));
}

void SoundDisplay::show(bool spectrum) {
    if (spectrum == showsSpectrum()) return;
    spectrum_.setVisible(spectrum);
    wave_.setVisible(!spectrum);
    if (!ui.reducedMotion) wipe_.restart();
    ui.session.settings().set(kSpectrumSetting, spectrum);
    requestFrame();
}

// Mixed music is a flat line in so small a picture, so it is turned up, at most four times and never beyond the
// edge. How loud it really is can be seen on the meter next to it. The gain moves slowly: the wave keeps its shape.
void SoundDisplay::amplify(double dt) {
    const std::uint64_t written = source_.scope->written();
    const auto fresh = static_cast<int>(std::min<std::uint64_t>(written - std::min(seen_, written), ScopeBuffer::kSize));
    seen_ = written;
    if (fresh == 0) return;
    source_.scope->read(samples_.data(), fresh);
    loudest_ *= static_cast<float>(std::exp(-dt / 1.5));
    for (int i = 0; i < fresh; ++i) loudest_ = std::max(loudest_, std::abs(samples_[static_cast<std::size_t>(i)]));
    const float wanted = std::clamp(0.8f / std::max(loudest_, 1.0e-4f), 1.0f, 4.0f);
    gain_ += (wanted - gain_) * static_cast<float>(wanted < gain_ ? 1.0 : std::min(1.0, dt * 3.0));
    for (int i = 0; i < fresh; ++i) samples_[static_cast<std::size_t>(i)] *= gain_;
    amplified_.write(samples_.data(), fresh);
}

void SoundDisplay::tick(double dt) {
    Control::tick(dt);
    amplify(dt);
    animate(wipe_, dt);
    spectrum_.setSampleRate(source_.sampleRate());
}

void SoundDisplay::draw(Canvas& c) {
    const Theme& t = theme();
    c.box(area(), paint::screen(t).mix(t.raised, 0.18f * hover()), kRadius);
}

void SoundDisplay::drawOver(Canvas& c) {
    const Theme& t = theme();
    if (!wipe_.done()) c.wipe(area().inset(6.0f, 4.0f), wipe_.easeInOut(), paint::screen(t).mix(t.raised, 0.18f * hover()), Canvas::Wipe::random);
    drawRipple(c, area(), kRadius, t.text.fade(0.5f));
}

void SoundDisplay::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(mouseX(e), mouseY(e));
    show(!showsSpectrum());
}

void SoundDisplay::mouseUp(const juce::MouseEvent&) { rise(); }

std::string SoundDisplay::describe() const {
    return showsSpectrum() ? ui.tr("Spectrum of the master · Click to show the wave", "主输出的频谱 · 点击改看波形") : ui.tr("Wave of the master · Click to show the spectrum", "主输出的波形 · 点击改看频谱");
}

void SoundDisplay::contextMenu(float x, float y) {
    if (ui.overlay == nullptr) return;
    const juce::Component::SafePointer<SoundDisplay> self(this);
    std::vector<MenuItem> items;
    items.push_back(item(ui.tr("Wave", "波形"), "wave-sine", [self] { if (self != nullptr) self->show(false); }));
    items.back().checked = !showsSpectrum();
    items.push_back(item(ui.tr("Spectrum", "频谱"), "equalizer", [self] { if (self != nullptr) self->show(true); }));
    items.back().checked = showsSpectrum();
    ui.overlay->showContextMenu(std::move(items), *this, x, y);
}

// --------------------------------------------------------------------------------------- the level
void LoadHistory::add(float load) noexcept {
    values[next] = load;
    next = (next + 1) % kSize;
    count = std::min(count + 1, kSize);
}

// The loudest moment so far; a click forgets it.
class MasterPanel::PeakLabel final : public Control {
public:
    PeakLabel(UiContext& context, MasterPanel& panel) : Control(context), panel_(panel) { id = "master.peak"; }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const double db = toDb(panel_.peak_);
        const Color ink = db > 0.0 ? t.meterHigh : db > -1.0 ? t.meterMid : t.textDim;
        ShortText text = db < -90.0 ? ShortText("-- ") : levelText(db);
        if (area().w > 40.0f) text.add(" dB");
        c.textIn(fonts::tiny, {4.0f, 0.0f, area().w - 4.0f, area().h}, text.view(), ink.mix(t.text, 0.6f * hover()));
        drawFocus(c, area(), 4.0f);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (acceptPress(e)) panel_.resetPeak();
    }

protected:
    std::string describe() const override {
        const double db = toDb(panel_.peak_);
        const std::string value = db < -90.0 ? std::string("-") : std::string(levelText(db).view()) + " dB";
        return ui.tr("Peak ", "峰值 ") + value + (db > 0.0 ? ui.tr(" · Too loud: it clips · Click to reset", " · 太响，已经削波 · 点击清零") : ui.tr(" · The loudest moment so far · Click to reset", " · 到现在为止最响的一刻 · 点击清零"));
    }

private:
    MasterPanel& panel_;
};

class MasterPanel::LoudnessLabel final : public Control {
public:
    LoudnessLabel(UiContext& context, MasterPanel& panel) : Control(context), panel_(panel) {
        id = "master.loudness";
        focusable = false;
    }
    void draw(Canvas& c) override {
        ShortText text;
        if (panel_.lufs_) text.decimal(*panel_.lufs_, 1);
        else text.add("--");
        c.textIn(fonts::tiny, area(), text.add(" LUFS").view(), theme().textDim.mix(theme().text, 0.6f * hover()), Align::center);
    }

protected:
    std::string describe() const override {
        const std::string value = panel_.lufs_ ? std::string(ShortText().decimal(*panel_.lufs_, 1).view()) : std::string("--");
        return ui.tr("Loudness ", "响度 ") + value + ui.tr(" LUFS over the last 3 seconds · Streaming services play at about -14", " LUFS，最近 3 秒 · 流媒体平台大约按 -14 播放");
    }

private:
    MasterPanel& panel_;
};

class MasterPanel::LoadLabel final : public Control {
public:
    LoadLabel(UiContext& context, MasterPanel& panel) : Control(context), panel_(panel) { id = "engine.cpu"; }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const int lost = panel_.dropouts_ - panel_.dropoutsBefore_;
        const bool silent = !panel_.problem_.empty();
        // A warning takes the place of the word: there is no room for both.
        const bool warns = lost > 0 && !silent;
        ShortText text;
        if (silent) text.add(ui.tr("No audio", "没有声音"));
        else (area().w > 40.0f && !warns ? text.add("CPU ") : text).number(panel_.percent_).add("%");
        const Color ink = (silent ? t.danger : loadColor(t, panel_.percent_ / 100.0, t.textDim)).mix(t.danger, panel_.dropout_.value()).mix(t.text, 0.6f * hover());
        const float w = c.textIn(fonts::tiny, {0.0f, 0.0f, area().w - 4.0f, area().h}, text.view(), ink, Align::right);
        if (warns) c.icon("warning.fill", area().w - 4.0f - w - 13.0f, area().cy() - 5.5f, 10.0f, t.warn);
        drawFocus(c, area(), 4.0f);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (acceptPress(e)) panel_.showPerformance();
    }

protected:
    std::string describe() const override {
        if (!panel_.problem_.empty()) return ui.tr("No sound · ", "没有声音 · ") + panel_.problem_;
        const int lost = panel_.dropouts_ - panel_.dropoutsBefore_;
        std::string text = ui.tr("Audio load ", "音频负荷 ") + std::to_string(panel_.percent_) + "%";
        if (lost > 0) text += ui.tr(" · Dropouts: ", " · 爆音断音 ") + std::to_string(lost) + ui.tr("", " 次");
        return text + ui.tr(" · Click for details", " · 点击看详情");
    }

private:
    MasterPanel& panel_;
};

MasterPanel::MasterPanel(UiContext& context, const SoundSource& source) : View(context), source_(source), meter_(context, 2, false) {
    id = "topbar.master";
    meter_.id = "master.meter";
    meter_.showsClip = true;
    meter_.source = [this] {
        const auto m = source_.level();
        return LedMeter::Levels{m.peakL, m.peakR};
    };
    peakLabel_ = std::make_unique<PeakLabel>(ui, *this);
    loudnessLabel_ = std::make_unique<LoudnessLabel>(ui, *this);
    loadLabel_ = std::make_unique<LoadLabel>(ui, *this);
    for (View* v : {static_cast<View*>(&meter_), static_cast<View*>(peakLabel_.get()), static_cast<View*>(loudnessLabel_.get()), static_cast<View*>(loadLabel_.get())}) addAndMakeVisible(v);
    dropoutsBefore_ = dropouts_ = source_.dropouts();
    languageChanged();
}

MasterPanel::~MasterPanel() = default;

void MasterPanel::languageChanged() {
    meter_.hint = ui.tr("Level of the master · The light at the end stays on after clipping, click to clear it", "主输出电平 · 末端的灯在削波后常亮，点击清除");
    requestFrame();
}

void MasterPanel::resized() {
    const int w = getWidth(), h = getHeight();
    meter_.setBounds(10, 8, w - 20, 15);
    // The loudness is the first to go.
    const bool all = w >= 150;
    const int side = all ? 50 : (w - 12) / 2;
    peakLabel_->setBounds(6, h - 16, all ? 46 : side, 14);
    loadLabel_->setBounds(w - 6 - side, h - 16, side, 14);
    loudnessLabel_->setVisible(all);
    loudnessLabel_->setBounds(peakLabel_->getRight(), h - 16, std::max(0, loadLabel_->getX() - peakLabel_->getRight()), 14);
}

void MasterPanel::resetPeak() {
    peak_ = 0.0f;
    meter_.resetClip();
    requestFrame();
}

void MasterPanel::songChanged() {
    resetPeak();
    loudness_.clear();
    lufs_.reset();
}

bool MasterPanel::sample() {
    const double load = source_.load();
    history_.add(static_cast<float>(load));
    const int percent = static_cast<int>(std::lround(std::clamp(load, 0.0, 9.99) * 100.0)), dropouts = source_.dropouts();
    std::string problem = source_.problem();
    const bool more = dropouts > dropouts_;
    const bool watched = ui.overlay != nullptr && ui.overlay->isOpenFor(*loadLabel_);
    if (percent == percent_ && dropouts == dropouts_ && problem == problem_) return watched;
    percent_ = percent;
    dropouts_ = dropouts;
    dropoutsBefore_ = std::min(dropoutsBefore_, dropouts);  // the engine has started over
    problem_ = std::move(problem);
    if (more) dropout_.trigger();
    return true;
}

void MasterPanel::tick(double dt) {
    const auto level = source_.level();
    peak_ = std::max({peak_, level.peakL, level.peakR});
    loudness_.prepare(source_.sampleRate());
    loudness_.update(*source_.scope, level);
    if ((lufsAge_ += dt) >= 0.2) {                          // a number that changes with every frame cannot be read
        lufsAge_ = 0.0;
        lufs_ = loudness_.lufs();
    }
    if (std::exchange(clipped_, meter_.isClipped()) != meter_.isClipped() && meter_.isClipped() && !ui.reducedMotion) clipFlash_.restart();
    if (clipFlash_.step(dt)) requestFrame();
    if (dropout_.step(dt)) requestFrame();
}

void MasterPanel::draw(Canvas& c) { c.box(area(), paint::screen(theme()), kRadius); }

void MasterPanel::drawOver(Canvas& c) {
    if (clipFlash_.done()) return;
    // The clip light flashes twice before it stays on.
    const RectF m{static_cast<float>(meter_.getX()), static_cast<float>(meter_.getY()), static_cast<float>(meter_.getWidth()), static_cast<float>(meter_.getHeight())};
    const auto wave = static_cast<float>(std::abs(std::sin(clipFlash_.linear() * 2.0 * std::numbers::pi)));
    c.glow({m.right() - 5.0f, m.y, 5.0f, m.h}, 2.0f, 12.0f, theme().meterHigh.withAlpha(0.9f * wave));
}

void MasterPanel::showPerformance() {
    if (ui.overlay == nullptr) return;
    if (!problem_.empty() && ui.window.onSettings) {
        ui.window.showSettings("audio");
        return;
    }
    const auto lost = [this] { return dropouts_ - dropoutsBefore_; };
    const auto forget = [this] {
        dropoutsBefore_ = dropouts_;
        requestFrame();
    };
    ui.overlay->showPopup(std::make_unique<PerformanceView>(ui, history_, lost, forget), *loadLabel_, loadLabel_->area());
}

}  // namespace bitlody::ui::topbar
