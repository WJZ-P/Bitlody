// The sampler: the recording with everything that is marked in it, then filter, envelopes and voices.
#include "core/Music.h"
#include "dsp/Analysis.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/controls/Button.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Displays.h"
#include "ui/controls/Indicators.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/devices/bodies/Samples.h"
#include "ui/devices/bodies/Sequence.h"
#include "ui/devices/bodies/VoiceSections.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

namespace fonts = gfx::fonts;

constexpr int kFirstSliceKey = 36;

struct SampleState {
    std::string sample, loop = "off";
    int root = 60;
    double start = 0.0, end = 1.0, loopStart = 0.0, loopEnd = 1.0;
    bool reverse = false;
    std::vector<double> slices;
};

SampleState read(const Json& state) {
    SampleState s;
    if (!state.is_object()) return s;
    const auto text = [&](const char* key, std::string fallback) { const auto it = state.find(key); return it != state.end() && it->is_string() ? it->get<std::string>() : std::move(fallback); };
    s.sample = text("sample", {});
    s.loop = text("loop", "off");
    s.root = static_cast<int>(std::clamp(numberIn(state, "root", 60.0), 0.0, 127.0));
    s.start = std::clamp(numberIn(state, "start", 0.0), 0.0, 1.0);
    s.end = std::clamp(numberIn(state, "end", 1.0), s.start, 1.0);
    s.loopStart = std::clamp(numberIn(state, "loopStart", s.start), 0.0, 1.0);
    s.loopEnd = std::clamp(numberIn(state, "loopEnd", s.end), s.loopStart, 1.0);
    const auto backwards = state.find("reverse");
    s.reverse = backwards != state.end() && backwards->is_boolean() && backwards->get<bool>();
    if (const auto it = state.find("slices"); it != state.end() && it->is_array())
        for (const auto& v : *it)
            if (v.is_number()) s.slices.push_back(std::clamp(v.get<double>(), 0.0, 1.0));
    return s;
}

// ------------------------------------------------------------------------------------- recording
// The marks over the waveform: beginning and end, the loop, the slices, and where the voices are.
class SampleMarks final : public HandlePicture {
public:
    SampleMarks(DeviceLink& link, std::function<void(double from, double to)> zoomed) : HandlePicture(link), fade_(link.param("loop_fade")), zoomed_(std::move(zoomed)) {
        face = false;
        handleReach = 9.0f;
        id = "device." + link.id.str() + ".marks";
    }
    ~SampleMarks() override { stopNote(); }

    void show(const SampleState& s, double frames, double rate) {
        s_ = s;
        frames_ = frames;
        rate_ = rate;
        requestFrame();
    }
    double from() const noexcept { return from_; }
    double to() const noexcept { return to_; }

    std::string hintText() override {
        if (active() >= 0) return HandlePicture::hintText();
        return ui.tr("Click to hear it · ", "点击试听 · ") + shortcutText("alt") + ui.tr("+wheel zooms", " 加滚轮缩放") + (from_ > 0.0 || to_ < 1.0 ? ui.tr(" · Drag moves along", " · 拖动平移") : "") + ui.tr(" · Double-click adds a slice · Right-click for more", " · 双击添加切片 · 右键更多");
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        HandlePicture::mouseDrag(e);
        if (held() >= 0 || !panning_) return;
        const double by = static_cast<double>((panX_ - mouseX(e)) / area().w) * (to_ - from_);
        panX_ = mouseX(e);
        look(from_ + by, to_ + by);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        panning_ = false;
        stopNote();
        HandlePicture::mouseUp(e);
    }

protected:
    RectF plotArea() const override { return area(); }
    void layHandles(std::vector<Handle>& all) override {
        kinds_.clear();
        const auto add = [&](Kind kind, double at, float y, int slice = -1) {
            all.push_back({x(at), y, {}, {}, false, true});
            kinds_.push_back({kind, slice});
        };
        if (s_.sample.empty()) return;
        add(Kind::start, s_.start, 0.96f);
        add(Kind::end, s_.end, 0.96f);
        if (s_.loop != "off") {
            add(Kind::loopStart, s_.loopStart, 0.05f);
            add(Kind::loopEnd, s_.loopEnd, 0.05f);
        }
        for (std::size_t i = 0; i < s_.slices.size(); ++i) add(Kind::slice, s_.slices[i], 0.75f, static_cast<int>(i));
    }
    void moveHandle(int handle, float px, float) override {
        if (handle >= static_cast<int>(kinds_.size())) return;
        const auto [kind, slice] = kinds_[static_cast<std::size_t>(handle)];
        double at = std::clamp(from_ + static_cast<double>(px) * (to_ - from_), 0.0, 1.0);
        const double least = frames_ > 0.0 ? 32.0 / frames_ : 0.001;
        const auto set = [&](const char* key, double v) { link_.changeState(name(kind), [&](Json& state) { state[key] = roundTo(v, 6); }); };
        switch (kind) {
            case Kind::start: set("start", std::min(at, s_.end - least)); break;
            case Kind::end: set("end", std::max(at, s_.start + least)); break;
            case Kind::loopStart: set("loopStart", std::min(at, s_.loopEnd - least)); break;
            case Kind::loopEnd: set("loopEnd", std::max(at, s_.loopStart + least)); break;
            case Kind::slice: {
                // Between its neighbours, so that every slice stays on its key.
                auto list = s_.slices;
                const auto i = static_cast<std::size_t>(slice);
                if (i > 0) at = std::max(at, list[i - 1] + least);
                if (i + 1 < list.size()) at = std::min(at, list[i + 1] - least);
                list[i] = at;
                putSlices(list, name(kind));
                break;
            }
        }
    }
    void doubleClicked(int handle) override {
        const auto [kind, slice] = kinds_[static_cast<std::size_t>(handle)];
        if (kind == Kind::slice) {
            auto list = s_.slices;
            list.erase(list.begin() + slice);
            putSlices(list, ui.tr("Remove slice", "移除切片"));
            link_.release();
            return;
        }
        const char* key = kind == Kind::start ? "start" : kind == Kind::end ? "end" : kind == Kind::loopStart ? "loopStart" : "loopEnd";
        link_.setState(name(kind), [key](Json& state) { state.erase(key); });
    }
    std::string textOf(int handle) override {
        if (handle >= static_cast<int>(kinds_.size())) return {};
        const auto [kind, slice] = kinds_[static_cast<std::size_t>(handle)];
        const double at = kind == Kind::start ? s_.start : kind == Kind::end ? s_.end : kind == Kind::loopStart ? s_.loopStart : kind == Kind::loopEnd ? s_.loopEnd : s_.slices[static_cast<std::size_t>(slice)];
        return name(kind) + (kind == Kind::slice ? " " + std::to_string(slice + 1) + " (" + noteName(kFirstSliceKey + slice) + ")" : std::string()) + "  " + juce::String(at * frames_ / std::max(1.0, rate_), 3).toStdString() + " s";
    }
    void pressedBeside(const juce::MouseEvent& e) override {
        if (s_.sample.empty()) return;
        const double at = from_ + static_cast<double>(mouseX(e) / area().w) * (to_ - from_);
        if (e.getNumberOfClicks() == 2) {
            auto list = s_.slices;
            if (list.empty()) list.push_back(s_.start);          // what is in front of the first mark is a slice as well
            list.push_back(at);
            std::sort(list.begin(), list.end());
            putSlices(list, ui.tr("Add slice", "添加切片"));
            link_.release();
            return;
        }
        panning_ = from_ > 0.0 || to_ < 1.0;
        panX_ = mouseX(e);
        // The slice under the pointer, or the whole at its own pitch.
        int key = s_.root;
        for (std::size_t i = 0; i < s_.slices.size(); ++i)
            if (at >= s_.slices[i]) key = kFirstSliceKey + static_cast<int>(i);
        note_ = std::min(127, key);
        ui.engine().auditionNote(link_.track, note_, 100, true);
    }
    bool wheel(const juce::MouseEvent& e, float notches) override {
        const double at = from_ + static_cast<double>(mouseX(e) / area().w) * (to_ - from_), factor = std::pow(0.8, static_cast<double>(notches));
        const double length = std::clamp((to_ - from_) * factor, std::min(1.0, 64.0 / std::max(64.0, frames_)), 1.0), left = at - static_cast<double>(mouseX(e) / area().w) * length;
        look(left, left + length);
        return true;
    }
    void contextMenu(float px, float) override {
        if (ui.overlay == nullptr || s_.sample.empty()) return;
        const juce::Component::SafePointer<SampleMarks> safe(this);
        std::vector<MenuItem> items, parts;
        const double at = from_ + static_cast<double>(px / area().w) * (to_ - from_);
        items.push_back(item(ui.tr("Slice at the hits", "按击打自动切片"), "lightning", [safe] { if (safe != nullptr) safe->sliceAtHits(); }));
        for (const int n : {2, 4, 8, 16, 32}) parts.push_back(item(std::to_string(n), {}, [safe, n] {
            if (safe == nullptr) return;
            std::vector<double> list;
            for (int i = 0; i < n; ++i) list.push_back(safe->s_.start + (safe->s_.end - safe->s_.start) * i / n);
            safe->putSlices(list, safe->ui.tr("Slice evenly", "等分切片"));
            safe->link_.release();
        }));
        items.push_back(submenu(ui.tr("Slice into equal parts", "等分切片"), "columns", std::move(parts)));
        items.push_back(item(ui.tr("Remove all slices", "移除所有切片"), "x", [safe] { if (safe != nullptr) safe->link_.setState(safe->ui.tr("Remove slices", "移除切片"), [](Json& state) { state.erase("slices"); }); }));
        items.back().enabled = !s_.slices.empty();
        items.push_back(MenuItem::line());
        const auto mark = [&](const char* text, const char* zh, const char* icon, const char* key, bool enabled) {
            items.push_back(item(ui.tr(text, zh), icon, [safe, key, at, label = std::string(ui.tr(text, zh))] { if (safe != nullptr) safe->link_.setState(label, [&](Json& state) { state[key] = roundTo(at, 6); }); }));
            items.back().enabled = enabled;
        };
        mark("Start here", "从这里开始", "arrow-line-right", "start", at < s_.end);
        mark("End here", "到这里结束", "arrow-line-left", "end", at > s_.start);
        items.push_back(item(ui.tr("Use all of it", "使用整个采样"), "arrows-out-line-horizontal", [safe] { if (safe != nullptr) safe->link_.setState(safe->ui.tr("Use all of the sample", "使用整个采样"), [](Json& state) { for (const char* key : {"start", "end", "loopStart", "loopEnd"}) state.erase(key); }); }));
        items.push_back(MenuItem::line());
        items.push_back(item(ui.tr("Show all", "显示全部"), "magnifying-glass-minus", [safe] { if (safe != nullptr) safe->look(0.0, 1.0); }));
        items.back().enabled = from_ > 0.0 || to_ < 1.0;
        ui.overlay->showContextMenu(std::move(items), *this, px, 20.0f);
    }

    void drawPicture(Canvas& c, RectF plot) override {
        if (s_.sample.empty()) return;
        const Theme& t = theme();
        const auto at = [&](double place) { return plot.x + plot.w * x(place); };
        const Color dim = t.lcd.withAlpha(0.68f);
        if (const float left = at(s_.start); left > plot.x) c.rect({plot.x, plot.y, left - plot.x, plot.h}, dim);
        if (const float right = at(s_.end); right < plot.right()) c.rect({right, plot.y, plot.right() - right, plot.h}, dim);
        const bool loops = s_.loop != "off";
        if (loops) {
            const float left = at(s_.loopStart), right = at(s_.loopEnd);
            c.rect({left, plot.y, right - left, plot.h}, t.accent.withAlpha(0.10f));
            c.box({left, plot.bottom() - 4.0f, right - left, 3.0f}, t.accent.withAlpha(0.65f), 1.5f);
            if (frames_ > 0.0 && fade_.shown() > 0.0) {
                const float length = std::min(right - left, plot.w * static_cast<float>(fade_.shown() / 1000.0 * rate_ / frames_ / (to_ - from_)));
                c.line(right - length, plot.y + 2.0f, right, plot.bottom() - 5.0f, t.accent.withAlpha(0.6f), 1.2f);
            }
        }
        for (std::size_t i = 0; i < s_.slices.size(); ++i) {
            const float sx = at(s_.slices[i]), next = i + 1 < s_.slices.size() ? at(s_.slices[i + 1]) : at(s_.end);
            if (sx < plot.x - 1.0f || sx > plot.right()) continue;
            c.rect({sx, plot.y, c.hairline(), plot.h}, t.text.withAlpha(0.45f));
            if (next - sx > 13.0f) c.text(fonts::tiny, sx + 4.0f, plot.y + 11.0f, next - sx > 30.0f ? noteName(kFirstSliceKey + static_cast<int>(i)) : std::to_string(i + 1), t.text.withAlpha(0.75f));
        }
        const auto line = [&](double place, Color color, float strength) { c.rect({at(place) - 0.5f, plot.y, 1.0f, plot.h}, color.withAlpha(strength)); };
        line(s_.start, t.accent, 0.95f);
        line(s_.end, t.accent, 0.95f);
        if (loops) {
            line(s_.loopStart, t.accent, 0.55f);
            line(s_.loopEnd, t.accent, 0.55f);
        }
        if (link_.isActive())
            for (int i = 0; i < 16; ++i)
                if (const float place = link_.visual(i); place >= 0.0f) {
                    const float px = at(static_cast<double>(place));
                    c.gradient({px - 12.0f, plot.y, 12.0f, plot.h}, t.play.withAlpha(0.0f), t.play.withAlpha(0.22f), true);
                    c.rect({px - 0.75f, plot.y, 1.5f, plot.h}, t.play);
                }
        drawHandles(c, plot);
    }

private:
    enum class Kind { start, end, loopStart, loopEnd, slice };
    float x(double place) const noexcept { return static_cast<float>((place - from_) / (to_ - from_)); }
    std::string name(Kind kind) const {
        switch (kind) {
            case Kind::start: return ui.tr("Start", "起点");
            case Kind::end: return ui.tr("End", "终点");
            case Kind::loopStart: return ui.tr("Loop start", "循环起点");
            case Kind::loopEnd: return ui.tr("Loop end", "循环终点");
            case Kind::slice: break;
        }
        return ui.tr("Slice", "切片");
    }
    void putSlices(const std::vector<double>& list, const std::string& label) {
        link_.changeState(label, [&](Json& state) {
            if (list.empty()) {
                state.erase("slices");
                return;
            }
            Json out = Json::array();
            for (const double v : list) out.push_back(roundTo(v, 6));
            state["slices"] = std::move(out);
        });
    }
    void look(double from, double to) {
        const double length = std::min(1.0, to - from);
        from_ = std::clamp(from, 0.0, 1.0 - length);
        to_ = from_ + length;
        if (to_ - from_ > 0.9995) {
            from_ = 0.0;
            to_ = 1.0;
        }
        zoomed_(from_, to_);
        requestFrame();
    }
    void sliceAtHits() {
        const Media* media = sampleMedia(ui.project(), s_.sample);
        if (media == nullptr) return;
        const juce::Component::SafePointer<SampleMarks> safe(this);
        UiContext* context = &ui;
        if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("Looking for the hits…", "正在查找击打…"));
        ui.engine().media().loadAsync(*media, [safe, context](AudioDataPtr audio) {
            if (safe == nullptr || audio == nullptr) return;
            const auto found = std::make_shared<std::vector<double>>();
            context->inBackground([audio, found] {
                dsp::AnalysisOptions options;
                options.loudnessInterval = 0.0;
                options.harmony = false;
                const auto report = dsp::analyse(*audio, options);
                for (const double at : report.onsets) found->push_back(at / std::max(0.001, report.seconds));
            }, [safe, found] {
                if (safe == nullptr) return;
                std::vector<double> list{safe->s_.start};
                const double least = 0.02 / std::max(0.02, safe->frames_ / std::max(1.0, safe->rate_));
                for (const double at : *found)
                    if (at > list.back() + least && at < safe->s_.end - least && list.size() < 64) list.push_back(at);
                if (list.size() < 2) {
                    if (safe->ui.overlay != nullptr) safe->ui.overlay->toast(safe->ui.tr("No clear hits found", "没有找到明显的击打"));
                    return;
                }
                safe->putSlices(list, safe->ui.tr("Slice at the hits", "按击打切片"));
                safe->link_.release();
                if (safe->ui.overlay != nullptr) safe->ui.overlay->toast(std::to_string(list.size()) + safe->ui.tr(" slices, on the keys from C2 upwards", " 个切片，从 C2 键开始排列"), Overlay::Tone::success);
            });
        });
    }
    void stopNote() {
        if (note_ >= 0) ui.engine().auditionNote(link_.track, note_, 0, false);
        note_ = -1;
    }

    struct Mark { Kind kind; int slice; };
    const Param fade_;
    std::function<void(double, double)> zoomed_;
    SampleState s_;
    std::vector<Mark> kinds_;                               // what the handles are
    double frames_ = 0.0, rate_ = 48000.0, from_ = 0.0, to_ = 1.0;
    int note_ = -1;
    bool panning_ = false;
    float panX_ = 0.0f;
};

class SampleView final : public View, public DropTarget {
public:
    explicit SampleView(DeviceLink& link)
        : View(link.ui), link_(link), wave_(link.ui, WaveformDisplay::Style::solid, link.tint), marks_(link, [this](double, double) { updateRange(); }), load_(link.ui, {"Choose a sample…", "选择采样…"}, "folder-open") {
        setInterceptsMouseClicks(true, true);
        id = "device." + link.id.str() + ".sample";
        wave_.face = false;
        wave_.setInterceptsMouseClicks(false, false);
        load_.id = id + ".load";
        load_.onClick = [this] { choose(); };
        addAndMakeVisible(wave_);
        addAndMakeVisible(marks_);
        addAndMakeVisible(load_);
        ready_ = ui.engine().media().peaksReady.connect([this] { update(); });
        update();
    }
    void choose() {
        const juce::Component::SafePointer<SampleView> safe(this);
        question_ = chooseFile(ui, ui.tr("Sample", "采样"), MediaPool::supportedPatterns(), [safe](std::string path) { if (safe != nullptr) safe->load(path); });
    }
    void load(const std::string& sample) {
        // Marks belong to the old recording.
        Json patch = {{"sample", sample}, {"start", nullptr}, {"end", nullptr}, {"loopStart", nullptr}, {"loopEnd", nullptr}, {"slices", nullptr}};
        patchState(link_, std::move(patch));
    }
    void tick(double dt) override {
        if (std::exchange(seen_, link_.revision()) != link_.revision()) update();
        drop_.set(dropping_ ? 1.0f : 0.0f);
        if (drop_.step(dt)) requestFrame();
    }
    void resized() override {
        const auto inside = getLocalBounds().reduced(2, 2);
        const int head = getHeight() > 70 ? 16 : 0;
        wave_.setBounds(inside.withTrimmedTop(head));
        marks_.setBounds(inside.withTrimmedTop(head));
        load_.setBounds(getLocalBounds().withSizeKeepingCentre(load_.idealWidth(), 26).translated(0, 14));
    }
    void draw(Canvas& c) override {
        const Theme& t = screenTheme(theme());
        drawScreen(c, t, area());
        if (now_.sample.empty()) {
            c.iconIn("waveform", {0.0f, area().cy() - 44.0f, area().w, 26.0f}, 24.0f, t.textFaint);
            c.textIn(fonts::small, {8.0f, area().cy() - 20.0f, area().w - 16.0f, 16.0f}, ui.tr("Drop a sample here. Until then a plain tone plays", "把采样拖到这里，在此之前会播放内置的音"), t.textDim, Align::center);
        } else if (area().h > 70.0f) {
            c.textIn(fonts::small, {8.0f, 2.0f, area().w * 0.62f, 15.0f}, name_, t.text.mix(t.lcd, 0.15f));
            c.textIn(fonts::tiny, {area().w * 0.5f, 2.0f, area().w * 0.5f - 8.0f, 15.0f}, facts_, t.textDim, Align::right);
        }
    }
    void drawOver(Canvas& c) override {
        if (drop_ > 0.01f) c.outline(area(), theme().accent.withAlpha(drop_), theme().controlRadius + 1.0f, 2.0f);
    }
    bool canDrop(const DragItem& item, float, float) override {
        dropping_ = !droppedAudio(item).empty();
        requestFrame();
        return dropping_;
    }
    void dragLeft() override {
        dropping_ = false;
        requestFrame();
    }
    void drop(const DragItem& item, float, float) override {
        dragLeft();
        load(droppedAudio(item));
    }

private:
    void update() {
        now_ = read(link_.state());
        const bool any = !now_.sample.empty();
        load_.setVisible(!any);
        wave_.setVisible(any);
        marks_.setVisible(any);
        peaks_ = any ? samplePeaks(ui, now_.sample) : nullptr;
        wave_.setPeaks(peaks_);
        wave_.setLoading(any && peaks_ == nullptr);
        name_ = sampleName(ui.project(), now_.sample);
        const Media* media = sampleMedia(ui.project(), now_.sample);
        const double frames = peaks_ != nullptr ? static_cast<double>(peaks_->frames) : media != nullptr ? static_cast<double>(media->frames) : 0.0, rate = peaks_ != nullptr ? peaks_->sampleRate : media != nullptr ? media->sampleRate : 48000.0;
        facts_ = frames <= 0.0 ? std::string() : juce::String(frames / rate, 2).toStdString() + " s   " + juce::String(rate / 1000.0, 1).toStdString() + " kHz" + (now_.slices.empty() ? "" : "   " + std::to_string(now_.slices.size()) + ui.tr(" slices", " 个切片"));
        marks_.show(now_, frames, rate);
        updateRange();
        requestFrame();
    }
    void updateRange() {
        if (peaks_ != nullptr) wave_.setRange(static_cast<double>(peaks_->frames) * marks_.from(), static_cast<double>(peaks_->frames) * marks_.to());
    }
    DeviceLink& link_;
    WaveformDisplay wave_;
    SampleMarks marks_;
    Button load_;
    Connection ready_;
    FileQuestion question_;
    SampleState now_;
    WaveformPeaksPtr peaks_;
    std::string name_, facts_;
    std::uint64_t seen_ = 0;
    bool dropping_ = false;
    Spring drop_{0.0f, 0.1f};
};

// Off, forwards, to and fro.
class LoopCell final : public View {
public:
    explicit LoopCell(DeviceLink& link) : View(link.ui), link_(link), modes_(link.ui, {pictureSegment("x", {"No loop", "不循环"}), pictureSegment("arrow-right", {"Forwards", "正向循环"}), pictureSegment("arrows-left-right", {"To and fro", "往返循环"})}) {
        setInterceptsMouseClicks(false, true);
        modes_.tint = link.tint;
        modes_.id = "device." + link.id.str() + ".loop";
        modes_.onChange = [this](int i) { link_.setState(ui.tr("Loop", "循环"), [i](Json& state) { state["loop"] = i == 0 ? "off" : i == 1 ? "forward" : "pingpong"; }); };
        addAndMakeVisible(modes_);
    }
    void resized() override { modes_.setBounds(2, juce::roundToInt(cell::centre(area().h)) - 12, getWidth() - 4, 24); }
    void tick(double) override {
        if (std::exchange(seen_, link_.revision()) == link_.revision()) return;
        const std::string loop = read(link_.state()).loop;
        modes_.setIndex(loop == "forward" ? 1 : loop == "pingpong" ? 2 : 0);
    }
    void draw(Canvas& c) override { c.text(fonts::tiny, area().cx(), cell::labelTop(area().h) + 9.5f, ui.tr("Loop", "循环"), theme().textDim, Align::center); }

private:
    DeviceLink& link_;
    Segmented modes_;
    std::uint64_t seen_ = 0;
};

// Backwards on or off.
class ReverseCell final : public View {
public:
    explicit ReverseCell(DeviceLink& link) : View(link.ui), link_(link), switch_(link.ui) {
        setInterceptsMouseClicks(false, true);
        switch_.tint = link.tint;
        switch_.id = "device." + link.id.str() + ".reverse";
        switch_.setTip({"Reverse\nPlays the sample backwards", "反向\n倒着播放采样"});
        switch_.onToggle = [this](bool on) { link_.setState(ui.tr("Reverse sample", "反转采样"), [on](Json& state) { if (on) state["reverse"] = true; else state.erase("reverse"); }); };
        addAndMakeVisible(switch_);
    }
    void resized() override {
        const int w = std::min(getWidth(), switch_.idealWidth());
        switch_.setBounds((getWidth() - w) / 2, juce::roundToInt(cell::centre(area().h)) - 11, w, 22);
    }
    void tick(double) override {
        if (std::exchange(seen_, link_.revision()) != link_.revision()) switch_.setOn(read(link_.state()).reverse);
    }
    void draw(Canvas& c) override { c.text(fonts::tiny, area().cx(), cell::labelTop(area().h) + 9.5f, ui.tr("Reverse", "反向"), theme().textDim, Align::center); }

private:
    DeviceLink& link_;
    Switch switch_;
    std::uint64_t seen_ = 0;
};

}  // namespace

Body sampler(DeviceLink& link) {
    DeviceLink* l = &link;
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Sample", "采样"}, 18);
    auto view = std::make_unique<SampleView>(link);
    SampleView* sample = view.get();
    auto open = std::make_unique<IconButton>(link.ui, "folder-open", Caption{"Choose another sample", "选择其他采样"}, Button::Look::flat);
    open->id = "device." + link.id.str() + ".sample.open";
    open->onClick = [sample] { sample->choose(); };
    s.titleView(std::move(open), 22);
    s.picture(std::move(view), {90.0f, 190.0f, 400.0f});
    s.add<LoopCell>(4, link);
    s.knob("loop_fade");
    s.usedWhile([l] { return read(l->state()).loop != "off"; });
    auto root = ParamSpec::whole("root", "Root", "原始音高", 0, 127, 60);
    auto& key = s.add<StateKnob>(2, link, root, [l] { return static_cast<double>(read(l->state()).root); }, [](Json& state, double v) { state["root"] = static_cast<int>(std::lround(v)); });
    key.format = [](double v) { return noteName(static_cast<int>(std::lround(v))); };
    key.parse = [](const std::string& text) -> std::optional<double> { const auto n = parseNoteName(text); return n ? std::optional<double>(*n) : std::nullopt; };
    key.id = "device." + link.id.str() + ".root";
    for (const char* p : {"tune", "fine", "key_track"}) s.knob(p);
    s.toggle("one_shot");
    s.add<ReverseCell>(2, link);
    addFilterSection(link, *body, 1, -1);
    addEnvelopeSection(link, *body, {"Filter envelope", "滤波包络"}, "filter_", {});
    addEnvelopeSection(link, *body, {"Volume envelope", "音量包络"}, "", {});
    addVoiceSection(link, *body, 6, true);
    return body;
}

}  // namespace bitlody::ui::bodies
