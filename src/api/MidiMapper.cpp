#include "api/MidiMapper.h"

#include "api/ParamAccess.h"
#include "api/Session.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody {

namespace {

// Hardware has 128 steps. Closer than about one and a half of them counts as the same position.
constexpr double kReach = 1.5 / 127.0;

bool isDown(float value) noexcept { return value >= 0.5f; }

std::string mergeKey(const MidiMapping& m) { return "midi:" + m.track.str() + ":" + m.target.device.str() + ":" + m.target.param; }

}  // namespace

MidiMapper::MidiMapper(Session& session) : session_(session) {
    connections_.push_back(session.document().changed.connect([this](const DocumentChange&) { updateRoutes(); }));
    connections_.push_back(session.engine().midi().devicesChanged.connect([this] { updateRoutes(); }));
    session.engine().midi().setControllerFilter([this](const MidiHub::Controller& c) { return receive(c); });
    updateRoutes();
}

MidiMapper::~MidiMapper() {
    session_.engine().midi().setControllerFilter({});   // waits for a call that is running
    cancelPendingUpdate();
    stopTimer();
}

// ----------------------------------------------------------------------------------------- learning
void MidiMapper::learn(Target target) {
    learning_ = std::move(target);
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        listening_ = true;
        moved_.clear();
    }
    changed();
}

void MidiMapper::stopLearning() {
    if (!learning_) return;
    learning_.reset();
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        listening_ = false;
    }
    changed();
}

void MidiMapper::finishLearning(const MidiHub::Controller& c) {
    const auto inputs = session_.engine().midi().inputs();
    MidiMapping m;
    m.device = c.device >= 0 && static_cast<std::size_t>(c.device) < inputs.size() ? inputs[static_cast<std::size_t>(c.device)].name : std::string();
    m.channel = c.channel + 1;
    m.controller = c.number;
    m.track = learning_->track;
    m.target = learning_->param;
    stopLearning();
    if (map(m)) learned(m);
}

// ----------------------------------------------------------------------------------------- mappings
const MidiMapping* MidiMapper::find(const Target& target) const noexcept {
    const auto& map = session_.document().project().midiMap;
    const auto it = std::find_if(map.begin(), map.end(), [&](const MidiMapping& m) { return Target{m.track, m.target} == target; });
    return it == map.end() ? nullptr : &*it;
}

Result<void> MidiMapper::map(const MidiMapping& mapping, const Actor& actor) {
    return session_.document().edit({session_.chinese() ? "MIDI 映射" : "MIDI mapping", actor}, [&](Project& p) -> Result<void> {
        const auto spec = findParamSpec(session_.engine(), p, mapping.target);
        if (!spec || !paramInSong(session_.engine(), p, mapping.track, mapping.target, *spec)) return makeError("not_found", "The parameter \"" + mapping.target.param + "\" does not exist.");
        put(p, mapping);
        return {};
    });
}

void MidiMapper::put(Project& p, const MidiMapping& mapping) {
    p.midiMap.erase(std::remove_if(p.midiMap.begin(), p.midiMap.end(), [&](const MidiMapping& m) {
        const bool sameHand = m.device == mapping.device && m.channel == mapping.channel && m.controller == mapping.controller;
        return sameHand || (m.track == mapping.track && m.target == mapping.target);
    }), p.midiMap.end());
    p.midiMap.push_back(mapping);
}

Result<void> MidiMapper::unmap(const Target& target, const Actor& actor) {
    if (!find(target)) return makeError("not_found", "No controller is mapped to \"" + target.param.param + "\".");
    return session_.document().edit({session_.chinese() ? "取消 MIDI 映射" : "Remove MIDI mapping", actor}, [&](Project& p) -> Result<void> {
        p.midiMap.erase(std::remove_if(p.midiMap.begin(), p.midiMap.end(), [&](const MidiMapping& m) { return Target{m.track, m.target} == target; }), p.midiMap.end());
        return {};
    });
}

int MidiMapper::deviceIndex(const std::string& name) const {
    if (name.empty()) return -1;
    const auto inputs = session_.engine().midi().inputs();
    for (std::size_t i = 0; i < inputs.size(); ++i)
        if (inputs[i].connected && inputs[i].name == name) return static_cast<int>(i);
    return -1;
}

void MidiMapper::updateRoutes() {
    const auto& map = session_.document().project().midiMap;
    std::vector<Route> routes;
    for (const auto& m : map) routes.push_back({deviceIndex(m.device), m.channel, m.controller});
    hands_.erase(std::remove_if(hands_.begin(), hands_.end(), [&](const Hand& h) { return find(h.target) == nullptr; }), hands_.end());
    const std::lock_guard<std::mutex> lock(mutex_);
    routes_ = std::move(routes);
}

// ----------------------------------------------------------------------------------- from the hands
bool MidiMapper::receive(const MidiHub::Controller& c) {
    const std::lock_guard<std::mutex> lock(mutex_);
    const bool mine = listening_ || std::any_of(routes_.begin(), routes_.end(), [&](const Route& r) {
        return (r.device < 0 || r.device == c.device) && (r.channel == 0 || r.channel == c.channel + 1) && r.controller == c.number;
    });
    if (!mine) return false;
    // Only the newest position matters, except that a pad must not lose the moment it was pressed.
    const auto last = std::find_if(moved_.rbegin(), moved_.rend(), [&](const MidiHub::Controller& m) { return m.device == c.device && m.channel == c.channel && m.number == c.number; });
    if (last != moved_.rend() && isDown(last->value) == isDown(c.value)) *last = c;
    else moved_.push_back(c);
    triggerAsyncUpdate();
    return true;
}

bool MidiMapper::matches(const MidiMapping& m, const MidiHub::Controller& c) const {
    const int device = deviceIndex(m.device);
    return (device < 0 || device == c.device) && (m.channel == 0 || m.channel == c.channel + 1) && m.controller == c.number;
}

void MidiMapper::handleAsyncUpdate() {
    std::vector<MidiHub::Controller> moved;
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        moved.swap(moved_);
    }
    for (const auto& c : moved) {
        if (learning_) {
            finishLearning(c);
            continue;
        }
        const auto map = session_.document().project().midiMap;   // a copy: applying one changes the song
        for (const auto& m : map)
            if (matches(m, c)) apply(m, c);
    }
}

void MidiMapper::apply(const MidiMapping& m, const MidiHub::Controller& c) {
    const Project& song = session_.document().project();
    const auto spec = findParamSpec(session_.engine(), song, m.target);
    const auto now = spec ? paramInSong(session_.engine(), song, m.track, m.target, *spec) : std::nullopt;
    if (!now) return;                                   // a plug-in that is not loaded
    Hand& h = hand({m.track, m.target});
    double value = 0.0;
    if (spec->isToggle()) {
        // Pads send a high value when hit and zero when let go. Every hit switches.
        const bool hit = isDown(c.value) && !h.pressed;
        h.pressed = isDown(c.value);
        if (!hit) return;
        value = *now >= 0.5 ? 0.0 : 1.0;
    } else {
        const double position = std::clamp(m.from + (m.to - m.from) * static_cast<double>(c.value), 0.0, 1.0);
        const double current = spec->toNormal(*now);
        const auto before = std::exchange(h.position, position);
        const bool inCharge = h.written && std::abs(*h.written - current) < 1.0e-6;
        const bool passed = std::abs(position - current) <= kReach || (before && (*before - current) * (position - current) <= 0.0);
        if (!inCharge && !passed && session_.settings().get<std::string>("midi.takeover", "pickup") != "jump") {
            h.waiting = true;
            changed();
            return;
        }
        h.waiting = false;
        value = spec->fromNormal(position);
        h.written = spec->toNormal(value);
        if (value == *now) return;
    }
    gesture_ = mergeKey(m);
    startTimer(700);
    const auto edited = session_.document().edit({session_.chinese() && !spec->nameZh.empty() ? spec->nameZh : spec->name, Actor::user(), gesture_}, [&](Project& p) -> Result<void> {
        return setParamInSong(p, m.track, m.target, *spec, value) ? Result<void>() : Result<void>(makeError("not_found", "The parameter is gone."));
    });
    if (!edited) h.written.reset();
}

void MidiMapper::timerCallback() {
    stopTimer();
    // The hands have come to rest: the next movement is another undo step. Not when something else was
    // edited in between, because that may be a drag that is still going on.
    Document& doc = session_.document();
    if (!doc.history().empty() && doc.history().back().mergeKey == gesture_) doc.endGesture();
}

MidiMapper::Hand& MidiMapper::hand(const Target& target) {
    const auto it = std::find_if(hands_.begin(), hands_.end(), [&](const Hand& h) { return h.target == target; });
    if (it != hands_.end()) return *it;
    hands_.push_back({target, {}, {}, false, false});
    return hands_.back();
}

const MidiMapper::Hand* MidiMapper::findHand(const Target& target) const noexcept {
    const auto it = std::find_if(hands_.begin(), hands_.end(), [&](const Hand& h) { return h.target == target; });
    return it == hands_.end() ? nullptr : &*it;
}

std::optional<double> MidiMapper::waitingAt(const Target& target) const noexcept {
    const Hand* h = findHand(target);
    return h && h->waiting ? h->position : std::nullopt;
}

}  // namespace bitlody
