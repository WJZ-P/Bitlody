// Prepare audio joins in a private mix. Never introduce overlaps into the user's track or
// rewrite any source file, even for a join of two differently trimmed parts of one recording.
#include "core/Edit.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <memory>
#include <unordered_set>
#include <utility>

namespace bitlody::edit {

Result<AudioJoin> planAudioJoin(const Project& p, const std::vector<ClipId>& ids, double crossfadeMs, bool keepCut) {
    if (!std::isfinite(crossfadeMs) || crossfadeMs < 0.0 || crossfadeMs > 5000.0)
        return makeError("out_of_range", "Choose a crossfade between 0 and 5000 ms.");
    const std::unordered_set<ClipId> wanted(ids.begin(), ids.end());
    if (wanted.size() < 2) return makeError("invalid_params", "Select at least two audio clips on the same track.");
    if (keepCut && (wanted.size() != 2 || crossfadeMs <= 0))
        return makeError("invalid_params", "To keep the cut, select two touching clips and choose a positive crossfade.");
    const Track* track = nullptr;
    for (const ClipId id : wanted) {
        const Track* owner = nullptr;
        const auto clip = requireClip(p, id, &owner);
        if (!clip) return clip.error();
        if ((*clip)->type != ClipType::audio || owner->type != TrackType::audio) return makeError("wrong_type", "Only audio clips can be joined this way.");
        if (track && owner != track) return makeError("not_possible", "Select audio clips from one track.");
        if (!p.findMedia((*clip)->audio.media)) return makeError("not_found", "The recording of " + id.str() + " is missing.");
        track = owner;
    }
    AudioJoin plan;
    plan.track = track->id;
    auto dry = std::make_shared<Project>(Project::createEmpty());
    dry->nextId = p.nextId;
    dry->tempo = p.tempo;
    dry->meters = p.meters;
    dry->media = p.media;
    Track takes;
    takes.id = track->id;
    takes.type = TrackType::audio;
    const TempoMap tempo(p);
    plan.muted = true;
    Tick originalEnd = 0;
    for (const auto& ref : track->clips) {
        if (!wanted.contains(ref->id)) {
            if (!takes.clips.empty() && takes.clips.size() < wanted.size())
                return makeError("not_possible", "There is an unselected clip between the selected clips.", "Select it as well, or move it first.");
            continue;
        }
        Clip part = *ref;
        plan.muted &= part.muted;
        if (takes.clips.empty()) {
            plan.start = part.start;
        } else {
            Clip& left = takes.clips.back().edit();
            if (originalEnd > ref->start) return makeError("not_possible", "Separate overlapping audio clips before joining them.");
            if (originalEnd == ref->start) {
                // Reuse the player's equal-power fades. Shift by exactly the shared interval,
                // keeping the outside fades and making room for the next boundary on a short take.
                const double boundary = static_cast<double>(left.end());
                const double before = tempo.secondsToTicks(tempo.ticksToSeconds(boundary) - crossfadeMs * 0.001);
                const Tick wantedTicks = crossfadeMs == 0.0 ? 0 : std::max<Tick>(1, static_cast<Tick>(std::llround(boundary - before)));
                const Tick overlap = std::min({wantedTicks, left.length / 2, part.length / 2, left.length - left.audio.fadeIn, part.length - part.audio.fadeOut});
                if (keepCut && overlap <= 0) return makeError("not_possible", "The existing fades leave no room for a crossfade.");
                part.start = left.end();
                if (overlap > 0) {
                    part.start -= overlap;
                    left.audio.fadeOut = part.audio.fadeIn = overlap;
                    if (keepCut) plan.cut = part.start + overlap / 2;
                }
            } else if (keepCut) {
                return makeError("not_possible", "Move the clips together before crossfading their boundary.");
            }
        }
        originalEnd = ref->end();
        plan.end = part.end();
        takes.clips.emplace_back(std::move(part));
    }
    if (plan.muted)
        for (auto& part : takes.clips) part.edit().muted = false;
    dry->tracks.emplace_back(std::move(takes));
    plan.dry = std::move(dry);
    return plan;
}

Result<std::vector<ClipId>> installAudioJoin(Project& p, const AudioJoin& plan, Media recording) {
    const Track* owner = p.findTrack(plan.track);
    if (!owner || !plan.dry || plan.dry->tracks.empty() || recording.frames <= 0 || recording.file.empty())
        return makeError("invalid_params", "The joined recording or its track is missing.");
    const auto& source = plan.dry->tracks.front()->clips;
    if (source.size() < 2) return makeError("invalid_params", "The join has no clips.");
    const auto first = std::find_if(owner->clips.begin(), owner->clips.end(), [&](const auto& c) { return c->id == source.front()->id; });
    if (first == owner->clips.end() || static_cast<std::size_t>(owner->clips.end() - first) < source.size()
        || !std::equal(source.begin(), source.end(), first, [](const auto& x, const auto& y) { return x->id == y->id; }))
        return makeError("conflict", "The selection changed while rendering.", "Select the audio clips again.");
    const auto index = first - owner->clips.begin();
    const TempoMap time(p);
    const auto existing = std::find_if(p.media.begin(), p.media.end(), [&](const Media& m) { return m.file == recording.file; });
    const MediaId id = existing != p.media.end() ? existing->id : p.makeId<MediaId>();
    if (existing == p.media.end()) {
        recording.id = id;
        p.media.push_back(std::move(recording));
    }
    auto& clips = p.editTrack(plan.track)->clips;
    const auto begin = clips.begin() + index;
    const int count = plan.cut > 0 ? 2 : 1;
    std::vector<ClipId> output;
    for (int i = 0; i < count; ++i) {
        Clip& clip = begin[i].edit();
        output.push_back(clip.id);
        clip.start = i == 0 ? plan.start : plan.cut;
        clip.length = (i + 1 == count ? plan.end : plan.cut) - clip.start;
        clip.loop = false;
        clip.loopLength = clip.offset = 0;
        clip.muted = plan.muted;
        clip.audio = {};
        clip.audio.media = id;
        clip.audio.offsetSeconds = time.ticksToSeconds(static_cast<double>(clip.start)) - time.ticksToSeconds(static_cast<double>(plan.start));
    }
    clips.erase(begin + count, begin + static_cast<std::ptrdiff_t>(source.size()));
    return output;
}

}  // namespace bitlody::edit
