// Every control in every state, on one sheet that scrolls. It is there to judge the look, for visual tests
// (shot_gallery), and as a reference with working examples. Theme, language and motion can be switched at
// the top, and all controls work.
#include "core/Music.h"
#include "ui/Panels.h"
#include "ui/controls/Controls.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <numbers>
#include <optional>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr int kGap = 8, kCaption = 15;
constexpr double kPi = std::numbers::pi;

// A titled panel. Its cells flow from left to right and wrap; a cell is a view with a caption below it.
class Card final : public View {
public:
    Card(UiContext& context, std::string name, Caption title) : View(context), name_(std::move(name)), title_(std::move(title)) { id = "gallery." + name_; }

    // width 0: the whole row
    template <class V, class... Args>
    V& add(int width, int height, Caption caption, Args&&... args) {
        auto view = std::make_unique<V>(ui, std::forward<Args>(args)...);
        V& ref = *view;
        ref.id = id + "." + std::to_string(cells_.size());
        addAndMakeVisible(ref);
        cells_.push_back({std::move(view), {}, width, height, std::move(caption), false, {}});
        return ref;
    }
    // The same, as wide as its text needs in the current language.
    template <class V, class... Args>
    V& fit(int height, Args&&... args) {
        V& ref = add<V>(0, height, {}, std::forward<Args>(args)...);
        cells_.back().idealWidth = [&ref] { return ref.idealWidth(); };
        return ref;
    }
    void endRow() { cells_.back().endsRow = true; }

    // Places the cells for this width and returns the height they need.
    int arrange(int width) {
        const int pad = 16, gapX = 12, gapY = 14;
        int x = pad, y = 40, height = 0;
        std::size_t rowStart = 0;
        const auto finishRow = [&](std::size_t end) {
            bool captions = false;
            for (std::size_t i = rowStart; i < end; ++i) captions = captions || !cells_[i].caption.empty();
            for (std::size_t i = rowStart; i < end; ++i) {
                Cell& cell = cells_[i];
                cell.view->setTopLeftPosition(cell.view->getX(), y + (height - cell.view->getHeight()) / 2);
                cell.captionArea = {static_cast<float>(cell.view->getX()) - 14.0f, static_cast<float>(cell.view->getBottom() + 2), static_cast<float>(cell.view->getWidth()) + 28.0f, 14.0f};
            }
            rowStart = end;
            y += height + gapY + (captions ? kCaption : 0);
            x = pad;
            height = 0;
        };
        for (std::size_t i = 0; i < cells_.size(); ++i) {
            Cell& cell = cells_[i];
            const int w = std::min(cell.idealWidth ? cell.idealWidth() : cell.w <= 0 ? width : cell.w, width - 2 * pad);
            if (x > pad && x + w > width - pad) finishRow(i);
            cell.view->setBounds(x, y, w, cell.h);
            x += w + gapX;
            height = std::max(height, cell.h);
            if (cell.endsRow) finishRow(i + 1);
        }
        if (rowStart < cells_.size()) finishRow(cells_.size());
        return y + 2;
    }

    void draw(Canvas& c) override {
        c.box(area(), theme().panel, theme().panelRadius);
        c.text(fonts::title, 16.0f, 25.0f, title_.in(ui), theme().text);
        for (const auto& cell : cells_)
            if (!cell.caption.empty()) c.textIn(fonts::tiny, cell.captionArea, cell.caption.in(ui), theme().textFaint, Align::center);
    }

private:
    struct Cell { std::unique_ptr<View> view; std::function<int()> idealWidth; int w, h; Caption caption; bool endsRow; RectF captionArea; };
    std::string name_;
    Caption title_;
    std::vector<Cell> cells_;
};

struct State {
    Caption name;
    std::optional<Control::Pose> pose;
    bool on = false, enabled = true;
};

const std::vector<State>& states() {
    static const std::vector<State> list = {
        {{"Live", "可操作"}, {}},
        {{"Hover", "悬停"}, Control::Pose{1.0f, 0.0f, 0.0f, 1.0f}},
        {{"Pressed", "按下"}, Control::Pose{1.0f, 1.0f, 0.0f, 0.35f}},
        {{"On", "选中"}, Control::Pose{}, true},
        {{"Focus", "焦点"}, Control::Pose{0.0f, 0.0f, 1.0f, 1.0f}},
        {{"Disabled", "禁用"}, {}, false, false}};
    return list;
}

template <class C>
void show(C& control, const State& s) {
    control.pose = s.pose;
    control.setEnabled(s.enabled);
}

// A sound that everything with a meter can show: a chord that is plucked twice a second.
class Pretend {
public:
    ScopeBuffer scope;
    float level = 0.0f;

    void advance(double now, double dt) {
        const int n = std::clamp(static_cast<int>(dt * 48000.0), 1, 4096);
        level = 0.0f;
        for (int i = 0; i < n; ++i) {
            const double t = now + i / 48000.0, beat = std::fmod(t * 2.0, 1.0), loud = std::exp(-beat * 3.2);
            double v = 0.0;
            for (const double hz : {110.0, 220.0, 277.18, 329.63, 554.37, 1760.0}) v += std::sin(2.0 * kPi * hz * t) * 60.0 / (60.0 + hz * 0.35);
            samples_[static_cast<std::size_t>(i)] = static_cast<float>(v * loud * 0.34);
            level = std::max(level, std::abs(samples_[static_cast<std::size_t>(i)]));
        }
        scope.write(samples_.data(), n);
    }

private:
    std::vector<float> samples_ = std::vector<float>(4096);
};

WaveformPeaksPtr pretendPeaks() {
    auto p = std::make_shared<WaveformPeaks>();
    p->channels = 2;
    p->frames = 48000 * 2;
    std::vector<WaveformPeaks::Peak> level;
    unsigned seed = 7;
    for (std::int64_t i = 0; i < p->frames / WaveformPeaks::kBaseFrames; ++i) {
        const double t = static_cast<double>(i) / 1500.0, beat = std::fmod(t * 4.0, 1.0);
        for (int lane = 0; lane < 2; ++lane) {
            seed = seed * 1664525u + 1013904223u;
            const double noise = 0.6 + 0.4 * static_cast<double>(seed >> 16) / 65535.0, v = std::exp(-beat * (lane == 0 ? 2.6 : 3.4)) * noise * (0.45 + 0.55 * std::exp(-t * 0.9));
            level.push_back({static_cast<std::int8_t>(-110.0 * v), static_cast<std::int8_t>(120.0 * v)});
        }
    }
    while (level.size() > 4) {
        p->levels.push_back(level);
        std::vector<WaveformPeaks::Peak> next;
        for (std::size_t i = 0; i + 3 < level.size(); i += 4)
            for (std::size_t lane = 0; lane < 2; ++lane) next.push_back({std::min(level[i + lane].low, level[i + 2 + lane].low), std::max(level[i + lane].high, level[i + 2 + lane].high)});
        level = std::move(next);
    }
    return p;
}

// Some sounds in folders, like in the browser.
std::vector<TreeItem> pretendFolder(const std::string& folder) {
    struct Entry { const char *folder, *key, *name, *icon; int color; bool star; };
    static const Entry entries[] = {
        {"", "chip", "芯片合成器", "", 0, false},      {"chip", "chip/pulse", "脉冲主音", "wave-square", 6, true},     {"chip", "chip/tri", "三角贝斯", "wave-triangle", 6, false},
        {"chip", "chip/arp", "糖果琶音", "wave-square", 6, false}, {"", "fm", "FM Synth", "", 1, false},               {"fm", "fm/bell", "Glass Bell", "wave-sine", 1, false},
        {"fm", "fm/ep", "Soft E-Piano", "wave-sine", 1, true},     {"", "analog", "复音合成器", "", 3, false},          {"analog", "analog/super", "超级锯齿", "wave-sawtooth", 3, false},
        {"analog", "analog/pads", "Pads 铺底", "", 3, false},      {"analog/pads", "analog/pads/warm", "暖垫", "waves", 3, false}, {"analog/pads", "analog/pads/air", "Air Choir", "waves", 3, false},
        {"", "drums", "鼓机", "", 12, false},          {"drums", "drums/kit", "Trap Kit 808", "drum", 12, false},      {"", "vst", "VST3 插件", "", 9, false},
        {"vst", "vst/surge", "Surge XT", "plugs", 9, false},       {"vst", "vst/vital", "Vital", "plugs", 9, true}};
    std::vector<TreeItem> items;
    for (const auto& e : entries) {
        if (folder != e.folder) continue;
        TreeItem i;
        i.key = e.key;
        i.folder = std::string(e.icon).empty();
        i.row.text = e.name;
        i.row.icon = i.folder ? "folder.fill" : e.icon;
        i.row.iconTint = Tint::track(e.color);
        if (!i.folder) {
            i.row.trailing = "star";
            i.row.trailingOn = e.star;
        }
        items.push_back(std::move(i));
    }
    return items;
}

// A plain coloured sheet to scroll, or to put on both sides of a splitter.
class Sheet final : public View {
public:
    Sheet(UiContext& context, bool lines) : View(context), lines_(lines) {}
    void draw(Canvas& c) override {
        const Theme& t = theme();
        if (!lines_) {
            c.box(area(), t.inset, t.controlRadius * 1.5f);
            return;
        }
        for (int i = 0; i * 26 < getHeight(); ++i) {
            const auto& color = t.track(i * 5);
            c.box({8.0f, 5.0f + static_cast<float>(i) * 26.0f, area().w - 24.0f, 21.0f}, color.clipTop, t.clipRadius);
            c.textIn(fonts::small, {16.0f, 5.0f + static_cast<float>(i) * 26.0f, 120.0f, 21.0f}, "Clip " + std::to_string(i + 1), color.note);
        }
    }

private:
    bool lines_;
};

// Two sheets that share a width.
class SplitDemo final : public View {
public:
    explicit SplitDemo(UiContext& context) : View(context) {
        for (View* v : {static_cast<View*>(&left_), static_cast<View*>(&splitter_), static_cast<View*>(&right_)}) addAndMakeVisible(*v);
        splitter_.id = "gallery.splitter";
        splitter_.onBegin = [this] { before_ = width_; };
        splitter_.onDrag = [this](float distance) { share(before_ + distance); };
        splitter_.onReset = [this] { share(90.0f); };
    }
    void resized() override {
        const int w = std::clamp(static_cast<int>(width_), 30, std::max(30, getWidth() - 40));
        left_.setBounds(0, 0, w, getHeight());
        splitter_.setBounds(w, 0, 8, getHeight());
        right_.setBounds(w + 8, 0, getWidth() - w - 8, getHeight());
    }

private:
    void share(float width) {
        width_ = width;
        resized();
    }
    Sheet left_{ui, false}, right_{ui, false};
    Splitter splitter_{ui, true};
    float width_ = 90.0f, before_ = 90.0f;
};

// Lies behind a group of numbers, as in the transport.
class Lcd final : public View {
public:
    explicit Lcd(UiContext& context) : View(context), position_(context, position()), tempo_(context, tempo()) {
        for (NumberField* f : {&position_, &tempo_}) {
            f->bare = true;
            f->font = fonts::display;
            f->showsUnit = false;
            addAndMakeVisible(*f);
        }
        position_.id = "gallery.lcd.position";
        position_.ink = paint::lcdInk;
        position_.steps = {4.0, 1.0, 0.25};
        position_.format = [](double beats) {
            const int bar = static_cast<int>(beats / 4.0), beat = static_cast<int>(beats) % 4, step = static_cast<int>(std::round((beats - std::floor(beats)) * 4.0)) % 4;
            return std::to_string(bar + 1) + "." + std::to_string(beat + 1) + "." + std::to_string(step + 1);
        };
        position_.parse = [](const std::string& text) -> std::optional<double> {
            int part[3] = {0, 1, 1}, n = 0;
            for (const char ch : text) {
                if (ch == '.' && n < 2) part[++n] = 0;
                else if (ch >= '0' && ch <= '9' && part[n] < 10000) part[n] = part[n] * 10 + (ch - '0');
                else return {};
            }
            if (std::min({part[0], part[1], part[2]}) < 1) return {};
            return (part[0] - 1) * 4.0 + (part[1] - 1) + (part[2] - 1) * 0.25;
        };
        position_.setValue(33.25);
        tempo_.id = "gallery.lcd.tempo";
        tempo_.steps = {1.0, 0.1};
        tempo_.ink = &Theme::lcdText;
        tempo_.format = [](double v) { return toFixed(v, 1); };
    }
    void resized() override {
        position_.setBounds(12, 4, 84, 26);
        tempo_.setBounds(108, 4, 76, 26);
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        c.box(area(), t.lcd, t.controlRadius * 2.0f);
        c.textIn(fonts::tiny, {12.0f, 30.0f, 84.0f, 12.0f}, ui.tr("Bar · beat · step", "小节 · 拍 · 格"), t.lcdDim, Align::center);
        c.textIn(fonts::tiny, {108.0f, 30.0f, 76.0f, 12.0f}, "BPM", t.lcdDim, Align::center);
    }
    static std::string toFixed(double v, int digits) {
        const double k = std::pow(10.0, digits);
        const auto whole = static_cast<long long>(std::llround(v * k));
        const auto unit = static_cast<long long>(k);
        std::string rest = std::to_string(whole % unit);
        return std::to_string(whole / unit) + "." + std::string(static_cast<std::size_t>(digits) - std::min(rest.size(), static_cast<std::size_t>(digits)), '0') + rest;
    }

private:
    static ParamSpec position() { return ParamSpec::linear("position", "Position", "位置", 0.0, 4000.0, 0.0); }
    static ParamSpec tempo() { return ParamSpec::linear("tempo", "Tempo", "速度", 20.0, 400.0, 128.0, "BPM"); }
    NumberField position_, tempo_;
};

// An equaliser: its curve lies over the spectrum of what it does.
class EqDemo final : public View {
public:
    EqDemo(UiContext& context, const ScopeBuffer& scope) : View(context), curve(context, &Theme::accent), spectrum_(context, &scope, SpectrumDisplay::Style::curve, paint::screenInk) {
        curve.id = "gallery.curve";
        curve.face = curve.fills = false;
        spectrum_.showsScale = true;
        for (View* v : {static_cast<View*>(&spectrum_), static_cast<View*>(&curve)}) addAndMakeVisible(*v);
    }
    void resized() override {
        for (View* v : {static_cast<View*>(&spectrum_), static_cast<View*>(&curve)}) v->setBounds(getLocalBounds());
    }
    CurveDisplay curve;

private:
    SpectrumDisplay spectrum_;
};

// ------------------------------------------------------------------------------------------ sheet
class Cards final : public View {
public:
    explicit Cards(UiContext& context) : View(context) {
        buttons();
        choices();
        knobs();
        mixer();
        numbers();
        text();
        lists();
        displays();
        indicators();
        keys();
    }

    bool live = true;                            // the pretended sound goes on

    // In as many columns as fit, each card into the shortest one.
    int arrange(int width) {
        const int columns = std::clamp((width - kGap) / 560, 1, 3), w = (width - kGap * (columns + 1)) / columns;
        std::vector<int> bottom(static_cast<std::size_t>(columns), kGap);
        for (auto& card : cards_) {
            const auto shortest = std::min_element(bottom.begin(), bottom.end());
            const int h = card->arrange(w);
            card->setBounds(kGap + static_cast<int>(shortest - bottom.begin()) * (w + kGap), *shortest, w, h);
            *shortest += h + kGap;
        }
        return *std::max_element(bottom.begin(), bottom.end());
    }

    void tick(double dt) override {
        if (live && dt > 0.0) {
            pretend_.advance(ui.now, dt);
            const double t = ui.now;
            const float level = pretend_.level;
            for (std::size_t i = 0; i < meters_.size(); ++i) meters_[i]->setLevels(level * (0.5f + 0.35f * static_cast<float>(i % 3)), level * (0.42f + 0.35f * static_cast<float>(i % 3)));
            for (auto* m : reductions_) m->setLevels(1.0f - 0.7f * level, 1.0f - 0.7f * level);
            cutoff_->setLive(800.0 * std::pow(2.0, 2.0 * std::sin(t * 2.1)));
            lfo_->setMarker(static_cast<float>(std::fmod(t * 0.5, 1.0)));
            wave_->setProgress(static_cast<float>(std::fmod(t * 0.22, 1.0)));
            std::bitset<128> down;
            down.set(static_cast<std::size_t>(57 + std::array<int, 4>{0, 4, 7, 12}[static_cast<std::size_t>(std::fmod(t * 4.0, 4.0))]));
            down.set(64);
            for (auto* k : keys_) k->setSounding(down);
            requestFrame();
        }
    }

private:
    Card& card(std::string name, Caption title) {
        cards_.push_back(std::make_unique<Card>(ui, std::move(name), std::move(title)));
        addAndMakeVisible(*cards_.back());
        return *cards_.back();
    }

    void buttons() {
        Card& c = card("buttons", {"Buttons", "按钮"});
        for (const auto look : {Button::Look::normal, Button::Look::primary, Button::Look::danger, Button::Look::flat}) {
            for (const auto& s : states()) {
                const bool flat = look == Button::Look::flat, danger = look == Button::Look::danger;
                auto& b = c.add<Button>(72, 28, look == Button::Look::flat ? s.name : Caption{}, danger ? Caption{"Delete", "删除"} : flat ? Caption{"Snap", "吸附"} : Caption{"Apply", "应用"}, flat ? "magnet-straight" : "", look);
                show(b, s);
                b.toggles = look == Button::Look::normal || flat;
                b.setOn(s.on);
            }
            c.endRow();
        }
        for (const auto& s : states()) {
            auto& b = c.add<IconButton>(30, 30, s.name, "repeat", Caption{"Loop\tL", "循环\tL"});
            show(b, s);
            b.toggles = true;
            b.setOn(s.on);
        }
        for (const auto& s : states()) {
            auto& b = c.add<IconButton>(28, 26, s.name, "eye", Caption{"Show notes of other clips", "显示其他片段的音符"}, Button::Look::flat);
            show(b, s);
            b.toggles = true;
            b.setOn(s.on);
        }
        c.endRow();
        for (const auto& s : states()) {
            auto& play = c.add<IconButton>(36, 36, s.name, "play.fill", Caption{"Play\tSpace", "播放\t空格"}, Button::Look::primary);
            show(play, s);
            play.round = play.fireOnPress = true;
            play.tint = &Theme::play;
        }
        for (const auto& s : states()) {
            auto& rec = c.add<IconButton>(30, 30, s.name, "circle.fill", Caption{"Record\tR", "录音\tR"});
            show(rec, s);
            rec.round = rec.toggles = true;
            rec.tint = &Theme::record;
            rec.iconTint = Tint(&Theme::record);
            rec.setOn(s.on);
        }
        c.endRow();
        c.fit<Button>(30, Caption{"Export", "导出"}, "export");
        c.fit<Button>(26, Caption{"Add track", "添加轨道"}, "plus");
        c.add<Button>(110, 26, {}, Caption{"A text that is much too long", "一段放不下会被截断的文字"}, "plus");
        auto& repeat = c.add<Button>(70, 22, {}, Caption{"0", "0"});
        repeat.id = "gallery.repeat";
        repeat.repeats = true;
        repeat.setTip({"Hold to repeat", "按住连续触发"});
        repeat.onClick = [&repeat, n = 0]() mutable { repeat.setText(std::to_string(++n)); };
    }

    void choices() {
        Card& c = card("choices", {"Tools, tabs, switches", "工具、标签、开关"});
        const std::vector<Segmented::Item> tools = {{"select", "cursor", {}, {"Select\tV", "选择\tV"}}, {"draw", "pencil-simple", {}, {"Draw\tB", "绘制\tB"}}, {"erase", "eraser", {}, {"Erase\tE", "擦除\tE"}}, {"cut", "scissors", {}, {"Cut\tC", "切割\tC"}}, {"mute", "speaker-x", {}, {"Mute\tT", "静音\tT"}}};
        c.add<Segmented>(158, 26, {}, tools, 1).id = "gallery.tools";
        c.add<Segmented>(190, 26, {}, std::vector<Segmented::Item>{{"n", "", {"Notes", "音符"}}, {"v", "", {"Velocity", "力度"}}, {"c", "", {"Chance", "概率"}}}, 0).id = "gallery.lanes";
        auto& off = c.add<Segmented>(96, 26, {}, std::vector<Segmented::Item>{{"a", "list-bullets"}, {"b", "squares-four"}, {"c", "rows"}}, 1);
        off.setEnabled(false);
        c.endRow();
        auto& tabs = c.add<Tabs>(0, 26, {}, std::vector<Segmented::Item>{{"roll", "piano-roll", {"Piano roll", "钢琴卷帘"}}, {"steps", "grid-four", {"Steps", "步进"}}, {"mixer", "faders", {"Mixer", "混音台"}}, {"devices", "plugs-connected", {"Devices", "设备链"}}, {"ai", "sparkle", {"AI", "AI"}, {}, "3"}}, 0);
        tabs.id = "gallery.tabs";
        c.endRow();
        for (const auto& s : states()) {
            auto& d = c.add<Dropdown>(72, 24, s.name, std::vector<Dropdown::Option>{{"1/16"}, {"1/8"}, {"1/4"}, {{"Triplets", "三连音"}}, {{"Off", "关闭"}}}, 0);
            show(d, s);
            if (s.on) d.setIndex(3);
        }
        c.endRow();
        auto& key = c.add<Dropdown>(112, 26, {}, std::vector<Dropdown::Option>{{{"A minor", "A 小调"}}, {{"C major", "C 大调"}}, {{"D dorian", "D 多利亚"}}}, 0);
        key.id = "gallery.key";
        key.icon = "music-notes";
        auto& wave = c.add<Dropdown>(112, 26, {}, std::vector<Dropdown::Option>{{{"Sawtooth", "锯齿"}, "wave-sawtooth"}, {{"Square", "方波"}, "wave-square"}, {{"Sine", "正弦"}, "wave-sine"}}, 1);
        wave.wheelChanges = true;
        wave.iconTint = &Theme::accent;
        auto& flat = c.add<Dropdown>(104, 26, {}, std::vector<Dropdown::Option>{{{"Follow clip", "跟随片段"}}, {{"Fixed", "固定"}}}, 0);
        flat.flat = true;
        c.endRow();
        for (const auto& [letter, tint] : {std::pair<const char*, Tint>{"M", &Theme::mute}, {"S", &Theme::solo}, {"R", &Theme::record}}) {
            for (const auto& s : states()) {
                auto& p = c.add<TogglePill>(17, 20, {}, std::string(letter), tint);
                show(p, s);
                p.setOn(s.on);
            }
        }
        c.endRow();
        for (const auto& s : states()) {
            auto& w = c.add<Switch>(34, 22, s.name);
            show(w, s);
            w.setOn(s.on);
        }
        auto& follow = c.fit<Switch>(22, Caption{"Follow playhead", "跟随播放线"});
        follow.id = "gallery.switch";
        follow.setOn(true);
        c.endRow();
        for (const auto& s : states()) {
            auto& l = c.add<LedDot>(34, 20, s.name);
            show(l, s);
            l.onToggle = [](bool) {};
            l.setOn(s.on || (s.pose && s.pose->hover > 0.0f));
        }
        auto& armed = c.add<TogglePill>(17, 20, {"Armed", "录音中"}, std::string("R"), &Theme::record, Caption{"Armed", "准备录音"});
        armed.setOn(true);
        armed.setBlinking(true);
    }

    void knobs() {
        Card& c = card("knobs", {"Knobs", "旋钮"});
        const auto cutoff = ParamSpec::freq("cutoff", "Cutoff", "截止", 20.0, 20000.0, 1200.0).tip("Frequencies above it are removed.");
        for (const auto& s : states()) {
            auto& k = c.add<Knob>(48, 50, s.on ? Caption{"MIDI learn", "MIDI 学习"} : s.name, cutoff);
            show(k, s);
            if (s.on) {
                k.setLearning(true);
                k.pose.reset();
            }
            k.setValue(s.on ? 6000.0 : 1200.0);
        }
        c.endRow();
        cutoff_ = &c.add<Knob>(48, 50, {"Automated", "自动化"}, cutoff);
        cutoff_->id = "gallery.knob.live";
        auto& pan = c.add<Knob>(48, 50, {"Bipolar", "双向"}, *mixerParam("pan"));
        pan.tint = &Theme::solo;
        pan.setValue(-0.4);
        auto& centre = c.add<Knob>(48, 50, {"Centre", "居中"}, *mixerParam("pan"));
        centre.tint = &Theme::solo;
        auto& mode = c.add<Knob>(48, 50, {"Choices", "选项"}, ParamSpec::choice("wave", "Wave", "波形", {"saw", "square", "triangle", "sine", "noise"}, 1, {"锯齿", "方波", "三角", "正弦", "噪声"}));
        mode.id = "gallery.knob.choice";
        mode.tint = &Theme::play;
        auto& semis = c.add<Knob>(48, 50, {"Whole numbers", "整数"}, ParamSpec::whole("semi", "Tune", "音高", -24, 24, 0, "st"));
        semis.tint = Tint::track(9);
        semis.setValue(7);
        c.endRow();
        int i = 0;
        for (const float r : {22.0f, 18.0f, 16.0f, 12.0f, 11.0f, 9.0f}) {
            const bool label = r >= 12.0f;
            auto& k = c.add<Knob>(static_cast<int>(r * 2.0f) + 14, static_cast<int>(r * 2.0f) + (label ? 16 : 4), {}, ParamSpec::percent("amount", "Mix", "混合", 30.0 + 10.0 * i));
            k.radius = r;
            k.showsLabel = label;
            k.tint = Tint::track(i * 3);
            ++i;
        }
    }

    void mixer() {
        Card& c = card("mixer", {"Faders, meters, sliders", "推子、电平、滑杆"});
        const auto fader = [&](int width, double db, Tint tint) -> Fader& {
            auto& f = c.add<Fader>(width, 150, {}, *mixerParam("volume"));
            f.tint = tint;
            f.setValue(db);
            return f;
        };
        const auto meter = [&](int width, int channels) {
            auto& m = c.add<LedMeter>(width, 150, {}, channels, true);
            m.showsClip = channels == 2;
            meters_.push_back(&m);
        };
        auto& scaled = fader(50, -6.0, Tint::track(4));
        scaled.id = "gallery.fader";
        scaled.showsScale = true;
        meter(14, 2);
        fader(24, 0.0, Tint::track(7));
        meter(6, 1);
        auto& hovered = fader(24, -18.0, Tint::track(10));
        hovered.pose = Control::Pose{1.0f, 0.0f, 0.0f, 1.0f};
        meter(14, 2);
        auto& pressed = fader(24, 6.0, Tint::track(12));
        pressed.pose = Control::Pose{1.0f, 1.0f, 0.0f, 0.4f};
        auto& focused = fader(24, -30.0, Tint::track(1));
        focused.pose = Control::Pose{0.0f, 0.0f, 1.0f, 1.0f};
        fader(24, -60.0, Tint::track(2)).setEnabled(false);
        auto& reduction = c.add<LedMeter>(8, 150, {}, 1, true, LedMeter::Kind::reduction);
        reductions_.push_back(&reduction);
        c.endRow();
        for (const auto& s : states()) {
            auto& p = c.add<Slider>(72, 20, s.name, *mixerParam("pan"));
            show(p, s);
            p.tint = &Theme::solo;
            p.setValue(s.on ? 0.0 : -0.5);
        }
        c.endRow();
        auto& zoom = c.add<Slider>(130, 20, {"Zoom", "缩放"}, ParamSpec::percent("zoom", "Zoom", "缩放", 40.0));
        zoom.id = "gallery.slider";
        zoom.gripRadius = 6.0f;
        for (int i = 0; i < 2; ++i) {
            auto& m = c.add<LedMeter>(150, i == 0 ? 14 : 6, {"Level", "电平"}, i == 0 ? 2 : 1, false);
            m.showsClip = i == 0;
            meters_.push_back(&m);
        }
    }

    void numbers() {
        Card& c = card("numbers", {"Numbers", "数字"});
        c.add<Lcd>(196, 46, {});
        auto& steps = c.add<NumberField>(56, 26, {"Swing", "摇摆"}, ParamSpec::percent("swing", "Swing", "摇摆", 58.0));
        steps.id = "gallery.number";
        steps.steps = {1.0};
        auto& length = c.add<NumberField>(56, 26, {"Bars", "小节"}, ParamSpec::whole("bars", "Bars", "小节", 1, 64, 8));
        length.steps = {1.0};
        c.endRow();
        for (const auto& s : states()) {
            if (s.on) continue;
            auto& n = c.add<NumberField>(66, 24, s.name, ParamSpec::freq("freq", "Frequency", "频率", 20.0, 20000.0, 440.0));
            show(n, s);
        }
    }

    void text() {
        Card& c = card("text", {"Text", "文字输入"});
        c.add<TextField>(150, 26, {"Placeholder", "占位文字"}, Caption{"Track name", "轨道名称"}).id = "gallery.text";
        auto& filled = c.add<TextField>(150, 26, {"Hover", "悬停"});
        filled.setText("未来贝斯 Future Bass");
        filled.pose = Control::Pose{1.0f, 0.0f, 0.0f, 1.0f};
        auto& focused = c.add<TextField>(150, 26, {"Focus", "焦点"});
        focused.setText("副歌 Chorus");
        focused.pose = Control::Pose{0.0f, 0.0f, 1.0f, 1.0f};
        focused.select(3, 9);
        c.endRow();
        auto& wrong = c.add<TextField>(150, 26, {"Not valid", "无效"});
        wrong.setText("128x");
        wrong.setInvalid(true);
        auto& secret = c.add<TextField>(150, 26, {"Password", "密码"}, Caption{}, "lock-simple");
        secret.setText("sk-0123456789");
        secret.setPassword(true);
        auto& off = c.add<TextField>(150, 26, {"Disabled", "禁用"});
        off.setText("Master");
        off.setEnabled(false);
        c.endRow();
        c.add<SearchField>(150, 26, {}, Caption{"Search sounds", "搜索音色、采样"}).id = "gallery.search";
        auto& found = c.add<SearchField>(150, 26, {});
        found.setText("超级锯齿");
        auto& search = c.add<SearchField>(150, 26, {});
        search.pose = Control::Pose{0.0f, 0.0f, 1.0f, 1.0f};
        search.setText("Kick");
        c.endRow();
        auto& chat = c.add<TextArea>(0, 76, {}, Caption{"Tell the AI what to do…", "告诉 AI 想要什么…"});
        chat.id = "gallery.area";
        chat.setText("把第 9 小节的旋律改得更有起伏，保留原来的节奏。\nMake the bass follow the kick, and leave room for the vocals in the second half of the chorus.\n然后给和声加一点摇摆。\n最后导出一份试听。");
    }

    void lists() {
        Card& c = card("lists", {"Lists", "列表"});
        auto& tree = c.add<TreeView>(210, 240, {"Folders", "文件夹"});
        tree.id = "gallery.tree";
        tree.sunken = true;
        tree.childrenOf = pretendFolder;
        tree.setOpenFolders({"chip", "analog", "analog/pads"});
        tree.setCurrentKey("analog/super");
        auto& list = c.add<ListView>(180, 240, {"100 000 rows", "十万行"});
        list.id = "gallery.list";
        list.sunken = list.multiSelect = true;
        list.rowAt = [](int i) {
            ListRow r;
            if (i % 12 == 0) {
                r.text = "TAKE " + std::to_string(i / 12 + 1);
                r.header = true;
                return r;
            }
            r.icon = "file-audio";
            r.text = noteName(36 + i % 48) + (i % 5 == 0 ? " Vocal" : i % 3 == 0 ? " Kick" : " Snare");
            r.detail = std::to_string(1 + i * 7 % 9) + "." + std::to_string(i * 3 % 10) + " s";
            r.dim = i % 17 == 0;
            return r;
        };
        list.setRowCount(100000);
        list.setSelection({2, 3, 5});
        auto& scroll = c.add<ScrollView>(110, 240, {"Scrolling", "滚动"});
        scroll.id = "gallery.scroll";
        auto sheet = std::make_unique<Sheet>(ui, true);
        sheet->setSize(110, 1200);
        scroll.setContent(std::move(sheet));
        scroll.edge = &Theme::panel;
    }

    void displays() {
        Card& c = card("displays", {"Displays", "显示屏"});
        CurveDisplay& eq = c.add<EqDemo>(259, 96, {"Filter curve over the spectrum", "频谱上的滤波曲线"}, pretend_.scope).curve;
        nodes_ = {{0.16f, 0.5f, "1", Tint::track(12)}, {0.42f, 0.68f, "2", &Theme::accent}, {0.76f, 0.38f, "3", &Theme::solo}};
        const auto shape = [this, &eq] {
            eq.setNodes(nodes_);
            eq.setCurve([this](float x) {
                float y = 0.5f;
                for (const auto& n : nodes_) y += (n.y - 0.5f) * std::exp(-std::pow((x - n.x) / 0.10f, 2.0f));
                return y;
            });
        };
        shape();
        eq.onNodeDrag = [this, shape](int i, float x, float y) {
            nodes_[static_cast<std::size_t>(i)].x = x;
            nodes_[static_cast<std::size_t>(i)].y = y;
            shape();
        };
        eq.onNodeReset = [this, shape](int i) {
            nodes_[static_cast<std::size_t>(i)].y = 0.5f;
            shape();
        };
        auto& spectrum = c.add<SpectrumDisplay>(259, 96, {"Spectrum", "频谱"}, &pretend_.scope, SpectrumDisplay::Style::curve, &Theme::solo);
        spectrum.showsScale = true;
        c.endRow();
        auto& envelope = c.add<CurveDisplay>(169, 64, {"Envelope", "包络"}, Tint::track(4));
        envelope.setPoints({{0.0f, 0.0f}, {0.12f, 0.95f}, {0.38f, 0.55f}, {0.68f, 0.55f}, {1.0f, 0.0f}});
        lfo_ = &c.add<CurveDisplay>(169, 64, {"LFO", "低频振荡"}, Tint::track(9));
        lfo_->zero = 0.5f;
        lfo_->setCurve([](float x) { return 0.5f + 0.42f * std::sin(x * 2.0f * std::numbers::pi_v<float>); });
        c.add<ScopeDisplay>(168, 64, {"Oscilloscope", "示波器"}, &pretend_.scope);
        c.endRow();
        c.add<SpectrumDisplay>(259, 64, {"Spectrum of lights", "灯柱频谱"}, &pretend_.scope, SpectrumDisplay::Style::bars, &Theme::play);
        wave_ = &c.add<WaveformDisplay>(259, 64, {"Preview", "试听"}, WaveformDisplay::Style::bars);
        wave_->id = "gallery.wave";
        wave_->setPeaks(pretendPeaks());
        wave_->onSeek = [this](float x) { wave_->setProgress(x); };
        c.endRow();
        auto& solid = c.add<WaveformDisplay>(259, 80, {"Waveform", "波形"}, WaveformDisplay::Style::solid, Tint::track(6));
        solid.setPeaks(pretendPeaks());
        c.add<WaveformDisplay>(259, 80, {"Loading", "读取中"}, WaveformDisplay::Style::bars).setLoading(true);
    }

    void keys() {
        Card& c = card("keys", {"Piano keys", "钢琴键"});
        auto& lying = c.add<PianoKeys>(390, 110, {}, false);
        lying.id = "gallery.keys";
        lying.setRange(48, 79);
        auto& standing = c.add<PianoKeys>(56, 170, {}, true);
        standing.setView(71.0, 13.0f);
        standing.inScale = [](int pitch) { return !isBlackKey(pitch); };
        auto& small = c.add<PianoKeys>(56, 170, {}, true);
        small.setView(80.0, 8.0f);
        small.tint = Tint::track(4);
        keys_ = {&lying, &standing, &small};
    }

    void indicators() {
        Card& c = card("indicators", {"Progress and notes", "进度与提示"});
        c.add<ProgressBar>(148, 20, {"Rendering", "渲染中"}).setValue(0.62f);
        c.add<ProgressBar>(148, 20, {"Unknown", "未知"}, &Theme::ai).setValue({});
        c.add<ProgressBar>(148, 20, {"Done", "完成"}, &Theme::good).setValue(1.0f);
        c.add<Spinner>(20, 20, {});
        c.add<Spinner>(14, 20, {}, &Theme::ai);
        c.endRow();
        auto& count = c.add<Badge>(24, 20, {}, Caption{"3"});
        c.add<Badge>(28, 20, {}, Caption{"12"}, &Theme::danger);
        c.add<Badge>(38, 20, {}, Caption{"New", "新"}, &Theme::ai);
        auto& more = c.add<Button>(46, 22, {}, Caption{"+1", "+1"});
        more.id = "gallery.more";
        more.onClick = [&count, n = 3]() mutable { count.setText(std::to_string(++n)); };
        for (const auto& [text, icon, on] : {std::tuple<Caption, const char*, bool>{{"Bass", "贝斯"}, "", true}, {{"Warm", "温暖"}, "", false}, {{"8 AI notes", "AI 8 个音符"}, "sparkle.fill", false}}) {
            auto& chip = c.fit<Chip>(24, text, std::string(icon));
            chip.toggles = true;
            chip.setOn(on);
            if (*icon != 0) chip.tint = &Theme::ai;
        }
        auto& tag = c.fit<Chip>(24, Caption{"Tag", "标签"});
        tag.onRemove = [&tag] { tag.setVisible(false); };
        c.endRow();
        c.add<TooltipBox>(280, 80, {}, Caption{"Humanise", "人性化"}, "Ctrl+Shift+H", Caption{"Moves the selected notes a little in time and strength, so that they sound played.", "把选中的音符在时间和力度上稍微打散，听起来更像人弹的。"}, "hand-tap");
        c.add<SplitDemo>(238, 80, {});
        c.endRow();
        auto& empty = c.add<EmptyState>(259, 170, {}, "music-notes", Caption{"No clip selected", "没有选中片段"}, Caption{"Double click in the arrangement to make one, or ask the AI for an idea.", "在编曲区双击新建一个，或让 AI 给点灵感。"});
        empty.setAction({"New clip", "新建片段"}, "plus", [] {});
        auto& cat = c.add<EmptyState>(259, 170, {}, "cat", Caption{"All quiet", "一切安静"}, Caption{"Nothing is playing.", "没有正在播放的内容。"});
        cat.sprite = "cat";
    }

    // The help box inside of a popup surface.
    class TooltipBox final : public View {
    public:
        TooltipBox(UiContext& context, Caption title, std::string shortcut, Caption body, std::string icon) : View(context), content_(context, std::move(title), std::move(shortcut), std::move(body), std::move(icon)) { addAndMakeVisible(content_); }
        void tick(double) override {
            if (chinese_ == ui.chinese) return;
            chinese_ = ui.chinese;
            content_.fit(getWidth());
        }
        void draw(Canvas& c) override {
            gfx::BoxStyle s;
            s.fill = theme().popup;
            s.radius = theme().popupRadius;
            s.highlight = theme().highlight;
            c.box(RectF{0.0f, 0.0f, static_cast<float>(content_.getWidth()), static_cast<float>(content_.getHeight())}, s);
        }

    private:
        TooltipContent content_;
        std::optional<bool> chinese_;
    };

    std::vector<std::unique_ptr<Card>> cards_;
    Pretend pretend_;
    std::vector<LedMeter*> meters_, reductions_;
    std::vector<PianoKeys*> keys_;
    std::vector<CurveDisplay::Node> nodes_;
    Knob* cutoff_ = nullptr;
    CurveDisplay* lfo_ = nullptr;
    WaveformDisplay* wave_ = nullptr;
};

// The bar at the top and the sheet below it.
class Gallery final : public View {
public:
    explicit Gallery(UiContext& context) : View(context), theme_(context, themes()), language_(context, {{"en", "", "English"}, {"zh", "", "中文"}}, context.chinese ? 1 : 0), motion_(context, {"Less motion", "减少动效"}), live_(context, {"Sound", "声音"}), scroll_(context) {
        id = "gallery";
        theme_.id = "gallery.theme";
        theme_.icon = "palette";
        theme_.onChange = [this](int i) {
            ui.theme = &allThemes()[static_cast<std::size_t>(i)];
            requestFrame();
        };
        language_.id = "gallery.language";
        language_.onChange = [this](int i) {
            ui.chinese = i == 1;
            resized();
        };
        motion_.id = "gallery.motion";
        motion_.setOn(ui.reducedMotion);
        motion_.onToggle = [this](bool on) { ui.reducedMotion = on; };
        live_.id = "gallery.sound";
        live_.setOn(true);
        auto cards = std::make_unique<Cards>(ui);
        cards_ = cards.get();
        live_.onToggle = [this](bool on) { cards_->live = on; };
        scroll_.id = "gallery.sheet";
        scroll_.contentHeight = [this](int width) { return cards_->arrange(width); };
        for (View* v : {static_cast<View*>(&theme_), static_cast<View*>(&language_), static_cast<View*>(&motion_), static_cast<View*>(&live_), static_cast<View*>(&scroll_)}) addAndMakeVisible(*v);
        scroll_.setContent(std::move(cards));
    }

    void draw(Canvas& c) override {
        c.rect(area(), theme().window);
        c.sprite("cat", 14.0f, 6.0f, 1.25f);
        c.text(fonts::title, 42.0f, 24.0f, ui.tr("Bitlody controls", "Bitlody 控件"), theme().text);
    }

    void resized() override {
        int x = getWidth() - 12;
        const auto place = [&](View& v, int width) {
            v.setBounds(x - width, 8, width, 24);
            x -= width + 14;
        };
        place(theme_, 116);
        place(language_, 120);
        place(motion_, motion_.idealWidth());
        place(live_, live_.idealWidth());
        scroll_.setBounds(0, 38, getWidth(), std::max(0, getHeight() - 38));
        scroll_.layOut();
    }

    void tick(double) override {
        for (std::size_t i = 0; i < allThemes().size(); ++i)
            if (ui.theme == &allThemes()[i]) theme_.setIndex(static_cast<int>(i));
        language_.setIndex(ui.chinese ? 1 : 0);
    }

private:
    static std::vector<Dropdown::Option> themes() {
        std::vector<Dropdown::Option> all;
        for (const auto& t : allThemes()) all.push_back({{t.name, t.nameZh}});
        return all;
    }
    Dropdown theme_;
    Segmented language_;
    Switch motion_, live_;
    ScrollView scroll_;
    Cards* cards_ = nullptr;
};

}  // namespace

std::unique_ptr<View> createGallery(UiContext& ui) { return std::make_unique<Gallery>(ui); }

}  // namespace bitlody::ui
