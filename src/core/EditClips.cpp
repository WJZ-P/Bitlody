// Editing operations on clips. The overlap rule is clearBelow(), behind makeRoom().
#include "core/Edit.h"
#include "core/AudioTime.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <map>
#include <unordered_set>
#include <utility>

namespace bitlody::edit {

namespace {

bool clipOrder(const Cow<Clip>& a, const Cow<Clip>& b) noexcept {
    return a->start < b->start || (a->start == b->start && a->id < b->id);
}

std::string quoted(const Clip& c) { return c.name.empty() ? c.id.str() : c.id.str() + " \"" + c.name + "\""; }

bool loops(const Clip& c) noexcept { return c.loop && c.loopLength > 0; }

// ------------------------------------------------------------------------------------------ checks
Result<void> checkHolds(const Track& t, ClipType type) {
    if (t.type == (type == ClipType::midi ? TrackType::instrument : TrackType::audio)) return {};
    return makeError("wrong_type", t.id.str() + " \"" + t.name + "\" (" + toString(t.type) + " track) cannot hold " + (type == ClipType::midi ? "MIDI" : "audio") + " clips.",
                     "MIDI clips go on instrument tracks, audio clips on audio tracks.");
}

Result<void> checkSpan(Tick start, Tick length) {
    if (start < 0) return makeError("out_of_range", "A clip cannot start before the song (beat " + beatsText(start) + ").");
    if (length < 1) return makeError("invalid_params", "A clip needs a length above 0.");
    if (start > kMaxPosition || length > kMaxPosition - start) return makeError("out_of_range", "The clip would end behind beat " + beatsText(kMaxPosition) + ", the longest possible song.");
    return {};
}

Result<void> checkNotEmpty(const std::vector<ClipId>& ids) {
    if (ids.empty()) return makeError("invalid_params", "No clips were given.");
    return {};
}

// -------------------------------------------------------------------------------------- audio time
bool followsTempo(const AudioContent& a) noexcept { return a.stretch != StretchMode::off && a.bpm > 0.0; }

// Seconds of the file that are played between two song positions; negative when `to` is the earlier one.
double sourceBetween(const TempoMap& tempo, const AudioContent& a, Tick from, Tick to) noexcept {
    if (followsTempo(a)) return ticksToBeats(to - from) * 60.0 / a.bpm;
    return tempo.ticksToSeconds(static_cast<double>(to)) - tempo.ticksToSeconds(static_cast<double>(from));
}

// Song position where `seconds` of the file have been played since `from`.
double positionAfter(const TempoMap& tempo, const AudioContent& a, Tick from, double seconds) noexcept {
    if (followsTempo(a)) return static_cast<double>(from) + seconds * a.bpm / 60.0 * static_cast<double>(kTicksPerBeat);
    return tempo.secondsToTicks(tempo.ticksToSeconds(static_cast<double>(from)) + seconds);
}

Tick lengthFor(const TempoMap& tempo, const AudioContent& a, Tick start, double seconds) noexcept {
    const double end = std::min(positionAfter(tempo, a, start, seconds), static_cast<double>(kMaxPosition));
    return std::max<Tick>(1, static_cast<Tick>(std::llround(end)) - start);
}

void limitFades(Clip& c) noexcept {
    c.audio.fadeIn = std::clamp<Tick>(c.audio.fadeIn, 0, c.length);
    c.audio.fadeOut = std::clamp<Tick>(c.audio.fadeOut, 0, c.length - c.audio.fadeIn);
}

// ---------------------------------------------------------------------------------------- geometry
// Makes the clip a window onto [start, end) without moving its content in the song. The caller makes sure
// that the content reaches back to `start`.
void reframe(Clip& c, const TempoMap& tempo, Tick start, Tick end) noexcept {
    if (c.type == ClipType::midi || mappedAudio(c)) {
        const Tick offset = c.offset + (start - c.start);
        // Keep the original tempo reference when a recording is split in a later pass.
        c.offset = loops(c) && (c.type == ClipType::midi || offset < 0) ? floorMod(offset, c.loopLength) : std::max<Tick>(0, offset);
    } else if (start != c.start) {
        const double played = sourceBetween(tempo, c.audio, c.start, start);
        c.audio.offsetSeconds = std::max(0.0, c.audio.offsetSeconds + (c.audio.reversed ? -played : played));
    }
    c.start = start;
    c.length = end - start;
    limitFades(c);
}

// The earliest song position to which the start of a clip can be pulled out.
Tick earliestStart(const Project& p, const TempoMap& tempo, const Clip& c) {
    if (loops(c)) return 0;
    if (c.type == ClipType::midi || mappedAudio(c)) return std::max<Tick>(0, c.start - c.offset);
    const Media* media = p.findMedia(c.audio.media);
    const double available = !c.audio.reversed ? c.audio.offsetSeconds : media ? media->seconds() - c.audio.offsetSeconds : 0.0;
    if (available <= 0.0) return c.start;
    // Rounded so that the start never lies before the file, except for rounding errors of the division.
    const Tick limit = static_cast<Tick>(std::ceil(positionAfter(tempo, c.audio, c.start, -available) - 1.0e-6));
    return std::clamp<Tick>(limit, 0, c.start);
}

// The clip at another position. Unstretched audio keeps its duration under the tempo there.
Clip movedTo(const TempoMap& tempo, const Clip& clip, Tick start) {
    Clip c = clip;
    c.start = std::max<Tick>(0, start);
    if (c.type == ClipType::audio && !mappedAudio(c) && !followsTempo(c.audio)) {
        c.length = lengthFor(tempo, c.audio, c.start, sourceBetween(tempo, c.audio, clip.start, clip.end()));
        limitFades(c);
    }
    return c;
}

// ------------------------------------------------------------------------------------ on the track
Cow<Track>& trackRef(Project& p, TrackId id) { return p.tracks[static_cast<std::size_t>(p.trackIndex(id))]; }

void clearBelow(Project& p, const TempoMap& tempo, Cow<Track>& track, Tick start, Tick end, const std::vector<ClipId>& keep) {
    const auto spared = [&](const Cow<Clip>& c) { return c->end() <= start || c->start >= end || std::find(keep.begin(), keep.end(), c->id) != keep.end(); };
    if (std::all_of(track->clips.begin(), track->clips.end(), spared)) return;

    std::vector<Cow<Clip>> result;
    result.reserve(track->clips.size() + 1);
    for (const auto& below : track->clips) {
        if (spared(below)) {
            result.push_back(below);
            continue;
        }
        const bool left = below->start < start, right = below->end() > end;
        if (left) result.emplace_back(clipWindow(tempo, *below, below->start, start));
        if (right) {
            Clip rest = clipWindow(tempo, *below, end, below->end());
            if (left) renewIds(p, rest);
            result.emplace_back(std::move(rest));
        }
    }
    std::sort(result.begin(), result.end(), clipOrder);
    track.edit().clips = std::move(result);
}

// Puts a finished clip on a track, and everything below it gives way.
void put(Project& p, const TempoMap& tempo, Cow<Track>& track, Clip clip) {
    clearBelow(p, tempo, track, clip.start, clip.end(), {});
    auto& clips = track.edit().clips;
    Cow<Clip> ref(std::move(clip));
    clips.insert(std::upper_bound(clips.begin(), clips.end(), ref, clipOrder), std::move(ref));
}

void takeAway(Project& p, const std::unordered_set<ClipId>& ids) {
    const auto listed = [&](const Cow<Clip>& c) { return ids.count(c->id) != 0; };
    for (auto& t : p.tracks) {
        if (std::none_of(t->clips.begin(), t->clips.end(), listed)) continue;
        auto& clips = t.edit().clips;
        clips.erase(std::remove_if(clips.begin(), clips.end(), listed), clips.end());
    }
}

// Where the free space behind a clip ends.
Tick nextStart(const Track& t, const Clip& c) noexcept {
    const auto next = std::upper_bound(t.clips.begin(), t.clips.end(), c.start, [](Tick start, const Cow<Clip>& other) { return start < other->start; });
    return next == t.clips.end() ? kMaxPosition : (*next)->start;
}

// What MIDI clips of one track play one after the other, as the content of a single clip in their place: loops
// written out, hidden notes gone. Notes that need a new id lose theirs: repeats, and notes that linked clips go
// on using. What is muted stays silent, unless all of the clips are.
MidiContent flattened(const std::vector<Clip>& parts) {
    const Tick start = parts.front().start, end = parts.back().end();
    const bool allMuted = std::all_of(parts.begin(), parts.end(), [](const Clip& c) { return c.muted; });
    MidiContent out;
    std::vector<const Clip*> heard;
    for (const Clip& c : parts) {
        const bool silent = c.muted && !allMuted;
        if (!silent) heard.push_back(&c);
        std::unordered_set<NoteId> used;
        visitClipNotes(c, [&](const Note& n, Tick pos, Tick length) {
            Note note = n;
            note.start = pos - start;
            note.length = length;
            note.muted = n.muted || silent;
            if (c.linkGroup != 0 || !used.insert(n.id).second) note.id = {};
            out.notes.push_back(note);
        });
    }
    for (const auto& c : playedControls(heard))
        if (c.pos < end) out.controls.push_back({c.pos - start, c.kind, c.value});
    return out;
}

// Checks targets and fills in the tracks that were left out.
Result<std::vector<ClipTarget>> resolved(const Project& p, std::vector<ClipTarget> targets) {
    if (targets.empty()) return makeError("invalid_params", "No clips were given.");
    for (auto& t : targets) {
        const Track* owner = nullptr;
        const auto clip = requireClip(p, t.clip, &owner);
        if (!clip) return clip.error();
        if (!t.track) t.track = owner->id;
        const auto track = requireTrack(p, t.track);
        if (!track) return track.error();
        if (const auto r = checkHolds(**track, (*clip)->type); !r) return r.error();
        t.start = std::max<Tick>(0, t.start);
        if (const auto r = checkSpan(t.start, (*clip)->length); !r) return r.error();
    }
    return targets;
}

}  // namespace

void renewIds(Project& p, Clip& c) {
    c.id = p.makeId<ClipId>();
    if (c.type == ClipType::midi && c.linkGroup == 0 && !c.midi->notes.empty())
        for (auto& n : c.midi.edit().notes) n.id = p.makeId<NoteId>();
}

// ----------------------------------------------------------------------------------- overlap rule
Clip clipWindow(const TempoMap& tempo, const Clip& clip, Tick start, Tick end) {
    start = std::clamp(start, clip.start, clip.end() - 1);
    end = std::clamp(end, start + 1, clip.end());
    Clip c = clip;
    // A fade is cut together with the clip: its inner end stays where it was.
    c.audio.fadeIn = std::max<Tick>(0, clip.audio.fadeIn - (start - clip.start));
    c.audio.fadeOut = std::max<Tick>(0, clip.audio.fadeOut - (clip.end() - end));
    reframe(c, tempo, start, end);
    return c;
}

Result<void> makeRoom(Project& p, TrackId id, Tick start, Tick end, const std::vector<ClipId>& keep) {
    const auto track = requireTrack(p, id);
    if (!track) return track.error();
    if (end <= start) return makeError("invalid_params", "The end of the range must lie behind its start.");
    if ((*track)->type == TrackType::master) return {};
    clearBelow(p, TempoMap(p), trackRef(p, id), start, end, keep);
    return {};
}

// ----------------------------------------------------------------------------------------- adding
Result<ClipId> placeClip(Project& p, TrackId id, Clip clip) {
    const auto track = requireTrack(p, id);
    if (!track) return track.error();
    if (const auto r = checkHolds(**track, clip.type); !r) return r.error();
    if (const auto r = checkSpan(clip.start, clip.length); !r) return r.error();
    if (clip.type == ClipType::audio)
        if (const auto media = requireMedia(p, clip.audio.media); !media) return media.error();
    clip.offset = std::clamp<Tick>(clip.offset, 0, kMaxPosition);
    clip.loopLength = std::clamp<Tick>(clip.loopLength, 0, kMaxPosition);
    clip.loop = loops(clip);
    clip.linkGroup = 0;
    clip.audio.offsetSeconds = std::max(0.0, clip.audio.offsetSeconds);
    limitFades(clip);

    renewIds(p, clip);
    const ClipId result = clip.id;
    const bool hasContent = !clip.midi->notes.empty() || !clip.midi->controls.empty();
    put(p, TempoMap(p), trackRef(p, id), std::move(clip));
    if (hasContent) p.editMidi(result, [](MidiContent&) {});     // sorts and limits what comes from outside
    return result;
}

Result<ClipId> addMidiClip(Project& p, TrackId track, Tick start, Tick length, std::string name) {
    Clip c;
    c.start = start;
    c.length = length;
    c.name = std::move(name);
    return placeClip(p, track, std::move(c));
}

Tick naturalLength(const TempoMap& tempo, const Media& media, const AudioContent& audio, Tick start) {
    const double seconds = audio.reversed ? audio.offsetSeconds : media.seconds() - audio.offsetSeconds;
    return seconds > 0.0 ? lengthFor(tempo, audio, start, seconds) : 0;
}

Result<ClipId> addAudioClip(Project& p, TrackId track, const NewAudioClip& options) {
    const auto owner = requireTrack(p, track);
    if (!owner) return owner.error();
    if (const auto r = checkHolds(**owner, ClipType::audio); !r) return r.error();
    const auto media = requireMedia(p, options.media);
    if (!media) return media.error();
    if (!std::isfinite(options.offsetSeconds) || !std::isfinite(options.bpm) || !std::isfinite(options.gainDb)) return makeError("invalid_params", "Offset, tempo and gain must be numbers.");

    Clip c;
    c.type = ClipType::audio;
    c.name = options.name.empty() ? (*media)->name : options.name;
    c.start = options.start;
    c.audio.media = options.media;
    c.audio.offsetSeconds = std::max(0.0, options.offsetSeconds);
    c.audio.gainDb = std::clamp(options.gainDb, kSilenceDb, 24.0);
    const double bpm = options.bpm > 0.0 ? options.bpm : (*media)->bpm;
    c.audio.bpm = bpm > 0.0 ? std::clamp(bpm, 10.0, 999.0) : 0.0;
    c.audio.stretch = options.stretch.value_or(bpm > 0.0 ? StretchMode::stretch : StretchMode::off);
    if (c.audio.stretch != StretchMode::off && bpm <= 0.0) return makeError("invalid_params", "The tempo of \"" + (*media)->name + "\" is unknown, so it cannot follow the song.", "Give the tempo of the file as bpm, or use the stretch mode off.");
    if (const auto r = checkSpan(c.start, 1); !r) return r.error();
    c.length = options.length > 0 ? options.length : naturalLength(TempoMap(p), **media, c.audio, c.start);
    if (c.length == 0) return makeError("out_of_range", "\"" + (*media)->name + "\" is only " + numberText((*media)->seconds(), 3) + " s long, there is nothing to hear from " + numberText(c.audio.offsetSeconds, 3) + " s on.", "Use a smaller offset.");
    return placeClip(p, track, std::move(c));
}

// ------------------------------------------------------------------------------- moving and copying
Result<std::vector<ClipTarget>> shiftedTargets(const Project& p, const std::vector<ClipId>& ids, Tick ticks, int rows) {
    if (const auto r = checkNotEmpty(ids); !r) return r.error();
    std::vector<ClipTarget> targets;
    std::unordered_set<ClipId> seen;
    Tick first = kMaxPosition;
    for (const ClipId id : ids) {
        const Track* owner = nullptr;
        const auto clip = requireClip(p, id, &owner);
        if (!clip) return clip.error();
        if (!seen.insert(id).second) continue;
        TrackId track = owner->id;
        if (rows != 0) {
            const int row = p.trackIndex(owner->id) + rows;
            if (row < 0 || row >= static_cast<int>(p.tracks.size())) return makeError("out_of_range", "There is no track " + std::to_string(std::abs(rows)) + (rows < 0 ? " above \"" : " below \"") + owner->name + "\".");
            const Track& target = *p.tracks[static_cast<std::size_t>(row)];
            if (const auto r = checkHolds(target, (*clip)->type); !r) return r.error();
            track = target.id;
        }
        first = std::min(first, (*clip)->start);
        targets.push_back({id, track, (*clip)->start});
    }
    const Tick shift = std::clamp(ticks, -first, kMaxPosition);
    for (auto& t : targets) t.start += shift;
    return targets;
}

Result<void> moveClips(Project& p, const std::vector<ClipTarget>& wanted) {
    const auto targets = resolved(p, wanted);
    if (!targets) return targets.error();
    std::unordered_set<ClipId> ids;
    for (const auto& t : *targets)
        if (!ids.insert(t.clip).second) return makeError("invalid_params", "Clip " + t.clip.str() + " is listed twice.", "Give one target per clip, or copy the clip.");

    const TempoMap tempo(p);
    std::vector<Clip> moved;
    for (const auto& t : *targets) moved.push_back(movedTo(tempo, *p.findClip(t.clip), t.start));
    takeAway(p, ids);
    for (std::size_t i = 0; i < moved.size(); ++i) put(p, tempo, trackRef(p, (*targets)[i].track), std::move(moved[i]));
    return {};
}

Result<std::vector<ClipId>> copyClips(Project& p, const std::vector<ClipTarget>& wanted, bool linked) {
    const auto targets = resolved(p, wanted);
    if (!targets) return targets.error();

    const TempoMap tempo(p);
    std::vector<Clip> copies;
    std::vector<ClipId> ids;
    for (const auto& t : *targets) {
        if (linked)
            if (const Clip* source = p.findClip(t.clip); source->type == ClipType::midi && source->linkGroup == 0) {
                const std::uint32_t group = p.nextId++;
                p.editClip(t.clip)->linkGroup = group;
            }
        Clip c = movedTo(tempo, *p.findClip(t.clip), t.start);
        if (!linked) c.linkGroup = 0;
        renewIds(p, c);
        ids.push_back(c.id);
        copies.push_back(std::move(c));
    }
    for (std::size_t i = 0; i < copies.size(); ++i) put(p, tempo, trackRef(p, (*targets)[i].track), std::move(copies[i]));
    return ids;
}

Result<void> removeClips(Project& p, const std::vector<ClipId>& ids) {
    if (const auto r = checkNotEmpty(ids); !r) return r;
    for (const ClipId id : ids)
        if (const auto clip = requireClip(p, id); !clip) return clip.error();
    takeAway(p, std::unordered_set<ClipId>(ids.begin(), ids.end()));
    return {};
}

// ----------------------------------------------------------------------------- cutting and resizing
Result<ClipId> splitClip(Project& p, ClipId id, Tick at) {
    const Track* owner = nullptr;
    const auto clip = requireClip(p, id, &owner);
    if (!clip) return clip.error();
    const Clip whole = **clip;
    if (at <= whole.start || at >= whole.end())
        return makeError("out_of_range", "Clip " + quoted(whole) + " cannot be split at beat " + beatsText(at) + ".", "It goes from beat " + beatsText(whole.start) + " to " + beatsText(whole.end()) + "; choose a position between them.");

    const TempoMap tempo(p);
    Clip right = clipWindow(tempo, whole, at, whole.end());
    renewIds(p, right);
    const ClipId result = right.id;
    auto& clips = trackRef(p, owner->id).edit().clips;
    const auto it = std::find_if(clips.begin(), clips.end(), [&](const auto& c) { return c->id == id; });
    *it = Cow<Clip>(clipWindow(tempo, whole, whole.start, at));
    clips.insert(it + 1, Cow<Clip>(std::move(right)));
    return result;
}

Result<Tick> resizeClip(Project& p, ClipId id, Edge edge, Tick position) {
    const Track* owner = nullptr;
    const auto clip = requireClip(p, id, &owner);
    if (!clip) return clip.error();

    const TempoMap tempo(p);
    Clip c = **clip;
    const Tick shortest = std::min(c.length, kShortest);
    if (edge == Edge::start) {
        position = std::clamp(position, earliestStart(p, tempo, c), c.end() - shortest);
        reframe(c, tempo, position, c.end());
    } else {
        position = std::clamp(position, c.start + shortest, std::max(kMaxPosition, c.end()));
        reframe(c, tempo, c.start, position);
    }
    auto& track = trackRef(p, owner->id);
    clearBelow(p, tempo, track, c.start, c.end(), {id});
    *p.editClip(id) = std::move(c);
    if (!std::is_sorted(track->clips.begin(), track->clips.end(), clipOrder)) {
        auto& clips = track.edit().clips;
        std::sort(clips.begin(), clips.end(), clipOrder);
    }
    return position;
}

// ------------------------------------------------------------------------------ MIDI clip contents
std::vector<ControlPoint> playedControls(const std::vector<const Clip*>& clips) {
    std::vector<ControlPoint> sent;
    std::vector<int> moved;                             // the kinds that the clip before has used
    const auto has = [](const std::vector<int>& kinds, int kind) { return std::find(kinds.begin(), kinds.end(), kind) != kinds.end(); };
    for (const Clip* clip : clips) {
        const auto& controls = clip->midi->controls;
        std::vector<int> kinds;
        for (const auto& c : controls)
            if (!isParameterMessage(c.kind) && !has(kinds, c.kind)) kinds.push_back(c.kind);
        for (const int kind : moved)
            if (!has(kinds, kind)) sent.push_back({clip->start, kind, neutralValue(kind)});

        // The same windows as in visitClipNotes().
        const bool looping = loops(*clip);
        const Tick span = looping ? clip->loopLength : clip->offset + clip->length;
        const Tick firstOffset = looping ? floorMod(clip->offset, span) : clip->offset;
        for (Tick base = clip->start - firstOffset; base < clip->end() && !controls.empty(); base += span) {
            const Tick from = std::max(clip->start, base), to = std::min(clip->end(), base + span);
            for (const int kind : kinds) sent.push_back({from, kind, neutralValue(kind)});     // unless there is something in force
            for (const auto& c : controlsInForce(controls, from - base)) sent.push_back({from, c.kind, c.value});
            for (const auto& c : controls)
                if (base + c.pos > from && base + c.pos < to) sent.push_back({base + c.pos, c.kind, c.value});
            if (!looping) break;
        }
        for (const int kind : kinds)
            if (isPedal(kind)) sent.push_back({clip->end(), kind, 0});
        moved = std::move(kinds);
    }

    // The last value of a kind at one position counts, and only when it is a new one.
    std::map<std::pair<Tick, int>, std::size_t> last;
    std::stable_sort(sent.begin(), sent.end(), [](const ControlPoint& a, const ControlPoint& b) { return a.pos < b.pos; });
    for (std::size_t i = 0; i < sent.size(); ++i) last[{sent[i].pos, sent[i].kind}] = i;
    std::map<int, int> values;
    std::vector<ControlPoint> out;
    for (std::size_t i = 0; i < sent.size(); ++i) {
        const ControlPoint& c = sent[i];
        int& value = values.try_emplace(c.kind, neutralValue(c.kind)).first->second;
        if (!isParameterMessage(c.kind) && (value == c.value || last.at({c.pos, c.kind}) != i)) continue;
        value = c.value;
        out.push_back(c);
    }
    return out;
}

Result<void> setClipLoop(Project& p, ClipId id, bool loop, Tick length) {
    const auto clip = requireClip(p, id);
    if (!clip) return clip.error();
    if (length < 0 || length > kMaxPosition) return makeError("out_of_range", "The loop length must be between 0 and " + beatsText(kMaxPosition) + " beats.");
    if ((*clip)->type == ClipType::audio) {
        Clip& c = *p.editClip(id);
        if (!loop && loops(c)) c.offset = floorMod(c.offset, c.loopLength);
        c.loop = loop;
        if (loop) {
            if (length > 0) c.loopLength = std::max(length, kShortest);
            else if (c.loopLength <= 0) c.loopLength = c.length + c.offset;
        }
        return {};
    }

    Clip& c = *p.editClip(id);
    c.loop = loop;
    if (!loop) return {};
    if (length > 0) {
        c.loopLength = std::max(length, kShortest);
    } else if (c.loopLength <= 0) {
        if (c.offset > 0 && !isLinked(p, c)) {
            // Loops always start at content position 0, so what is visible now has to move there.
            c.loop = false;
            c.linkGroup = 0;
            c.midi = Cow<MidiContent>(flattened({c}));
            c.offset = 0;
            c.loop = true;
        }
        c.loopLength = c.offset + c.length;
    }
    c.offset = floorMod(c.offset, c.loopLength);
    return {};
}

Result<void> setAudioWarp(Project& p, ClipId id, std::vector<AudioAnchor> points) {
    const auto clip = requireClip(p, id);
    if (!clip) return clip.error();
    const Clip& c = **clip;
    if (c.type != ClipType::audio) return makeError("wrong_type", "Time anchors require an audio clip.");
    if (!points.empty()) {
        const Tick end = loops(c) ? c.loopLength : std::max(c.offset + c.length, c.audio.warp.empty() ? Tick{} : c.audio.warp.back().at);
        points.push_back({end, end});
        if (!validAudioWarp(points))
            return makeError("out_of_range", "Keep time anchors strictly increasing in both directions, inside the clip or loop, at 1/8 to 8 times the original speed.", "Use up to 1024 points, without the fixed start and end.");
    }
    p.editClip(id)->audio.warp = std::move(points);
    return {};
}

Result<ClipId> joinClips(Project& p, const std::vector<ClipId>& ids) {
    if (const auto r = checkNotEmpty(ids); !r) return r.error();
    const Track* track = nullptr;
    std::unordered_set<ClipId> joined;
    for (const ClipId id : ids) {
        const Track* owner = nullptr;
        const auto clip = requireClip(p, id, &owner);
        if (!clip) return clip.error();
        if ((*clip)->type != ClipType::midi) return makeError("wrong_type", "Clip " + quoted(**clip) + " is an audio clip; only MIDI clips can be joined.");
        if (track && track != owner) return makeError("not_possible", "The clips are on different tracks (\"" + track->name + "\" and \"" + owner->name + "\").", "Move them to one track first.");
        track = owner;
        joined.insert(id);
    }

    std::vector<Clip> parts;            // in song order, as the track keeps them
    for (const auto& c : track->clips)
        if (joined.count(c->id) != 0) parts.push_back(*c);
    const Tick start = parts.front().start, end = parts.back().end();
    for (const auto& c : track->clips)
        if (joined.count(c->id) == 0 && c->start < end && c->end() > start)
            return makeError("not_possible", "Clip " + quoted(*c) + " lies between the clips to join.", "Include it, or move it away first.");

    Clip result = parts.front();
    result.muted = std::all_of(parts.begin(), parts.end(), [](const Clip& c) { return c.muted; });
    result.length = end - start;
    result.offset = 0;
    result.loop = false;
    result.loopLength = 0;
    result.linkGroup = 0;
    result.midi = Cow<MidiContent>(flattened(parts));
    const ClipId id = result.id;
    const TrackId owner = track->id;
    takeAway(p, joined);
    put(p, TempoMap(p), trackRef(p, owner), std::move(result));
    p.editMidi(id, [](MidiContent&) {});         // sorts and hands out the missing ids
    return id;
}

Result<void> makeUnique(Project& p, const std::vector<ClipId>& ids) {
    if (const auto r = checkNotEmpty(ids); !r) return r;
    for (const ClipId id : ids)
        if (const auto clip = requireClip(p, id); !clip) return clip.error();
    for (const ClipId id : ids) {
        if (p.findClip(id)->linkGroup == 0) continue;
        Clip& c = *p.editClip(id);
        c.linkGroup = 0;
        for (auto& n : c.midi.edit().notes) n.id = p.makeId<NoteId>();
    }
    return {};
}

bool isLinked(const Project& p, const Clip& clip) noexcept {
    if (clip.linkGroup == 0) return false;
    for (const auto& t : p.tracks)
        for (const auto& c : t->clips)
            if (c->linkGroup == clip.linkGroup && c->id != clip.id) return true;
    return false;
}

// -------------------------------------------------------------------------------------- properties
namespace {

Result<void> changeAudio(const Project& p, const TempoMap& tempo, const Track& track, Clip& c, const ClipChanges& changes) {
    AudioContent& a = c.audio;
    const Media* media = p.findMedia(a.media);
    if (changes.gainDb) a.gainDb = std::clamp(*changes.gainDb, kSilenceDb, 24.0);
    if (changes.semitones) a.semitones = std::clamp(*changes.semitones, -24.0, 24.0);

    if (changes.stretch || changes.bpm) {
        const double heard = sourceBetween(tempo, a, c.start, c.end());
        if (changes.stretch) a.stretch = *changes.stretch;
        if (changes.bpm) a.bpm = std::clamp(*changes.bpm, 10.0, 999.0);
        if (a.bpm <= 0.0 && media && media->bpm > 0.0) a.bpm = std::clamp(media->bpm, 10.0, 999.0);
        if (a.stretch != StretchMode::off && a.bpm <= 0.0) return makeError("invalid_params", "The tempo of the file in clip " + quoted(c) + " is unknown, so it cannot follow the song.", "Give the tempo of the file as bpm too.");
        c.length = std::min(lengthFor(tempo, a, c.start, heard), nextStart(track, c) - c.start);
    }
    if (changes.reversed && *changes.reversed != a.reversed) {
        // The same part of the file is heard, so its other end comes first now.
        const Tick end = loops(c) ? c.start - c.offset + c.loopLength : c.end();
        const double heard = sourceBetween(tempo, a, c.start - c.offset, end);
        const double first = a.reversed ? a.offsetSeconds - heard : a.offsetSeconds + heard;
        a.offsetSeconds = std::max(0.0, media ? std::min(first, media->seconds()) : first);
        a.reversed = *changes.reversed;
    }
    // The fade that is set gives way to the other one.
    if (changes.fadeIn) a.fadeIn = std::clamp<Tick>(*changes.fadeIn, 0, std::max<Tick>(0, c.length - (changes.fadeOut ? 0 : a.fadeOut)));
    if (changes.fadeOut) a.fadeOut = std::clamp<Tick>(*changes.fadeOut, 0, std::max<Tick>(0, c.length - a.fadeIn));
    limitFades(c);
    return {};
}

}  // namespace

Result<void> setClips(Project& p, const std::vector<ClipId>& ids, const ClipChanges& changes) {
    if (const auto r = checkNotEmpty(ids); !r) return r;
    for (const auto& number : {changes.gainDb, changes.semitones, changes.bpm})
        if (number && !std::isfinite(*number)) return makeError("invalid_params", "Gain, transposition and tempo must be numbers.");
    const bool audio = changes.gainDb || changes.semitones || changes.fadeIn || changes.fadeOut || changes.stretch || changes.bpm || changes.reversed;

    const TempoMap tempo(p);
    std::vector<Clip> updated;
    for (const ClipId id : ids) {
        const Track* owner = nullptr;
        const auto clip = requireClip(p, id, &owner);
        if (!clip) return clip.error();
        if (audio && (*clip)->type != ClipType::audio) return makeError("wrong_type", "Clip " + quoted(**clip) + " is a MIDI clip; gain, transposition, fades, stretching and reversing are for audio clips.", "For MIDI clips change the notes instead.");
        Clip c = **clip;
        if (changes.name) c.name = *changes.name;
        if (changes.color) c.color = std::clamp(*changes.color, -1, 15);
        if (changes.muted) c.muted = *changes.muted;
        if (audio)
            if (const auto r = changeAudio(p, tempo, *owner, c, changes); !r) return r;
        updated.push_back(std::move(c));
    }
    for (auto& c : updated) {
        const ClipId id = c.id;
        *p.editClip(id) = std::move(c);
    }
    return {};
}

// ------------------------------------------------------------------------------------ tempo changes
void keepAudioDurations(Project& p, const TempoMap& before) {
    const TempoMap now(p);
    for (auto& track : p.tracks)
        for (std::size_t i = 0; i < track->clips.size(); ++i) {
            const Clip& c = *track->clips[i];
            if (c.type != ClipType::audio || followsTempo(c.audio) || mappedAudio(c)) continue;
            const Tick wanted = lengthFor(now, c.audio, c.start, sourceBetween(before, c.audio, c.start, c.end()));
            const Tick length = std::max<Tick>(1, std::min(wanted, nextStart(*track, c) - c.start));
            if (length == c.length) continue;
            Clip& e = track.edit().clips[i].edit();
            e.length = length;
            limitFades(e);
        }
}

}  // namespace bitlody::edit
