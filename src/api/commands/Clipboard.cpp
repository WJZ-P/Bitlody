// Edits of what the user has selected, clips or notes: copy, cut, paste, delete, duplicate, select all.
#include "api/commands/support/Clipboard.h"

#include "api/commands/Commands.h"
#include "api/commands/support/ClipEdits.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/MediaFiles.h"
#include "api/commands/support/NoteParts.h"
#include "api/commands/support/Operations.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <unordered_set>
#include <utility>

namespace bitlody::cmd {

namespace {

bool loops(const Clip& c) { return c.loop && c.loopLength > 0; }
// Where in the song the content of a clip begins; for loops the first pass of it.
Tick contentStart(const Clip& c) { return c.start - (loops(c) ? floorMod(c.offset, c.loopLength) : c.offset); }

// ------------------------------------------------------------------------------------- the selection
struct Chosen {
    ClipId open;                        // notes: the clip they are in
    edit::NoteIds notes;
    std::vector<ClipId> clips;
    std::vector<TrackId> tracks;        // everything on these tracks in `span`: a time selection
    Span span;                          // what it takes up in the song
    bool empty() const noexcept { return notes.empty() && clips.empty() && tracks.empty(); }
    std::string text() const { return !notes.empty() ? plural(static_cast<std::int64_t>(notes.size()), "note") : plural(static_cast<std::int64_t>(clips.size()), "clip"); }
};

// Notes when some are selected, otherwise clips, otherwise the selected bars of the selected tracks.
Chosen chosen(Session& session, const Project& p, const Args& a) {
    const EditorState& e = session.editor();
    const std::string what = a.text("what");
    Chosen c;
    if (what != "clips") {
        if (const Clip* open = p.findClip(e.clip); open && open->type == ClipType::midi && !e.notes.empty()) {
            const std::unordered_set<NoteId> wanted(e.notes.begin(), e.notes.end());
            c.open = e.clip;
            c.span = {edit::kMaxPosition, 0};
            for (const auto& n : open->midi->notes) {
                if (wanted.count(n.id) == 0) continue;
                c.notes.push_back(n.id);
                c.span = {std::min(c.span.start, contentStart(*open) + n.start), std::max(c.span.end, contentStart(*open) + n.end())};
            }
        }
        if (!c.notes.empty() || what == "notes") return c;
    }
    Span around{edit::kMaxPosition, 0};
    for (const ClipId id : e.clips)
        if (const Clip* clip = p.findClip(id)) {
            c.clips.push_back(id);
            around = {std::min(around.start, clip->start), std::max(around.end, clip->end())};
        }
    const Span range{e.rangeStart, e.rangeEnd};
    // Bars that were selected together with the clips say how much room they need.
    const bool covers = !range.empty() && range.start <= around.start && range.end >= around.end;
    if (!c.clips.empty()) {
        c.span = covers ? range : around;
    } else if (!range.empty()) {
        c.span = range;
        for (const TrackId id : e.selectedTracks())
            if (const Track* t = p.findTrack(id))
                if (std::any_of(t->clips.begin(), t->clips.end(), [&](const auto& clip) { return range.overlaps(clip->start, clip->end()); })) c.tracks.push_back(id);
    }
    return c;
}

CommandOutput nothing(const std::string& text) { return answer({{"changed", false}}, text); }

// The playhead, on the grid when snapping is on.
Tick playhead(Session& session, const BarTime& time) {
    const Tick at = std::max<Tick>(0, static_cast<Tick>(std::llround(session.engine().transport().tick)));
    const EditorState& e = session.editor();
    if (!e.snap) return at;
    const Tick grid = e.grid > 0 ? e.grid : kTicks16th, step = std::max<Tick>(1, e.triplets ? grid * 2 / 3 : grid);
    const Tick bar = time.barAt(at).start;
    return bar + (at - bar + step / 2) / step * step;
}

// ------------------------------------------------------------------------------------------- copying
Clipboard copied(Session& session, const Project& p, const Chosen& c) {
    Clipboard board;
    board.start = c.span.start;
    if (!c.notes.empty()) {
        const Clip& open = *p.findClip(c.open);
        const std::unordered_set<NoteId> wanted(c.notes.begin(), c.notes.end());
        board.clipStart = open.start;
        for (const auto& n : open.midi->notes)
            if (wanted.count(n.id) != 0) {
                board.notes.push_back(n);
                board.notes.back().start += contentStart(open);
            }
        return board;
    }
    const TempoMap tempo(p);
    const auto add = [&](const Clip& clip, const Track& track) {
        Clipboard::CopiedClip part;
        part.clip = clip;
        part.track = track.id;
        part.row = p.trackIndex(track.id);
        if (clip.type == ClipType::audio) {
            if (const Media* media = p.findMedia(clip.audio.media)) part.file = session.engine().media().fileOf(*media);
            if (clip.audio.stretch == StretchMode::off) part.seconds = tempo.ticksToSeconds(static_cast<double>(clip.end())) - tempo.ticksToSeconds(static_cast<double>(clip.start));
        }
        board.clips.push_back(std::move(part));
    };
    for (const ClipId id : c.clips) {
        const Track* owner = nullptr;
        const Clip* clip = p.findClip(id, &owner);
        add(*clip, *owner);
    }
    for (const TrackId id : c.tracks) {
        const Track& track = *p.findTrack(id);
        for (const auto& clip : track.clips)
            if (c.span.overlaps(clip->start, clip->end())) add(edit::clipWindow(tempo, *clip, c.span.start, c.span.end), track);
    }
    int top = board.clips.front().row;
    for (const auto& part : board.clips) top = std::min(top, part.row);
    for (auto& part : board.clips) part.row -= top;
    return board;
}

Result<Outcome> removeChosen(EditScope& s, const Chosen& c) {
    Outcome out;
    if (!c.notes.empty()) {
        if (auto r = edit::editNotes(s.song, c.open, [&](MidiContent& m) { return edit::removeNotes(m, c.notes); }); !r) return r.error();
        out.text = [id = c.open, count = c.text()](const Project& p) { return count + " removed, now " + clipText(p, id); };
        out.data = {{"notes", c.notes.size()}, {"clip", c.open.str()}};
        out.select = [](EditorState& e) { e.notes.clear(); };
        return out;
    }
    if (!c.clips.empty()) {
        if (auto r = edit::removeClips(s.song, c.clips); !r) return r.error();
        out.text = [count = c.text()](const Project&) { return count + " removed"; };
        out.data = {{"removed", idList(c.clips)}};
        out.select = [](EditorState& e) { e.clips.clear(); };
        return out;
    }
    std::vector<std::string> names;
    for (const TrackId id : c.tracks) {
        if (auto r = edit::makeRoom(s.song, id, c.span.start, c.span.end); !r) return r.error();
        names.push_back(trackName(s.song, id));
    }
    out.text = [line = s.time().text(c.span) + " cleared on " + joined(names)](const Project&) { return line; };
    return out;
}

// ------------------------------------------------------------------------------------------- pasting
bool holds(const Track& t, ClipType type) { return t.type == (type == ClipType::midi ? TrackType::instrument : TrackType::audio); }

// The tracks that the copied clips go to: the selected one and those below it, in the order they had. When they do not
// fit there, the ones they come from.
Result<std::vector<TrackId>> targetTracks(const EditScope& s, const Clipboard& board, bool inPlace) {
    const auto& tracks = s.song.tracks;
    std::vector<TrackId> here, origin;
    const int first = s.song.trackIndex(s.session().editor().track);
    for (const auto& part : board.clips) {
        const auto row = static_cast<std::size_t>(first + part.row);
        if (first >= 0 && row < tracks.size() && holds(*tracks[row], part.clip.type)) here.push_back(tracks[row]->id);
        const Track* own = s.song.findTrack(part.track);
        if (own && holds(*own, part.clip.type)) origin.push_back(part.track);
    }
    const bool fitsHere = here.size() == board.clips.size(), fitsOrigin = origin.size() == board.clips.size();
    if (fitsOrigin && (inPlace || !fitsHere)) return origin;
    if (fitsHere) return here;
    const bool audio = board.clips.front().clip.type == ClipType::audio;
    if (first < 0) return makeError("missing_target", "Select the track that the clips should go to.");
    if (board.clips.size() == 1) return makeError("wrong_type", trackName(*tracks[static_cast<std::size_t>(first)]) + " cannot hold " + (audio ? "audio" : "notes") + ".", std::string("Select an ") + (audio ? "audio" : "instrument") + " track.");
    return makeError("wrong_type", "The copied clips do not fit on the tracks from " + trackName(*tracks[static_cast<std::size_t>(first)]) + " on.", "Select a track that has tracks of the same kinds below it as the copied ones.");
}

Result<Outcome> pasteClips(EditScope& s, const Args& a, const Clipboard& board) {
    const bool inPlace = a.boolean("in_place");
    const auto targets = targetTracks(s, board, inPlace);
    if (!targets) return targets.error();
    Tick at = inPlace ? board.start : playhead(s.session(), s.time());
    if (a.has("at")) {
        const auto p = s.time().position(a["at"], "at");
        if (!p) return p.error();
        at = *p;
    }
    const Project before = s.song;
    std::vector<ClipId> made;
    for (std::size_t i = 0; i < board.clips.size(); ++i) {
        const auto& part = board.clips[i];
        Clip clip = part.clip;
        clip.start += at - board.start;
        if (clip.type == ClipType::audio) {
            if (!s.song.findMedia(clip.audio.media)) {
                const auto media = importMedia(s, part.file);
                if (!media) return media.error();
                clip.audio.media = *media;
            }
            if (part.seconds > 0.0) clip.length = std::max<Tick>(1, s.time().secondsAfter(clip.start, part.seconds));
        }
        const auto id = edit::placeClip(s.song, (*targets)[i], std::move(clip));
        if (!id) return id.error();
        made.push_back(*id);
    }
    reportLosses(before, s.song, made, s.warnings);
    return clipsOutcome(made);
}

Outcome notesOutcome(ClipId clip, edit::NoteIds ids) {
    Outcome out;
    out.data = {{"clip", clip.str()}, {"notes", ids.size()}};
    out.text = [clip, count = ids.size()](const Project& p) { return "+" + plural(static_cast<std::int64_t>(count), "note") + " in " + clipText(p, clip); };
    out.select = [clip, ids = std::move(ids)](EditorState& e) {
        e.clip = clip;
        e.notes = ids;
    };
    return out;
}

// Adds notes to a clip, whose starts are positions in its content already.
Result<Outcome> addCopies(EditScope& s, ClipId id, std::vector<Note> notes) {
    const auto before = notesById(*s.song.findClip(id)->midi);
    edit::NoteIds ids;
    for (auto& n : notes) {
        n.id = s.song.makeId<NoteId>();
        ids.push_back(n.id);
    }
    if (auto r = edit::editNotes(s.song, id, [&](MidiContent& m) { return edit::addNotes(m, notes); }); !r) return r.error();
    if (auto r = makeRoomFor(s, id, before); !r) return r.error();
    return notesOutcome(id, std::move(ids));
}

Result<Outcome> pasteNotes(EditScope& s, const Args& a, const Clipboard& board) {
    const EditorState& e = s.session().editor();
    std::optional<Tick> wanted;
    if (a.has("at")) {
        const auto p = s.time().position(a["at"], "at");
        if (!p) return p.error();
        wanted = *p;
    }
    const Clip* open = s.song.findClip(e.clip);
    ClipId id = open && open->type == ClipType::midi ? open->id : ClipId{};
    if (!id) {
        // Nothing is open: they get a clip of their own.
        const Track* track = s.song.findTrack(e.track);
        if (!track) return makeError("missing_target", "Open a clip or select an instrument track for the notes.");
        const Tick at = wanted.value_or(playhead(s.session(), s.time()));
        const Span bar = s.time().barAt(at);
        const auto made = edit::addMidiClip(s.song, track->id, bar.start, bar.length());
        if (!made) return made.error();
        id = *made;
        wanted = at;
    }
    const Clip clip = *s.song.findClip(id);
    if (!wanted) {
        const Tick here = playhead(s.session(), s.time());
        if (a.boolean("in_place")) wanted = board.start >= clip.start && board.start < clip.end() ? board.start : clip.start + std::max<Tick>(0, board.start - board.clipStart);
        else wanted = here >= clip.start && here < clip.end() ? here : clip.start;
    }
    if (*wanted < clip.start) return makeError("out_of_range", "at: " + clipName(clip) + " begins at " + s.time().text(clip.start) + ", after " + s.time().text(*wanted) + ".");
    std::vector<Note> notes = board.notes;
    for (auto& n : notes) {
        n.start += *wanted - board.start - contentStart(clip);
        if (loops(clip)) n.start = floorMod(n.start, clip.loopLength);
    }
    return addCopies(s, id, std::move(notes));
}

// --------------------------------------------------------------------------------------- duplicating
// Notes repeat after whole beats, or after whole bars when they take up a bar or more, so that a copy keeps the rhythm.
Result<Outcome> duplicateNotes(EditScope& s, const Chosen& c) {
    const BarTime time = s.time();
    const Clip clip = *s.song.findClip(c.open);
    const Span bar = time.barAt(c.span.start);
    const Tick unit = c.span.length() < bar.length() ? kTicksPerBeat : bar.length();
    const Tick shift = std::max<Tick>(1, (c.span.length() + unit - 1) / unit) * unit;
    const std::unordered_set<NoteId> wanted(c.notes.begin(), c.notes.end());
    std::vector<Note> notes;
    Tick last = 0;
    for (const auto& n : clip.midi->notes)
        if (wanted.count(n.id) != 0) {
            notes.push_back(n);
            notes.back().start += shift;
            last = std::max(last, notes.back().start);
        }
    if (loops(clip) && last >= clip.loopLength) {
        // The copy is to be heard, so the loop gets as many bars as it needs.
        const Tick length = time.barAt(contentStart(clip) + last).end - contentStart(clip);
        if (auto r = edit::setClipLoop(s.song, c.open, true, length); !r) return r.error();
        s.warnings.add(clipName(clip) + " loops " + time.lengthText(length, clip.start) + " now instead of " + time.lengthText(clip.loopLength, clip.start) + ", to hold the copy.", Warnings::Level::hint);
    }
    return addCopies(s, c.open, std::move(notes));
}

Result<Outcome> duplicateClips(EditScope& s, const Args& a, const Chosen& c) {
    const bool linked = a.boolean("linked");
    const Project before = s.song;
    std::vector<edit::ClipTarget> targets;
    for (const ClipId id : c.clips) targets.push_back({id, {}, s.song.findClip(id)->start + c.span.length()});
    auto made = c.clips.empty() ? copyRange(s.song, c.tracks, c.span, c.span.end, 1, {}, linked) : edit::copyClips(s.song, targets, linked);
    if (!made) return made.error();
    reportLosses(before, s.song, *made, s.warnings);
    Outcome out = clipsOutcome(*made);
    // Selected bars move along, so that doing it again goes on from there.
    out.select = [select = out.select, span = c.span, hasClips = !c.clips.empty()](EditorState& e) {
        const bool follows = e.rangeEnd > e.rangeStart && e.rangeStart == span.start && e.rangeEnd == span.end;
        if (hasClips || !follows) select(e);
        if (!follows) return;
        e.rangeStart += span.length();
        e.rangeEnd += span.length();
    };
    return out;
}

// ------------------------------------------------------------------------------------------ commands
CommandParam whatParam() { return optional("what", schema::oneOf({"clips", "notes"}, "Default: notes when some are selected, otherwise clips")); }

CommandResult selectAll(CommandContext& context, const Args& a) {
    EditorState& e = context.session.editor();
    const Project& p = context.project();
    const Clip* open = p.findClip(e.clip);
    const bool notes = a.has("what") ? a.text("what") == "notes" : !e.notes.empty();
    if (notes) {
        if (!open || open->type != ClipType::midi) return nothing("No clip with notes is open.");
        e.notes = heardIds(*open, {open->start, open->end()});
    } else {
        e.notes.clear();
        e.clips.clear();
        for (const auto& t : p.tracks)
            for (const auto& c : t->clips) e.clips.push_back(c->id);
    }
    e.notify();
    const auto count = static_cast<std::int64_t>(notes ? e.notes.size() : e.clips.size());
    return answer({{"selected", count}}, plural(count, notes ? "note" : "clip") + " selected");
}

}  // namespace

void addClipboardCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    using namespace schema;
    // Everything here works on what the user has selected, so all of it belongs into the palette.
    const auto add = [&](const char* name, const char* title, const char* titleZh, const char* description, CommandKind kind, std::vector<CommandParam> params, std::function<CommandResult(CommandContext&, const Args&)> run) {
        Command c;
        c.name = name;
        c.title = title;
        c.titleZh = titleZh;
        c.description = description;
        c.kind = kind;
        c.advanced = true;
        c.palette = true;
        c.params = std::move(params);
        c.run = std::move(run);
        registry.add(std::move(c));
    };
    static constexpr const char* kNothing = "Nothing is selected.";

    add("edit_copy", "Copy", "复制", "Puts the clips or notes that the user has selected on the clipboard of the program. To copy inside the song without touching the user's selection use clip_edit.", CommandKind::control, {whatParam()}, [memory](CommandContext& context, const Args& args) -> CommandResult {
        const auto c = chosen(context.session, context.project(), args);
        if (c.empty()) return nothing(kNothing);
        Clipboard board = copied(context.session, context.project(), c);
        const auto count = static_cast<std::int64_t>(board.notes.empty() ? board.clips.size() : board.notes.size());
        const std::string noun = board.notes.empty() ? "clip" : "note";
        memory->clipboard(context.session) = std::move(board);
        return answer({{"copied", count}, {"what", noun + "s"}}, plural(count, noun) + " copied");
    });
    add("edit_cut", "Cut", "剪切", "Copies the selected clips or notes and removes them.", CommandKind::edit, {whatParam()}, [memory](CommandContext& context, const Args& args) -> CommandResult {
        const auto c = chosen(context.session, context.project(), args);
        if (c.empty()) return nothing(kNothing);
        Clipboard board = copied(context.session, context.project(), c);
        auto result = runEdit(context, "Cut", [&](EditScope& s) { return removeChosen(s, c); });
        if (result) memory->clipboard(context.session) = std::move(board);
        return result;
    });
    add("edit_paste", "Paste", "粘贴",
        "Inserts what edit_copy or edit_cut took: clips on the selected track and those below it, notes into the open clip. Default position: the playhead; when it is outside of the open clip, the start of that clip.", CommandKind::edit,
        {untyped("at", "bar:beat"), optional("in_place", boolean("At the position and on the tracks it was copied from")), whatParam()}, [memory](CommandContext& context, const Args& args) -> CommandResult {
            const Clipboard& board = memory->clipboard(context.session);
            if (board.empty()) return nothing("Nothing has been copied yet.");
            const bool notes = !board.notes.empty();
            if (args.has("what") && (args.text("what") == "notes") != notes) return nothing(notes ? "The clipboard holds notes, not clips." : "The clipboard holds clips, not notes.");
            return runEdit(context, "Paste", [&](EditScope& s) { return notes ? pasteNotes(s, args, board) : pasteClips(s, args, board); });
        });
    add("edit_delete", "Delete", "删除", "Removes the selected clips or notes, or what the selected tracks play in the selected bars.", CommandKind::edit, {whatParam()}, [](CommandContext& context, const Args& args) -> CommandResult {
        const auto c = chosen(context.session, context.project(), args);
        if (c.empty()) return nothing(kNothing);
        return runEdit(context, "Delete", [&](EditScope& s) { return removeChosen(s, c); });
    });
    add("edit_duplicate", "Duplicate", "重复", "Repeats the selected clips or notes directly behind themselves and selects the copy.", CommandKind::edit, {optional("linked", boolean("Clips: the copies share their notes with the originals")), whatParam()},
        [](CommandContext& context, const Args& args) -> CommandResult {
            const auto c = chosen(context.session, context.project(), args);
            if (c.empty()) return nothing(kNothing);
            return runEdit(context, "Duplicate", [&](EditScope& s) { return c.notes.empty() ? duplicateClips(s, args, c) : duplicateNotes(s, c); });
        });
    add("edit_select_all", "Select all", "全选", "Selects all clips of the song, or all notes of the open clip.", CommandKind::control, {optional("what", oneOf({"clips", "notes"}, "Default: notes when some are selected already, otherwise clips"))}, selectAll);
}

}  // namespace bitlody::cmd
