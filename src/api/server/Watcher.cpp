#include "api/server/Watcher.h"

#include "api/server/Text.h"
#include "core/Diff.h"
#include "engine/Engine.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::server {

namespace {

constexpr int kFast = 100, kSlow = 30000;       // milliseconds

template <class AnyId>
void addIds(Json& to, const char* key, const std::vector<AnyId>& ids) {
    if (ids.empty()) return;
    Json& list = to[key];
    for (const auto& id : ids) list.push_back(id.str());
}

Json changesOf(const ProjectDiff& d) {
    Json out = Json::object();
    addIds(out, "tracksAdded", d.tracksAdded);
    addIds(out, "tracksRemoved", d.tracksRemoved);
    addIds(out, "tracksChanged", d.tracksChanged);
    addIds(out, "clipsAdded", d.clipsAdded);
    addIds(out, "clipsRemoved", d.clipsRemoved);
    addIds(out, "clipsChanged", d.clipsChanged);
    addIds(out, "devicesAdded", d.devicesAdded);
    addIds(out, "devicesRemoved", d.devicesRemoved);
    addIds(out, "devicesChanged", d.devicesChanged);
    addIds(out, "automationAdded", d.lanesAdded);
    addIds(out, "automationRemoved", d.lanesRemoved);
    addIds(out, "automationChanged", d.lanesChanged);
    for (const auto& n : d.notes) out["notesChanged"].push_back(n.clip.str());
    if (d.tempoChanged || d.metersChanged || d.keyChanged || d.markersChanged || d.songInfoChanged || d.orderChanged) out["song"] = true;
    return out;
}

Json activityData(const Activity& a) {
    return {{"id", a.id}, {"client", a.client}, {"command", a.command}, {"title", a.title}, {"running", a.running}, {"ok", a.ok}, {"summary", a.summary}, {"error", a.error}};
}

Json proposalData(const Proposal& p) {
    const char* state = p.state == Proposal::State::drafting ? "drafting" : p.state == Proposal::State::ready ? "ready" : p.state == Proposal::State::accepted ? "accepted" : "rejected";
    return {{"id", p.id}, {"title", p.title}, {"by", p.author.name}, {"state", state}};
}

}  // namespace

Watcher::Watcher(CorePtr core, std::function<void()> clientsChanged) : core_(std::move(core)), session_(*core_->session), clientsChanged_(std::move(clientsChanged)) {
    core_->greet = [this](EventStream& stream) { greet(stream); };
    connections_.push_back(session_.document().changed.connect([this](const DocumentChange& c) {
        if (!core_->events.isWanted("song")) return;
        if (!before_) {
            before_ = c.before;
            // An edit may stand in the history already, or will do so when its command ends.
            const auto& history = session_.document().history();
            const auto older = std::find_if(history.rbegin(), history.rend(), [&](const HistoryEntry& e) { return e.after != c.after; });
            entry_ = older == history.rend() ? 0 : older->id;
        }
        kind_ = c.kind == DocumentChange::Kind::load ? "load" : c.kind == DocumentChange::Kind::undo ? "undo" : c.kind == DocumentChange::Kind::redo ? "redo" : "edit";
        by_ = c.actor.isAi() ? c.actor.name : c.actor.kind == Actor::Kind::user ? "user" : "Bitlody";
        label_ = c.label;
        schedule();
    }));
    connections_.push_back(session_.activity().changed.connect([this](const Activity& a) { core_->events.publish("activity", activityData(a)); }));
    connections_.push_back(session_.proposals().changed.connect([this](const Proposal& p) { core_->events.publish("proposal", proposalData(p)); }));
    connections_.push_back(session_.songFileChanged.connect([this] { core_->events.publish("file", songState()); }));
    schedule();
}

Watcher::~Watcher() {
    stopTimer();
    core_->greet = nullptr;
}

Json Watcher::songState() const {
    const auto file = session_.songFile();
    const Document& song = session_.document();
    return {{"name", song.project().name}, {"path", file == juce::File() ? Json() : Json(fromJuce(file.getFullPathName().replaceCharacter('\\', '/')))}, {"revision", song.revision()}, {"modified", song.isModified()}};
}

Json Watcher::transportState() const {
    const auto t = session_.engine().transport();
    return {{"playing", t.playing}, {"recording", t.recording}, {"beat", roundTo(t.tick / static_cast<double>(kTicksPerBeat), 2)}, {"bpm", roundTo(t.bpm, 2)}};
}

void Watcher::greet(EventStream& stream) {
    stream.push("hello", streamEvent(dump({{"app", "Bitlody"}, {"version", BITLODY_VERSION}, {"instance", core_->instance}, {"song", songState()}, {"transport", transportState()}}), "hello"));
    schedule();
}

void Watcher::schedule() {
    const int interval = before_ || core_->events.isWanted("transport") ? kFast : kSlow;
    if (getTimerInterval() != interval || !isTimerRunning()) startTimer(interval);
}

void Watcher::timerCallback() {
    publishSong();
    if (core_->events.isWanted("transport")) publishTransport();
    const std::size_t clients = core_->clients.recent(nowSeconds()).size();
    if (std::exchange(clients_, clients) > clients) clientsChanged_();
    schedule();
}

// A command changes the song step by step, but what it is called stands in the history.
std::string Watcher::labels() const {
    static constexpr std::size_t kMost = 5;
    std::vector<std::string> names;
    std::size_t more = 0;
    const Document& song = session_.document();
    for (std::size_t i = 0; i < song.historyPosition(); ++i) {
        const HistoryEntry& e = song.history()[i];
        if (e.id <= entry_ || (!names.empty() && names.back() == e.label)) continue;
        if (names.size() < kMost) names.push_back(e.label);
        else ++more;
    }
    if (names.empty() || kind_ != "edit") return label_;
    return joined(names) + (more > 0 ? " and " + std::to_string(more) + " more" : "");
}

void Watcher::publishSong() {
    if (!before_) return;
    const ProjectPtr before = std::exchange(before_, nullptr), after = session_.document().snapshot();
    Json event = {{"revision", session_.document().revision()}, {"kind", kind_}, {"label", labels()}, {"by", by_}};
    if (kind_ == "load") {
        event["name"] = after->name;        // comparing two different songs says nothing
    } else {
        const auto diff = diffProjects(*before, *after);
        event["summary"] = diff.summary(*before, *after);
        event["changes"] = changesOf(diff);
    }
    core_->events.publish("song", event);
}

void Watcher::publishTransport() {
    // While playing the position moves all the time: told once a second, everybody can count on from there.
    Json now = transportState();
    const auto same = [&](const char* key) { return transport_.is_object() && transport_[key] == now[key]; };
    const double moved = transport_.is_object() ? std::abs(now["beat"].get<double>() - transport_["beat"].get<double>()) : 1.0;
    const double beatsPerSecond = now["bpm"].get<double>() / 60.0;
    const bool jumped = now["playing"].get<bool>() ? moved >= beatsPerSecond : moved > 0.0;
    if (same("playing") && same("recording") && same("bpm") && !jumped) return;
    core_->events.publish("transport", now);
    transport_ = std::move(now);
}

}  // namespace bitlody::server
