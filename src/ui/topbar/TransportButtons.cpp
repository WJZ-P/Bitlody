#include "ui/topbar/TransportButtons.h"

#include "ui/controls/Paint.h"
#include "ui/topbar/Text.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

namespace {

float clamp01(float v) noexcept { return std::clamp(v, 0.0f, 1.0f); }

bool canRecord(const Track& t) noexcept { return t.type == TrackType::instrument || t.type == TrackType::audio; }

}  // namespace

std::string recordingTracks(UiContext& ui) {
    const Project& p = ui.project();
    std::vector<const Track*> tracks;
    for (const auto& t : p.tracks)
        if (t->armed && canRecord(*t)) tracks.push_back(&*t);
    if (tracks.empty())
        if (const Track* selected = p.findTrack(ui.editor().track); selected != nullptr && canRecord(*selected)) tracks.push_back(selected);
    std::string names;
    for (std::size_t i = 0; i < tracks.size() && i < 2; ++i) names += (i > 0 ? ui.tr(", ", "、") : "") + tracks[i]->name;
    if (tracks.size() > 2) names += " +" + std::to_string(tracks.size() - 2);
    return names;
}

// -------------------------------------------------------------------------------------------- play
PlayButton::PlayButton(UiContext& context, SongState& state) : Control(context), state_(state) {}

void PlayButton::tick(double dt) {
    Control::tick(dt);
    const auto& now = state_.transport();
    playing_.set(now.playing ? 1.0f : 0.0f);
    counting_.set(now.countIn > 0 ? 1.0f : 0.0f);
    if (now.countIn > 0 && std::exchange(count_, now.countIn) != now.countIn) {
        fall_.snap(ui.reducedMotion ? 0.0f : -1.0f);        // every number drops in from above
        fall_.set(0.0f);
        beat_.trigger();
    }
    if (now.countIn == 0) count_ = 0;
    if (state_.beat() > 0.0f) beat_.trigger(state_.beat());
    animate(playing_, dt);
    animate(counting_, dt);
    animate(fall_, dt);
    animate(beat_, dt);
}

void PlayButton::draw(Canvas& c) {
    const Theme& t = theme();
    const Overdraw room(c, area());
    const float x = area().cx(), y = area().cy(), full = std::min(area().w, area().h) / 2.0f;
    const float playing = clamp01(playing_), counting = clamp01(counting_), beat = beat_.value();
    const Color base = t.play.mix(t.record, counting);
    if (beat > 0.01f) c.glow({x - full * 0.8f, y - full * 0.8f, full * 1.6f, full * 1.6f}, full * 0.8f, 8.0f + 7.0f * beat, base.withAlpha(0.55f * t.glow * beat));
    const float r = paint::raisedDisc(c, t, x, y, full, base, 0.75f + 0.25f * std::max(playing, counting), hover(), press());
    if (beat > 0.01f) c.circle(x, y, r, t.highlight.withAlpha(0.30f * beat));
    drawRipple(c, {x - r, y - r, 2.0f * r, 2.0f * r}, r, t.highlight.withAlpha(1.0f));
    drawFocus(c, {x - full, y - full, 2.0f * full, 2.0f * full}, full);

    const Color ink = paint::onFill(t, base);
    if (count_ > 0) {
        const float fall = fall_, there = clamp01(1.0f + fall);
        c.text(fonts::display, x, y + 7.5f + 12.0f * fall, ShortText().number(count_).view(), ink.fade(there), Align::center);
        return;
    }
    // One sign shrinks into the other.
    const float size = full;
    if (playing < 0.99f) c.iconIn("play.fill", {x - full + 1.0f, y - full, 2.0f * full, 2.0f * full}, size * (1.0f - 0.35f * playing), ink.fade(1.0f - playing));
    if (playing > 0.01f) c.iconIn("pause.fill", {x - full, y - full, 2.0f * full, 2.0f * full}, size * (0.65f + 0.35f * playing), ink.fade(playing));
}

void PlayButton::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(mouseX(e), mouseY(e));
    fire(onPress);
}

void PlayButton::mouseUp(const juce::MouseEvent&) { rise(); }

bool PlayButton::keyPressed(const juce::KeyPress& key) {
    if (!isActivation(key)) return Control::keyPressed(key);
    startRipple(area().cx(), area().cy());
    fire(onPress);
    return true;
}

std::string PlayButton::describe() const {
    if (state_.isRunning()) return ui.tr("Stop · The playhead stays here · The stop button goes back to the start", "停止 · 播放头停在原地 · 停止键会回到起播处");
    return ui.tr("Play from ", "从 ") + state_.map().format(state_.playhead()) + ui.tr(" · Right-click for more", " 开始播放 · 右键更多");
}

// ------------------------------------------------------------------------------------------ record
RecordButton::RecordButton(UiContext& context, SongState& state) : Control(context), state_(state) {}

void RecordButton::tick(double dt) {
    Control::tick(dt);
    const bool on = state_.transport().recording;
    on_.set(on ? 1.0f : 0.0f);
    animate(on_, dt);
    if (on && !ui.reducedMotion) requestFrame();
}

void RecordButton::draw(Canvas& c) {
    const Theme& t = theme();
    const Overdraw room(c, area());
    const float x = area().cx(), y = area().cy(), full = std::min(area().w, area().h) / 2.0f, on = clamp01(on_);
    const float breath = ui.reducedMotion ? 1.0f : 0.5f + 0.5f * static_cast<float>(std::sin(ui.now * 2.0 * std::numbers::pi / 1.2));
    const Color base = paint::face(t, t.record, on, hover(), press());
    if (on > 0.0f) c.glow({x - full * 0.7f, y - full * 0.7f, full * 1.4f, full * 1.4f}, full * 0.7f, 7.0f + 5.0f * breath, t.record.withAlpha((0.25f + 0.45f * breath) * t.glow * on));
    const float r = paint::raisedDisc(c, t, x, y, full, base, on, hover(), press());
    drawRipple(c, {x - r, y - r, 2.0f * r, 2.0f * r}, r, on > 0.5f ? t.highlight.withAlpha(1.0f) : t.record);
    drawFocus(c, {x - full, y - full, 2.0f * full, 2.0f * full}, full);
    c.circle(x, y, full * (0.40f + 0.04f * hover() - 0.03f * press()), t.record.lighter(0.12f * hover()).mix(paint::onFill(t, t.record), on));
}

void RecordButton::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    sink(mouseX(e), mouseY(e));
    fire(onPress);
}

void RecordButton::mouseUp(const juce::MouseEvent&) { rise(); }

bool RecordButton::keyPressed(const juce::KeyPress& key) {
    if (!isActivation(key)) return Control::keyPressed(key);
    startRipple(area().cx(), area().cy());
    fire(onPress);
    return true;
}

std::string RecordButton::describe() const {
    if (state_.transport().recording) return ui.tr("Stop recording · What was played becomes a clip", "停止录音 · 录到的内容会变成片段");
    const std::string tracks = recordingTracks(ui);
    if (tracks.empty()) return ui.tr("Record · Select an instrument or audio track first", "录音 · 先选一条乐器轨或音频轨");
    const int bars = ui.engine().settings().countInBars;
    return ui.tr("Record into ", "录音到 ") + tracks + (bars > 0 ? ui.tr(" · Count-in: ", " · 预备拍 ") + std::to_string(bars) + (bars == 1 ? ui.tr(" bar", " 小节") : ui.tr(" bars", " 小节")) : std::string()) + ui.tr(" · Right-click for the count-in", " · 右键设预备拍");
}

// --------------------------------------------------------------------------------------- metronome
MetronomeButton::MetronomeButton(UiContext& context, SongState& state) : Button(context, {}, "metronome"), state_(state) {
    toggles = true;
    fireOnPress = true;
}

void MetronomeButton::tick(double dt) {
    setOn(ui.engine().settings().metronome);
    if (isOn() && state_.beat() > 0.0f) beat_.trigger(state_.beat());
    animate(beat_, dt);
    iconSize = 16.0f + 3.0f * beat_.value();
    Button::tick(dt);
}

std::string MetronomeButton::describe() const {
    const auto now = ui.engine().settings();
    return ui.tr("Metronome ", "节拍器 ") + std::string(levelText(now.metronomeDb).view()) + " dB · " + (now.countInBars > 0 ? ui.tr("count-in ", "预备拍 ") + std::to_string(now.countInBars) + ui.tr(" · ", " 小节 · ") : std::string()) + ui.tr("Right-click for volume and count-in", "右键设音量和预备拍");
}

// ---------------------------------------------------------------------------------------- switches
LampSwitch::LampSwitch(UiContext& context, std::string icon) : IconButton(context, icon, {}), icon_(std::move(icon)) {}

void LampSwitch::setNews(bool news) {
    if (std::exchange(news_, news) == news) return;
    dot_.set(news ? 1.0f : 0.0f);
    requestFrame();
}

void LampSwitch::tick(double dt) {
    Button::tick(dt);
    lit_.set(isOn() ? 1.0f : 0.0f);
    animate(lit_, dt);
    animate(dot_, dt);
}

void LampSwitch::draw(Canvas& c) {
    if (fills) return Button::draw(c);
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    const Overdraw room(c, area());
    const float radius = paint::radius(t, area().h), on = clamp01(lit_);
    const Color light = tint.in(t);
    const RectF f = paint::raised(c, t, area(), paint::face(t, light, 0.0f, hover(), press()), radius, hover(), press());
    drawRipple(c, f, radius, t.text);
    drawFocus(c, area(), radius);
    c.iconIn(icon_, f.moved(0.0f, -1.5f * on), iconSize > 0.0f ? iconSize : 17.0f, t.textDim.mix(t.text, hover()).mix(light, on));
    if (on < 0.01f) return;
    const RectF lamp{f.cx() - 5.0f * on, f.bottom() - 5.0f, 10.0f * on, 2.0f};
    c.box(lamp, light.fade(on), 1.0f);
    c.glow(lamp, 1.0f, 4.0f, light.fade(0.35f * t.glow * on));
}

void LampSwitch::drawOver(Canvas& c) {
    if (dot_ < 0.01f) return;
    const Overdraw room(c, area());
    const Theme& t = theme();
    const float x = area().w - 2.0f, y = 2.5f;
    c.circle(x, y, 5.5f * dot_, t.panel);
    c.circle(x, y, 3.8f * dot_, isOn() && fills ? t.text : tint.in(t));
}

}  // namespace bitlody::ui::topbar
