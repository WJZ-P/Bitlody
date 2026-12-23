// The drum machine: sixteen pads that light up when they sound, the sound of the selected pad, and the kit.
#include "core/Music.h"
#include "devices/chip/ChipInstruments.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/controls/Displays.h"
#include "ui/controls/Paint.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/devices/bodies/Samples.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

namespace fonts = gfx::fonts;

// What the parts of the panel share: the selected pad and what the state says about all of them.
class DrumModel {
public:
    explicit DrumModel(DeviceLink& link) : link(link) {}
    DeviceLink& link;
    int selected = 0;
    FileQuestion question;                                  // for a sample

    const DrumPadSettings& pad(int i) {
        if (std::exchange(seen_, link.revision()) != link.revision()) pads_ = drumPadSettings(link.state());
        return pads_[static_cast<std::size_t>(i)];
    }
    const DrumPadSettings& pad() { return pad(selected); }
    static const DrumPadInfo& info(int i) { return drumPads()[static_cast<std::size_t>(i)]; }
    std::string name(int i) {
        const auto& own = pad(i).name;
        return !own.empty() ? own : pad(i).sample.empty() ? link.ui.tr(info(i).name, info(i).nameZh) : sampleName(link.ui.project(), pad(i).sample);
    }
    // One number or text of a pad. Null: back to what the kit says.
    void set(Json& state, int i, const char* key, Json value) const {
        Json& mine = state["pads"][info(i).id];
        if (!mine.is_object()) mine = Json::object();
        if (value.is_null()) mine.erase(key);
        else mine[key] = std::move(value);
        if (mine.empty()) state["pads"].erase(info(i).id);
        if (state["pads"].empty()) state.erase("pads");
    }
    void load(int i, const std::string& sample) {
        Json pad = Json::object(), pads = Json::object(), patch = Json::object();
        pad["sample"] = sample;
        pads[info(i).id] = std::move(pad);
        patch["pads"] = std::move(pads);
        patchState(link, std::move(patch));
    }

private:
    std::uint64_t seen_ = 0;
    std::array<DrumPadSettings, kDrumPads> pads_{};
};

// ------------------------------------------------------------------------------------------- pads
class PadGrid final : public Control, public DropTarget {
public:
    PadGrid(DrumModel& model, std::function<void(int)> select) : Control(model.link.ui), model_(model), select_(std::move(select)) {
        id = "device." + model.link.id.str() + ".pads";
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        focusable = false;
    }
    ~PadGrid() override { stop(); }

    void tick(double dt) override {
        Control::tick(dt);
        const bool active = model_.link.isActive();
        for (int i = 0; i < kDrumPads; ++i) {
            auto& p = pads_[static_cast<std::size_t>(i)];
            const float now = active ? std::clamp(model_.link.visual(i) * 1.6f, 0.0f, 1.0f) : 0.0f, before = p.light;
            p.light = std::max(now, p.light - static_cast<float>(dt) * 3.4f);
            if (p.light < 0.004f) p.light = 0.0f;
            p.hover.set(i == over_ || i == drop_ ? 1.0f : 0.0f);
            p.down.set(i == held_ ? 1.0f : 0.0f);
            p.chosen.set(i == model_.selected ? 1.0f : 0.0f);
            for (Spring* s : {&p.hover, &p.down, &p.chosen}) animate(*s, dt);
            if (p.light != before) requestFrame();
        }
    }
    void mouseMove(const juce::MouseEvent& e) override {
        const int now = padAt(mouseX(e), mouseY(e));
        if (std::exchange(over_, now) != now) requestFrame();
    }
    void mouseExit(const juce::MouseEvent& e) override {
        over_ = -1;
        Control::mouseExit(e);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        const int i = padAt(mouseX(e), mouseY(e));
        if (i >= 0) select_(i);
        over_ = i;
        if (!acceptPress(e) || i < 0) return;
        play(i, mouseY(e));
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        if (held_ < 0) return;
        const int i = padAt(mouseX(e), mouseY(e));          // sliding over the pads plays them
        if (i < 0 || i == held_) return;
        select_(i);
        over_ = i;
        play(i, mouseY(e));
    }
    void mouseUp(const juce::MouseEvent& e) override {
        stop();
        Control::mouseUp(e);
    }
    std::string hintText() override {
        if (over_ < 0) return ui.tr("Click a pad to hear it, louder further down. Drop samples onto pads", "点击鼓垫试听，越靠下越响。可以把采样拖到鼓垫上");
        return model_.name(over_) + " " + noteName(model_.pad(over_).note) + ui.tr(" · Click to hear and edit it · Drop a sample here · Right-click for more", " · 点击试听并编辑 · 可拖入采样 · 右键更多");
    }

    // ---- Samples from the browser
    bool canDrop(const DragItem& item, float x, float y) override {
        drop_ = droppedAudio(item).empty() ? -1 : padAt(x, y);
        requestFrame();
        return drop_ >= 0;
    }
    void dragLeft() override {
        drop_ = -1;
        requestFrame();
    }
    void drop(const DragItem& item, float x, float y) override {
        const int first = padAt(x, y);
        dragLeft();
        if (first < 0) return;
        // Several files fill the pads from here on.
        const auto files = droppedFiles(item);
        if (files.size() <= 1) model_.load(first, droppedAudio(item));
        else {
            ui.doc().beginGroup(EditInfo(ui.tr("Load samples", "载入采样")));
            for (std::size_t i = 0; i < files.size() && first + static_cast<int>(i) < kDrumPads; ++i) model_.load(first + static_cast<int>(i), files[i]);
            ui.doc().endGroup();
        }
        select_(first);
    }

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Color tint = model_.link.tint.in(t);
        for (int i = 0; i < kDrumPads; ++i) {
            const auto& p = pads_[static_cast<std::size_t>(i)];
            RectF r = padArea(i);
            const float sink = p.down.value();
            r = r.inset(1.2f * sink);
            const bool filled = !model_.pad(i).sample.empty();
            if (p.light > 0.0f) c.glow(r, 6.0f, 9.0f, tint.withAlpha(0.5f * p.light * t.glow));
            gfx::BoxStyle face;
            face.fill = t.raised.mix(t.panelHeader, 0.35f).lighter(0.03f * p.hover).mix(tint, 0.88f * p.light);
            face.fillBottom = face.fill.darker(0.05f);
            face.radius = 6.0f;
            face.highlight = t.highlight.fade(1.0f - sink);
            face.shadow = t.shadow.fade(0.7f - 0.5f * sink);
            face.shadowBlur = 4.0f;
            face.shadowY = 1.5f;
            c.box(r, face);
            if (p.chosen > 0.01f) c.outline(r, t.accent.withAlpha(p.chosen), 6.0f, 1.6f);
            if (i == drop_) c.outline(r.inset(-1.0f), t.accent, 7.0f, 2.0f);
            const Color ink = paint::onFill(t, face.fill);       // a mixture would be unreadable halfway
            const bool roomy = r.h > 34.0f;
            c.textIn(fonts::small, {r.x + 4.0f, roomy ? r.y + r.h * 0.42f : r.y, r.w - 8.0f, roomy ? r.h * 0.5f : r.h}, model_.name(i), ink.fade(0.92f), Align::center);
            if (!roomy) continue;
            c.text(fonts::tiny, r.x + 6.0f, r.y + 12.0f, noteName(model_.pad(i).note), ink.fade(0.5f));
            if (filled) c.iconIn("waveform", {r.right() - 18.0f, r.y + 3.0f, 14.0f, 12.0f}, 11.0f, ink.fade(0.7f));
            else c.box({r.right() - 12.0f, r.y + 6.0f, 5.0f, 5.0f}, tint.mix(t.text, 0.6f * p.light).withAlpha(0.35f + 0.65f * p.light), 1.5f);
        }
    }

protected:
    void contextMenu(float x, float y) override {
        const int i = padAt(x, y);
        if (i < 0 || ui.overlay == nullptr) return;
        select_(i);
        DrumModel* m = &model_;
        UiContext* context = &ui;
        const juce::Component::SafePointer<PadGrid> safe(this);
        const std::string name = model_.name(i);
        std::vector<MenuItem> items;
        items.push_back(item(ui.tr("Load a sample…", "载入采样…"), "folder-open", [safe, m, context, i] {
            if (safe != nullptr) m->question = chooseFile(*context, context->tr("Sample for the pad", "鼓垫的采样"), MediaPool::supportedPatterns(), [safe, m, i](std::string path) { if (safe != nullptr) m->load(i, path); });
        }));
        items.push_back(item(ui.tr("Remove the sample", "移除采样"), "x", [safe, m, context, i] {
            if (safe != nullptr) m->link.setState(context->tr("Remove sample", "移除采样"), [&](Json& state) { for (const char* key : {"sample", "start", "end", "reverse"}) m->set(state, i, key, nullptr); });
        }));
        items.back().enabled = !model_.pad(i).sample.empty();
        items.push_back(item(ui.tr("Play it backwards", "反向播放"), "arrow-bend-up-left", [safe, m, context, i, now = model_.pad(i).reverse] {
            if (safe != nullptr) m->link.setState(context->tr("Reverse sample", "反转采样"), [&](Json& state) { m->set(state, i, "reverse", now ? Json(nullptr) : Json(true)); });
        }));
        items.back().enabled = !model_.pad(i).sample.empty();
        items.back().checked = model_.pad(i).reverse;
        items.push_back(MenuItem::line());
        items.push_back(item(ui.tr("Rename…", "重命名…"), "pencil-simple", [safe, m, context, i, name] {
            if (context->overlay != nullptr) context->overlay->askText(context->tr("Name of the pad", "鼓垫名称"), context->shown(name), [safe, m, context, i](std::string text) {
                if (safe != nullptr) m->link.setState(context->tr("Rename pad", "重命名鼓垫"), [&](Json& state) { m->set(state, i, "name", text.empty() ? Json(nullptr) : Json(text)); });
            });
        }));
        std::vector<MenuItem> chokes;
        for (int group = 0; group <= 4; ++group) {
            chokes.push_back(item(group == 0 ? ui.tr("None", "无") : ui.tr("Group ", "第 ") + std::to_string(group) + ui.tr("", " 组"), {}, [safe, m, context, i, group] {
                if (safe != nullptr) m->link.setState(context->tr("Choke group", "互斥组"), [&](Json& state) { m->set(state, i, "choke", group); });
            }));
            chokes.back().checked = model_.pad(i).choke == group;
        }
        items.push_back(submenu(ui.tr("Choke group: cuts off the others", "互斥组：互相打断"), "scissors", std::move(chokes)));
        items.push_back(MenuItem::line());
        items.push_back(item(ui.tr("Reset the pad", "复位鼓垫"), "arrow-counter-clockwise", [safe, m, context, i] {
            if (safe != nullptr) m->link.setState(context->tr("Reset pad", "复位鼓垫"), [i](Json& state) {
                if (state.contains("pads") && state["pads"].is_object()) state["pads"].erase(DrumModel::info(i).id);
            });
        }));
        ui.overlay->showContextMenu(std::move(items), *this, x, y);
    }

private:
    struct Pad { float light = 0.0f; Spring hover{0.0f, 0.08f}, down{0.0f, 0.05f}, chosen{0.0f, 0.09f}; };
    // The first pad is at the bottom left, as on the machines.
    RectF padArea(int i) const noexcept {
        constexpr float kGap = 5.0f;
        const float w = (area().w - 3.0f * kGap) / 4.0f, h = (area().h - 3.0f * kGap) / 4.0f;
        return {static_cast<float>(i % 4) * (w + kGap), static_cast<float>(3 - i / 4) * (h + kGap), w, h};
    }
    int padAt(float x, float y) const noexcept {
        for (int i = 0; i < kDrumPads; ++i)
            if (padArea(i).contains(x, y)) return i;
        return -1;
    }
    void play(int i, float y) {
        stop();
        held_ = i;
        const RectF r = padArea(i);
        note_ = model_.pad(i).note;
        ui.engine().auditionNote(model_.link.track, note_, std::clamp(static_cast<int>(55.0f + 72.0f * (y - r.y) / r.h), 40, 127), true);
        requestFrame();
    }
    void stop() {
        if (note_ >= 0) ui.engine().auditionNote(model_.link.track, note_, 0, false);
        note_ = held_ = -1;
        requestFrame();
    }
    DrumModel& model_;
    std::function<void(int)> select_;
    std::array<Pad, kDrumPads> pads_;
    int over_ = -1, held_ = -1, note_ = -1, drop_ = -1;
};

// ---------------------------------------------------------------------------------- the pad alone
// The sample of the pad, or how a hit of the synthesised drum rises and dies away.
class HitPicture final : public Picture, public DropTarget {
public:
    explicit HitPicture(DrumModel& model) : Picture(model.link), model_(model), wave_(ui, WaveformDisplay::Style::solid, model.link.tint), tune_(link_.param("tune")), decay_(link_.param("decay")) {
        wave_.face = false;
        wave_.setInterceptsMouseClicks(false, false);
        addChildComponent(wave_);
        setTip({"The sound of the pad\nDrop a sample here, or click to choose one", "鼓垫的声音\n可拖入采样，或点击选择文件"});
        setMouseCursor(juce::MouseCursor::PointingHandCursor);
        loading_ = ui.engine().media().peaksReady.connect([this] { peaks(); });
        peaks();
    }
    void show() { peaks(); }
    void resized() override {
        Picture::resized();
        wave_.setBounds(getLocalBounds().reduced(5, 5));
    }
    void tick(double dt) override {
        Picture::tick(dt);
        if (std::exchange(changed_, link_.revision()) != link_.revision()) peaks();
        const float now = link_.isActive() ? link_.visual(model_.selected) : 0.0f;
        light_ = std::max(std::clamp(now * 1.4f, 0.0f, 1.0f), light_ - static_cast<float>(dt) * 3.0f);
        drop_.set(dropping_ ? 1.0f : 0.0f);
        animate(drop_, dt);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (!acceptPress(e)) return;
        const juce::Component::SafePointer<HitPicture> safe(this);
        DrumModel* m = &model_;
        model_.question = chooseFile(ui, ui.tr("Sample for the pad", "鼓垫的采样"), MediaPool::supportedPatterns(), [safe, m, i = model_.selected](std::string path) { if (safe != nullptr) m->load(i, path); });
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
        model_.load(model_.selected, droppedAudio(item));
    }

protected:
    void drawPicture(Canvas& c, RectF plot) override {
        const Theme& t = theme();
        const auto& pad = model_.pad();
        c.rect({plot.x, plot.cy(), plot.w, c.hairline()}, t.gridBeat);
        if (pad.sample.empty()) {
            const auto& info = DrumModel::info(model_.selected);
            const bool noisy = info.group == DrumGroup::hats || info.group == DrumGroup::snare || info.group == DrumGroup::percussion;
            const float cycles = (info.group == DrumGroup::kick ? 7.0f : info.group == DrumGroup::toms ? 10.0f : 16.0f) * std::exp2(static_cast<float>(pad.tune + tune_.shown()) / 24.0f);
            const float length = 0.42f * static_cast<float>(pad.decay / 100.0 * decay_.shown() / 100.0) + 0.05f, noise = static_cast<float>(pad.noise / 100.0) * (noisy ? 1.0f : 0.25f), punch = 0.35f + 0.65f * static_cast<float>(pad.punch / 100.0);
            std::uint32_t random = 0x9E3779B9u;
            sample(line_, plot, [&](float x) {
                const float fall = std::exp(-x / length * 1.6f), swing = std::sin(2.0f * std::numbers::pi_v<float> * cycles * (x + 0.16f * punch * (1.0f - std::exp(-x * 14.0f))));
                random = random * 1664525u + 1013904223u;
                const float dust = static_cast<float>(random >> 16) / 32768.0f - 1.0f;
                return 0.5f + 0.46f * fall * (swing * (1.0f - 0.75f * noise) + dust * noise);
            }, 1.0f);
            fillTo(c, line_, plot.cy(), ink().withAlpha(0.22f + 0.3f * light_));
            stroke(c, line_, ink().mix(t.text, 0.4f * light_), 1.3f);
        }
        note(c, plot, pad.sample.empty() ? ui.tr("From the kit", "来自鼓组") : sampleName(ui.project(), pad.sample), Align::right);        // where the sound has died away
        if (drop_ > 0.01f) c.outline(area().inset(1.0f), t.accent.withAlpha(drop_), t.controlRadius, 2.0f);
    }

private:
    void peaks() {
        const auto& sample = model_.pad().sample;
        wave_.setVisible(!sample.empty());
        if (sample.empty()) return;
        const auto now = samplePeaks(ui, sample);
        wave_.setPeaks(now);
        wave_.setLoading(now == nullptr);
        if (now != nullptr) wave_.setRange(static_cast<double>(now->frames) * model_.pad().start / 100.0, static_cast<double>(now->frames) * model_.pad().end / 100.0);
    }
    DrumModel& model_;
    WaveformDisplay wave_;
    const Param tune_, decay_;
    Connection loading_;
    std::uint64_t changed_ = 0;
    float light_ = 0.0f;
    bool dropping_ = false;
    Spring drop_{0.0f, 0.1f};
    Line line_;
};

class DrumsBody final : public DeviceBody {
public:
    explicit DrumsBody(DeviceLink& link) : DeviceBody(link), model_(link) {
        auto& pads = section({}, 10);
        pads.picture(std::make_unique<PadGrid>(model_, [this](int i) { select(i); }), {150.0f, 310.0f, 268.0f});

        pad_ = &section({model_.name(0), model_.name(0)}, 10);
        auto hit = std::make_unique<HitPicture>(model_);
        hit_ = hit.get();
        pad_->picture(std::move(hit), {56.0f, 110.0f, 200.0f});
        for (const auto& spec : drumPadParams()) {
            if (spec.id == "note" || spec.id == "start" || spec.id == "end") continue;
            const std::string key = spec.id;
            knobs_.push_back(&pad_->add<StateKnob>(2, link, spec, [this, key] { return number(key); }, [this, key](Json& state, double v) { model_.set(state, model_.selected, key.c_str(), v); }));
            knobs_.back()->id = "device." + link.id.str() + ".pad." + key;
        }

        auto& kit = section({"Kit", "鼓组"}, 6);
        kit.titleView(std::make_unique<ParamTitleChoice>(link, link.param("kit")), 92);
        for (const char* p : {"tune", "decay", "humanize", "drive", "room", "volume"}) kit.knob(p);
        auto& levels = section({"Levels", "各组音量"}, 6);
        for (const char* p : {"level_kick", "level_snare", "level_hats", "level_toms", "level_perc"}) levels.knob(p);
        select(0);
    }
    void deviceChanged() override {
        const std::string name = title();
        pad_->setTitle({name, name});
    }

private:
    std::string title() { return std::to_string(model_.selected + 1) + "  " + model_.name(model_.selected) + "  ·  " + noteName(model_.pad().note); }
    double number(const std::string& key) {
        const auto& p = model_.pad();
        return key == "tune" ? p.tune : key == "decay" ? p.decay : key == "tone" ? p.tone : key == "punch" ? p.punch : key == "noise" ? p.noise : key == "level" ? p.level : key == "pan" ? p.pan : key == "velocity" ? p.velocity : static_cast<double>(p.choke);
    }
    void select(int i) {
        model_.selected = i;
        for (auto* k : knobs_) k->refresh();
        hit_->show();
        deviceChanged();
        requestFrame();
    }
    DrumModel model_;
    Section* pad_ = nullptr;
    HitPicture* hit_ = nullptr;
    std::vector<StateKnob*> knobs_;
};

}  // namespace

Body drums(DeviceLink& link) { return std::make_unique<DrumsBody>(link); }

}  // namespace bitlody::ui::bodies
