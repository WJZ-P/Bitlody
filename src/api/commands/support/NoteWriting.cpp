#include "api/commands/support/NoteWriting.h"

#include "api/commands/support/Checks.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/NoteParts.h"
#include "api/commands/support/Sounds.h"
#include "core/Edit.h"
#include "music/NoteText.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::cmd {

namespace {

struct Line {                                   // of the answer
    ClipId clip;
    Span bars;
    music::NoteTextChange change;
    bool isNew = false;
};

struct Job {                                    // one block of the text
    TrackId track;                              // the target is either a track or a clip
    ClipId clip;
    std::string_view text;
    int firstLine = 1;
};

struct Writing {
    EditScope& scope;
    std::optional<Span> bars;                   // where it should go
    music::NoteTextMode mode = music::NoteTextMode::bars;
    std::vector<Line> lines;
    std::vector<std::string> remarks;

    void remark(std::string text) {
        if (std::find(remarks.begin(), remarks.end(), text) == remarks.end()) remarks.push_back(std::move(text));
    }
};

Span hullOf(const music::NoteText& text) {
    Span hull{edit::kMaxPosition, 0};
    for (const auto& s : text.spans) hull = {std::min(hull.start, s.start), std::max(hull.end, s.end)};
    return hull;
}

// [{"p": "C4", "at": "9:2.5", "len": 0.5, "v": 96}] as if it had been a text. Without bars nothing is replaced.
Result<music::NoteText> readNoteList(const Json& list, const BarTime& time, const music::NotePlace& place, const std::optional<Span>& bars) {
    music::NoteText out;
    std::vector<Problem> problems;
    std::vector<std::pair<Note, music::NoteText::Slack>> entries;
    for (std::size_t i = 0; i < list.size(); ++i) {
        const Json& e = list[i];
        const std::string where = "notes[" + std::to_string(i) + "]";
        const auto read = [&]() -> Result<void> {
            if (!e.is_object()) return makeError("invalid_params", "expected an object such as {\"p\": \"C4\", \"at\": \"9:2.5\", \"len\": 0.5, \"v\": 96}, got " + shortened(e.dump(), 40) + ".");
            for (const auto& [key, value] : e.items()) {
                static constexpr const char* kFields[] = {"p", "at", "t", "len", "v", "dt", "prob", "m", "id"};
                if (std::none_of(std::begin(kFields), std::end(kFields), [&](const char* f) { return key == f; }))
                    return makeError("invalid_params", "unknown field \"" + key + "\".", "Fields: p, at (or t), len, v, dt, prob, m.");
            }
            const Args n(e);
            if (!n.has("p")) return makeError("invalid_params", "\"p\" (the pitch) is missing.");
            if (n.has("at") == n.has("t")) return makeError("invalid_params", n.has("at") ? "give either \"at\" or \"t\", not both." : "\"at\" (bar:beat) is missing.");
            const auto pitch = readPitch(n["p"], "p");
            if (!pitch) return pitch.error();
            Tick at = 0;
            if (n.has("at")) {
                const auto p = time.position(n["at"], "at");
                if (!p) return p.error();
                at = *p;
            } else {
                if (!n["t"].is_number() || n.number("t") < 0.0 || n.number("t") > 1.0e6) return makeError("invalid_params", "t: expected beats from the start of the bars or the clip, 0 or more.");
                at = place.first + beatsToTicks(n.number("t"));
            }
            const auto number = [&](const char* name, double low, double high, double usual) -> Result<double> {
                if (!n.has(name)) return usual;
                if (!n[name].is_number() || n.number(name) < low || n.number(name) > high) return makeError("out_of_range", std::string(name) + ": expected a number from " + numberText(low) + " to " + numberText(high) + ", got " + n[name].dump() + ".");
                return n.number(name);
            };
            const auto velocity = number("v", 1, 127, 100), chance = number("prob", 0, 100, 100), late = number("dt", -500, 500, 0);
            for (const auto* r : {&velocity, &chance, &late})
                if (!*r) return r->error();
            Tick length = kTicks16th;
            if (n.has("len")) {
                const auto l = time.length(n["len"], at, "len");
                if (!l) return l.error();
                length = *l;
            }
            if (n.has("m") && !n["m"].is_boolean()) return makeError("invalid_params", "m: expected true or false.");
            at += *late < 0.0 ? -time.secondsAfter(at, -*late / 1000.0) : time.secondsAfter(at, *late / 1000.0);
            Note note;
            note.pitch = static_cast<std::uint8_t>(*pitch);
            note.velocity = static_cast<std::uint8_t>(std::lround(*velocity));
            note.chance = static_cast<std::uint8_t>(std::lround(*chance));
            note.muted = n.boolean("m");
            note.start = at - place.origin;
            note.length = length;
            if (note.start < 0) return makeError("out_of_range", "at: " + time.text(std::max<Tick>(0, at)) + " is before the clip, which begins at " + time.text(place.first) + ".");
            // What is not given stays as it is when the note is already there.
            music::NoteText::Slack slack{note.velocity, note.velocity, !n.has("len")};
            if (!n.has("v")) slack = {1, 127, slack.anyLength};
            entries.emplace_back(note, slack);
            return {};
        }();
        if (!read) problems.push_back({where, read.error()});
    }
    if (!problems.empty()) return combined(problems);
    std::stable_sort(entries.begin(), entries.end(), [](const auto& x, const auto& y) { return noteOrder(x.first, y.first); });
    for (const auto& [note, slack] : entries) {
        out.notes.push_back(note);
        out.slack.push_back(slack);
        out.end = std::max(out.end, time.wholeBars({place.origin + note.start, place.origin + note.start + 1}).end - place.origin);
    }
    if (bars) {
        out.spans.push_back({bars->start - place.origin, bars->end - place.origin, -1});
        out.end = std::max(out.end, out.spans.back().end);
    }
    return out;
}

// Reads what the caller wrote for one target. A text that is shorter than the bars it is meant for is repeated.
Result<music::NoteText> readSource(Writing& w, const Args& a, const Job& job, const music::NotePlace& place) {
    const BarTime time = w.scope.time();
    if (a.has("notes")) {
        auto list = readNoteList(a["notes"], time, place, w.bars);
        if (list && w.bars)
            for (const auto& n : list->notes)
                if (!w.bars->contains(place.origin + n.start)) return makeError("out_of_range", "There is a note at " + time.text(place.origin + n.start) + ", outside of " + time.text(*w.bars) + ".", "Leave out \"bars\" to only add notes.");
        return list;
    }
    auto text = music::parseNoteText(job.text, place, job.firstLine);
    if (!text) return text.error();
    if (text->spans.empty()) return makeError("empty", "The text has no notes and no bars.", "Example: bass/8: A1 A1 A2 A1:2 G1 A1 C2 | %");
    for (const auto& r : text->remarks) w.remark(r);
    if (!w.bars) return text;

    const Span bars{w.bars->start - place.origin, w.bars->end - place.origin}, hull = hullOf(*text);
    const auto inSong = [&](const Span& s) { return time.text(Span{place.origin + s.start, place.origin + s.end}); };
    if (hull.start < bars.start || hull.end > bars.end) return makeError("out_of_range", "The text covers " + inSong(hull) + ", but it should go to " + inSong(bars) + ".", "Shorten the text, or change \"bars\".");
    if (hull.start > bars.start || hull.end == bars.end) return text;
    const Tick length = hull.length(), barLength = time.map().barLengthAt(place.origin + bars.start);
    const Tick size = bars.length();
    if (size % length != 0) return makeError("out_of_range", "The text has " + time.lengthText(length, place.origin + hull.start) + ", which does not fit evenly into " + inSong(bars) + ".", "Write all bars, or give only the bars that the text fills.");
    for (Tick at = bars.start; at < bars.end; at += barLength)
        if (time.map().barLengthAt(place.origin + at) != barLength) return makeError("not_possible", "The text cannot be repeated through " + inSong(bars) + ", because the meter changes there.", "Write all bars.");
    const auto times = static_cast<std::size_t>(size / length);
    const std::size_t notes = text->notes.size(), spans = text->spans.size();
    if (notes * times > 200000) return makeError("too_large", "Repeated through " + inSong(bars) + " these would be " + withCommas(static_cast<std::int64_t>(notes * times)) + " notes.", "Make the clip loop instead.");
    for (std::size_t k = 1; k < times; ++k) {
        const Tick shift = static_cast<Tick>(k) * length;
        for (std::size_t i = 0; i < notes; ++i) {
            Note n = text->notes[i];
            n.start += shift;
            text->notes.push_back(n);
            text->slack.push_back(text->slack[i]);
        }
        for (std::size_t i = 0; i < spans; ++i) {
            auto s = text->spans[i];
            s.start += shift;
            s.end += shift;
            text->spans.push_back(s);
        }
    }
    text->end = bars.end;
    w.remark("the text was repeated " + std::to_string(times) + " times to fill " + inSong(bars));
    return text;
}

// What a text says about a part of its range, moved by -shift.
music::NoteText cut(const music::NoteText& text, const Span& window, Tick shift, bool& shortened) {
    music::NoteText out;
    for (std::size_t i = 0; i < text.notes.size(); ++i) {
        Note n = text.notes[i];
        auto slack = text.slack[i];
        if (!window.contains(n.start)) continue;
        if (n.end() > window.end) {
            n.length = window.end - n.start;
            slack.mayGoOn = true;               // a note that is there may hang over the end already
            shortened = shortened || !slack.anyLength;
        }
        n.start -= shift;
        out.notes.push_back(n);
        out.slack.push_back(slack);
    }
    for (auto s : text.spans) {
        s.start = std::max(s.start, window.start) - shift;
        s.end = std::min(s.end, window.end) - shift;
        if (s.end > s.start) out.spans.push_back(s);
    }
    out.end = std::min(text.end, window.end) - shift;
    return out;
}

bool changesNothing(const music::NoteTextChange& c) { return c.added == 0 && c.changed == 0 && c.removed == 0; }

Result<void> writeToClip(Writing& w, const Args& a, const Job& job) {
    Project& song = w.scope.song;
    const Track* track = nullptr;
    const Clip clip = *song.findClip(job.clip, &track);
    if (clip.type != ClipType::midi) return makeError("wrong_type", clipName(clip) + " is audio and cannot hold notes.");
    auto place = clipPlace(w.scope.session(), song, clip, *track);
    if (w.bars) place.first = w.bars->start;
    const auto text = readSource(w, a, job, place);
    if (!text) return text.error();

    const BarTime time = w.scope.time();
    const bool loops = clip.loop && clip.loopLength > 0;
    const Span content = loops ? Span{0, clip.loopLength} : Span{clip.offset, clip.offset + clip.length};
    // Texts have whole bars, clips may begin and end inside of one.
    const Span around = time.wholeBars({place.origin + content.start, place.origin + content.end});
    Span written = text->spans.empty() ? Span{edit::kMaxPosition, 0} : hullOf(*text);
    for (const auto& n : text->notes) written = {std::min(written.start, n.start), std::max(written.end, n.start + 1)};
    written = time.wholeBars({place.origin + written.start, place.origin + written.end});
    if (written.start < around.start) return makeError("out_of_range", "The text starts at " + time.text(Span{written.start, time.barAt(written.start).end}) + ", before " + clipName(clip) + " (" + time.text(around) + ").", "Write to the track " + trackName(*track) + " instead, which makes a new clip there.");
    if (written.end > around.end) {
        if (loops) return makeError("out_of_range", clipName(clip) + " repeats " + time.text(around) + "; the text goes on to " + time.text(Span{around.end, written.end}) + ".", "Write only the bars that repeat, or the track " + trackName(*track) + " to change single repeats.");
        for (const auto& c : track->clips)
            if (c->start >= clip.end() && c->start < written.end)
                return makeError("not_possible", clipName(clip) + " ends at " + time.text(clip.end()) + " and " + clipName(*c) + " follows at " + time.text(c->start) + ", so there is no room for " + time.text(Span{around.end, written.end}) + ".", "Write to the track " + trackName(*track) + ": then every bar goes into the clip that is there.");
        if (auto r = edit::resizeClip(song, job.clip, edit::Edge::end, written.end); !r) return r.error();
    }
    const auto change = edit::editNotes(song, job.clip, [&](MidiContent& m) -> Result<music::NoteTextChange> { return music::applyNoteText(m, *text, place, w.mode); });
    if (!change) return change.error();
    w.lines.push_back({job.clip, w.mode == music::NoteTextMode::all ? time.wholeBars({clip.start, clip.end()}) : written, *change, false});

    const Clip& now = *song.findClip(job.clip);
    const Span heard = loops ? content : Span{now.offset, now.offset + now.length};
    const auto outside = std::count_if(text->notes.begin(), text->notes.end(), [&](const Note& n) { return !heard.contains(n.start); });
    if (outside > 0) w.scope.warnings.add(plural(outside, "note") + " outside of " + clipName(clip) + ", which goes from " + time.text(place.origin + heard.start) + " to " + time.text(place.origin + heard.end) + ", so nobody hears " + (outside == 1 ? "it." : "them."), Warnings::Level::serious);
    return {};
}

// Where the text says something: its bars, and the bars around notes that stand outside of them.
std::vector<Span> spokenFor(const music::NoteText& text, const BarTime& time) {
    std::vector<Span> all;
    for (const auto& s : text.spans) all.push_back({s.start, s.end});
    for (const auto& n : text.notes)
        if (std::none_of(text.spans.begin(), text.spans.end(), [&](const auto& s) { return n.start >= s.start && n.start < s.end; })) all.push_back(time.barAt(n.start));
    std::sort(all.begin(), all.end(), [](const Span& x, const Span& y) { return x.start < y.start; });
    std::vector<Span> merged;
    for (const auto& s : all) {
        if (!merged.empty() && s.start <= merged.back().end) merged.back().end = std::max(merged.back().end, s.end);
        else merged.push_back(s);
    }
    return merged;
}

// Every bar goes into the clip that is there; clips grow when the text goes on directly behind them, and what is
// left over gets new clips.
Result<void> writeToTrack(Writing& w, const Args& a, const Job& job) {
    EditScope& scope = w.scope;
    Project& song = scope.song;
    const Track& track = *song.findTrack(job.track);
    if (track.type != TrackType::instrument) return makeError("wrong_type", trackName(track) + " is " + (track.type == TrackType::audio ? "an audio track" : "no instrument track") + " and cannot hold notes.", "Add an instrument track with track_edit.");
    const BarTime time = scope.time();
    music::NotePlace place;                     // positions of the song
    place.tempo = time.map();
    place.key = song.key;
    place.drums = isDrumKit(scope.session(), track);
    if (w.bars) place.first = w.bars->start;
    else if (track.clips.size() == 1) place.first = track.clips.front()->start;
    auto text = readSource(w, a, job, place);
    if (!text) return text.error();
    if (!w.bars && track.clips.size() > 1 && !a.has("notes") && job.text.find('@') == std::string_view::npos) w.remark("no bar was given for " + trackName(track) + ", so the text starts at bar 1");
    auto places = spokenFor(*text, time);
    if (places.empty()) return {};              // an empty list and no bars
    auto mode = w.mode;
    if (mode == music::NoteTextMode::all) {     // of the bars the text is about, not of a whole clip
        places = {{places.front().start, places.back().end}};
        text->spans.push_back({places.front().start, places.front().end, -1});
        mode = music::NoteTextMode::bars;
    }

    const auto hasNotes = [&](const Span& s) { return std::any_of(text->notes.begin(), text->notes.end(), [&](const Note& n) { return s.contains(n.start); }); };
    bool shortened = false;
    std::vector<Span> taken;
    const auto clips = track.clips;             // as they are now
    for (std::size_t i = 0; i < clips.size(); ++i) {
        const Clip& before = *clips[i];
        const auto touched = std::find_if(places.begin(), places.end(), [&](const Span& s) { return s.overlaps(before.start, before.end()); });
        if (before.type != ClipType::midi || touched == places.end()) continue;
        Tick end = before.end();
        const Tick room = i + 1 < clips.size() ? clips[i + 1]->start : edit::kMaxPosition;
        for (const auto& s : places)
            if (s.start < before.end() && s.end > before.end() && hasNotes({before.end(), std::min(room, s.end)})) end = std::min(room, s.end);
        taken.push_back({before.start, end});

        // Tried on a copy first: a clip that says the same already keeps its loop and its links.
        Project trial = song;
        Warnings warnings;
        EditScope attempt{scope.context, trial, warnings, scope.useSelection};
        if (auto r = separate(attempt, before.id, {places.front().start, places.back().end}); !r) return r;
        if (end > before.end()) {
            // Notes that an earlier cut has hidden behind the end must not come back.
            const Clip& c = *trial.findClip(before.id);
            const Tick from = c.offset + c.length;
            const auto cleared = edit::editNotes(trial, before.id, [&](MidiContent& m) -> Result<void> {
                m.notes.erase(std::remove_if(m.notes.begin(), m.notes.end(), [&](const Note& n) { return n.start >= from; }), m.notes.end());
                return {};
            });
            if (!cleared) return cleared.error();
            if (auto r = edit::resizeClip(trial, before.id, edit::Edge::end, end); !r) return r.error();
        }
        const Clip& c = *trial.findClip(before.id);
        auto inside = place;
        inside.origin = c.start - c.offset;
        inside.first = c.start;
        const auto part = cut(*text, {c.start, c.end()}, inside.origin, shortened);
        const auto change = edit::editNotes(trial, before.id, [&](MidiContent& m) -> Result<music::NoteTextChange> { return music::applyNoteText(m, part, inside, mode); });
        if (!change) return change.error();
        Span bars{edit::kMaxPosition, 0};
        for (const auto& s : places)
            if (s.overlaps(c.start, c.end())) bars = {std::min(bars.start, std::max(s.start, c.start)), std::max(bars.end, std::min(s.end, c.end()))};
        w.lines.push_back({before.id, bars, *change, false});
        if (changesNothing(*change) && end == before.end()) continue;
        song = std::move(trial);
        for (auto& text : warnings.take()) scope.warnings.add(std::move(text));
    }

    for (const auto& s : places) {
        Tick at = s.start;
        const auto fill = [&](Tick to) -> Result<void> {
            const Span gap{at, to};
            if (gap.empty() || !hasNotes(gap)) return {};
            const auto id = edit::addMidiClip(song, job.track, gap.start, gap.length());
            if (!id) return id.error();
            const auto part = cut(*text, gap, gap.start, shortened);
            if (auto r = edit::editNotes(song, *id, [&](MidiContent& m) { return edit::addNotes(m, part.notes); }); !r) return r;
            w.lines.push_back({*id, gap, {static_cast<int>(part.notes.size()), 0, 0, 0}, true});
            return {};
        };
        for (const auto& t : taken) {
            if (!s.overlaps(t.start, t.end)) continue;
            if (auto r = fill(t.start); !r) return r;
            at = std::max(at, t.end);
        }
        if (auto r = fill(s.end); !r) return r;
    }
    if (shortened) scope.warnings.add("Notes that go on into another clip on " + trackName(track) + " were cut at the end of theirs. Join the clips to hold them.");
    return {};
}

// "c14 "Bassline" on t4 Bass, bars 29-32: +3 -1 ~2, 21 unchanged"
std::string lineText(const Project& p, const Line& line) {
    if (line.isNew) return "new " + clipText(p, line.clip);
    const Track* track = nullptr;
    const Clip* c = p.findClip(line.clip, &track);
    if (!c) return line.clip.str() + " was removed";
    const auto& n = line.change;
    std::string s = clipName(*c) + " on " + trackName(*track) + ", " + BarTime(p).text(line.bars) + ": ";
    if (changesNothing(n)) return s + "as before, " + plural(n.unchanged, "note");
    std::vector<std::string> counts;
    if (n.added > 0) counts.push_back("+" + withCommas(n.added));
    if (n.removed > 0) counts.push_back("-" + withCommas(n.removed));
    if (n.changed > 0) counts.push_back("~" + withCommas(n.changed));
    s += joined(counts, " ") + ", " + withCommas(n.unchanged) + " unchanged";
    if (const auto linked = linkedClips(p, *c); !linked.empty()) s += ", also in " + (linked.size() > 4 ? std::to_string(linked.size()) + " linked clips" : [&] {
        std::vector<std::string> ids;
        for (const ClipId id : linked) ids.push_back(id.str());
        return joined(ids);
    }());
    return s;
}

}  // namespace

Result<Outcome> writeNotes(EditScope& s, const Args& a) {
    if (s.context.actor.isAi()) s.useSelection = false;         // an AI has to say where
    static constexpr const char* kExample = "Example: {\"track\": \"Bass\", \"bars\": \"9-16\", \"text\": \"bass/8: A1! A1 A2 A1:2 G1 A1 C2 | %\"}";
    if (a.has("text") && a.has("notes")) return makeError("invalid_params", "Give either \"text\" or \"notes\", not both.");
    if (!a.has("text") && !a.has("notes")) return makeError("invalid_params", "What should be written? \"text\" is missing.", kExample);
    Writing w{s, {}, music::NoteTextMode::bars, {}, {}};
    if (a.has("bars")) {
        const auto r = s.time().range(a["bars"], "bars");
        if (!r) return r.error();
        w.bars = *r;
    }
    const std::string mode = a.text("mode", "replace");
    if (mode == "merge" || (a.has("notes") && !w.bars && mode == "replace")) w.mode = music::NoteTextMode::merge;
    else if (mode == "clear") w.mode = music::NoteTextMode::all;

    // The target named by the parameters, for everything before the first "[Name]".
    Job general;
    const auto readGeneral = [&]() -> Result<void> {
        if (a.has("clip")) {
            const auto id = s.clip(a);
            if (!id) return id.error();
            general.clip = *id;
            return {};
        }
        const auto id = s.track(a);
        if (!id) return id.error();
        general.track = *id;
        return {};
    };

    const std::string text = a.text("text");
    std::vector<Job> jobs;
    std::vector<Problem> problems;
    if (a.has("notes")) {
        if (auto r = readGeneral(); !r) return r.error();
        jobs.push_back(general);
    } else {
        const auto parts = music::splitNoteText(text);
        if (parts.empty()) return makeError("empty", "The text is empty.", "To remove all notes of some bars, send \"notes\": [] with \"bars\".");
        for (const auto& part : parts) {
            Job job;
            if (part.name.empty()) {
                if (auto r = readGeneral(); !r) {
                    problems.push_back({{}, r.error()});
                    continue;
                }
                job = general;
            } else if (const auto clip = ClipId::parse(part.name.substr(0, part.name.find(' ')))) {
                const auto id = findClip(s.song, part.name);
                if (!id) problems.push_back({"line " + std::to_string(part.firstLine - 1), id.error()});
                else job.clip = *id;
            } else {
                const auto id = findTrack(s.song, part.name);
                if (!id) problems.push_back({"line " + std::to_string(part.firstLine - 1), id.error()});
                else job.track = *id;
            }
            if (!job.clip && !job.track) continue;
            job.text = part.text;
            job.firstLine = part.firstLine;
            jobs.push_back(job);
        }
        // A target next to a text that names its own ones is probably a mistake.
        if (problems.empty() && !general.clip && !general.track && (a.has("track") || a.has("clip"))) {
            if (auto r = readGeneral(); !r) return r.error();
            for (const auto& job : jobs) {
                const Track* owner = nullptr;
                if (job.clip) s.song.findClip(job.clip, &owner);
                if (job.clip ? (job.clip != general.clip && owner->id != general.track) : job.track != general.track)
                    return makeError("invalid_params", "The text names its targets itself ([" + parts.front().name + "]), but not the one in \"" + (a.has("clip") ? "clip" : "track") + "\".", "Leave one of them out.");
            }
        }
    }
    for (const auto& job : jobs) {
        const auto r = job.clip ? writeToClip(w, a, job) : writeToTrack(w, a, job);
        if (!r) problems.push_back({{}, r.error()});
    }
    if (!problems.empty()) return combined(problems);

    // Look at the result as a whole, track by track.
    std::vector<WrittenPart> written;
    for (const auto& line : w.lines) {
        const Track* track = nullptr;
        if (!s.song.findClip(line.clip, &track)) continue;
        const auto known = std::find_if(written.begin(), written.end(), [&](const WrittenPart& part) { return part.track == track->id; });
        if (known == written.end()) written.push_back({track->id, line.bars});
        else known->range = {std::min(known->range.start, line.bars.start), std::max(known->range.end, line.bars.end)};
    }
    checkNotes(s.session(), s.song, written, s.warnings);

    Outcome out;
    Json clips = Json::array();
    for (const auto& line : w.lines) {
        const Track* track = nullptr;
        const Clip* c = s.song.findClip(line.clip, &track);
        if (c && c->muted) s.warnings.add(clipName(*c) + " is muted.");
        clips.push_back({{"clip", line.clip.str()}, {"track", track ? track->id.str() : std::string()}, {"new", line.isNew}, {"added", line.change.added}, {"changed", line.change.changed}, {"removed", line.change.removed}, {"unchanged", line.change.unchanged}});
    }
    out.data = {{"clips", std::move(clips)}};
    if (!w.lines.empty()) out.data["clip"] = w.lines.front().clip.str();
    if (w.remarks.size() > 8) w.remarks.resize(8);
    out.text = [lines = std::move(w.lines), remarks = std::move(w.remarks)](const Project& p) {
        static constexpr std::size_t kMost = 12;
        std::vector<std::string> all;
        for (const auto& line : lines) {
            if (all.size() == kMost && lines.size() > kMost + 1) {
                all.push_back("and " + std::to_string(lines.size() - kMost) + " more clips");
                break;
            }
            all.push_back(lineText(p, line));
        }
        for (const auto& r : remarks) all.push_back("// " + shortened(r, 300));
        return joined(all, "\n");
    };
    return out;
}

}  // namespace bitlody::cmd
