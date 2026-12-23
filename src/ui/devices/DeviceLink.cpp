#include "ui/devices/DeviceLink.h"

#include "api/ParamAccess.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/SongWatch.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>

namespace bitlody::ui {

namespace {
constexpr float kAudible = 0.0006f;                     // about -64 dB: below that nothing moves any more

const AutomationLane* activeLane(const Project& song, TrackId track, const ParamRef& target) {
    if (const Track* t = song.findTrack(track))
        for (const auto& lane : t->automation)
            if (lane->enabled && !lane->points.empty() && lane->target == target) return &*lane;
    return nullptr;
}
}  // namespace

// ------------------------------------------------------------------------------------------- param
const ParamSpec& Param::spec() const noexcept { return link_->spec->params[static_cast<std::size_t>(index_)]; }
ParamRef Param::ref() const { return {link_->id, spec().id}; }
double Param::value() const noexcept { return link_ == nullptr ? 0.0 : link_->glides_[static_cast<std::size_t>(index_)].value; }
double Param::live() const noexcept { return link_ == nullptr ? 0.0 : link_->glides_[static_cast<std::size_t>(index_)].live; }
bool Param::isAutomated() const noexcept { return link_ != nullptr && link_->glides_[static_cast<std::size_t>(index_)].automated; }
float Param::place() const noexcept { return link_ == nullptr ? 0.0f : std::clamp(link_->glides_[static_cast<std::size_t>(index_)].shown.value(), 0.0f, 1.0f); }

double Param::shown() const noexcept {
    if (link_ == nullptr) return 0.0;
    const auto& g = link_->glides_[static_cast<std::size_t>(index_)];
    if (!g.shown.moving()) return g.live;               // exactly, not by way of the scale
    const auto& s = spec();
    if (s.isChoice()) return g.live;
    const double n = std::clamp<double>(g.shown.value(), 0.0, 1.0);
    if (!s.integer) return s.fromNormal(n);
    return s.min + (s.max - s.min) * n;                 // whole numbers glide as well
}

std::optional<double> Param::proposed() const {
    const Device* device = link_ == nullptr ? nullptr : link_->proposed();
    if (device == nullptr) return std::nullopt;
    const auto it = device->params.find(spec().id);
    const double wanted = it == device->params.end() ? spec().def : spec().clamp(it->second);
    return std::abs(spec().toNormal(wanted) - spec().toNormal(value())) > 1.0e-6 ? std::optional<double>(wanted) : std::nullopt;
}

// -------------------------------------------------------------------------------------------- link
DeviceLink::DeviceLink(UiContext& context, TrackId owner, Cow<Device> device)
    : ui(context), track(owner), id(device->id), spec(device->isPlugin() ? nullptr : findDeviceSpec(device->type)), device_(std::move(device)), chinese_(context.chinese) {
    if (spec != nullptr) glides_.resize(spec->params.size());
    read();
    readLanes();
    for (std::size_t i = 0; i < glides_.size(); ++i) glides_[i].shown.snap(static_cast<float>(spec->params[i].toNormal(glides_[i].live)));
    learning_ = ui.session.midiMapper().changed.connect([this] {
        ++revision_;
        ui.requestFrame();
    });
}

Param DeviceLink::param(std::string_view name) const noexcept {
    const int i = spec == nullptr ? -1 : spec->paramIndex(name);
    return i < 0 ? Param() : Param(this, i);
}

const Device* DeviceLink::proposed() const {
    if (ui.watch == nullptr || !ui.watch->isProposed(id)) return nullptr;
    const Project* song = ui.watch->proposed();
    return song != nullptr ? song->findDevice(id) : nullptr;
}

bool DeviceLink::follow(const Cow<Device>& device) {
    if (device_.same(device)) return false;
    device_ = device;
    read();
    touch();
    return true;
}

void DeviceLink::read() {
    for (std::size_t i = 0; i < glides_.size(); ++i) {
        const auto& s = spec->params[i];
        const auto it = device_->params.find(s.id);
        auto& g = glides_[i];
        g.value = it == device_->params.end() ? s.def : s.clamp(it->second);
        if (!g.automated) g.live = g.value;
    }
}

void DeviceLink::readLanes() {
    if (lanesOf_ == ui.doc().revision()) return;
    lanesOf_ = ui.doc().revision();
    const Track* t = ui.project().findTrack(track);
    if (t == nullptr) return;
    std::vector<int> found;
    for (const auto& lane : t->automation)
        if (lane->target.device == id && lane->enabled && !lane->points.empty())
            if (const int i = spec == nullptr ? -1 : spec->paramIndex(lane->target.param); i >= 0) found.push_back(i);
    if (found == automated_) return;
    automated_ = std::move(found);
    for (auto& g : glides_) {
        g.automated = false;
        g.live = g.value;
    }
    for (const int i : automated_) glides_[static_cast<std::size_t>(i)].automated = true;
    touch();
}

void DeviceLink::tick(double dt) {
    readLanes();
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        touch();
    }
    if (!automated_.empty()) {
        const double now = ui.engine().transport().tick;
        for (const int i : automated_) {
            const auto& s = spec->params[static_cast<std::size_t>(i)];
            auto& g = glides_[static_cast<std::size_t>(i)];
            const double live = s.clamp(automatedValue(ui.project(), track, {id, s.id}, s, now).value_or(g.value));
            if (live == g.live) continue;
            g.live = live;
            ++revision_;
        }
    }
    bool moving = false;
    for (std::size_t i = 0; i < glides_.size(); ++i) {
        auto& g = glides_[i];
        const auto target = static_cast<float>(spec->params[i].toNormal(g.live));
        if (g.shown.target() != target) {
            if (ui.reducedMotion || spec->params[i].isChoice()) g.shown.snap(target);
            else g.shown.set(target);
            moving = true;
        }
        moving = g.shown.step(dt) || moving;
    }
    if (moving) {
        ++shape_;
        ui.requestFrame();
    }
    visuals_ = ui.engine().visuals(id);
    const bool sounds = visuals_ != nullptr && std::max(visuals_->peakL.load(std::memory_order_relaxed), visuals_->peakR.load(std::memory_order_relaxed)) > kAudible;
    active_ = device_->enabled && (sounds || ui.engine().transport().playing);
}

// ------------------------------------------------------------------------------------------- edits
void DeviceLink::change(const Values& values, const std::string& label) {
    std::vector<std::pair<Param, double>> wanted;
    std::vector<LaneId> lanes;                          // the hand wins over automation, until the user gives the parameter back
    for (const auto& [p, v] : values) {
        if (!p.exists()) continue;
        wanted.emplace_back(p, p.spec().clamp(v));
        if (const auto* lane = p.isAutomated() ? activeLane(ui.project(), track, p.ref()) : nullptr) lanes.push_back(lane->id);
    }
    if (wanted.empty()) return;
    const auto& first = wanted.front().first.spec();
    const std::string name = label.empty() ? ui.tr(first.name, first.nameZh) : label;
    ui.edit(name, key() + ":" + first.id, [&](Project& song) {
        for (const auto& [p, v] : wanted) setParamInSong(song, track, p.ref(), p.spec(), v);
        for (const LaneId lane : lanes)
            if (auto* mine = song.editLane(lane)) mine->enabled = false;
    });
    // What the hand does is shown at once; only what others change glides. The chain has told follow() by now.
    readLanes();
    for (const auto& entry : wanted) {
        auto& g = glides_[static_cast<std::size_t>(entry.first.index())];
        g.shown.snap(static_cast<float>(entry.first.spec().toNormal(g.live)));
    }
    touch();
    if (lanes.empty() || std::exchange(overrode_, true) || ui.overlay == nullptr) return;
    UiContext* context = &ui;
    ui.overlay->toast(ui.tr("The automation of ", "已停用自动化：") + name + ui.tr(" is off now", ""), Overlay::Tone::info, ui.tr("Switch on again", "重新启用"), [context, lanes] {
        context->edit(context->tr("Automation on", "启用自动化"), {}, [&](Project& song) {
            for (const LaneId lane : lanes)
                if (auto* mine = song.editLane(lane)) mine->enabled = true;
        });
    });
}

void DeviceLink::set(Param param, double value) {
    if (!param.exists() || param.spec().clamp(value) == param.value()) return;
    change({{param, value}});
    release();
}

void DeviceLink::changeState(const std::string& label, const std::function<void(Json&)>& fn) {
    ui.edit(label, key() + ":state", [&](Project& song) {
        Device* mine = song.editDevice(id);
        if (mine == nullptr) return;
        Json& state = mine->state.edit();
        if (!state.is_object()) state = Json::object();
        fn(state);
    });
}

void DeviceLink::release() {
    overrode_ = false;
    ui.doc().endGesture();
}

}  // namespace bitlody::ui
