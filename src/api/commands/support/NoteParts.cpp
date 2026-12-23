#include "api/commands/support/NoteParts.h"

#include "api/commands/support/Describe.h"
#include "api/commands/support/Sounds.h"
#include "music/Drums.h"
#include "music/Harmony.h"

#include <algorithm>
#include <unordered_set>

namespace bitlody::cmd {

namespace {

// Loops of an empty range still have to look somewhere.
constexpr Span kEverywhere{0, edit::kMaxPosition};

std::vector<std::string> filterItems(const Json& value) {
    std::vector<std::string> items;
    const auto split = [&](std::string_view text) {
        while (!text.empty()) {
            const auto end = std::min(text.find_first_of(", ;+"), text.size());
            if (const auto item = trimmed(text.substr(0, end)); !item.empty()) items.emplace_back(item);
            text.remove_prefix(std::min(end + 1, text.size()));
        }
    };
    if (value.is_string()) {
        // Drums have names of several words, too: "open hat".
        if (const auto& whole = value.get_ref<const std::string&>(); music::findDrum(whole)) return {whole};
        split(value.get_ref<const std::string&>());
    } else if (value.is_number()) {
        items.push_back(numberText(value.get<double>()));
    } else if (value.is_array()) {
        for (const auto& e : value) {
            const auto more = filterItems(e);
            items.insert(items.end(), more.begin(), more.end());
        }
    }
    return items;
}

// All clips that play the same notes as this one, itself included.
std::vector<ClipId> sharing(const Project& p, const Clip& clip) {
    auto ids = linkedClips(p, clip);
    ids.push_back(clip.id);
    return ids;
}

struct Candidate {
    ClipId clip;
    TrackId track;
};

Error nothingThere(const EditScope& s, const std::vector<Candidate>& looked, const Args& a, const NoteFilter& filter) {
    std::string where = looked.empty() ? std::string("There are no clips with notes") : "There are no notes" + (filter.empty() ? std::string() : " " + a["only"].dump());
    if (a.has("bars")) where += " in " + s.time().text(*s.time().range(a["bars"], "bars"));
    if (looked.size() == 1) where += " in " + clipName(*s.song.findClip(looked.front().clip));
    else if (a.has("track")) where += " on " + (a["track"].is_string() ? a.text("track") : a["track"].dump());
    return makeError("empty", where + ".", "notes_read shows what is there.");
}

}  // namespace

bool NoteFilter::accepts(const Note& n) const noexcept {
    return empty() || notes.count(n.id) != 0 || std::any_of(pitches.begin(), pitches.end(), [&](const auto& r) { return n.pitch >= r.first && n.pitch <= r.second; });
}

Result<NoteFilter> readNoteFilter(Session& session, const Json& value, const std::string& name) {
    NoteFilter f;
    for (const auto& item : filterItems(value)) {
        const std::string word = lowerCase(item);
        if (word == "selected" || word == "selection") {
            const auto& chosen = session.editor().notes;
            if (chosen.empty()) return makeError("empty", name + ": the user has not selected any notes.");
            f.notes.insert(chosen.begin(), chosen.end());
        } else if (const auto id = NoteId::parse(item)) {
            f.notes.insert(*id);
        } else if (const auto* drum = music::findDrum(item)) {
            f.pitches.emplace_back(drum->pitch, drum->pitch);
        } else if (const auto pitch = parseNoteName(item)) {
            f.pitches.emplace_back(*pitch, *pitch);
        } else {
            // "C2-C4", and "C-1-C4" with a negative octave
            bool isRange = false;
            for (auto dash = item.find('-', 1); dash != std::string::npos && !isRange; dash = item.find('-', dash + 1)) {
                const auto low = parseNoteName(std::string_view(item).substr(0, dash)), high = parseNoteName(std::string_view(item).substr(dash + 1));
                isRange = low && high;
                if (isRange) f.pitches.emplace_back(std::min(*low, *high), std::max(*low, *high));
            }
            if (!isRange) return makeError("invalid_params", name + ": \"" + shortened(item, 40) + "\" is no drum, pitch or note.", "Write drums (\"kick\", \"hat snare\"), pitches (\"F#3\"), a range (\"C2-C4\") or \"selected\".");
        }
    }
    if (f.empty()) return makeError("invalid_params", name + ": expected drums, pitches or note ids, got " + value.dump() + ".");
    return f;
}

int NoteTarget::count() const noexcept {
    int n = 0;
    for (const auto& p : parts) n += static_cast<int>(p.notes.size());
    return n;
}

edit::NoteIds heardIds(const Clip& clip, const Span& range, const NoteFilter& filter) {
    edit::NoteIds out;
    std::unordered_set<NoteId> seen;
    visitClipNotes(clip, [&](const Note& n, Tick start, Tick) {
        if (range.contains(start) && filter.accepts(n) && seen.insert(n.id).second) out.push_back(n.id);
    });
    return out;
}

Result<void> separate(EditScope& s, ClipId id, const Span& range, bool keepLoop) {
    const Clip clip = *s.song.findClip(id);         // a copy, joining replaces it
    std::vector<std::string> linked, done;
    for (const ClipId other : linkedClips(s.song, clip)) linked.push_back(other.str());
    const bool covered = range.start <= clip.start && range.end >= clip.end();
    if (clip.loop && clip.loopLength > 0 && !(keepLoop && covered)) {
        if (auto r = edit::joinClips(s.song, {id}); !r) return r.error();
        done.emplace_back("no longer loops, its repeats were written out");
    }
    if (!linked.empty()) {
        if (auto r = edit::makeUnique(s.song, {id}); !r) return r;
        done.push_back("is no longer linked with " + (linked.size() > 4 ? std::to_string(linked.size()) + " clips" : joined(linked)));
    }
    if (!done.empty()) s.warnings.add(clipName(clip) + " " + joined(done, " and ") + ", so that only these bars change. To change them everywhere, name the clip instead of the track.");
    return {};
}

Result<NoteTarget> noteTarget(EditScope& s, const Args& a) {
    NoteFilter filter;
    if (a.has("only")) {
        auto f = readNoteFilter(s.session(), a["only"], "only");
        if (!f) return f.error();
        filter = std::move(*f);
    }
    Span range = kEverywhere;
    if (a.has("bars")) {
        const auto r = s.time().range(a["bars"], "bars");
        if (!r) return r.error();
        range = *r;
    }

    std::vector<Candidate> found;
    const auto addClip = [&](ClipId id) -> Result<void> {
        const Track* owner = nullptr;
        const Clip* c = s.song.findClip(id, &owner);
        if (c->type != ClipType::midi) return makeError("wrong_type", clipName(*c) + " is audio and has no notes.");
        found.push_back({id, owner->id});
        return {};
    };
    const EditorState& editor = s.session().editor();
    const bool byTrack = !a.has("clip") && a.has("track");
    if (byTrack) {
        const auto tracks = s.tracks(a);
        if (!tracks) return tracks.error();
        for (const TrackId id : *tracks) {
            const Track& t = *s.song.findTrack(id);
            if (t.type != TrackType::instrument) return makeError("wrong_type", trackName(t) + " is " + (t.type == TrackType::audio ? "an audio track" : "no instrument track") + " and has no notes.");
            for (const auto& c : t.clips)
                if (range.overlaps(c->start, c->end())) found.push_back({c->id, id});
        }
    } else if (!a.has("clip") && a.has("only") && !filter.notes.empty()) {
        // Notes named by their ids, or selected ones: the open clip, or wherever they are.
        for (const auto& t : s.song.tracks)
            for (const auto& c : t->clips)
                if (c->type == ClipType::midi && std::any_of(c->midi->notes.begin(), c->midi->notes.end(), [&](const Note& n) { return filter.accepts(n); })) found.push_back({c->id, t->id});
    } else if (const Clip* open = s.song.findClip(editor.clip); s.useSelection && !a.has("clip") && !a.has("only") && open && open->type == ClipType::midi && !editor.notes.empty()) {
        filter.notes.insert(editor.notes.begin(), editor.notes.end());
        if (auto r = addClip(editor.clip); !r) return r.error();
    } else {
        const auto ids = s.clips(a);
        if (!ids) return ids.error();
        for (const ClipId id : *ids)
            if (auto r = addClip(id); !r) return r.error();
    }

    // Links and loops. A clip named by the caller keeps both: changes show wherever its notes are heard.
    NoteTarget target;
    std::unordered_set<ClipId> done;
    Tick from = edit::kMaxPosition, to = 0;
    for (const auto& candidate : found) {
        if (done.count(candidate.clip) != 0) continue;
        const Clip* clip = s.song.findClip(candidate.clip);
        if (heardIds(*clip, range, filter).empty()) continue;
        std::vector<ClipId> together{candidate.clip};       // edited as one
        if (byTrack) {
            const auto group = sharing(s.song, *clip);
            const auto isWhole = [&](ClipId id) {
                const Clip* c = s.song.findClip(id);
                return range.start <= c->start && range.end >= c->end() && std::any_of(found.begin(), found.end(), [&](const Candidate& f) { return f.clip == id; });
            };
            if (std::all_of(group.begin(), group.end(), isWhole)) together = group;
            else if (auto r = separate(s, candidate.clip, range, true); !r) return r.error();
        } else {
            for (const ClipId id : sharing(s.song, *clip))
                if (id != candidate.clip && std::any_of(found.begin(), found.end(), [&](const Candidate& f) { return f.clip == id; })) together.push_back(id);
        }
        NotePart part;
        part.clip = candidate.clip;
        part.all = filter.empty();
        std::unordered_set<NoteId> seen;
        for (const ClipId id : together) {
            done.insert(id);
            const Clip& c = *s.song.findClip(id);
            for (const NoteId n : heardIds(c, range, filter))
                if (seen.insert(n).second) part.notes.push_back(n);
            part.all = part.all && range.start <= c.start && range.end >= c.end();
            from = std::min(from, std::max(c.start, range.start));
            to = std::max(to, std::min(c.end(), range.end));
        }
        if (std::find(target.tracks.begin(), target.tracks.end(), candidate.track) == target.tracks.end()) target.tracks.push_back(candidate.track);
        target.parts.push_back(std::move(part));
    }
    if (target.parts.empty()) return nothingThere(s, found, a, filter);
    target.range = {from, to};
    return target;
}

NotesById notesById(const MidiContent& m) {
    NotesById out;
    for (const auto& n : m.notes) out.emplace(n.id, n);
    return out;
}

Result<void> makeRoomFor(EditScope& s, ClipId id, const NotesById& before) {
    const Track* track = nullptr;
    const Clip& clip = *s.song.findClip(id, &track);
    if (clip.loop && clip.loopLength > 0) return {};
    const Tick origin = clip.start - clip.offset, oldEnd = clip.end();
    const auto isBehind = [&](const Note& n, Tick end) {        // and was not before
        const auto old = before.find(n.id);
        return origin + n.start >= end && (old == before.end() || origin + old->second.start < oldEnd);
    };
    Tick last = -1;
    for (const auto& n : clip.midi->notes)
        if (isBehind(n, oldEnd)) last = std::max(last, origin + n.start);
    if (last < 0) return {};
    Tick end = s.time().barAt(last).end;
    for (const auto& c : track->clips)
        if (c->start >= oldEnd) end = std::min(end, c->start);
    if (end > oldEnd)
        if (auto r = edit::resizeClip(s.song, id, edit::Edge::end, end); !r) return r.error();
    const Clip& now = *s.song.findClip(id);
    const auto lost = std::count_if(now.midi->notes.begin(), now.midi->notes.end(), [&](const Note& n) { return isBehind(n, now.end()); });
    if (lost > 0) s.warnings.add(plural(lost, "note") + " of " + clipName(now) + (lost == 1 ? " lies" : " lie") + " behind its end at " + s.time().text(now.end()) + " now and " + (lost == 1 ? "is" : "are") + " not heard, because another clip follows.", Warnings::Level::serious);
    return {};
}

music::NotePlace clipPlace(Session& session, const Project& p, const Clip& clip, const Track& track) {
    auto place = music::notePlace(p, clip, isDrumKit(session, track));
    if (clip.loop && clip.loopLength > 0 && place.origin < 0) {
        place.origin += (-place.origin + clip.loopLength - 1) / clip.loopLength * clip.loopLength;
        place.first = std::max(place.first, place.origin);
    }
    return place;
}

std::string pitchText(int pitch, bool drums, const Key& key) {
    if (const auto* sound = drums ? music::findDrum(pitch) : nullptr) return sound->id;
    return music::spellPitch(pitch, key);
}

}  // namespace bitlody::cmd
