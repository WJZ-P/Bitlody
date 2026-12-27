// clip_edit and the single commands for clips: placing, copying, cutting, looping, audio settings.
#include "api/commands/Commands.h"
#include "api/commands/support/ClipEdits.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"
#include "core/AudioTime.h"

#include <algorithm>
#include <cmath>

namespace bitlody::cmd {

void addAudioJoinCommand(CommandRegistry& registry, const MemoryPtr& memory);

namespace {

Tick firstStart(const Project& p, const std::vector<ClipId>& ids) {
    Tick start = edit::kMaxPosition;
    for (const ClipId id : ids) start = std::min(start, p.findClip(id)->start);
    return start;
}
Tick lastEnd(const Project& p, const std::vector<ClipId>& ids) {
    Tick end = 0;
    for (const ClipId id : ids) end = std::max(end, p.findClip(id)->end());
    return end;
}

// The track that a block of clips goes to; empty when everything stays on its own track.
Result<TrackId> readTargetTrack(EditScope& s, const Args& a, const std::vector<ClipId>& ids, const char* name) {
    if (!a.has(name)) return TrackId{};
    const auto to = findTrack(s.song, a.text(name));
    if (!to) return to.error();
    const Track* first = nullptr;
    s.song.findClip(ids.front(), &first);
    for (const ClipId id : ids) {
        const Track* owner = nullptr;
        s.song.findClip(id, &owner);
        if (owner->id != first->id) return makeError("invalid_params", std::string(name) + ": the clips come from several tracks, so they cannot all go to one.", "Move them one track at a time.");
    }
    return *to;
}

// ------------------------------------------------------------------------------------- operations
Result<Outcome> addOne(EditScope& s, const Args& a) {
    const auto track = s.track(a);
    if (!track) return track.error();
    const Track* t = s.song.findTrack(*track);
    const BarTime time = s.time();
    Tick at = 0;
    if (a.has("at")) {
        const auto p = time.position(a["at"], "at");
        if (!p) return p.error();
        at = *p;
    } else if (s.useSelection) {
        at = time.barAt(static_cast<Tick>(s.session().engine().transport().tick)).start;
    } else if (!t->clips.empty()) {
        at = time.wholeBars({t->clips.back()->start, t->clips.back()->end()}).end;
    }
    const Project before = s.song;
    Result<Outcome> out = makeError("internal", {});
    if (a.has("file")) {
        const auto id = addAudioFile(s, a, a.text("file"), *track, at);
        out = id ? Result<Outcome>(clipsOutcome({*id})) : Result<Outcome>(id.error());
    } else {
        for (const char* field : {"gain", "pitch", "fade_in", "fade_out", "stretch", "bpm", "reverse"})
            if (a.has(field)) return makeError("invalid_params", std::string(field) + " is for audio, but no \"file\" was given.");
        Tick length = time.plusBars(at, 1.0) - at;
        if (a.has("length")) {
            const auto l = time.length(a["length"], at, "length");
            if (!l) return l.error();
            length = *l;
        }
        const auto id = edit::addMidiClip(s.song, *track, at, length, std::string(trimmed(a.text("name"))));
        out = id ? Result<Outcome>(clipsOutcome({*id})) : Result<Outcome>(id.error());
    }
    if (!out) return out;
    const auto id = ClipId::parse(out->data["clip"].get<std::string>()).value_or(ClipId{});
    if (a.has("color")) {
        const auto c = readColor(a["color"], "color");
        if (!c) return c.error();
        s.song.editClip(id)->color = *c;
    }
    reportLosses(before, s.song, {id}, s.warnings);
    return out;
}

Result<Outcome> setSome(EditScope& s, const Args& a) {
    const auto ids = s.clips(a);
    if (!ids) return ids.error();
    const auto fields = readAudioSettings(s, a, s.song.findClip(ids->front())->start);
    if (!fields) return fields.error();
    edit::ClipChanges changes = fields->changes;
    if (fields->any)
        for (const ClipId id : *ids)
            if (const Clip* c = s.song.findClip(id); c->type == ClipType::midi)
                return makeError("wrong_type", clipName(*c) + " holds notes; gain, pitch, fades, stretch and reverse are for audio clips.", "Use notes_transform for notes, or the volume of the track.");
    if (a.has("name")) changes.name = std::string(trimmed(a.text("name")));
    if (a.has("mute")) changes.muted = a.boolean("mute");
    if (a.has("color")) {
        const bool own = !(a["color"].is_string() && sameName(a.text("color"), "track")) && a["color"] != -1;
        const auto c = own ? readColor(a["color"], "color") : Result<int>(-1);
        if (!c) return c.error();
        changes.color = *c;
    }
    const Project before = s.song;
    if (auto r = edit::setClips(s.song, *ids, changes); !r) return r.error();
    reportLosses(before, s.song, *ids, s.warnings);
    Outcome out = clipsOutcome(*ids);
    out.select = nullptr;
    return out;
}

Result<Outcome> moveSome(EditScope& s, const Args& a) {
    const auto ids = s.clips(a);
    if (!ids) return ids.error();
    const auto to = readTargetTrack(s, a, *ids, "track");
    if (!to) return to.error();
    const Tick first = firstStart(s.song, *ids);
    Tick shift = 0;
    if (a.has("to")) {
        const auto p = s.time().position(a["to"], "to");
        if (!p) return p.error();
        shift = *p - first;
    } else if (a.has("by")) {
        const auto by = s.time().shift(a["by"], first, "by");
        if (!by) return by.error();
        shift = std::max(*by, -first);
    } else if (!*to) {
        return makeError("invalid_params", "Where should the clip go?", "Give \"to\" (a position), \"by\" (e.g. \"-1 bar\") or \"track\".");
    }
    std::vector<edit::ClipTarget> targets;
    for (const ClipId id : *ids) targets.push_back({id, *to, s.song.findClip(id)->start + shift});
    const Project before = s.song;
    if (auto r = edit::moveClips(s.song, targets); !r) return r.error();
    reportLosses(before, s.song, *ids, s.warnings);
    return clipsOutcome(*ids);
}

// Copies the part of some tracks between two positions.
Result<Outcome> copyBars(EditScope& s, const Args& a) {
    const auto tracks = s.tracks(a);
    if (!tracks) return tracks.error();
    const BarTime time = s.time();
    const auto range = time.range(a["bars"], "bars");
    if (!range) return range.error();
    Tick to = range->end;
    if (a.has("to")) {
        const auto p = time.position(a["to"], "to");
        if (!p) return p.error();
        to = *p;
    }
    TrackId other;
    if (a.has("to_track")) {
        if (tracks->size() > 1) return makeError("invalid_params", "to_track: the clips come from several tracks, so they cannot all go to one.");
        const auto t = findTrack(s.song, a.text("to_track"));
        if (!t) return t.error();
        other = *t;
    }
    const Project before = s.song;
    const auto made = copyRange(s.song, *tracks, *range, to, a.integer("times", 1), other, a.boolean("linked"));
    if (!made) return made.error();
    if (made->empty()) return makeError("empty", "There are no clips in " + time.text(*range) + " on " + trackName(s.song, tracks->front()) + (tracks->size() > 1 ? " and the other tracks." : "."));
    reportLosses(before, s.song, *made, s.warnings);
    return clipsOutcome(*made);
}

Result<Outcome> copySome(EditScope& s, const Args& a) {
    if (a.has("bars")) {
        if (a.has("clip")) return makeError("invalid_params", "Give either \"clip\", or \"track\" and \"bars\".");
        return copyBars(s, a);
    }
    const auto ids = s.clips(a);
    if (!ids) return ids.error();
    const auto to = readTargetTrack(s, a, *ids, "to_track");
    if (!to) return to.error();
    const Tick first = firstStart(s.song, *ids), span = lastEnd(s.song, *ids) - first;
    Tick at = *to ? first : first + span;
    if (a.has("to")) {
        const auto p = s.time().position(a["to"], "to");
        if (!p) return p.error();
        at = *p;
    }
    const int times = a.integer("times", 1);
    const Project before = s.song;
    std::vector<edit::ClipTarget> targets;
    for (int i = 0; i < times; ++i)
        for (const ClipId id : *ids) targets.push_back({id, *to, at + i * span + (s.song.findClip(id)->start - first)});
    const auto copies = edit::copyClips(s.song, targets, a.boolean("linked"));
    if (!copies) return copies.error();
    reportLosses(before, s.song, *copies, s.warnings);
    return clipsOutcome(*copies);
}

Result<Outcome> splitSome(EditScope& s, const Args& a) {
    const auto ids = s.clips(a);
    if (!ids) return ids.error();
    const auto at = s.position(a, "at");
    if (!at) return at.error();
    std::vector<ClipId> parts;
    for (const ClipId id : *ids) {
        const Clip* c = s.song.findClip(id);
        if (ids->size() > 1 && (*at <= c->start || *at >= c->end())) continue;      // of several clips, those at the place
        const auto right = edit::splitClip(s.song, id, *at);
        if (!right) return right.error();
        parts.push_back(id);
        parts.push_back(*right);
    }
    if (parts.empty()) return makeError("out_of_range", "None of the clips reaches over " + s.time().text(*at) + ".");
    return clipsOutcome(parts);
}

Result<Outcome> joinSome(EditScope& s, const Args& a) {
    const auto ids = s.clips(a);
    if (!ids) return ids.error();
    if (s.song.findClip(ids->front())->type == ClipType::audio)
        return makeError("wrong_type", "Use audio_join to render audio clips together, with optional crossfades.");
    const auto id = edit::joinClips(s.song, *ids);
    if (!id) return id.error();
    return clipsOutcome({*id});
}

Result<Outcome> resizeOne(EditScope& s, const Args& a) {
    const auto id = s.clip(a);
    if (!id) return id.error();
    if (!a.has("start") && !a.has("end") && !a.has("length")) return makeError("invalid_params", "Give \"start\", \"end\" or \"length\".");
    if (a.has("end") && a.has("length")) return makeError("invalid_params", "Give \"end\" or \"length\", not both.");
    const Project before = s.song;
    const BarTime time = s.time();
    const auto pull = [&](edit::Edge edge, Tick wanted) -> Result<void> {
        const auto went = edit::resizeClip(s.song, *id, edge, wanted);
        if (!went) return went.error();
        if (*went != wanted) s.warnings.add(clipName(*s.song.findClip(*id)) + " could only be pulled to " + time.text(*went) + ", because its content " + (edge == edit::Edge::start ? "begins" : "ends") + " there.");
        return {};
    };
    if (a.has("start")) {
        const auto p = time.position(a["start"], "start");
        if (!p) return p.error();
        if (auto r = pull(edit::Edge::start, *p); !r) return r.error();
    }
    if (a.has("end") || a.has("length")) {
        const Tick start = s.song.findClip(*id)->start;
        auto end = a.has("end") ? time.position(a["end"], "end") : time.length(a["length"], start, "length");
        if (!end) return end.error();
        if (auto r = pull(edit::Edge::end, a.has("end") ? *end : start + *end); !r) return r.error();
    }
    reportLosses(before, s.song, {*id}, s.warnings);
    Outcome out = clipsOutcome({*id});
    out.select = nullptr;
    return out;
}

Result<Outcome> loopSome(EditScope& s, const Args& a) {
    const auto ids = s.clips(a);
    if (!ids) return ids.error();
    const Project before = s.song;
    const BarTime time = s.time();
    const bool on = a.boolean("on", a.has("length") || a.has("end") || !s.song.findClip(ids->front())->loop);
    for (const ClipId id : *ids) {
        const Clip* c = s.song.findClip(id);
        if (!c) return makeError("not_possible", "Extending one loop would erase another selected clip.");
        Tick length = 0;
        if (a.has("length")) {
            const auto l = time.length(a["length"], c->start, "length");
            if (!l) return l.error();
            length = *l;
        }
        if (auto r = edit::setClipLoop(s.song, id, on, length); !r) return r.error();
        if (a.has("end")) {
            const auto end = time.position(a["end"], "end");
            if (!end) return end.error();
            const auto went = edit::resizeClip(s.song, id, edit::Edge::end, *end);
            if (!went) return went.error();
        }
    }
    reportLosses(before, s.song, *ids, s.warnings);
    Outcome out = clipsOutcome(*ids);
    out.select = nullptr;
    return out;
}

Result<Outcome> warpOne(EditScope& s, const Args& a) {
    const auto id = s.clip(a);
    if (!id) return id.error();
    if (a["anchors"].size() > kMaxAudioAnchors) return makeError("out_of_range", "An audio clip supports up to 1024 anchors.");
    std::vector<AudioAnchor> points;
    for (const auto& point : a["anchors"])
        points.push_back({beatsToTicks(point.at("at").get<double>()), beatsToTicks(point.at("source").get<double>())});
    if (const auto result = edit::setAudioWarp(s.song, *id, std::move(points)); !result) return result.error();
    Outcome out = clipsOutcome({*id});
    out.data["anchors"] = a["anchors"];
    out.select = nullptr;
    return out;
}

Result<Outcome> unlinkSome(EditScope& s, const Args& a) {
    const auto ids = s.clips(a);
    if (!ids) return ids.error();
    if (auto r = edit::makeUnique(s.song, *ids); !r) return r.error();
    Outcome out = clipsOutcome(*ids);
    out.select = nullptr;
    return out;
}

Result<Outcome> removeSome(EditScope& s, const Args& a) {
    const auto ids = s.clips(a);
    if (!ids) return ids.error();
    std::vector<std::string> lost;
    for (const ClipId id : *ids) lost.push_back("removed " + clipText(s.song, id));
    if (lost.size() > 8) {
        lost.resize(7);
        lost.push_back("and " + std::to_string(ids->size() - 7) + " more clips");
    }
    if (auto r = edit::removeClips(s.song, *ids); !r) return r.error();
    Outcome out;
    out.data = {{"removed", idList(*ids)}};
    out.text = [lost](const Project&) { return joined(lost, "\n"); };
    return out;
}

Result<Outcome> clearRange(EditScope& s, const Args& a) {
    const auto tracks = s.tracks(a);
    if (!tracks) return tracks.error();
    const BarTime time = s.time();
    const auto range = time.range(a["bars"], "bars");
    if (!range) return range.error();
    std::vector<std::string> names;
    int hit = 0;
    for (const TrackId id : *tracks) {
        for (const auto& c : s.song.findTrack(id)->clips) hit += range->overlaps(c->start, c->end()) ? 1 : 0;
        if (auto r = edit::makeRoom(s.song, id, range->start, range->end); !r) return r.error();
        names.push_back(trackName(s.song, id));
    }
    Outcome out;
    out.data = {{"clips", hit}};
    out.text = [line = time.text(*range) + " cleared on " + joined(names) + (hit == 0 ? " (there was nothing)" : "")](const Project&) { return line; };
    return out;
}

// Moves the content inside the window of a clip.
Result<Outcome> slipSome(EditScope& s, const Args& a) {
    const auto ids = s.clips(a);
    if (!ids) return ids.error();
    const BarTime time = s.time();
    for (const ClipId id : *ids) {
        const auto by = time.shift(a["by"], s.song.findClip(id)->start, "by");
        if (!by) return by.error();
        Clip& c = *s.song.editClip(id);
        if (c.type == ClipType::midi) {
            const Tick offset = c.offset - *by;
            c.offset = c.loop ? floorMod(offset, c.loopLength) : std::max<Tick>(0, offset);
            if (!c.loop && offset < 0) s.warnings.add(clipName(c) + ": the content begins at the clip start and cannot go further right.");
        } else {
            const double from = time.map().ticksToSeconds(static_cast<double>(c.start)), to = time.map().ticksToSeconds(static_cast<double>(c.start + *by));
            const double speed = c.audio.stretch != StretchMode::off && c.audio.bpm > 0.0 ? time.map().bpmAt(static_cast<double>(c.start)) / c.audio.bpm : 1.0;
            const Media* media = s.song.findMedia(c.audio.media);
            const double wanted = c.audio.offsetSeconds - (to - from) * speed * (c.audio.reversed ? -1.0 : 1.0);
            c.audio.offsetSeconds = std::clamp(wanted, 0.0, media ? media->seconds() : 1.0e9);
        }
    }
    Outcome out = clipsOutcome(*ids);
    out.select = nullptr;
    return out;
}

}  // namespace

void addClipCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    const auto target = [](const char* text = "Clip id or name, or a list") { return untyped("clip", text, true); };
    const auto selected = [](const char* text = "Clip id or name, or a list. Default: the selected clips") { return untyped("clip", text); };
    const auto name = optional("name", schema::text({}));
    const auto color = untyped("color", "0-15, \"blue\", or \"track\"");
    const std::vector<CommandParam> audio = {untyped("gain", "\"-3dB\""), untyped("pitch", "Semitones, \"-2st\""), untyped("fade_in", "Length"), untyped("fade_out", "Length"),
                                             optional("stretch", schema::oneOf({"off", "repitch", "stretch"}, "Follow the song tempo: off = own speed, stretch keeps the pitch")),
                                             optional("bpm", schema::number("Tempo of the file", 10, 999)), optional("reverse", schema::boolean({}))};
    const auto with = [](std::vector<CommandParam> a, const std::vector<CommandParam>& b) {
        a.insert(a.end(), b.begin(), b.end());
        return a;
    };

    Tool tool;
    tool.name = "clip_edit";
    tool.title = "Edit clips";
    tool.titleZh = "编辑片段";
    tool.description = "Arranges clips: adds, moves, copies, loops, warps, cuts and removes them, and imports audio files. For audio joins and boundary crossfades use audio_join. Clips on a track never overlap: what is placed last replaces what was there. "
                       "Examples: {\"op\":\"copy\",\"clip\":\"c3\",\"to\":\"9\",\"times\":2,\"linked\":true}, {\"op\":\"copy\",\"track\":\"Bass\",\"bars\":\"1-8\",\"to\":\"17\"}, {\"op\":\"loop\",\"clip\":\"c3\",\"length\":\"4 bars\",\"end\":\"17\"}, "
                       "{\"op\":\"clear\",\"track\":[\"Kick\",\"Bass\"],\"bars\":\"9-12\"}, {\"op\":\"add\",\"track\":\"Vox\",\"file\":\"C:/audio/take 2.wav\",\"at\":\"9\",\"stretch\":\"off\"}.";
    tool.operations = {
        {"add", "clip_add", "Add clip", "添加片段",
         "Adds an empty clip for notes, or a clip that plays an audio file (\"file\", on an audio track; the file is copied into the song folder). To write notes use notes_write, which makes clips by itself. Default position: the bar of the playhead.",
         with({untyped("track", "Track id or name"), untyped("at", "bar:beat"), untyped("length", "\"4 bars\", or beats"), name, color, optional("file", schema::text("Path of an audio file"))}, audio), true, addOne},
        {"set", "clip_set", "Change clip", "修改片段", "Changes name, colour or mute of clips, and for audio clips gain, pitch, fades, speed and direction. Only what is given changes. Example: {\"clip\":\"c4\",\"gain\":\"-3dB\",\"fade_in\":\"1 beat\"}.",
         with({target(), name, color, optional("mute", schema::boolean({}))}, audio), false, setSome},
        {"move", "clip_move", "Move clip", "移动片段", "Moves clips to a position (\"to\"), by an amount (\"by\") or to another track. Several clips keep their distances.",
         {selected(), untyped("to", "bar:beat"), untyped("by", "\"-1 bar\", beats"), untyped("track", "Track to move to")}, false, moveSome},
        {"copy", "clip_duplicate", "Duplicate clip", "复制片段",
         "Copies clips, or the part of tracks between two positions (\"track\" and \"bars\"). Without \"to\" the copy comes directly behind the original. \"linked\" copies share their notes: editing one changes all. Example: {\"clip\":\"c3\",\"times\":3,\"linked\":true}.",
         {selected(), untyped("track", "With \"bars\": where to copy from"), untyped("bars", "\"1-8\""), untyped("to", "bar:beat"), optional("to_track", schema::text("Default: the same track")), optional("times", schema::integer({}, 1, 256)), optional("linked", schema::boolean("Copies share their notes"))},
         true, copySome},
        {"split", "clip_split", "Split clip", "切开片段", "Cuts clips in two at a position. Default: the selected clips at the playhead.", {selected(), untyped("at", "bar:beat")}, true, splitSome},
        {"join", "clip_join", "Join clips", "合并片段", "Turns several note clips of one track into one. With a single looped clip it writes the loop out as notes.", {selected()}, true, joinSome},
        {"resize", "clip_resize", "Resize clip", "调整片段长度", "Moves the start or the end of a clip. The notes stay where they are in the song.", {untyped("clip", "Clip id or name. Default: the selected clip"), untyped("start", "bar:beat"), untyped("end", "bar:beat"), untyped("length", "\"4 bars\", or beats")}, false, resizeOne},
        {"warp", "clip_warp", "Audio time anchors", "音频时间锚点", "Replace tape-style time anchors. Each {source, at} maps a source beat to a playback beat, both local to the content (one pass for loops). Both columns must increase. The endpoints are fixed. [] clears anchors.",
         {target(), required("anchors", schema::list(schema::object({required("source", schema::number("Original beat", 0, 1000000)), required("at", schema::number("Playback beat", 0, 1000000))}, {}), "Local beat positions"))}, false, warpOne},
        {"loop", "clip_loop", "Loop clip", "循环片段", "Repeats the first \"length\" of a MIDI or audio clip until its end; \"end\" pulls the clip longer in the same step. Example: {\"clip\":\"c3\",\"length\":\"2 bars\",\"end\":\"17\"}.",
         {selected(), optional("on", schema::boolean("Default: switches between on and off")), untyped("length", "\"4 bars\", or beats"), untyped("end", "bar:beat")}, true, loopSome},
        {"unlink", "clip_make_unique", "Make clip unique", "取消片段链接", "Ends the link to other clips, so that editing the notes changes only this one.", {selected()}, true, unlinkSome},
        {"clear", "clip_clear_range", "Clear bars", "清空小节", "Removes what tracks play between two positions; clips are cut where needed. Example: {\"track\":[\"Kick\",\"Bass\"],\"bars\":\"9-12\"}.", {untyped("track", "Track ids or names"), untyped("bars", "\"9-12\"", true)}, false, clearRange},
        {"remove", "clip_remove", "Delete clip", "删除片段", "Deletes clips.", {selected()}, true, removeSome},
        {"", "clip_slip", "Slip clip content", "滑移片段内容", "Moves the content of clips while their edges stay. Example: {\"clip\":\"c4\",\"by\":\"1/16\"}.", {selected(), untyped("by", "\"-1 beat\", \"1/16\"", true)}, false, slipSome},
    };
    addTool(registry, std::move(tool));
    addAudioJoinCommand(registry, memory);
}

}  // namespace bitlody::cmd
