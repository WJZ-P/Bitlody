// notes_read and notes_write: notes as text that can be read, changed and sent back. The notation is
// described in music/NoteText.h, what writing it does to clips in support/NoteWriting.h.
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/NoteParts.h"
#include "api/commands/support/NoteWriting.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/SongChords.h"
#include "api/commands/support/Sounds.h"
#include "core/Music.h"
#include "core/NoteSelection.h"
#include "music/NoteText.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace bitlody::cmd {

namespace {

constexpr std::size_t kMostText = 9000;         // bytes. Longer answers are cut by some clients and hard to keep in mind

Json beatsJson(Tick ticks) { return std::round(ticksToBeats(ticks) * 10000.0) / 10000.0; }     // finds the same tick again

Json noteJson(const Note& n, const BarTime& time, const music::NotePlace& place) {
    Json j{{"id", n.id.str()}, {"p", noteName(n.pitch, prefersFlats(place.key))}, {"at", time.text(place.origin + n.start)}, {"len", beatsJson(n.length)}, {"v", n.velocity}};
    if (n.chance != 100) j["prob"] = n.chance;
    if (n.muted) j["m"] = true;
    return j;
}

// The part of the content that a text shows: one pass of a loop, otherwise what is inside the clip and the bars.
Span shownContent(const Clip& c, const music::NotePlace& place, const std::optional<Span>& bars) {
    if (c.loop && c.loopLength > 0) return {0, c.loopLength};
    Span shown{c.offset, c.offset + c.length};
    if (bars) shown = {std::max(shown.start, bars->start - place.origin), std::min(shown.end, bars->end - place.origin)};
    return shown;
}

// "[c14] // "Bassline" on t4 Bass, bars 25-32, 4/4, A minor, 52 notes E1-C3" and the notes.
std::string clipBlock(Session& session, const Project& p, const Clip& c, const Track& t, const Span& content, bool exact) {
    auto place = clipPlace(session, p, c, t);
    place.first = -1;                           // before the song: so every line says at which bar it starts
    const auto barOf = [&](Tick tick) { return place.tempo.barIndexAt(place.origin + tick) + 1; };
    std::string body = music::describeClip(c, place, barOf(content.start), barOf(content.end - 1));
    // The chords that this part alone suggests; readNotes() tells those of the song.
    if (const auto chords = body.find("// chords: "); chords != std::string::npos) body.erase(chords, body.find('\n', chords) + 1 - chords);
    if (exact) {
        std::size_t end = 0;                    // keep the comments only
        while (body.compare(end, 2, "//") == 0) end = std::min(body.find('\n', end), body.size() - 1) + 1;
        body = body.substr(0, end) + music::printNotes(c.midi->notes, content.start, content.end, place, music::NoteDetail::exact);
    }
    std::string head = "[" + c.id.str() + "] // " + (c.name.empty() ? "" : "\"" + c.name + "\" ") + "on " + trackName(t) + ", ";
    if (c.muted) head += "muted, ";
    if (c.loop && c.loopLength > 0) head += "loops up to " + BarTime(p).text(c.end()) + ", ";
    if (const auto linked = linkedClips(p, c); !linked.empty()) {
        std::vector<std::string> ids;
        for (const ClipId id : linked) ids.push_back(id.str());
        head += "linked with " + (ids.size() > 6 ? std::to_string(ids.size()) + " clips" : joined(ids)) + ", ";
    }
    return head + body.substr(std::min<std::size_t>(3, body.size())) + (body.empty() || body.back() != '\n' ? "\n" : "");
}

CommandResult readNotes(CommandContext& context, const Args& a) {
    Project song = context.project();
    Warnings warnings;
    EditScope scope{context, song, warnings, true};
    Session& session = context.session;
    const BarTime time(song);
    std::optional<Span> bars;
    if (a.has("bars")) {
        const auto r = time.range(a["bars"], "bars");
        if (!r) return r.error();
        bars = *r;
    }

    struct Item {
        const Clip* clip;
        const Track* track;
    };
    std::vector<Item> items;
    if (a.has("clip") || (!a.has("track") && !bars)) {
        const auto ids = scope.clips(a);
        if (!ids) return ids.error();
        for (const ClipId id : *ids) {
            const Track* owner = nullptr;
            const Clip* c = song.findClip(id, &owner);
            if (c->type != ClipType::midi) return makeError("wrong_type", clipName(*c) + " is audio and has no notes.", "analyze and look tell what it sounds like.");
            if (bars && !bars->overlaps(c->start, c->end())) return makeError("empty", clipName(*c) + " is at " + time.text(Span{c->start, c->end()}) + ", not in " + time.text(*bars) + ".");
            items.push_back({c, owner});
        }
    } else {
        std::vector<TrackId> tracks;
        if (a.has("track")) {
            const auto r = scope.tracks(a);
            if (!r) return r.error();
            tracks = *r;
        } else {
            for (const auto& t : song.tracks)
                if (t->type == TrackType::instrument) tracks.push_back(t->id);
        }
        std::vector<std::string> silent;
        for (const TrackId id : tracks) {
            const Track* t = song.findTrack(id);
            const std::size_t before = items.size();
            if (t->type != TrackType::instrument) {
                silent.push_back(trackName(*t) + " (no instrument track)");
                continue;
            }
            for (const auto& c : t->clips)
                if (!bars || bars->overlaps(c->start, c->end())) items.push_back({&*c, t});
            if (items.size() == before) silent.push_back(trackName(*t));
        }
        if (items.empty()) return makeError("empty", "There are no notes" + (bars ? " in " + time.text(*bars) : std::string()) + (a.has("track") ? " on " + joined(silent) : std::string()) + ".", "song_read shows where the clips are.");
        if (a.has("track") && !silent.empty()) warnings.add("Nothing there on " + joined(silent) + ".");
    }

    const bool exact = a.boolean("exact");
    std::string text;
    std::vector<std::string> left;              // what did not fit
    Span pitched{edit::kMaxPosition, 0};        // what is shown of melodic tracks
    Json clips = Json::array();
    for (const auto& item : items) {
        const Clip& c = *item.clip;
        const auto place = clipPlace(session, song, c, *item.track);
        const Span content = shownContent(c, place, bars);
        Json notes = Json::array();
        for (const auto& n : c.midi->notes)
            if (content.contains(n.start)) notes.push_back(noteJson(n, time, place));
        clips.push_back({{"clip", c.id.str()}, {"track", item.track->id.str()}, {"bars", time.shortText({place.origin + content.start, place.origin + content.end})}, {"notes", std::move(notes)}});
        if (!left.empty()) {
            left.push_back(c.id.str() + " (" + time.shortText({c.start, c.end()}) + ")");
            continue;
        }
        std::string block = clipBlock(session, song, c, *item.track, content, exact);
        // As many bars as there is room for, at least one.
        const int first = time.map().barIndexAt(place.origin + content.start), last = time.map().barIndexAt(place.origin + content.end - 1);
        int count = last - first + 1;
        while (count > 1 && text.size() + block.size() > kMostText) {
            count /= 2;
            block = clipBlock(session, song, c, *item.track, {content.start, std::min(content.end, time.map().barStart(first + count) - place.origin)}, exact);
        }
        if (!text.empty() && text.size() + block.size() > kMostText) {
            left.push_back(c.id.str() + " (" + time.shortText({c.start, c.end()}) + ")");
            continue;
        }
        text += block;
        if (!isDrumKit(session, *item.track)) pitched = {std::min(pitched.start, time.map().barStart(first)), std::max(pitched.end, time.map().barStart(first + count))};
        if (count < last - first + 1) left.push_back(c.id.str() + " (" + std::to_string(first + count + 1) + "-" + std::to_string(last + 1) + ")");
    }
    if (!left.empty()) {
        const std::size_t more = left.size() > 8 ? left.size() - 8 : 0;
        left.resize(left.size() - more);
        text += "// not shown, too long for one answer: " + joined(left) + (more > 0 ? " and " + std::to_string(more) + " more clips" : "") + ". Ask for them with clip and bars.\n";
    }
    if (!pitched.empty())
        if (const auto chords = chordsText(session, song, pitched); !chords.empty()) text.insert(0, "// chords of the song in " + time.text(pitched) + ": " + shortened(chords, 600) + "\n");
    return answer({{"clips", std::move(clips)}}, std::move(text), &warnings);
}

Result<Outcome> editSelection(EditScope& s, const Args& a) {
    NotesByClip selection;
    if (a.has("notes_by_clip")) {
        auto parsed = readNotesByClip(a["notes_by_clip"], s.song);
        if (!parsed) return parsed.error();
        selection = std::move(*parsed);
    } else {
        selection = s.session().editor().notesByClip();
    }
    edit::SelectionChange change;
    change.ticks = a.beats("beats");
    change.semitones = a.integer("semitones");
    change.velocity = a.integer("velocity");
    change.velocityDelta = a.integer("velocity_delta");
    change.erase = a.boolean("delete");
    if (a.has("velocity") && a.has("velocity_delta")) return makeError("invalid_params", "Use either velocity or velocity_delta.");
    if (change.erase && (a.has("beats") || a.has("semitones") || a.has("velocity") || a.has("velocity_delta")))
        return makeError("invalid_params", "Delete cannot be combined with moving or adjusting notes.");
    if (!change.erase && !a.has("beats") && !a.has("semitones") && !a.has("velocity") && !a.has("velocity_delta"))
        return makeError("missing_target", "Give beats, semitones, velocity, velocity_delta or delete.");
    const auto applied = edit::editNoteSelection(s.song, selection, change);
    if (!applied) return applied.error();
    if (applied->ticks != change.ticks || applied->semitones != change.semitones)
        s.warnings.add("Movement was limited for the whole selection to keep all notes inside their clips and the MIDI pitch range.");
    Outcome out;
    out.data = {{"notes_by_clip", notesByClipJson(selection)}, {"beats", beatsJson(applied->ticks)}, {"semitones", applied->semitones}, {"deleted", change.erase}};
    out.text = [count = selection.size(), change = *applied](const Project&) {
        std::string result = change.erase ? "Deleted notes" : "Edited notes";
        result += " in " + std::to_string(count) + (count == 1 ? " clip" : " clips");
        if (change.ticks) result += ", " + edit::beatsText(change.ticks) + " beats";
        if (change.semitones) result += ", " + std::to_string(change.semitones) + " semitones";
        if (change.velocity) result += ", velocity " + std::to_string(change.velocity);
        if (change.velocityDelta) result += ", velocity change " + std::to_string(change.velocityDelta);
        return result;
    };
    return out;
}

}  // namespace

void addNoteCommands(CommandRegistry& registry, const MemoryPtr&) {
    Command read;
    read.name = "notes_read";
    read.title = "Read notes";
    read.titleZh = "读取音符";
    read.description =
        "The notes of clips or tracks as compact text; comments tell the chords of the song, the range and the timing. Read before you change existing notes. "
        "Each block starts with its clip, e.g. [c14]; change lines and send the blocks to notes_write: what you leave as it is keeps its exact timing and velocity. "
        "Levels and lengths are rounded unless exact is set. Example: {\"track\": \"Bass\", \"bars\": \"25-32\"}";
    read.kind = CommandKind::query;
    read.params = {untyped("track", "Id or name, or a list"), untyped("clip", "Id, or a list, instead of track"), untyped("bars", "\"25-32\", \"chorus\"; default everything"),
                   optional("exact", schema::boolean("Exact velocities, lengths and positions; longer"))};
    read.run = [](CommandContext& context, const Args& args) { return readNotes(context, args); };
    registry.add(std::move(read));

    Command write;
    write.name = "notes_write";
    write.title = "Write notes";
    write.titleZh = "写入音符";
    write.description =
        std::string("Writes notes from text: new parts, or changed bars of existing ones; one call can fill several tracks. Start each track's lines with [Name]; without it they go to \"track\" or \"clip\". "
                    "Clips are created, extended and patched as needed. A line replaces the bars it covers, a drum line only its own drum; notes that stay the same keep their fine timing. "
                    "A track name changes only the bars you write. [c14] changes the clip itself: loops repeat it and linked clips follow.\n") +
        music::noteTextGuide();
    write.kind = CommandKind::edit;
    write.params = {optional("text", schema::text("Notes in the format above")),
                    untyped("track", "For lines without [Name]"),
                    untyped("clip", "Instead of track"),
                    untyped("bars", "Where lines without @bar go, \"9-16\"; a shorter text is repeated to fill them"),
                    optional("mode", schema::oneOf({"replace", "merge", "clear"}, "merge only adds; clear also removes drums and voices that the text does not mention. Default replace")),
                    optional("notes", Json{{"type", "array"}, {"items", {{"type", "object"}}}, {"description", "For exact data instead of text: [{\"p\":\"C4\",\"at\":\"9:2.5\",\"len\":0.5,\"v\":96}], also dt (ms off the grid), prob (%), m (muted). Replaces \"bars\" if given, else adds"}})};
    write.run = [](CommandContext& context, const Args& args) { return runEdit(context, "Write notes", [&](EditScope& s) { return writeNotes(s, args); }); };
    registry.add(std::move(write));

    Command selection;
    selection.name = "notes_edit_selection";
    selection.title = "Edit selected notes";
    selection.titleZh = "编辑所选音符";
    selection.description =
        "Move, transpose, adjust velocity or delete exact notes across MIDI clips as one undo step. "
        "Uses the current piano roll selection from ui_state or explicit notes_by_clip from notes_read. "
        "Linked copies and loop passes change only once. A locked target or linked copy cancels the whole edit.";
    selection.kind = CommandKind::edit;
    selection.params = {
        optional("notes_by_clip", schema::map(schema::list(schema::text("Note id"), "Selected notes"), R"(Clip ids to note ids, e.g. {"c3":["n5"],"c8":["n9"]})")),
        optional("beats", schema::number("Move together, in beats. Negative moves earlier.", -1000000, 1000000)),
        optional("semitones", schema::integer("Transpose together", -127, 127)),
        optional("velocity_delta", schema::integer("Relative change, clamped per note", -126, 126)),
        optional("velocity", schema::integer("Set all to this velocity", 1, 127)),
        optional("delete", schema::boolean("Remove the notes instead of adjusting them"))};
    selection.run = [](CommandContext& context, const Args& args) {
        return runEdit(context, "Edit selected notes", [&](EditScope& s) { return editSelection(s, args); });
    };
    registry.add(std::move(selection));
}

}  // namespace bitlody::cmd
