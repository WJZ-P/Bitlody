#include "ui/topbar/SongReadouts.h"

#include "api/ErrorText.h"
#include "core/Edit.h"
#include "core/Music.h"
#include "ui/SongWatch.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"
#include "ui/topbar/Pickers.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

namespace {

constexpr gfx::Font kDecimals{gfx::Face::bold, 15.0f};
const std::string kTempoDrag = "topbar.tempo";

// Cancelled: takes back what a gesture did so far. When somebody else has changed the song in the meantime the
// gesture is not the last step any more, and `restore` has to write the old value.
void cancelGesture(Document& doc, const std::string& key, const std::function<void()>& restore) {
    const std::size_t at = doc.historyPosition();
    if (at > 0 && doc.history()[at - 1].mergeKey == key) doc.undo();
    else restore();
}

int barNumber(const TempoMap& map, Tick at) { return map.barIndexAt(at) + 1; }

}  // namespace

std::string scaleName(const UiContext& ui, const Key& key) {
    const auto* scale = findScale(key.scale);
    return scale != nullptr ? ui.tr(scale->name, scale->nameZh) : key.scale;
}

// --------------------------------------------------------------------------------------- position
PositionReadout::PositionReadout(UiContext& context, SongState& state, bool clock) : Readout(context, state, {"Position", "位置"}), clock_(clock) {}

void PositionReadout::setClock(bool clock) {
    if (clock_ == clock) return;
    clock_ = clock;
    requestFrame();
}

void PositionReadout::read(Parts& parts) const {
    const auto& now = state_.transport();
    if (now.countIn > 0) {                              // the beats before the start are bars below zero
        const int perBar = state_.meter().num, bars = (now.countIn + perBar - 1) / perBar;
        parts.add(ShortText().number(-bars), fonts::display);
        parts.add(".", fonts::display);
        parts.add(ShortText().number(bars * perBar - now.countIn + 1), fonts::display);
        return;
    }
    if (clock_) {
        const auto tenths = static_cast<std::int64_t>(std::floor(state_.map().ticksToSeconds(static_cast<double>(state_.playhead())) * 10.0 + 1.0e-3));
        parts.add(ShortText().number(tenths / 600), fonts::display, 0);
        parts.add(":", fonts::display);
        parts.add(ShortText().number(tenths / 10 % 60, 2), fonts::display, 1);
        parts.add(".", fonts::display);
        parts.add(ShortText().number(tenths % 10), fonts::display, 2);
        return;
    }
    const BarBeat at = state_.map().barBeatAt(state_.playhead());
    parts.add(ShortText().number(at.bar), fonts::display, 0);
    parts.add(".", fonts::display);
    parts.add(ShortText().number(at.beat), fonts::display, 1);
    parts.add(".", fonts::display);
    parts.add(ShortText().number(at.sixteenth), fonts::display, 2);
}

Color PositionReadout::ink() const { return state_.transport().countIn > 0 ? theme().record : Readout::ink(); }

ShortText PositionReadout::label() const {
    if (state_.transport().countIn > 0) return ui.tr("Count-in", "预备拍");
    return clock_ ? ui.tr("min : sec", "时间") : ui.tr("bar · beat", "小节 · 拍 · 格");
}

Tick PositionReadout::stepped(Tick at, int part, int count) const {
    const TempoMap& map = state_.map();
    if (clock_) {
        // From the tenth that is shown to another one, and there to the first tick that shows it.
        static constexpr double kSeconds[] = {60.0, 1.0, 0.1};
        const double shown = std::floor(map.ticksToSeconds(static_cast<double>(at)) * 10.0 + 1.0e-3) / 10.0;
        const double seconds = std::max(0.0, shown + kSeconds[std::clamp(part, 0, 2)] * count);
        return static_cast<Tick>(std::ceil(map.secondsToTicks(seconds) - 1.0e-6));
    }
    if (part == 0) {
        const int bar = map.barIndexAt(at), to = std::max(0, bar + count);
        const Tick inBar = std::min(at - map.barStart(bar), map.barLengthAt(map.barStart(to)) - 1);
        at = map.barStart(to) + (bar + count < 0 ? 0 : inBar);
    } else {
        at += count * (part == 1 ? kTicksPerBeat * 4 / map.meterAt(at).den : kTicks16th);
    }
    at = std::max<Tick>(0, at);
    return at - map.barBeatAt(at).tick;                 // onto the sixteenth that is shown
}

void PositionReadout::beginSteps() {
    state_.update();
    start_ = at_ = state_.playhead();
}

void PositionReadout::step(int part, int count, bool fine) {
    if (state_.transport().playing) at_ = state_.playhead();
    at_ = stepped(at_, fine ? std::min(part + 1, 2) : part, count);
    ui.engine().setPosition(at_);
    state_.update();
}

void PositionReadout::endSteps(bool keep) {
    if (!keep) ui.engine().setPosition(start_);
}

std::string PositionReadout::typedText() const {
    const Tick at = state_.playhead();
    return clock_ ? std::string(clockText(state_.map().ticksToSeconds(static_cast<double>(at)), 2).view()) : state_.map().format(at);
}

bool PositionReadout::take(const std::string& text) {
    state_.update();
    const auto at = clock_ ? readClock(state_.map(), text, state_.playhead()) : readBars(state_.map(), text, state_.playhead());
    if (!at) return false;
    ui.engine().setPosition(*at);
    requestFrame();
    return true;
}

void PositionReadout::reset() {
    ui.engine().setPosition(0);
    requestFrame();
}

void PositionReadout::addMenuItems(std::vector<MenuItem>& items) {
    items.push_back(MenuItem::line());
    items.push_back(shortcutItem(ui, "transport.to_start", "skip-back"));
    items.push_back(shortcutItem(ui, "transport.to_loop_start", "repeat"));
    items.push_back(shortcutItem(ui, "transport.to_end", "skip-forward"));
    items.push_back(MenuItem::line());
    items.push_back(shortcutItem(ui, "marker.add", "flag"));
    if (onSwitch) {
        const juce::Component::SafePointer<PositionReadout> self(this);
        items.push_back(item(clock_ ? ui.tr("Show bars and beats", "改为显示小节") : ui.tr("Show the time", "改为显示时间"), "clock", [self] { if (self != nullptr) self->fire(self->onSwitch); }));
    }
}

std::string PositionReadout::describe() const {
    const std::string value = clock_ ? std::string(clockText(state_.map().ticksToSeconds(static_cast<double>(state_.playhead())), 3).view()) : state_.map().format(state_.playhead(), true);
    const std::string what = name() + " " + value;
    if (labelIsHovered()) return what + (clock_ ? ui.tr(" · Click to show bars and beats", " · 点击改为显示小节") : ui.tr(" · Click to show the time", " · 点击改为显示时间"));
    return what + (clock_ ? ui.tr(" · Drag a part up or down · Double-click to type 1:23.5", " · 上下拖动各段数字 · 双击输入 1:23.5") : ui.tr(" · Drag a part up or down · Double-click to type 17.3 or 1:23.5", " · 上下拖动各段数字 · 双击输入 17.3 或 1:23.5"));
}

// ------------------------------------------------------------------------------------------- tempo
std::optional<double> TapTempo::tap(double now) noexcept {
    if (isOver(now)) count_ = 0;
    if (count_ > 0 && now - last_ < 0.05) return {};    // one press that arrived twice
    times_[static_cast<std::size_t>(count_) % times_.size()] = now;
    last_ = now;
    ++count_;
    const int used = std::min(count_, static_cast<int>(times_.size()));
    if (used < 2) return {};
    const double first = times_[static_cast<std::size_t>(count_ - used) % times_.size()];
    const double bpm = 60.0 * (used - 1) / (now - first);
    return std::clamp(std::round(bpm * 10.0) / 10.0, 10.0, 999.0);
}

TempoReadout::TempoReadout(UiContext& context, SongState& state) : Readout(context, state, {"Tempo", "速度"}), clock([] { return juce::Time::getMillisecondCounterHiRes() / 1000.0; }) {}

double TempoReadout::shown() const {
    // While it is being edited the point counts, even when the playhead has moved on to another one.
    if (isStepping()) return SongState::tempoAt(ui.project(), target_).bpm;
    return state_.map().bpmAt(static_cast<double>(state_.playhead()));
}

void TempoReadout::read(Parts& parts) const {
    const auto hundredths = std::llround(shown() * 100.0);
    parts.add(ShortText().number(hundredths / 100), fonts::display, 0);
    parts.add(ShortText(".").number(hundredths % 100, 2), kDecimals, 1);
}

ShortText TempoReadout::label() const {
    if (tapping_.count() > 0) return ShortText("TAP ").number(tapping_.count());
    return hover() > 0.5f ? "BPM · TAP" : "BPM";
}

ShortText TempoReadout::ghost() const {
    const Project* p = ui.watch->proposed();
    if (p == nullptr) return {};
    const double bpm = SongState::tempoAt(*p, state_.playhead()).bpm;
    return std::abs(bpm - state_.tempo().bpm) < 0.005 ? ShortText() : ShortText("→ ").decimal(bpm, 2);
}

void TempoReadout::set(double bpm, const std::string& gesture) {
    const TempoPoint point = SongState::tempoAt(ui.project(), target_);
    if (point.pos != target_) return;                   // somebody has removed it meanwhile, and it should stay away
    const auto r = ui.doc().edit(EditInfo(ui.tr("Change tempo", "修改速度"), Actor::user(), gesture), [&](Project& p) { return edit::setTempo(p, point.pos, bpm, point.ramp); });
    if (!r && ui.overlay != nullptr) ui.overlay->toast(errorText(r.error(), ui.chinese), Overlay::Tone::error);
}

void TempoReadout::beginSteps() {
    state_.update();
    target_ = state_.tempo().pos;
    start_ = bpm_ = state_.tempo().bpm;
    edited_ = false;
}

void TempoReadout::step(int part, int count, bool fine) {
    const double unit = part == 1 ? 0.01 : fine ? 0.1 : 1.0;
    bpm_ = std::clamp(std::round((bpm_ + count * unit) * 1.0e6) / 1.0e6, 10.0, 999.0);      // sums of 0.1 should stay readable
    set(bpm_, kTempoDrag);
    edited_ = true;
}

void TempoReadout::endSteps(bool keep) {
    if (!std::exchange(edited_, false)) return;
    if (keep) ui.doc().endGesture();
    else cancelGesture(ui.doc(), kTempoDrag, [this] { set(start_, {}); });
}

void TempoReadout::tap() {
    const double now = clock();
    if (tapping_.isOver(now)) {
        ++taps_;
        state_.update();
        target_ = state_.tempo().pos;
    }
    beat_.trigger();
    requestFrame();
    if (const auto bpm = tapping_.tap(now)) {
        set(*bpm, "topbar.tap" + std::to_string(taps_));
        if (isTyping()) refresh();
    }
}

void TempoReadout::tick(double dt) {
    Readout::tick(dt);
    animate(beat_, dt);
    if (tapping_.count() == 0) return;
    requestFrame();                                     // to notice the pause
    if (!tapping_.isOver(clock())) return;
    tapping_.stop();
    ui.doc().endGesture();
}

std::string TempoReadout::typedText() const { return std::string(ShortText().decimal(state_.tempo().bpm, 2).view()); }

bool TempoReadout::take(const std::string& text) {
    if (text == typedText()) return true;               // opened and confirmed: nothing to undo
    state_.update();
    const auto bpm = readTempo(text, state_.tempo().bpm);
    if (!bpm) return false;
    ui.run("tempo_set", {{"bpm", *bpm}});
    return true;
}

bool TempoReadout::typingKey(const juce::KeyPress& key) {
    if (key.getModifiers().isAnyModifierKeyDown() || (key.getKeyCode() != 'T' && key.getKeyCode() != 't')) return false;
    tap();
    return true;
}

void TempoReadout::reset() { ui.run("tempo_set", {{"bpm", 120.0}}); }

void TempoReadout::addMenuItems(std::vector<MenuItem>& items) {
    state_.update();
    UiContext* const u = &ui;
    const Project& p = ui.project();
    const TempoPoint point = state_.tempo();
    const Tick here = state_.playhead();
    const std::string at = barBeat(p, point.pos), playhead = barBeat(p, here);
    items.push_back(item(ui.tr("Half", "减半"), {}, [u, bpm = point.bpm / 2.0] { u->run("tempo_set", {{"bpm", std::max(10.0, bpm)}}); }));
    items.push_back(item(ui.tr("Double", "加倍"), {}, [u, bpm = point.bpm * 2.0] { u->run("tempo_set", {{"bpm", std::min(999.0, bpm)}}); }));
    items.push_back(item(ui.tr("Reset to 120", "复位到 120"), "arrow-counter-clockwise", [u] { u->run("tempo_set", {{"bpm", 120.0}}); }));
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Add a tempo change at the playhead", "在播放头添加速度变化"), "plus", [u, playhead, bpm = shown()] { u->run("tempo_set", {{"bpm", bpm}, {"at", playhead}}); }));
    items.back().enabled = here != point.pos;
    const bool last = p.tempo.back().pos == point.pos;
    items.push_back(item(ui.tr("Glide to the next tempo", "平滑过渡到下一个速度"), {}, [u, at, point] { u->run("tempo_set", {{"bpm", point.bpm}, {"at", at}, {"ramp", !point.ramp}}); }));
    items.back().checked = point.ramp;
    items.back().enabled = !last;
    items.push_back(item(ui.tr("Remove this tempo change", "移除这个速度变化"), "trash", [u, at] { u->run("tempo_remove", {{"at", at}}); }));
    items.back().enabled = point.pos > 0;
}

std::string TempoReadout::describe() const {
    if (labelIsHovered() || tapping_.count() > 0) return ui.tr("Tap tempo · Click along with the beat · It counts from the second tap", "点拍测速 · 跟着节拍连续点击 · 从第 2 下起生效");
    std::string text = name() + " " + std::string(ShortText().decimal(shown(), 2).view());
    if (const auto& p = ui.project(); p.tempo.size() > 1) {
        const std::string bar = std::to_string(barNumber(state_.map(), isStepping() ? target_ : state_.tempo().pos));
        text += ui.chinese ? "（第 " + bar + " 小节起）" : " (from bar " + bar + ")";
    }
    if (isStepping()) return text + ui.tr(" · Shift for fine steps · Esc cancels", " · Shift 微调 · Esc 取消");
    return text + ui.tr(" · Drag up or down · Decimals are finer · Double-click to type", " · 上下拖动改变 · 小数部分更细 · 双击输入");
}

// ------------------------------------------------------------------------------------------- meter
MeterReadout::MeterReadout(UiContext& context, SongState& state) : Readout(context, state, {"Meter", "拍号"}) {}

void MeterReadout::open() { showMeterPicker(ui, state_, *this, area().inset(0.0f, 2.0f)); }

void MeterReadout::read(Parts& parts) const {
    const Meter& m = state_.meter();
    parts.add(ShortText().number(m.num).add("/").number(m.den), fonts::display);
}

ShortText MeterReadout::ghost() const {
    const Project* p = ui.watch->proposed();
    if (p == nullptr) return {};
    const Meter &now = state_.meter(), &then = SongState::meterAt(*p, state_.playhead());
    return now.num == then.num && now.den == then.den ? ShortText() : ShortText("→ ").number(then.num).add("/").number(then.den);
}

std::string MeterReadout::typedText() const { return std::to_string(state_.meter().num) + "/" + std::to_string(state_.meter().den); }

bool MeterReadout::take(const std::string& text) {
    state_.update();
    const auto meter = readMeter(text, state_.meter());
    return meter && ui.run("meter_set", {{"meter", std::to_string(meter->num) + "/" + std::to_string(meter->den)}});
}

void MeterReadout::addMenuItems(std::vector<MenuItem>& items) {
    state_.update();
    UiContext* const u = &ui;
    const Meter now = state_.meter();
    items.push_back(MenuItem::line());
    for (const char* const usual : kUsualMeters) {
        items.push_back(item(usual, {}, [u, usual] { u->run("meter_set", {{"meter", usual}}); }));
        items.back().checked = typedText() == usual;
    }
    items.push_back(MenuItem::line());
    const std::string at = std::to_string(barNumber(state_.map(), now.pos));
    items.push_back(item(ui.tr("Remove this meter change", "移除这个拍号变化"), "trash", [u, at] { u->run("meter_remove", {{"at", at}}); }));
    items.back().enabled = now.pos > 0;
}

std::string MeterReadout::describe() const {
    std::string text = name() + " " + typedText();
    if (ui.project().meters.size() > 1) {
        const std::string bar = std::to_string(barNumber(state_.map(), state_.meter().pos));
        text += ui.chinese ? "（第 " + bar + " 小节起）" : " (from bar " + bar + ")";
    }
    return text + ui.tr(" · Click to choose, or type 7/8 · Right-click for changes on the way", " · 点击选择，或直接输入 7/8 · 右键管理变化点");
}

// --------------------------------------------------------------------------------------------- key
KeyReadout::KeyReadout(UiContext& context, SongState& state) : Readout(context, state, {"Key", "调性"}) {}

void KeyReadout::open() { showKeyPicker(ui, *this, area().inset(0.0f, 2.0f)); }

void KeyReadout::read(Parts& parts) const { parts.add(ShortText(keyName(ui.project().key)), fonts::display); }

ShortText KeyReadout::label() const {
    const Key& key = ui.project().key;
    // The long English names in the way that chord books shorten them.
    static constexpr std::array<std::array<const char*, 2>, 8> kShort{{{"minor", "Minor"}, {"harmonic_minor", "Harm. minor"}, {"melodic_minor", "Mel. minor"}, {"major_pentatonic", "Maj. penta."}, {"minor_pentatonic", "Min. penta."},
                                                                      {"phrygian_dominant", "Phryg. dom."}, {"double_harmonic", "Dbl. harm."}, {"hungarian_minor", "Hung. minor"}}};
    if (!ui.chinese)
        for (const auto& [id, text] : kShort)
            if (key.scale == id) return text;
    return ShortText(scaleName(ui, key));
}

ShortText KeyReadout::ghost() const {
    const Project* p = ui.watch->proposed();
    if (p == nullptr) return {};
    const Key &now = ui.project().key, &then = p->key;
    return now.root == then.root && now.scale == then.scale ? ShortText() : ShortText("→ ").add(keyName(then));
}

std::string KeyReadout::typedText() const {
    const Key& key = ui.project().key;
    const auto* scale = findScale(key.scale);
    return rootName(key) + " " + (scale != nullptr ? scale->name : key.scale);
}

bool KeyReadout::take(const std::string& text) {
    const auto key = readKey(text);
    return key && ui.run("key_set", {{"key", rootName(*key) + " " + key->scale}});
}

void KeyReadout::addMenuItems(std::vector<MenuItem>& items) {
    // The keys whose notes are the same or nearly the same, which is what people look for most often.
    UiContext* const u = &ui;
    const Key now = ui.project().key;
    const bool minor = now.scale == "minor";
    if (!minor && now.scale != "major") return;
    const auto add = [&](const char* en, const char* zh, Key key) {
        const std::string name = rootName(key) + " " + key.scale;
        items.push_back(item(ui.tr(en, zh) + keyName(key), {}, [u, name] { u->run("key_set", {{"key", name}}); }));
    };
    items.push_back(MenuItem::line());
    add("Relative key: ", "关系调：", minor ? Key{(now.root + 3) % 12, "major"} : Key{(now.root + 9) % 12, "minor"});
    add("Parallel key: ", "同主音调：", Key{now.root, minor ? "major" : "minor"});
    add("A fifth up: ", "上五度：", Key{(now.root + 7) % 12, now.scale});
    add("A fifth down: ", "下五度：", Key{(now.root + 5) % 12, now.scale});
}

std::string KeyReadout::describe() const {
    const Key& key = ui.project().key;
    return name() + " " + rootName(key) + " " + scaleName(ui, key) + ui.tr(" · Click to choose, or type F# dorian · The piano roll and AI follow it", " · 点击选择，或直接输入 F# dorian · 卷帘高亮和 AI 都以它为准");
}

}  // namespace bitlody::ui::topbar
