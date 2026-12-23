// Note effects: arpeggiator, chord, scale, note echo, humanize. Their pictures show notes that have really been
// played through the effect, so they are always what will be heard.
#include "core/Music.h"
#include "devices/effects/ArpPattern.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/controls/Choice.h"
#include "ui/controls/PianoKeys.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/devices/bodies/Sequence.h"
#include "ui/devices/bodies/StepBars.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

namespace fonts = gfx::fonts;

struct PlayedNote { double start = 0.0, length = 0.25; int pitch = 60; float velocity = 0.8f; };       // in beats

// Sends keys through an effect of its own with the settings of this device.
std::vector<PlayedNote> playThrough(const DeviceLink& link, const std::vector<PlayedNote>& keys, double beats) {
    constexpr double kRate = 8000.0, kBpm = 120.0, kFramesPerBeat = kRate * 60.0 / kBpm;        // half a beat per block of 2000 frames
    constexpr int kBlock = 500;
    std::vector<PlayedNote> out;
    const auto effect = link.spec->create();
    effect->prepare(kRate, kBlock);
    effect->setState(link.state(), {});
    for (const auto& s : link.spec->params) {
        const Param p = link.param(s.id);
        effect->setParam(p.index(), static_cast<float>(p.live()));
    }
    std::vector<float> silence(static_cast<std::size_t>(kBlock) * 2, 0.0f);
    const auto events = std::make_unique<EventBuffer>();
    const int frames = static_cast<int>(beats * kFramesPerBeat);
    for (int from = 0; from < frames; from += kBlock) {
        events->clear();
        for (std::size_t i = 0; i < keys.size(); ++i)
            for (const bool on : {true, false}) {
                const int at = static_cast<int>((keys[i].start + (on ? 0.0 : keys[i].length)) * kFramesPerBeat) - from;
                if (at < 0 || at >= kBlock) continue;
                Event e;
                e.type = on ? Event::Type::noteOn : Event::Type::noteOff;
                e.pitch = static_cast<std::uint8_t>(keys[i].pitch);
                e.frame = at;
                e.value = keys[i].velocity;
                e.noteId = static_cast<std::uint32_t>(i + 1);
                events->add(e);
            }
        ProcessInfo info;
        info.frames = kBlock;
        info.sampleRate = kRate;
        info.bpm = kBpm;
        info.beat = from / kFramesPerBeat;
        info.playing = true;
        effect->process(info, *events, silence.data(), silence.data() + kBlock);
        for (const Event& e : *events) {
            const double at = (from + e.frame) / kFramesPerBeat;
            if (e.type == Event::Type::noteOn && e.value > 0.0f) {
                out.push_back({at, -1.0, e.pitch, e.value});
            } else if (e.type == Event::Type::noteOff || e.type == Event::Type::noteOn) {
                const auto open = std::find_if(out.begin(), out.end(), [&](const PlayedNote& n) { return n.pitch == e.pitch && n.length < 0.0; });
                if (open != out.end()) open->length = std::max(0.02, at - open->start);
            }
        }
    }
    for (auto& n : out)
        if (n.length < 0.0) n.length = beats - n.start;
    return out;
}

// A small piano roll with what comes out for some keys.
class RollPicture final : public Picture {
public:
    RollPicture(DeviceLink& link, std::vector<PlayedNote> keys, double beats) : Picture(link), keys_(std::move(keys)), beats_(beats) {}
    void tick(double dt) override {
        Picture::tick(dt);
        if (std::exchange(played_, link_.revision()) != link_.revision()) {
            auto notes = playThrough(link_, keys_, beats_);
            const bool same = notes.size() == notes_.size() && std::equal(notes.begin(), notes.end(), notes_.begin(), [](const PlayedNote& a, const PlayedNote& b) { return a.pitch == b.pitch && std::abs(a.start - b.start) < 0.001; });
            notes_ = std::move(notes);
            if (!same) grow_.restart();
            int low = 127, high = 0;
            for (const std::vector<PlayedNote>* list : {static_cast<const std::vector<PlayedNote>*>(&notes_), &keys_})
                for (const auto& n : *list) {
                    low = std::min(low, n.pitch);
                    high = std::max(high, n.pitch);
                }
            const int middle = (low + high) / 2, reach = std::max(7, (high - low) / 2 + 2);
            low_ = static_cast<float>(middle - reach);
            high_ = static_cast<float>(middle + reach);
        }
        if (ui.reducedMotion) grow_.finish();
        else if (grow_.step(dt)) requestFrame();
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const float row = plot.h / (high_ - low_ + 1.0f), beat = plot.w / static_cast<float>(beats_);
        const auto yOf = [&](int pitch) { return plot.y + (high_ - static_cast<float>(pitch)) * row; };
        for (int p = static_cast<int>(low_); p <= static_cast<int>(high_); ++p)
            if (isBlackKey(p)) c.rect({plot.x, yOf(p), plot.w, row}, t.gridBeat.fade(0.35f));
            else if (p % 12 == 0) c.rect({plot.x, yOf(p) + row - c.hairline(), plot.w, c.hairline()}, t.gridBeat);
        for (int i = 0; i <= static_cast<int>(beats_) * 4; ++i) c.rect({plot.x + beat * 0.25f * static_cast<float>(i), plot.y, c.hairline(), plot.h}, t.gridBeat.fade(i % 4 == 0 ? 0.9f : 0.3f));
        const float high = std::max(2.0f, row - 1.0f), radius = std::min(2.0f, high / 2.0f);
        for (const auto& k : keys_) c.outline({plot.x + beat * static_cast<float>(k.start), yOf(k.pitch), beat * static_cast<float>(k.length), high}, t.textFaint.withAlpha(0.55f), radius, 1.0f);
        const float grown = grow_.easeOut();
        for (const auto& n : notes_) c.box({plot.x + beat * static_cast<float>(n.start), yOf(n.pitch), std::max(2.0f, beat * static_cast<float>(n.length) * grown - 1.0f), high}, ink().withAlpha(0.28f + 0.72f * n.velocity), radius);
    }

private:
    const std::vector<PlayedNote> keys_;
    const double beats_;
    std::vector<PlayedNote> notes_;
    std::uint64_t played_ = 0;
    float low_ = 48.0f, high_ = 72.0f;
    Progress grow_{0.18f};
};

// ----------------------------------------------------------------------------------- arpeggiator
constexpr int kStandardSteps = 8;

ArpPattern stepsOf(const DeviceLink& link) {
    const Json& state = link.state();
    if (state.is_object() && state.contains("steps") && state["steps"].is_array() && !state["steps"].empty()) return parseArpPattern(state);
    ArpPattern all;                                         // without a pattern every step sounds
    all.count = kStandardSteps;
    return all;
}

// Velocity, pitch or length of the steps.
class ArpSteps final : public View {
public:
    explicit ArpSteps(DeviceLink& link)
        : View(link.ui), link_(link), bars_(link, kRanges[0]), kind_(link.ui, {wordSegment({"Velocity", "力度"}), wordSegment({"Pitch", "音高"}), wordSegment({"Length", "长度"})}),
          count_(createStepCount(link, ArpPattern::kMaxSteps, [this] { return stepsOf(link_).count; }, [this](int n) { resize(n); })) {
        setInterceptsMouseClicks(false, true);
        kind_.tint = link.tint;
        kind_.id = "device." + link.id.str() + ".steps.kind";
        kind_.onChange = [this](int kind) {
            bars_.setRange(kRanges[static_cast<std::size_t>(kind)]);
            bars_.standard = kind == 0 ? 1.0f : kRanges[static_cast<std::size_t>(kind)].base;
            link_.touch();                                  // the columns read their values again
        };
        bars_.id = "device." + link.id.str() + ".steps";
        bars_.standard = 1.0f;
        bars_.read = [this] {
            const auto pattern = stepsOf(link_);
            std::vector<float> values;
            for (int i = 0; i < pattern.count; ++i) values.push_back(value(pattern.steps[static_cast<std::size_t>(i)]));
            return values;
        };
        bars_.write = [this](const std::vector<float>& values) {
            auto pattern = stepsOf(link_);
            for (std::size_t i = 0; i < values.size() && i < pattern.steps.size(); ++i) put(pattern.steps[i], values[i]);
            write(ui.tr("Arpeggio steps", "琶音步进"), pattern);
        };
        bars_.text = [this](int, float v) -> std::string {
            if (kind_.index() == 1) return (v > 0 ? "+" : "") + std::to_string(static_cast<int>(std::lround(v))) + ui.tr(" st", " 半音");
            if (kind_.index() == 0 && v < 0.005f) return ui.tr("rest", "休止");
            return std::to_string(static_cast<int>(std::lround(v * 100.0f))) + "%";
        };
        bars_.current = [this] { return static_cast<int>(std::lround(link_.visual(0))); };
        bars_.onMenu = [this](float x, float y) {
            if (ui.overlay == nullptr) return;
            auto items = sequenceMenu(ui, bars_, kRanges[static_cast<std::size_t>(kind_.index())], kind_.index() == 1 ? 0.0f : 1.0f);
            items.push_back(item(ui.tr("No pattern: every step sounds", "不用步进，每一步都发声"), "x", [link = &link_] { link->setState(link->ui.tr("Remove arpeggio steps", "移除琶音步进"), [](Json& state) { state.erase("steps"); }); }));
            ui.overlay->showContextMenu(std::move(items), bars_, x, y);
        };
        for (View* v : {static_cast<View*>(&bars_), static_cast<View*>(&kind_), count_.get()}) addAndMakeVisible(*v);
    }
    void resized() override {
        const int w = getWidth(), h = getHeight(), row = h > 70 ? 20 : 0;
        kind_.setVisible(row > 0);
        count_->setVisible(row > 0);
        kind_.setBounds(0, 0, std::min(190, w - 60), row);
        count_->setBounds(w - 58, 1, 58, 18);
        bars_.setBounds(0, row > 0 ? row + 4 : 0, w, h - (row > 0 ? row + 4 : 0));
    }

private:
    static constexpr std::array<StepBars::Range, 3> kRanges = {{{0.0f, 1.0f, 0.0f, 0.0f}, {-24.0f, 24.0f, 1.0f, 0.0f}, {0.0f, 4.0f, 0.05f, 0.0f}}};
    float value(const ArpStep& s) const noexcept { return kind_.index() == 0 ? s.velocity : kind_.index() == 1 ? static_cast<float>(s.pitch) : s.length; }
    void put(ArpStep& s, float v) const noexcept {
        if (kind_.index() == 0) s.velocity = v;
        else if (kind_.index() == 1) s.pitch = static_cast<int>(std::lround(v));
        else s.length = std::max(0.05f, v);
    }
    void write(const std::string& label, const ArpPattern& pattern) { link_.changeState(label, [&](Json& state) { state["steps"] = arpPatternToJson(pattern); }); }
    void resize(int count) {
        auto pattern = stepsOf(link_);
        for (int i = pattern.count; i < count; ++i) pattern.steps[static_cast<std::size_t>(i)] = pattern.steps[static_cast<std::size_t>(i % pattern.count)];
        pattern.count = std::clamp(count, 1, ArpPattern::kMaxSteps);
        write(ui.tr("Number of arpeggio steps", "琶音步数"), pattern);
    }

    DeviceLink& link_;
    StepBars bars_;
    Segmented kind_;
    std::unique_ptr<View> count_;
};

// ----------------------------------------------------------------------------------------- chord
// Keys to try the effect on. They show the notes that come out: of the last key that was played, or of C4.
class ChordKeys final : public View {
public:
    explicit ChordKeys(DeviceLink& link) : View(link.ui), link_(link), keys_(link.ui, false) {
        setInterceptsMouseClicks(false, true);
        keys_.setRange(36, 84);
        keys_.tint = link.tint;
        keys_.id = "device." + link.id.str() + ".keys";
        const std::string own = link.spec->type;
        if (own == "chord")
            keys_.inScale = [this] (int pitch) { return link_.param("chord").choice() > 4 || inScale(pitch, link_.param("root").choice(), scaleId()); };
        keys_.onNoteOn = [this](int pitch, int velocity) {
            key_ = pitch;
            played_ = 0;
            ui.engine().auditionNote(link_.track, pitch, velocity, true);
            held_ = pitch;
        };
        keys_.onNoteOff = [this](int pitch) {
            ui.engine().auditionNote(link_.track, pitch, 0, false);
            held_ = -1;
        };
        addAndMakeVisible(keys_);
    }
    ~ChordKeys() override {
        if (held_ >= 0) ui.engine().auditionNote(link_.track, held_, 0, false);
    }
    void resized() override {
        const int name = getHeight() > 60 ? 24 : 0;
        keys_.setBounds(0, name, getWidth(), getHeight() - name);
    }
    void tick(double) override {
        // What sounds comes first.
        std::vector<int> now;
        if (link_.isActive())
            for (int i = 0; i < 8; ++i)
                if (const float p = link_.visual(i); p >= 0.0f) now.push_back(static_cast<int>(p));
        if (now.empty()) {
            if (std::exchange(played_, link_.revision()) == link_.revision()) return;
            for (const auto& n : playThrough(link_, {{0.0, 0.5, key_, 0.8f}}, 1.0)) now.push_back(n.pitch);
        } else {
            played_ = 0;
        }
        if (now == notes_) return;
        notes_ = std::move(now);
        std::bitset<128> sounding;
        for (const int p : notes_) sounding.set(static_cast<std::size_t>(std::clamp(p, 0, 127)));
        keys_.setSounding(sounding);
        name_ = detectChord(notes_);
        std::sort(notes_.begin(), notes_.end());
        text_.clear();
        for (const int p : notes_) text_ += (text_.empty() ? "" : "  ") + noteName(p);
        requestFrame();
    }
    void draw(Canvas& c) override {
        if (keys_.getY() == 0) return;
        const float w = c.textIn(fonts::strong, {2.0f, 0.0f, area().w * 0.5f, 20.0f}, name_.empty() ? ui.tr("Notes", "音符") : name_, theme().text);
        c.textIn(fonts::small, {w + 12.0f, 1.0f, area().w - w - 14.0f, 20.0f}, text_, theme().textDim);
    }

private:
    std::string scaleId() const {
        const auto& all = allScales();
        const auto i = static_cast<std::size_t>(std::max(0, link_.param("scale").choice()));
        return i < all.size() ? all[i].id : "major";
    }
    DeviceLink& link_;
    PianoKeys keys_;
    int key_ = 60, held_ = -1;
    std::uint64_t played_ = 0;
    std::vector<int> notes_{-1};
    std::string name_, text_;
};

// ----------------------------------------------------------------------------------------- scale
// Two rows of keys: what is played above, what it becomes below, with lines between them.
class ScalePicture final : public Picture {
public:
    explicit ScalePicture(DeviceLink& link) : Picture(link), root_(link.param("root")), scale_(link.param("scale")) {
        setTip({"From key to key\nAbove what is played, below what it becomes", "音高映射\n上方是弹下的键，下方是实际发出的音"});
    }
    void tick(double dt) override {
        Picture::tick(dt);
        if (std::exchange(played_, link_.revision()) != link_.revision()) {
            for (int i = 0; i < kKeys; ++i) {
                const auto notes = playThrough(link_, {{0.0, 0.1, kLowest + i, 0.8f}}, 0.25);
                to_[static_cast<std::size_t>(i)] = notes.empty() ? -1 : notes.front().pitch;
            }
        }
        // Lines glide to their new ends.
        for (std::size_t i = 0; i < to_.size(); ++i) {
            auto& s = end_[i];
            s.set(to_[i] < 0 ? s.target() : static_cast<float>(to_[i]));
            auto& there = there_[i];
            there.set(to_[i] < 0 ? 0.0f : 1.0f);
            animate(s, dt);
            animate(there, dt);
        }
        const int in = static_cast<int>(link_.visual(0)), out = static_cast<int>(link_.visual(1));
        if (link_.isActive() && in > 0 && (in != lastIn_ || out != lastOut_)) flash_.trigger();
        lastIn_ = in;
        lastOut_ = out;
        animate(flash_, dt);
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const float w = plot.w / static_cast<float>(kKeys), h = std::clamp(plot.h * 0.2f, 14.0f, 30.0f);
        const auto xOf = [&](float pitch) { return plot.x + (pitch - static_cast<float>(kLowest) + 0.5f) * w; };
        const std::string id = allScales()[static_cast<std::size_t>(std::clamp(scale_.choice(), 0, static_cast<int>(allScales().size()) - 1))].id;
        for (int i = 0; i < kKeys; ++i) {
            const int pitch = kLowest + i;
            const bool black = isBlackKey(pitch), in = inScale(pitch, root_.choice(), id), root = floorMod(pitch - root_.choice(), 12) == 0;
            const float x = xOf(static_cast<float>(pitch));
            const RectF above{x - w / 2.0f + 0.5f, plot.y, w - 1.0f, h}, below{above.x, plot.bottom() - h, above.w, h};
            const Color key = black ? t.lcd.mix(t.text, 0.13f) : t.lcd.mix(t.text, 0.42f);
            c.box(above, key, 1.5f);
            c.box(below, in ? ink().mix(t.lcd, root ? 0.0f : 0.45f) : key.fade(0.35f), 1.5f);
        }
        const float top = plot.y + h + 1.0f, bottom = plot.bottom() - h - 1.0f;
        for (int i = 0; i < kKeys; ++i) {
            const float there = there_[static_cast<std::size_t>(i)], from = xOf(static_cast<float>(kLowest + i)), to = xOf(end_[static_cast<std::size_t>(i)]);
            const bool live = flash_.value() > 0.02f && lastIn_ == kLowest + i;
            if (there < 0.02f) {
                c.rect({from - 1.5f, top + 2.0f, 3.0f, 3.0f}, t.danger.withAlpha(0.7f));       // left out
                continue;
            }
            const bool moved = std::abs(from - to) > 0.5f;
            const Color line = live ? t.text.mix(ink(), 0.4f) : ink().withAlpha(moved ? 0.85f : 0.35f);
            c.line(from, top, from, top + 3.0f, line.fade(there), live ? 2.2f : 1.3f);
            c.line(from, top + 3.0f, to, bottom - 3.0f, line.fade(there), live ? 2.2f : 1.3f);
            c.line(to, bottom - 3.0f, to, bottom, line.fade(there), live ? 2.2f : 1.3f);
        }
        if (flash_.value() > 0.02f && lastIn_ >= kLowest && lastIn_ < kLowest + kKeys) {
            const float lit = flash_.value();
            c.glow({xOf(static_cast<float>(lastIn_)) - 2.0f, plot.y + h * 0.5f - 2.0f, 4.0f, 4.0f}, 2.0f, 8.0f, t.text.withAlpha(0.7f * lit));
            if (lastOut_ >= 0) c.glow({xOf(static_cast<float>(lastOut_)) - 2.0f, plot.bottom() - h * 0.5f - 2.0f, 4.0f, 4.0f}, 2.0f, 8.0f, ink().withAlpha(lit));
        }
    }

private:
    static constexpr int kLowest = 48, kKeys = 25;
    const Param root_, scale_;
    std::uint64_t played_ = 0;
    std::array<int, kKeys> to_{};
    std::vector<Spring> end_{static_cast<std::size_t>(kKeys), Spring(60.0f, 0.14f, 0.9f)}, there_{static_cast<std::size_t>(kKeys), Spring(1.0f, 0.12f)};
    int lastIn_ = -1, lastOut_ = -1;
    Flash flash_{0.35f};
};

// -------------------------------------------------------------------------------------- humanize
// One bar of equal sixteenths, and what the effect makes of them.
class HumanPicture final : public Picture {
public:
    explicit HumanPicture(DeviceLink& link) : Picture(link) { setTip({"One bar of equal notes\nThe outlines are the notes as written, the columns what is played", "一小节均匀的十六分音符\n线框是写下的音符，柱子是实际演奏"}); }
    void tick(double dt) override {
        Picture::tick(dt);
        if (std::exchange(played_, link_.revision()) != link_.revision()) {
            std::vector<PlayedNote> keys;
            for (int i = 0; i < kNotes; ++i) keys.push_back({i * 0.25, 0.12, 40 + i, 0.75f});      // a pitch for each, to tell them apart
            auto played = playThrough(link_, keys, kNotes * 0.25 + 0.5);
            for (int i = 0; i < kNotes; ++i) {
                const auto it = std::find_if(played.begin(), played.end(), [&](const PlayedNote& n) { return n.pitch == 40 + i; });
                late_[static_cast<std::size_t>(i)].set(it != played.end() ? static_cast<float>(it->start - i * 0.25) : late_[static_cast<std::size_t>(i)].target());
                loud_[static_cast<std::size_t>(i)].set(it != played.end() ? it->velocity : 0.0f);
            }
        }
        for (auto* list : {&late_, &loud_})
            for (auto& s : *list) animate(s, dt);
        if (link_.visual(0) != lastDelay_ || link_.visual(1) != lastChange_) {
            lastDelay_ = link_.visual(0);
            lastChange_ = link_.visual(1);
            flash_.trigger();
        }
        animate(flash_, dt);
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const float step = plot.w / kNotes, w = step * 0.42f;
        c.rect({plot.x, plot.bottom() - plot.h * 0.75f * 0.9f, plot.w, c.hairline()}, t.gridBeat);
        for (int i = 0; i < kNotes; ++i) {
            const float x = plot.x + step * static_cast<float>(i) + 1.0f, high = plot.h * 0.9f;
            c.rect({x - 1.0f, plot.y, c.hairline(), plot.h}, t.gridBeat.fade(i % 4 == 0 ? 0.9f : 0.35f));
            c.outline({x, plot.bottom() - high * 0.75f, w, high * 0.75f}, t.textFaint.withAlpha(0.4f), 2.0f, 1.0f);
            const float loud = loud_[static_cast<std::size_t>(i)], late = late_[static_cast<std::size_t>(i)] * 4.0f * step;
            if (loud > 0.01f) c.box({x + late, plot.bottom() - high * loud, w, high * loud}, ink().withAlpha(0.35f + 0.6f * loud), 2.0f);
        }
        if (flash_.value() > 0.02f) {
            const int change = static_cast<int>(std::lround(lastChange_ * 100.0f));
            note(c, plot, "+" + std::to_string(static_cast<int>(std::lround(lastDelay_))) + " ms   " + (change > 0 ? "+" : "") + std::to_string(change) + "%", Align::right);
        }
    }

private:
    static constexpr int kNotes = 16;
    std::uint64_t played_ = 0;
    std::vector<Spring> late_{static_cast<std::size_t>(kNotes), Spring(0.0f, 0.12f)}, loud_{static_cast<std::size_t>(kNotes), Spring(0.75f, 0.12f)};
    float lastDelay_ = 0.0f, lastChange_ = 0.0f;
    Flash flash_{1.2f};
};

}  // namespace

// ------------------------------------------------------------------------------------------- bodies
Body arp(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Arpeggio of C E G", "以 C E G 为例"}, 13);
    auto roll = std::make_unique<RollPicture>(link, std::vector<PlayedNote>{{0.0, 3.98, 60, 0.8f}, {0.0, 3.98, 64, 0.8f}, {0.0, 3.98, 67, 0.8f}}, 4.0);
    roll->setTip({"One bar of C E G held down, as it comes out", "按住 C E G 一小节时实际发出的音符"});
    s.picture(std::move(roll), {80.0f, 150.0f, 250.0f});
    s.choice("order", 5);
    s.choice("rate", 4);
    s.knob("octaves");
    s.toggle("hold");
    s.knob("gate");
    s.knob("swing");
    s.choice("velocity_mode", 4);
    s.knob("velocity");
    s.usedWhile([p = link.param("velocity_mode")] { return p.choice() != 0; });
    s.choice("restart", 3);
    auto& steps = body->section({"Steps", "步进"}, 10);
    steps.picture(std::make_unique<ArpSteps>(link), {80.0f, 260.0f, 240.0f});
    return body;
}

Body chord(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Chord", "和弦"}, 13);
    s.picture(std::make_unique<ChordKeys>(link), {66.0f, 112.0f, 300.0f});
    const Param shape = link.param("chord");
    const auto inKey = [shape] { return shape.choice() < 5; };
    s.choice("chord", 5);
    s.choice("root", 3);
    s.usedWhile(inKey);
    s.choice("scale", 5);
    s.usedWhile(inKey);
    s.knob("inversion");
    s.add<ParamSegments>(5, link, link.param("spread"));
    s.knob("bass");
    s.knob("velocity", {"Added level", "附加力度"});
    s.knob("strum");
    auto& custom = body->section({"Custom and strum", "自定义与扫弦"}, 4);
    for (const char* p : {"add_1", "add_2", "add_3", "add_4"}) {
        custom.knob(p);
        custom.usedWhile([shape] { return shape.choice() == static_cast<int>(shape.spec().choices.size()) - 1; });
    }
    custom.choice("direction", 4);
    custom.usedWhile([p = link.param("strum")] { return p.live() > 0.0; });
    return body;
}

Body scale(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Key", "调"}, 13);
    s.picture(std::make_unique<ScalePicture>(link), {80.0f, 170.0f, 300.0f});
    s.choice("root", 3);
    s.choice("scale", 5);
    s.choice("outside", 5);
    s.knob("shift");
    s.knob("octave");
    return body;
}

Body noteEcho(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Echo of one note", "一个音符的回声"}, 12);
    auto roll = std::make_unique<RollPicture>(link, std::vector<PlayedNote>{{0.0, 0.5, 60, 0.95f}}, 4.0);
    roll->setTip({"One bar: the note and its echoes", "一小节：原音符和它的回声"});
    s.picture(std::move(roll), {80.0f, 170.0f, 260.0f});
    s.choice("time", 4);
    for (const char* p : {"repeats", "decay", "gate", "transpose"}) s.knob(p);
    s.toggle("original");
    return body;
}

Body humanize(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Feel", "感觉"}, 8);
    s.picture(std::make_unique<HumanPicture>(link), {80.0f, 190.0f, 250.0f});
    for (const char* p : {"timing", "velocity", "chance", "variation"}) s.knob(p);
    return body;
}

}  // namespace bitlody::ui::bodies
