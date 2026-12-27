#include "core/Document.h"

#include <algorithm>
#include <chrono>
#include <string>
#include <unordered_set>

namespace bitlody {

namespace {
// Only orphaned freeze renders leave the current song. The files themselves stay in the
// working folder so history and recovery snapshots can still play them.
void discardRetiredRenders(const Project& before, Project& after) {
    std::unordered_set<MediaId> retired;
    for (const auto& track : before.tracks) {
        if (!track->frozenMedia) continue;
        const auto* now = after.findTrack(track->id);
        if (!now || now->frozenMedia != track->frozenMedia) retired.insert(track->frozenMedia);
    }
    if (retired.empty()) return;
    // A user can reuse a render in a clip, in a sampler, or in another frozen track.
    const auto keepSamples = [&](const auto& self, const Json& value) -> void {
        if (value.is_string()) {
            if (const auto id = MediaId::parse(value.get_ref<const std::string&>())) retired.erase(*id);
        } else if (value.is_structured()) {
            for (const auto& child : value) self(self, child);
        }
    };
    const auto keep = [&](const Track& track) {
        retired.erase(track.frozenMedia);
        for (const auto& clip : track.clips)
            if (clip->type == ClipType::audio) retired.erase(clip->audio.media);
        for (const auto& device : track.devices) keepSamples(keepSamples, *device->state);
    };
    keep(*after.master);
    for (const auto& track : after.tracks) {
        if (retired.empty()) return;
        keep(*track);
    }
    std::erase_if(after.media, [&](const Media& media) { return retired.contains(media.id); });
}

// A frozen render precedes the fader. Mixer changes stay live. When its source is
// changed (also by linked clips or AI), resume the original devices in that same edit.
void invalidateRenders(const Project& before, Project& after) {
    const auto sameNodes = [](const auto& a, const auto& b) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](const auto& x, const auto& y) { return x.same(y); });
    };
    for (auto& ref : after.tracks) {
        if (!ref->frozenMedia) continue;
        const auto* old = before.findTrack(ref->id);
        if (!old || old->frozenMedia != ref->frozenMedia) continue;
        const auto sameTempo = [](const TempoPoint& x, const TempoPoint& y) { return x.pos == y.pos && x.bpm == y.bpm && x.ramp == y.ramp; };
        const bool changed = after.swing != before.swing || !std::equal(after.tempo.begin(), after.tempo.end(), before.tempo.begin(), before.tempo.end(), sameTempo)
            || !sameNodes(ref->clips, old->clips) || !sameNodes(ref->devices, old->devices);
        const auto deviceLanesChanged = [](const Track& a, const Track& b) {
            for (const auto& lane : a.automation)
                if (lane->target.device && std::none_of(b.automation.begin(), b.automation.end(), [&](const auto& other) { return lane.same(other); })) return true;
            return false;
        };
        if (changed || ref->armed || deviceLanesChanged(*ref, *old) || deviceLanesChanged(*old, *ref)) ref.edit().frozenMedia = {};
    }
}

double nowSeconds() {
    return std::chrono::duration<double>(std::chrono::system_clock::now().time_since_epoch()).count();
}
}  // namespace

Document::Document() : Document(Project::createEmpty()) {}

Document::Document(Project initial) {
    initial.normalise();
    current_ = std::make_shared<const Project>(std::move(initial));
}

ProjectPtr Document::snapshot() const {
    const std::lock_guard<std::mutex> lock(mutex_);
    return current_;
}

void Document::setCurrent(ProjectPtr next, DocumentChange::Kind kind, std::string label, Actor actor) {
    DocumentChange change;
    change.kind = kind;
    change.before = current_;
    change.after = next;
    change.label = std::move(label);
    change.actor = std::move(actor);
    {
        const std::lock_guard<std::mutex> lock(mutex_);
        current_ = std::move(next);
        ++revision_;
    }
    changed(change);
}

Result<void> Document::edit(const EditInfo& info, const std::function<Result<void>(Project&)>& fn) {
    const ProjectPtr before = current_;
    Project copy = *before;
    if (auto r = fn(copy); !r) return r;
    invalidateRenders(*before, copy);
    copy.normalise();
    discardRetiredRenders(*before, copy);
    auto after = std::make_shared<const Project>(std::move(copy));
    if (info.undoable && groupDepth_ == 0) pushHistory(info, before, after);
    setCurrent(std::move(after), DocumentChange::Kind::edit, info.label, info.actor);
    return {};
}

void Document::pushHistory(const EditInfo& info, ProjectPtr before, ProjectPtr after) {
    history_.resize(position_);
    if (!info.mergeKey.empty() && !history_.empty()) {
        auto& last = history_.back();
        if (last.mergeKey == info.mergeKey && last.actor == info.actor) {
            last.after = std::move(after);
            last.time = nowSeconds();
            return;
        }
    }
    history_.push_back({nextEntry_++, info.label, info.actor, nowSeconds(), std::move(before), std::move(after), info.mergeKey});
    if (history_.size() > kMaxHistory) {
        baseEntry_ = history_.front().id;
        history_.erase(history_.begin());
    }
    position_ = history_.size();
}

void Document::beginGroup(EditInfo info) {
    if (groupDepth_++ == 0) {
        groupInfo_ = std::move(info);
        groupStart_ = current_;
    }
}

void Document::endGroup() {
    if (groupDepth_ == 0 || --groupDepth_ > 0) return;
    if (groupStart_ != current_) {
        endGesture();
        pushHistory(*groupInfo_, groupStart_, current_);
    }
    groupInfo_.reset();
    groupStart_.reset();
}

void Document::cancelGroup() {
    if (groupDepth_ == 0) return;
    groupDepth_ = 0;
    const auto start = std::move(groupStart_);
    const auto info = *groupInfo_;
    groupInfo_.reset();
    groupStart_.reset();
    if (start != current_) setCurrent(start, DocumentChange::Kind::undo, info.label, info.actor);
}

void Document::endGesture() {
    if (!history_.empty()) history_.back().mergeKey.clear();
}

bool Document::undo() {
    if (!canUndo() || groupDepth_ > 0) return false;
    endGesture();
    const auto entry = history_[--position_];
    Project p = *entry.before;
    carrySessionState(*current_, p);
    setCurrent(std::make_shared<const Project>(std::move(p)), DocumentChange::Kind::undo, entry.label, entry.actor);
    return true;
}

bool Document::redo() {
    if (!canRedo() || groupDepth_ > 0) return false;
    const auto entry = history_[position_++];
    Project p = *entry.after;
    carrySessionState(*current_, p);
    setCurrent(std::make_shared<const Project>(std::move(p)), DocumentChange::Kind::redo, entry.label, entry.actor);
    return true;
}

bool Document::jumpTo(std::uint64_t id) {
    std::size_t target = 0;
    if (id != 0) {
        const auto it = std::find_if(history_.begin(), history_.end(), [&](const auto& e) { return e.id == id; });
        if (it == history_.end()) return false;
        target = static_cast<std::size_t>(it - history_.begin()) + 1;
    }
    while (position_ > target)
        if (!undo()) return false;
    while (position_ < target)
        if (!redo()) return false;
    return true;
}

void Document::load(Project p, Actor actor) {
    p.normalise();
    history_.clear();
    position_ = 0;
    savedEntry_ = baseEntry_ = 0;
    groupDepth_ = 0;
    groupInfo_.reset();
    groupStart_.reset();
    auto next = std::make_shared<const Project>(std::move(p));
    setCurrent(std::move(next), DocumentChange::Kind::load, "Open song", std::move(actor));
}

void carrySessionState(const Project& from, Project& to) {
    to.loop = from.loop;
    to.viewState = from.viewState;
    // Ids handed out since then must never be reused, even though the objects are gone.
    to.nextId = std::max(to.nextId, from.nextId);
    const auto carry = [&](Cow<Track>& ref) {
        const Track* src = from.findTrack(ref->id);
        if (!src || src == &*ref) return;
        if (src->armed == ref->armed && src->monitor == ref->monitor && src->folded == ref->folded && src->height == ref->height) return;
        Track& t = ref.edit();
        t.armed = src->armed;
        t.monitor = src->monitor;
        t.folded = src->folded;
        t.height = src->height;
    };
    for (auto& ref : to.tracks) carry(ref);
    carry(to.master);
}

}  // namespace bitlody
