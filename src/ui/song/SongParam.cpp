#include "ui/song/SongParam.h"

#include "api/ParamAccess.h"

#include <algorithm>

namespace bitlody::ui {

namespace {

using Target = MidiMapper::Target;

const AutomationLane* laneOf(const Project& song, const Target& target) {
    if (const Track* track = song.findTrack(target.track))
        for (const auto& lane : track->automation)
            if (lane->target == target.param) return &*lane;
    return nullptr;
}

void switchLane(UiContext& ui, const Target& target, bool on) {
    ui.edit(on ? ui.tr("Automation on", "启用自动化") : ui.tr("Automation off", "停用自动化"), {}, [&](Project& p) {
        if (const auto* lane = laneOf(p, target))
            if (auto* mine = p.editLane(lane->id)) mine->enabled = on;
    });
}

// Shows the lane, or makes one with a single point at the present value.
void showLane(UiContext& ui, const Target& target) {
    Json params = {{"param", target.param.param}};
    if (target.param.device) params["device"] = target.param.device.str();
    else params["track"] = target.track.str();
    const auto* lane = laneOf(ui.project(), target);
    if (lane != nullptr) params["visible"] = true;
    if (!ui.run(lane != nullptr ? "automation_lane_set" : "automation_lane_add", params)) return;
    if (ui.session.ui.reveal) ui.session.ui.reveal(target.track, {}, {});
}

}  // namespace

SongParam::SongParam(ValueControl& control, TrackId track, ParamRef target) : control_(&control), ui_(control.ui), target_{track, std::move(target)} {
    control.onBegin = [this] { begin(); };
    control.onChange = [this](double v) { change(v); };
    control.onEnd = [this] { end(); };
    control.onMenuItems = [this](std::vector<MenuItem>& items) { addMenuItems(items); };
    update();
}

SongParam::~SongParam() {
    if (control_ == nullptr) return;
    control_->onBegin = nullptr;
    control_->onChange = nullptr;
    control_->onEnd = nullptr;
    control_->onMenuItems = nullptr;
}

void SongParam::setTarget(TrackId track, ParamRef target) {
    if (target_ == Target{track, target}) return;
    target_ = {track, std::move(target)};
    others_.clear();
    update();
}

std::string SongParam::label() const {
    const auto& spec = control_->spec();
    return ui_.tr(spec.name, spec.nameZh);
}

bool SongParam::update() {
    if (control_ == nullptr) return false;
    const auto& spec = control_->spec();
    const auto value = paramInSong(ui_.engine(), ui_.project(), target_.track, target_.param, spec);
    if (!value) return false;
    control_->setValue(*value);
    auto live = automatedValue(ui_.project(), target_.track, target_.param, spec, ui_.engine().transport().tick);
    // A controller that still has to be picked up shows where it stands, like something that wants to move the knob.
    if (const auto hand = ui_.session.midiMapper().waitingAt(target_); hand && !live) live = spec.fromNormal(*hand);
    control_->setLive(live);
    control_->setLearning(ui_.session.midiMapper().learning() == target_);
    return true;
}

// ---------------------------------------------------------------------------------------- gestures
void SongParam::begin() {
    others_.clear();
    overrode_ = false;
    if (control_ == nullptr) return;
    const auto& spec = control_->spec();
    start_ = paramInSong(ui_.engine(), ui_.project(), target_.track, target_.param, spec).value_or(spec.def);
    if (!partners || target_.param.device || juce::ModifierKeys::currentModifiers.isAltDown()) return;
    const auto tracks = partners();
    if (std::find(tracks.begin(), tracks.end(), target_.track) == tracks.end()) return;      // this one is not part of the selection
    for (const TrackId id : tracks)
        if (id != target_.track)
            if (const auto v = paramInSong(ui_.engine(), ui_.project(), id, target_.param, spec)) others_.emplace_back(id, *v);
}

void SongParam::change(double value) {
    if (control_ == nullptr) return;
    const ParamSpec& spec = control_->spec();
    const AutomationLane* lane = laneOf(ui_.project(), target_);
    const bool overrides = lane && lane->enabled && !lane->points.empty();
    const Target target = target_;
    ui_.edit(label(), "param:" + target.track.str() + ":" + target.param.device.str() + ":" + target.param.param, [&](Project& p) {
        setParamInSong(p, target.track, target.param, spec, value);
        // The hand wins over automation, until the user gives the parameter back.
        if (overrides)
            if (auto* mine = p.editLane(lane->id)) mine->enabled = false;
        // The distance to the others stays as it was; who reaches an end waits there. Silent tracks stay silent.
        for (const auto& [id, start] : others_) {
            const bool silent = spec.curve == ParamSpec::Curve::fader && start <= spec.min;
            if (!silent) setParamInSong(p, id, target.param, spec, spec.isToggle() || spec.isChoice() ? value : start + (value - start_));
        }
    });
    if (overrides && !overrode_ && ui_.overlay != nullptr) {
        overrode_ = true;
        UiContext* ui = &ui_;
        ui_.overlay->toast(ui_.tr("The automation of ", "已停用自动化：") + label() + ui_.tr(" is off now", ""), Overlay::Tone::info, ui_.tr("Switch on again", "重新启用"), [ui, target] { switchLane(*ui, target, true); });
    }
}

void SongParam::end() {
    ui_.doc().endGesture();
    others_.clear();
}

// -------------------------------------------------------------------------------------------- menu
void SongParam::addMenuItems(std::vector<MenuItem>& items) const {
    if (onMenuItems) onMenuItems(items);
    // The menu may live longer than this object, so its actions take everything along.
    UiContext* ui = &ui_;
    const Target target = target_;
    const auto add = [&](const char* text, const char* zh, const char* icon, std::function<void()> action) {
        MenuItem m;
        m.text = ui_.tr(text, zh);
        m.icon = icon;
        m.action = std::move(action);
        items.push_back(std::move(m));
    };
    items.push_back(MenuItem::line());
    const AutomationLane* lane = laneOf(ui_.project(), target);
    if (lane == nullptr) add("Automate", "添加自动化", "bezier-curve", [ui, target] { showLane(*ui, target); });
    else {
        if (!lane->visible) add("Show automation", "显示自动化", "bezier-curve", [ui, target] { showLane(*ui, target); });
        const bool on = lane->enabled;
        add("Automation on", "启用自动化", "", [ui, target, on] { switchLane(*ui, target, !on); });
        items.back().checked = on;
    }
    auto& mapper = ui_.session.midiMapper();
    if (mapper.learning() == target) add("Cancel MIDI learn", "取消 MIDI 学习", "plugs-connected", [ui] { ui->session.midiMapper().stopLearning(); });
    else add("MIDI learn", "MIDI 学习", "plugs-connected", [ui, target] {
        ui->session.midiMapper().learn(target);
        if (ui->overlay != nullptr) ui->overlay->toast(ui->tr("Move a knob or fader of your controller", "转动或推动 MIDI 控制器上的旋钮或推子"));
    });
    if (const auto* mapping = mapper.find(target)) {
        add("", "", "x", [ui, target] { if (!ui->session.midiMapper().unmap(target)) ui->requestFrame(); });
        items.back().text = ui_.tr("Remove MIDI mapping (CC ", "清除 MIDI 映射（CC ") + std::to_string(mapping->controller) + ui_.tr(")", "）");
    }
    if (ui_.askAi) {
        items.push_back(MenuItem::line());
        add("Ask AI about this...", "问 AI…", "sparkle", [ui, target, name = label()] {
            if (ui->askAi) ui->askAi({target.param.device ? target.param.device.str() : target.track.str()}, name);
        });
    }
}

}  // namespace bitlody::ui
