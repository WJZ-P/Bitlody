#include "ui/arrange/ClipMath.h"

#include "core/TempoMap.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace bitlody::ui::arrange {

using edit::Edge;

Result<void> slipClip(Project& p, ClipId id, Tick by) {
    const auto found = edit::requireClip(p, id);
    if (!found) return found.error();
    const Clip clip = **found;
    if (clip.type == ClipType::midi) {
        const Tick offset = clip.offset - by;
        p.editClip(id)->offset = clip.loop && clip.loopLength > 0 ? floorMod(offset, clip.loopLength) : std::max<Tick>(0, offset);
        return {};
    }
    const TempoMap tempo(p);
    const AudioContent& a = clip.audio;
    const double seconds = a.stretch != StretchMode::off && a.bpm > 0.0
                               ? ticksToBeats(by) * 60.0 / a.bpm
                               : tempo.ticksToSeconds(static_cast<double>(clip.start + by)) - tempo.ticksToSeconds(static_cast<double>(clip.start));
    const Media* media = p.findMedia(a.media);
    const double wanted = a.offsetSeconds - (a.reversed ? -seconds : seconds);
    p.editClip(id)->audio.offsetSeconds = std::clamp(wanted, 0.0, media != nullptr ? media->seconds() : std::max(0.0, wanted));
    return {};
}

Result<void> stretchClip(Project& p, ClipId id, Edge edge, Tick position) {
    const Track* owner = nullptr;
    const auto found = edit::requireClip(p, id, &owner);
    if (!found) return found.error();
    const Clip clip = **found;
    const TrackId track = owner->id;
    const Tick start = edge == Edge::start ? std::clamp<Tick>(position, 0, clip.end() - edit::kShortest) : clip.start;
    const Tick end = edge == Edge::end ? std::max(position, clip.start + edit::kShortest) : clip.end();
    const double factor = static_cast<double>(end - start) / static_cast<double>(clip.length);

    if (clip.type == ClipType::audio) {
        const double was = clip.audio.stretch != StretchMode::off && clip.audio.bpm > 0.0 ? clip.audio.bpm : TempoMap(p).bpmAt(static_cast<double>(clip.start));
        if (auto r = edit::makeRoom(p, track, start, end, {id}); !r) return r;
        if (start != clip.start)
            if (auto r = edit::moveClips(p, {{id, {}, start}}); !r) return r;
        edit::ClipChanges changes;
        changes.stretch = clip.audio.stretch == StretchMode::repitch ? StretchMode::repitch : StretchMode::stretch;
        changes.bpm = std::clamp(was * factor, 10.0, 999.0);
        return edit::setClips(p, {id}, changes);
    }
    // Other clips with the same notes keep theirs.
    if (auto r = edit::makeUnique(p, {id}); !r) return r;
    if (auto r = edit::editNotes(p, id, [&](MidiContent& m) { return edit::stretchNotes(m, {}, factor, Tick{0}); }); !r) return r;
    if (auto r = edit::makeRoom(p, track, start, end, {id}); !r) return r;
    const auto scaled = [&](Tick t) { return static_cast<Tick>(std::llround(static_cast<double>(t) * factor)); };
    Clip& c = *p.editClip(id);
    c.start = start;
    c.length = end - start;
    c.offset = scaled(clip.offset);
    c.loopLength = scaled(clip.loopLength);
    return {};
}

Result<void> repeatClip(Project& p, ClipId id, Tick end) {
    const auto found = edit::requireClip(p, id);
    if (!found) return found.error();
    const Clip clip = **found;
    if (clip.type == ClipType::midi) {
        if (!clip.loop && end > clip.end())
            if (auto r = edit::setClipLoop(p, id, true); !r) return r;
        if (const auto r = edit::resizeClip(p, id, Edge::end, end); !r) return r.error();
        return {};
    }
    if (end <= clip.end()) {
        if (const auto r = edit::resizeClip(p, id, Edge::end, end); !r) return r.error();
        return {};
    }
    constexpr int kMost = 500;                      // a tiny clip and a far away pointer
    std::vector<edit::ClipTarget> targets;
    for (Tick at = clip.end(); at < end && static_cast<int>(targets.size()) < kMost; at += clip.length) targets.push_back({id, {}, at});
    // The copies must not cut what is behind the end, so the last one gets its length first.
    const Tick last = targets.back().start;
    targets.pop_back();
    if (!targets.empty())
        if (const auto r = edit::copyClips(p, targets); !r) return r.error();
    const Track* owner = nullptr;
    p.findClip(id, &owner);
    Clip rest = edit::clipWindow(TempoMap(p), clip, clip.start, clip.start + std::min(clip.length, end - last));
    rest.start = last;
    rest.audio.fadeOut = std::min(rest.audio.fadeOut, rest.length);
    if (const auto r = edit::placeClip(p, owner->id, std::move(rest)); !r) return r.error();
    return {};
}

Result<TrackId> trackLike(Project& p, TrackId source) {
    const auto copies = edit::duplicateTracks(p, {source});
    if (!copies) return copies.error();
    const TrackId id = copies->front();
    Track& t = *p.editTrack(id);
    t.clips.clear();
    t.automation.clear();
    t.armed = false;
    if (auto r = edit::moveTracks(p, {id}, -1); !r) return r.error();
    return id;
}

}  // namespace bitlody::ui::arrange
