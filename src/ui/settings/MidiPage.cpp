#include "ui/settings/Hardware.h"
#include "ui/settings/Pages.h"

#include "engine/Engine.h"
#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

// Which key of the computer is which note: a little piano with letters on it.
class LetterPiano final : public View {
public:
    explicit LetterPiano(UiContext& context) : View(context) {}
    static constexpr int kHeight = 84;
    void draw(Canvas& c) override {
        const Theme& t = theme();
        constexpr int kWhites = 17;
        const float w = std::min(30.0f, area().w / static_cast<float>(kWhites)), x0 = std::round((area().w - w * static_cast<float>(kWhites)) / 2.0f), h = area().h;
        const auto& midi = ui.engine().midi();
        const int lowest = ui.editor().typingOctave * 12;
        const auto key = [&](RectF r, char letter, int step, bool black) {
            const bool down = midi.isKeyDown(std::clamp(lowest + step, 0, 127));
            const Color face = down ? t.keyDown : black ? t.keyBlack : t.keyWhite;
            c.box(r, face, 3.0f);
            c.outline(r, t.line, 3.0f);
            const Color ink = paint::onFill(t, face);
            c.textIn(fonts::strong, {r.x, r.bottom() - 21.0f, r.w, 18.0f}, std::string(1, letter), down ? ink : ink.fade(0.85f), Align::center);
        };
        int white = 0;
        for (const auto& k : kKeys)
            if (!isBlack(k.step)) key({x0 + w * static_cast<float>(white++) + 0.5f, 0.0f, w - 1.0f, h}, k.letter, k.step, false);
        white = 0;
        for (const auto& k : kKeys) {
            if (isBlack(k.step)) key({x0 + w * static_cast<float>(white) - w * 0.33f, 0.0f, w * 0.66f, h * 0.58f}, k.letter, k.step, true);
            else ++white;
        }
    }

private:
    struct Key { char letter; int step; };
    static bool isBlack(int step) {
        const int n = step % 12;
        return n == 1 || n == 3 || n == 6 || n == 8 || n == 10;
    }
    static constexpr std::array<Key, 29> kKeys = {{{'Z', 0}, {'S', 1}, {'X', 2}, {'D', 3}, {'C', 4}, {'V', 5}, {'G', 6}, {'B', 7}, {'H', 8}, {'N', 9}, {'J', 10}, {'M', 11}, {'Q', 12}, {'2', 13}, {'W', 14},
                                                   {'3', 15}, {'E', 16}, {'R', 17}, {'5', 18}, {'T', 19}, {'6', 20}, {'Y', 21}, {'7', 22}, {'U', 23}, {'I', 24}, {'9', 25}, {'O', 26}, {'0', 27}, {'P', 28}}};
};

class MidiPage final : public Page, private juce::Timer {
public:
    explicit MidiPage(UiContext& context) : Page(context) {
        form.group({"Keyboards and controllers", "键盘和控制器"}, {"New ones are found by themselves, also while Bitlody is running.", "插上就能用，不需要重新启动 Bitlody。"});
        none_ = &form.block(std::make_unique<EmptyState>(ui, "piano-keys", Caption{"No MIDI keyboard is connected", "没有连接 MIDI 键盘"}, Caption{"You can play with the computer keyboard as well, see below.", "也可以用电脑键盘弹奏，见下方。"}), [](int) { return 128; });
        for (int i = 0; i < kMost; ++i) {
            auto& row = form.row({}, {});
            auto& on = row.put(std::make_unique<Switch>(ui), 40, 22);
            on.id = "settings.midi.input" + std::to_string(i + 1);
            on.onToggle = [this, i](bool now) {
                if (i < static_cast<int>(inputs_.size())) ui.run("midi_input_set", {{"input", inputs_[static_cast<std::size_t>(i)].id}, {"on", now}});
                refresh();
            };
            rows_.push_back({&row, &on});
        }
        auto& test = form.row({"Try it", "试一试"}, {"Play: the lamp and the keys should light up", "弹几下，灯和琴键应该会亮"});
        lamp_ = &test.put(std::make_unique<LedDot>(ui, &Theme::good, Caption{"Lights up with every message from a MIDI device", "收到 MIDI 信号就会亮"}), 22, 22);
        lamp_->radius = 5.0f;
        keys_ = &form.block(std::make_unique<PianoKeys>(ui, false), [](int) { return 56; });
        keys_->id = "settings.midi.keys";
        keys_->setRange(36, 96);
        keys_->onNoteOn = [this](int pitch, int velocity) { play(pitch, velocity); };
        keys_->onNoteOff = [this](int pitch) { play(pitch, 0); };

        form.group({"Knobs of a controller", "控制器旋钮"});
        auto& row = form.row({"When a knob is somewhere else", "旋钮位置和画面不同时"}, {"Right click any knob in Bitlody to connect it with one of the controller", "在 Bitlody 里右键任意旋钮，就能和控制器的旋钮绑定"});
        takeover_ = &row.put(std::make_unique<Segmented>(ui, std::vector<Segmented::Item>{{"pickup", {}, {"Wait for it", "等它转到"}, {"Nothing changes until the knob passes the value on the screen", "转到画面上的数值才接手，声音不会突变"}},
                                                                                         {"jump", {}, {"Jump", "直接跳"}, {"The value follows the knob at once", "一转就跳到旋钮的位置"}}}), 180, 28);
        takeover_->id = "settings.midi.takeover";
        takeover_->onChange = [this](int i) { ui.session.settings().set("midi.takeover", i == 1 ? "jump" : "pickup"); };

        form.group({"Computer keyboard", "电脑键盘"});
        auto& typing = form.row({"Play notes with the computer keyboard", "用电脑键盘弹奏"}, {});
        typingRow_ = &typing;
        typing_ = &typing.put(std::make_unique<Switch>(ui), 40, 22);
        typing_->id = "settings.midi.typing";
        typing_->onToggle = [this](bool on) {
            ui.editor().typingKeyboard = on;
            ui.editor().notify();
        };
        form.block(std::make_unique<LetterPiano>(ui), [](int) { return LetterPiano::kHeight; });
        connections_.push_back(ui.engine().midi().devicesChanged.connect([this] { refresh(); }));
        connections_.push_back(ui.editor().changed.connect([this] { showTyping(); }));
        seen_ = ui.engine().midi().activity();
    }
    ~MidiPage() override { release(); }

    void refresh() override {
        inputs_ = hardware().midiInputs(ui);
        form.rowOf(*none_)->setVisible(inputs_.empty());
        for (std::size_t i = 0; i < rows_.size(); ++i) {
            auto& [row, on] = rows_[i];
            row->setVisible(i < inputs_.size());
            if (i >= inputs_.size()) continue;
            const auto& in = inputs_[i];
            row->setLabel(Caption(in.name));
            row->setNote(!in.connected ? Caption{"Not connected right now", "现在没有连接"} : !in.enabled ? Caption{"Switched off: Bitlody does not listen to it", "已关闭，Bitlody 不会接收它的信号"} : Caption{"Ready", "就绪"});
            row->setIcon(in.connected ? "piano-keys" : "plug", in.connected && in.enabled ? Tint(&Theme::good) : Tint(&Theme::textFaint));
            on->setOn(in.enabled);
        }
        takeover_->setIndex(ui.session.settings().get<std::string>("midi.takeover", "pickup") == "jump" ? 1 : 0);
        showTyping();
    }
    void shown(bool visible) override {
        if (visible) startTimerHz(30);
        else stopTimer();
        if (!visible) release();
    }

private:
    static constexpr int kMost = 12;
    void showTyping() {
        typing_->setOn(ui.editor().typingKeyboard);
        const std::string key = shortcuts(ui).text("typing_keyboard");
        typingRow_->setNote({key + " switches it on and off. - and = change the octave, Shift with a letter still is a shortcut", key + " 随时开关；- 和 = 换八度；Shift 加字母仍然是快捷键"});
        requestFrame();
    }
    // On the selected track, like a real keyboard.
    void play(int pitch, int velocity) {
        Event e;
        e.type = velocity > 0 ? Event::Type::noteOn : Event::Type::noteOff;
        e.pitch = static_cast<std::uint8_t>(pitch);
        e.value = static_cast<float>(velocity) / 127.0f;
        ui.engine().midi().inject(e);
        held_ = velocity > 0 ? pitch : -1;
    }
    void release() {
        if (held_ >= 0) play(held_, 0);
    }
    void timerCallback() override {
        const auto& midi = ui.engine().midi();
        std::bitset<128> down;
        for (int p = 0; p < 128; ++p) down[static_cast<std::size_t>(p)] = midi.isKeyDown(p);
        if (down != down_) {
            down_ = down;
            keys_->setSounding(down);
            requestFrame();
        }
        if (const auto now = midi.activity(); std::exchange(seen_, now) != now) lamp_->flash();
    }

    std::vector<MidiInputInfo> inputs_;
    struct Line { Form::Row* row; Switch* on; };
    std::vector<Line> rows_;
    EmptyState* none_ = nullptr;
    LedDot* lamp_ = nullptr;
    PianoKeys* keys_ = nullptr;
    Segmented* takeover_ = nullptr;
    Switch* typing_ = nullptr;
    Form::Row* typingRow_ = nullptr;
    std::bitset<128> down_;
    std::uint32_t seen_ = 0;
    int held_ = -1;
    std::vector<Connection> connections_;
};

}  // namespace

std::unique_ptr<Page> createMidiPage(UiContext& ui) { return std::make_unique<MidiPage>(ui); }

}  // namespace bitlody::ui
