#include "ui/settings/Hardware.h"
#include "api/ErrorText.h"
#include "ui/settings/Pages.h"

#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

std::string kiloHertz(double rate) {
    juce::String s(rate / 1000.0, 1);
    return fromJuce(s.trimCharactersAtEnd("0").trimCharactersAtEnd(".")) + " kHz";
}
std::string milliseconds(double ms) { return (ms < 10.0 ? fromJuce(juce::String(ms, 1)) : std::to_string(std::lround(ms))) + " ms"; }

// How things are, in one look: is there sound, through what, how fast; or why not, and what helps.
class AudioCard final : public View {
public:
    explicit AudioCard(UiContext& context) : View(context), meter_(context, 2, false) {
        meter_.source = [this] {
            const float level = hardware().level(ui, false);
            return LedMeter::Levels{level, level};
        };
        meter_.tooltip = ui.tr("What goes to the speakers right now", "正在送往扬声器的音量");
        addAndMakeVisible(meter_);
    }
    void show(const AudioState& s, bool switching) {
        state_ = s;
        switching_ = switching;
        meter_.setVisible(s.open && !switching);
        requestFrame();
    }
    int heightFor(int width) const {
        lines_ = state_.open ? std::vector<std::string>() : ui.gfx.text.wrap(fonts::small, advice(), static_cast<float>(width) - kText);
        return std::max(44, 20 + static_cast<int>(kLine) * static_cast<int>(std::max<std::size_t>(1, lines_.size())) + 4);
    }
    void resized() override { meter_.setBounds(getWidth() - 132, (getHeight() - 20) / 2, 132, 20); }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Color tint = switching_ ? t.textDim : state_.open ? t.good : t.warn;
        c.circle(20.0f, 22.0f, 19.0f, tint.withAlpha(0.16f));
        c.icon(switching_ ? "circle-notch" : state_.open ? "speaker-high.fill" : "speaker-slash.fill", 10.0f, 12.0f, 20.0f, tint);
        const float room = area().w - kText - (meter_.isVisible() ? 144.0f : 0.0f);
        c.textIn(fonts::title, {kText, 2.0f, room, 20.0f}, title(), t.text);
        if (state_.open && !switching_) {
            c.textIn(fonts::small, {kText, 22.0f, room, kLine}, kiloHertz(state_.rate) + " · " + std::to_string(state_.buffer) + ui.tr(" samples", " 个采样") + ui.tr(" · latency ", " · 延迟 ") + milliseconds(state_.latencyMs), t.textDim);
            return;
        }
        float y = 22.0f;
        for (const auto& line : lines_) {
            c.textIn(fonts::small, {kText, y, area().w - kText + 2.0f, kLine}, line, t.textDim);
            y += kLine;
        }
    }

private:
    static constexpr float kText = 52.0f, kLine = 16.0f;
    std::string title() const {
        if (switching_) return ui.tr("Switching the device...", "正在切换设备…");
        if (state_.open) return state_.output.empty() ? ui.tr("Sound works", "声音正常") : state_.output;
        return state_.outputs.empty() ? ui.tr("No sound output found", "没有找到声音输出") : ui.tr("No sound yet", "现在没有声音");
    }
    // What a person can do about it, before what the system says.
    std::string advice() const {
        if (switching_) return {};
        std::string text;
        if (state_.outputs.empty()) {
            text = ui.tr("Connect headphones, speakers or an audio interface, then press \"Try again\".", "请接上耳机、音箱或声卡，然后点“重试”。");
        } else if (state_.error.empty()) {
            text = ui.tr("Choose an output device below.", "请在下面选择一个输出设备。");
        } else if (state_.system == "ASIO") {
            text = ui.tr("The ASIO driver did not start. Another program may be using the interface, or it is not connected. Close that program, or choose \"Windows Audio\" as the audio system.",
                         "ASIO 驱动没有启动。声卡可能被别的程序占用，或者没有接好。请关闭那个程序，或把音频系统换成“Windows Audio”。");
        } else {
            text = ui.tr("The device did not start. Another program may be using it alone. Close that program, or choose another device.", "设备没有启动，可能被别的程序独占。请关闭那个程序，或换一个设备。");
        }
        if (!state_.error.empty()) text += std::string("\n") + ui.tr("The system says: ", "系统给出的原因：") + state_.error;
        return text;
    }
    AudioState state_;
    bool switching_ = false;
    mutable std::vector<std::string> lines_;
    LedMeter meter_;
};

class AudioPage final : public Page, private juce::ChangeListener, private juce::Timer {
public:
    explicit AudioPage(UiContext& context) : Page(context) {
        card_ = &form.block(std::make_unique<AudioCard>(ui), [this](int w) { return card_->heightFor(w); });
        auto& tools = form.row({"Is there sound?", "能听到吗？"}, {"Plays a short tone through the output", "从输出设备播放一声短促的测试音"});
        tools_ = &tools;
        test_ = &tools.put(std::make_unique<Button>(ui, Caption{"Test tone", "测试音"}, "music-note"), 104, 28);
        test_->id = "settings.audio.test";
        test_->onClick = [this] { hardware().playTest(ui); };
        auto& retry = form.row({"Look for devices again", "重新查找设备"}, {"For example after you have connected something", "例如刚接上耳机或声卡之后"});
        retry_ = &retry;
        auto& again = retry.put(std::make_unique<Button>(ui, Caption{"Try again", "重试"}, "arrow-clockwise", Button::Look::primary), 104, 28);
        again.id = "settings.audio.retry";
        again.onClick = [this] { change(state_.output.empty() && !state_.outputs.empty() ? Json{{"output", state_.outputs.front()}} : Json::object()); };

        form.group({"Devices", "设备"});
        system_ = &choice({"Audio system", "音频系统"}, "system", {}, [this](int i) { change({{"system", state_.systems[static_cast<std::size_t>(i)]}}); });
        output_ = &choice({"Output", "输出"}, "output", {"Where you hear the song", "从哪里听到歌曲"}, [this](int i) { change({{"output", state_.outputs[static_cast<std::size_t>(i)]}}); });
        input_ = &choice({"Input", "输入"}, "input", {"Microphone or guitar, for recording", "录音用的麦克风或吉他"}, [this](int i) { change({{"input", i == 0 ? std::string("none") : state_.inputs[static_cast<std::size_t>(i - 1)]}}); });
        auto& level = form.row({"Input level", "输入音量"}, {"Speak or play: the lights should move", "说话或弹奏，灯应该会动"});
        inputRow_ = &level;
        auto& meter = level.put(std::make_unique<LedMeter>(ui, 1, false), 220, 20);
        meter.source = [this] {
            const float now = hardware().level(ui, true);
            return LedMeter::Levels{now, now};
        };

        form.group({"Speed", "响应"}, {"A small buffer reacts at once when you play. When it crackles, take a larger one.", "缓冲越小，弹奏时反应越快；如果有爆音，就换大一点的。"});
        buffer_ = &choice({"Buffer", "缓冲"}, "buffer", {}, [this](int i) { change({{"buffer", state_.buffers[static_cast<std::size_t>(i)]}}); });
        rate_ = &choice({"Sample rate", "采样率"}, "rate", {}, [this](int i) { change({{"sample_rate", state_.rates[static_cast<std::size_t>(i)]}}); });
        auto& latency = form.row({"Latency", "延迟"}, {"From the notes to your ears, devices and effects of the song included", "从音符到耳朵的时间，包括设备和歌曲里的效果"});
        latency_ = &latency.put(std::make_unique<Fact>(ui), 90);
        auto& load = form.row({"Load", "负荷"}, {"How much of the available time the song needs", "歌曲占用了多少可用的处理时间"});
        loadBar_ = &load.put(std::make_unique<ProgressBar>(ui, &Theme::good), 120, 20);
        load_ = &load.put(std::make_unique<Fact>(ui), 48);
        auto& gaps = form.row({"Dropouts", "断音"}, {"How often the computer was too slow since you opened this page", "打开这个页面以来，电脑来不及处理的次数"});
        dropouts_ = &gaps.put(std::make_unique<Fact>(ui), 60);
        auto& zero = gaps.put(std::make_unique<Button>(ui, Caption{"Reset", "清零"}), 64);
        zero.id = "settings.audio.reset_dropouts";
        zero.onClick = [this] {
            from_ = state_.dropouts;
            showNumbers();
        };
        auto& panel = form.row({"Driver", "驱动程序"}, {"Settings of the ASIO driver itself", "ASIO 驱动自带的设置窗口"});
        panel_ = &panel;
        auto& open = panel.put(std::make_unique<Button>(ui, Caption{"Open panel", "打开面板"}, "sliders-horizontal"), 116, 28);
        open.id = "settings.audio.panel";
        open.onClick = [this] {
            hardware().showPanel(ui);
            refresh();
        };
        ui.engine().audioDevices().addChangeListener(this);
        from_ = ui.engine().dropouts();
    }
    ~AudioPage() override { ui.engine().audioDevices().removeChangeListener(this); }

    void refresh() override {
        state_ = hardware().audio(ui);
        showState();
    }
    void shown(bool visible) override {
        if (visible) {
            tap_ = hardware().listen(ui);
            startTimerHz(20);
        } else {
            tap_.reset();
            stopTimer();
        }
    }

private:
    Dropdown& choice(Caption label, const char* name, Caption note, std::function<void(int)> chosen) {
        auto& d = form.row(std::move(label), std::move(note)).put(std::make_unique<Dropdown>(ui, std::vector<Dropdown::Option>()), 250, 28);
        d.id = std::string("settings.audio.") + name;
        d.font = fonts::body;
        d.onChange = std::move(chosen);
        return d;
    }
    static std::vector<Dropdown::Option> named(const std::vector<std::string>& names) {
        std::vector<Dropdown::Option> out;
        for (const auto& n : names) out.push_back({Caption(n)});
        return out;
    }
    static int indexIn(const std::vector<std::string>& names, const std::string& name) {
        const auto it = std::find(names.begin(), names.end(), name);
        return it == names.end() ? -1 : static_cast<int>(it - names.begin());
    }

    // Opening a device can take a second, in which nothing moves. So the page says what is going on first.
    void change(Json params) {
        if (switching_) return;
        switching_ = true;
        showState();
        juce::Timer::callAfterDelay(60, [self = juce::Component::SafePointer<AudioPage>(this), params = std::move(params)] {
            if (self == nullptr) return;
            const auto result = hardware().setAudio(self->ui, params);
            self->switching_ = false;
            self->refresh();
            if (!result.ok() && self->state_.error.empty()) self->state_.error = errorText(result.error(), self->ui.chinese);
            self->showState();
        });
    }

    void showState() {
        const AudioState& s = state_;
        card_->show(s, switching_);
        tools_->setVisible(s.open);
        retry_->setVisible(!s.open);
        form.rowOf(*system_)->setVisible(s.systems.size() > 1);
        form.rowOf(*system_)->setNote(s.system == "ASIO" ? Caption{"The fastest way. Needs the driver of your audio interface", "反应最快，需要安装声卡的驱动"}
                                      : s.system.rfind("Windows Audio", 0) == 0 ? Caption{"Works with every device. ASIO reacts faster if your interface has a driver for it", "适用于所有设备；声卡有 ASIO 驱动时，用 ASIO 反应更快"} : Caption());
        system_->setOptions(named(s.systems));
        system_->setIndex(indexIn(s.systems, s.system));
        output_->setOptions(named(s.outputs));
        output_->setIndex(indexIn(s.outputs, s.output));
        output_->setText(s.output.empty() ? Caption{"Choose...", "请选择…"} : Caption());
        auto inputs = named(s.inputs);
        inputs.insert(inputs.begin(), {Caption{"None", "无"}});
        input_->setOptions(std::move(inputs));
        input_->setIndex(s.input.empty() ? 0 : indexIn(s.inputs, s.input) + 1);
        inputRow_->setVisible(s.open && !s.input.empty());

        std::vector<Dropdown::Option> buffers, rates;
        int buffer = -1, rate = -1;
        for (std::size_t i = 0; i < s.buffers.size(); ++i) {
            const auto time = s.rate > 0.0 ? " · " + milliseconds(1000.0 * s.buffers[i] / s.rate) : std::string();
            buffers.push_back({Caption{std::to_string(s.buffers[i]) + " samples" + time, std::to_string(s.buffers[i]) + " 个采样" + time}});
            if (s.buffers[i] == s.buffer) buffer = static_cast<int>(i);
        }
        for (std::size_t i = 0; i < s.rates.size(); ++i) {
            rates.push_back({Caption(kiloHertz(s.rates[i]))});
            if (std::abs(s.rates[i] - s.rate) < 1.0) rate = static_cast<int>(i);
        }
        buffer_->setOptions(std::move(buffers));
        buffer_->setIndex(buffer);
        rate_->setOptions(std::move(rates));
        rate_->setIndex(rate);
        // Without a device there is nothing to choose from and nothing to measure.
        for (const View* v : {static_cast<const View*>(buffer_), static_cast<const View*>(rate_), static_cast<const View*>(latency_), static_cast<const View*>(load_), static_cast<const View*>(dropouts_)}) form.rowOf(*v)->setVisible(s.open);
        for (Dropdown* d : {buffer_, rate_}) d->setEnabled(!switching_);
        for (Dropdown* d : {system_, output_, input_}) d->setEnabled(!switching_);
        panel_->setVisible(s.open && s.hasPanel);
        showNumbers();
        form.dirty();
    }
    void showNumbers() {
        latency_->setText(milliseconds(state_.latencyMs));
        load_->setText(std::to_string(static_cast<int>(std::lround(state_.load * 100.0))) + "%");
        loadBar_->setValue(static_cast<float>(std::clamp(state_.load, 0.0, 1.0)));
        const int lost = std::max(0, state_.dropouts - from_);
        dropouts_->setText(std::to_string(lost));
        dropouts_->setTint(lost > 0 ? &Theme::warn : &Theme::text);
    }

    void changeListenerCallback(juce::ChangeBroadcaster*) override {
        if (!switching_ && isVisible()) refresh();
    }
    void timerCallback() override {
        // The lights need a picture whenever there is sound; the numbers are read four times a second.
        if (hardware().level(ui, false) > 0.001f || (inputRow_->isVisible() && hardware().level(ui, true) > 0.001f)) requestFrame();
        if (++ticks_ % 5 != 0 || switching_) return;
        hardware().pulse(ui, state_);
        showNumbers();
        card_->show(state_, false);
    }

    AudioState state_;
    std::shared_ptr<void> tap_;
    bool switching_ = false;
    int from_ = 0, ticks_ = 0;
    AudioCard* card_ = nullptr;
    Form::Row *tools_ = nullptr, *retry_ = nullptr, *inputRow_ = nullptr, *panel_ = nullptr;
    Button* test_ = nullptr;
    Dropdown *system_ = nullptr, *output_ = nullptr, *input_ = nullptr, *buffer_ = nullptr, *rate_ = nullptr;
    Fact *latency_ = nullptr, *load_ = nullptr, *dropouts_ = nullptr;
    ProgressBar* loadBar_ = nullptr;
};

}  // namespace

std::unique_ptr<Page> createAudioPage(UiContext& ui) { return std::make_unique<AudioPage>(ui); }

}  // namespace bitlody::ui
