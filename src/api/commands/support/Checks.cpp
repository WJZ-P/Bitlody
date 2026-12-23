#include "api/commands/support/Checks.h"

#include "api/commands/support/Describe.h"
#include "api/commands/support/Sounds.h"
#include "music/Drums.h"
#include "music/Harmony.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::cmd {

namespace {

struct Heard {
    Tick start = 0, end = 0;
    int pitch = 60, velocity = 100;
    const Track* track = nullptr;
};

void collect(const Track& t, const Span& range, std::vector<Heard>& out) {
    for (const auto& c : t.clips)
        if (!c->muted && range.overlaps(c->start, c->end()))
            visitClipNotes(*c, [&](const Note& n, Tick start, Tick length) {
                if (!n.muted && range.contains(start)) out.push_back({start, start + length, n.pitch, n.velocity, &t});
            });
}

void sortByStart(std::vector<Heard>& notes) {
    std::stable_sort(notes.begin(), notes.end(), [](const Heard& a, const Heard& b) { return a.start < b.start; });
}

std::string places(const std::vector<std::string>& all) {
    static constexpr std::size_t kMost = 4;
    if (all.size() <= kMost) return joined(all);
    return joined({all.begin(), all.begin() + static_cast<std::ptrdiff_t>(kMost - 1)}) + " and " + std::to_string(all.size() - kMost + 1) + " more";
}

// Everything pitched that is heard in the bars in question, sorted by start.
struct Surroundings {
    std::vector<Heard> notes;
    Tick longest = 0;

    // Calls fn for every note that sounds at some time between two positions; it returns false to stop.
    template <class Fn>
    void sounding(Tick from, Tick to, Fn&& fn) const {
        auto it = std::lower_bound(notes.begin(), notes.end(), from - longest, [](const Heard& h, Tick t) { return h.start < t; });
        for (; it != notes.end() && it->start < to; ++it)
            if (it->end > from && !fn(*it)) return;
    }
};

// Notes outside of the scale that do not belong to the chord of the moment either. Short notes off the beat
// pass by unnoticed and are left out.
void checkKey(const Project& p, const BarTime& time, const std::vector<Heard>& own, const Surroundings& all, Warnings& warnings) {
    if (p.key.scale == "chromatic" || own.empty()) return;
    std::vector<std::string> found;
    std::map<Tick, std::optional<Chord>> chords;            // by the start of the half bar
    for (const auto& n : own) {
        if (inScale(n.pitch, p.key.root, p.key.scale)) continue;
        const Span bar = time.barAt(n.start);
        const bool onBeat = (n.start - bar.start) % kTicksPerBeat == 0;
        if (!onBeat && n.end - n.start < kTicksPerBeat / 2) continue;
        const Tick half = std::max<Tick>(1, bar.length() / 2);
        const Tick from = bar.start + (n.start - bar.start) / half * half;
        auto chord = chords.find(from);
        if (chord == chords.end()) {
            std::vector<Note> together;
            all.sounding(from, from + half, [&](const Heard& h) {
                Note note;
                note.pitch = static_cast<std::uint8_t>(h.pitch);
                note.start = h.start;
                note.length = h.end - h.start;
                together.push_back(note);
                return true;
            });
            std::sort(together.begin(), together.end(), noteOrder);
            chord = chords.emplace(from, music::recogniseChord(together, from, from + half, p.key)).first;
        }
        if (chord->second) {
            const auto step = static_cast<int>(floorMod(n.pitch - chord->second->root, 12));
            const auto& steps = chord->second->intervals;
            if (std::any_of(steps.begin(), steps.end(), [&](int s) { return floorMod(s, 12) == step; })) continue;
        }
        found.push_back(noteName(n.pitch, prefersFlats(p.key)) + " at " + time.text(n.start));
    }
    if (found.empty()) return;
    const auto outside = static_cast<std::int64_t>(found.size()), count = static_cast<std::int64_t>(own.size());
    if (outside * 10 >= count * 3 && count >= 8)
        warnings.add(withCommas(outside) + " of " + withCommas(count) + " notes are outside of " + keyText(p.key) + ". If the song is in another key, set it with song_edit.");
    else
        warnings.add(plural(outside, "note") + " outside of " + keyText(p.key) + " and the chord: " + places(found) + ". Fine if intended.");
}

// Notes of two tracks a semitone apart, or an octave more, that sound together for a beat or longer. Not when one of
// the tracks plays both of them: then it is the sound of the chord (E and F in Fmaj7) and no accident.
void checkClashes(const Project& p, const BarTime& time, const std::vector<Heard>& own, const Surroundings& all, std::set<std::pair<Tick, int>>& known, std::vector<std::string>& found) {
    const bool flats = prefersFlats(p.key);
    for (const auto& n : own)
        all.sounding(n.start, n.end, [&](const Heard& other) {
            const int distance = std::abs(n.pitch - other.pitch);
            const Tick from = std::max(n.start, other.start), to = std::min(n.end, other.end);
            if (other.track == n.track || (distance != 1 && distance != 13) || to - from < kTicksPerBeat) return true;
            bool isChord = false;
            all.sounding(from, to, [&](const Heard& h) {
                const int wanted = h.track == n.track ? other.pitch : h.track == other.track ? n.pitch : -1;
                isChord = wanted >= 0 && (h.pitch - wanted) % 12 == 0;
                return !isChord;
            });
            if (isChord) return true;
            if (known.insert({from, n.pitch + other.pitch}).second)     // the other track may have been written as well
                found.push_back(noteName(n.pitch, flats) + " against " + noteName(other.pitch, flats) + " of " + trackName(*other.track) + " at " + time.text(from));
            return false;
        });
}

void checkLowNotes(const BarTime& time, const std::vector<Heard>& own, const Project& p, Warnings& warnings) {
    static constexpr int kC3 = 48;
    std::vector<std::string> found;
    Tick reported = -1;
    for (std::size_t first = 0; first < own.size(); ++first) {
        const Heard& n = own[first];
        if (n.pitch >= kC3 || n.start == reported) continue;
        std::vector<int> together;
        for (std::size_t i = first; i < own.size() && own[i].start < n.end; ++i)
            if (own[i].pitch < kC3 && own[i].start - n.start < kTicksPerBeat / 4) together.push_back(own[i].pitch);
        std::sort(together.begin(), together.end());
        together.erase(std::unique(together.begin(), together.end()), together.end());
        for (std::size_t i = 0; i + 2 < together.size(); ++i)
            if (together[i + 2] - together[i] <= 12) {
                std::vector<std::string> names;
                for (std::size_t k = i; k < i + 3; ++k) names.push_back(noteName(together[k], prefersFlats(p.key)));
                found.push_back(joined(names, "+") + " at " + time.text(n.start));
                reported = n.start;
                break;
            }
    }
    if (!found.empty()) warnings.add("Three notes close together below C3 sound muddy: " + places(found) + ". Move them up or leave some out.");
}

// The voices of a track in which all notes are equally loud: "t5 Bass", "snare and hat of t3 Drums".
std::string flatVoices(const std::vector<Heard>& own, bool drums, const Track& track) {
    std::map<int, std::vector<int>> voices;                 // drums: one voice per sound
    for (const auto& n : own) voices[drums ? n.pitch : 0].push_back(n.velocity);
    std::vector<std::string> flat;
    for (const auto& [pitch, levels] : voices)
        if (levels.size() >= 16 && std::all_of(levels.begin(), levels.end(), [&, first = levels.front()](int v) { return v == first; })) {
            const auto* sound = drums ? music::findDrum(pitch) : nullptr;
            flat.push_back(sound ? sound->id : noteName(pitch));
        }
    if (flat.empty()) return {};
    return (drums ? joined(flat, " and ") + " of " : std::string()) + trackName(track);
}

int contentNotes(const Track& t) {
    int count = 0;
    for (const auto& c : t.clips) count += c->type == ClipType::midi && !c->muted ? heardNotes(*c) : 0;
    return count;
}

}  // namespace

void checkNotes(Session& session, const Project& p, const std::vector<WrittenPart>& parts, Warnings& warnings) {
    // Comparing notes with each other is quick for songs, but not for a million of them.
    static constexpr std::size_t kMostNotes = 4000;
    const BarTime time(p);
    std::vector<std::string> flat, clashes;
    std::set<std::pair<Tick, int>> known;
    for (const auto& part : parts) {
        const Track* track = p.findTrack(part.track);
        if (!track) continue;
        if (const auto why = whySilent(session, p, *track); !why.empty()) warnings.add("Nobody hears this: " + trackName(*track) + " " + why + ".", Warnings::Level::serious);
        std::vector<Heard> own;
        collect(*track, part.range, own);
        sortByStart(own);
        const bool drums = isDrumKit(session, *track);
        if (auto voices = flatVoices(own, drums, *track); !voices.empty()) flat.push_back(std::move(voices));
        if (drums || own.empty() || own.size() > kMostNotes) continue;
        Surroundings all;
        for (const auto& t : p.tracks)
            if (t->id == part.track || (whySilent(session, p, *t).empty() && !isDrumKit(session, *t))) collect(*t, part.range, all.notes);
        if (all.notes.size() > kMostNotes * 4) continue;
        sortByStart(all.notes);
        for (const auto& n : all.notes) all.longest = std::max(all.longest, n.end - n.start);
        checkKey(p, time, own, all, warnings);
        checkClashes(p, time, own, all, known, clashes);
        checkLowNotes(time, own, p, warnings);
    }
    if (!clashes.empty()) warnings.add("A semitone apart: " + places(clashes) + ".");
    if (!flat.empty()) warnings.add("Every note is equally loud: " + places(flat) + ". Accents (X g for drums, ! ? for notes) or notes_transform humanize make it livelier.", Warnings::Level::hint);
}

void checkSong(Session& session, const Project& p, bool isOpen, Warnings& warnings) {
    std::vector<std::string> empty;
    for (const auto& t : p.tracks) {
        if (t->type != TrackType::instrument && t->type != TrackType::audio) continue;
        const int notes = contentNotes(*t);
        const bool hasAudio = std::any_of(t->clips.begin(), t->clips.end(), [](const auto& c) { return c->type == ClipType::audio; });
        if (notes == 0 && !hasAudio) empty.push_back(trackName(*t));
        else if (const auto why = whySilent(session, p, *t); !why.empty())
            warnings.add(trackName(*t) + " " + why + (notes > 0 ? ", but has " + plural(notes, "note") : ", but has audio") + ".", why.find("instrument") != std::string::npos ? Warnings::Level::serious : Warnings::Level::normal);
    }
    if (!empty.empty()) warnings.add("Nothing plays on " + places(empty) + ".", Warnings::Level::hint);

    std::vector<std::string> missing;
    for (const auto& m : p.media)
        if (!session.engine().media().fileOf(m).existsAsFile()) missing.push_back("\"" + m.name + "\"");
    if (!missing.empty()) warnings.add("Audio files are missing: " + places(missing) + ".", Warnings::Level::serious);

    std::vector<std::string> broken;
    const auto look = [&](const Track& t) {
        for (const auto& d : t.devices) {
            const auto status = isOpen ? session.engine().deviceStatus(d->id) : DeviceStatus{};
            if (status.state == DeviceState::missing || status.state == DeviceState::failed) broken.push_back(deviceName(*d) + " on " + trackName(t));
        }
    };
    for (const auto& t : p.tracks) look(*t);
    look(*p.master);
    if (!broken.empty()) warnings.add("Not running, because they are missing or failed: " + places(broken) + ".", Warnings::Level::serious);

    const BarTime time(p);
    std::vector<std::string> silent;
    for (const auto& m : p.markers) {
        if (m.length <= 0) continue;
        const bool played = std::any_of(p.tracks.begin(), p.tracks.end(), [&](const auto& t) { return std::any_of(t->clips.begin(), t->clips.end(), [&](const auto& c) { return c->start < m.pos + m.length && c->end() > m.pos; }); });
        if (!played) silent.push_back((m.name.empty() ? m.id.str() : m.name) + " (" + time.text(Span{m.pos, m.pos + m.length}) + ")");
    }
    if (!silent.empty()) warnings.add("Empty sections: " + places(silent) + ".");
}

}  // namespace bitlody::cmd
