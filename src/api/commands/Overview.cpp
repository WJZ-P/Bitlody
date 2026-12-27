// song_read: the whole song on one page, one line per track. What an AI reads first.
#include "api/commands/Commands.h"
#include "api/commands/support/Checks.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/Paths.h"
#include "api/commands/support/SongChords.h"
#include "core/Music.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace bitlody::cmd {

namespace {

struct Wanted {
    std::vector<TrackId> tracks;        // empty = all
    std::optional<Span> bars;
    bool chords = false, devices = false, automation = false, clips = false, media = false;

    bool has(TrackId id) const { return tracks.empty() || std::find(tracks.begin(), tracks.end(), id) != tracks.end(); }
    bool has(const Clip& c) const { return !bars || bars->overlaps(c.start, c.end()); }
};

std::string ago(double seconds) {
    if (seconds < 90.0) return numberText(std::max(1.0, std::floor(seconds)), 0) + " s ago";
    if (seconds < 5400.0) return numberText(std::floor(seconds / 60.0), 0) + " min ago";
    return seconds < 172800.0 ? numberText(std::floor(seconds / 3600.0), 0) + " h ago" : numberText(std::floor(seconds / 86400.0), 0) + " days ago";
}

// `user: playhead 25:1 (playing), selected t5 Chords, c9, 4 notes C4-G4 at 25:1-25:4; last edit 40 s ago: Move clip`
std::string userLine(CommandContext& context) {
    Session& session = context.session;
    const Project& p = context.project();
    const BarTime time(p);
    const EditorState& e = session.editor();
    const auto transport = session.engine().transport();
    std::string s = "user: playhead " + time.text(std::max<Tick>(0, static_cast<Tick>(std::llround(transport.tick)))) + (transport.recording ? " (recording)" : transport.playing ? " (playing)" : "");

    std::vector<std::string> selected;
    if (const Track* t = p.findTrack(e.track)) selected.push_back(trackName(*t));
    std::vector<std::string> clips;
    for (const ClipId id : e.clips)
        if (p.findClip(id) && clips.size() < 8) clips.push_back(id.str());
    if (!clips.empty()) selected.push_back(joined(clips, " "));
    if (const Clip* c = p.findClip(e.clip)) {
        if (clips.empty()) selected.push_back("clip " + c->id.str());
        int count = 0, low = 127, high = 0;
        Span at{edit::kMaxPosition, 0};
        for (const auto& n : c->midi->notes)
            if (e.isSelected(n.id)) {
                ++count;
                low = std::min<int>(low, n.pitch);
                high = std::max<int>(high, n.pitch);
                at = {std::min(at.start, c->start - c->offset + n.start), std::max(at.end, c->start - c->offset + n.end())};
            }
        if (count > 0) selected.push_back(plural(count, "note") + " " + noteName(low, prefersFlats(p.key)) + (high > low ? "-" + noteName(high, prefersFlats(p.key)) : "") + " at " + time.text(std::max<Tick>(0, at.start)) + "-" + time.text(std::max<Tick>(0, at.end)));
    }
    if (const Device* d = p.findDevice(e.device)) selected.push_back(deviceName(*d));
    if (e.rangeEnd > e.rangeStart) selected.push_back(time.text(Span{e.rangeStart, e.rangeEnd}));
    s += selected.empty() ? ", nothing selected" : ", selected " + joined(selected);

    const Document& doc = context.doc;
    if (doc.historyPosition() > 0) {
        const auto& last = doc.history()[doc.historyPosition() - 1];
        const double now = static_cast<double>(juce::Time::currentTimeMillis()) / 1000.0;
        s += "; last edit " + ago(now - last.time) + ": " + last.label + (last.actor.isAi() ? " (" + (last.actor.name.empty() ? "AI" : last.actor.name) + ")" : " (user)");
    }
    return s;
}

// `c14 9-16 (29), =c14 17-24 as c15`: linked clips share their notes.
std::string clipList(const Project& p, const Track& t, const Wanted& wanted, std::set<std::uint32_t>& links, std::map<std::uint32_t, ClipId>& firstOf) {
    static constexpr std::size_t kMost = 12;
    const BarTime time(p);
    std::vector<std::string> parts;
    std::size_t hidden = 0;
    for (const auto& ref : t.clips) {
        const Clip& c = *ref;
        if (!wanted.has(c)) continue;
        if (!wanted.clips && parts.size() == kMost) {
            ++hidden;
            continue;
        }
        std::string s = c.id.str();
        const bool isCopy = c.linkGroup != 0 && !links.insert(c.linkGroup).second;
        if (isCopy) s += "=" + firstOf[c.linkGroup].str();
        else if (c.linkGroup != 0) firstOf[c.linkGroup] = c.id;
        if (!c.name.empty() && !sameName(c.name, t.name) && !isCopy) s += " \"" + c.name + "\"";
        s += " " + time.shortText({c.start, c.end()});
        if (!isCopy && c.type == ClipType::midi) s += " (" + std::to_string(heardNotes(c)) + (c.loop ? ", loop " + time.lengthText(c.loopLength, c.start) : "") + ")";
        if (c.type == ClipType::audio) {
            if (c.loop) s += " loop " + time.lengthText(c.loopLength, c.start);
            if (!c.audio.warp.empty()) {
                s += " " + std::to_string(c.audio.warp.size() - 1) + " time anchors";
                if (wanted.clips)
                    for (std::size_t i = 0; i + 1 < c.audio.warp.size(); ++i)
                        s += " " + numberText(ticksToBeats(c.audio.warp[i].source), 6) + "->" + numberText(ticksToBeats(c.audio.warp[i].at), 6);
            }
        }
        if (c.muted) s += " muted";
        parts.push_back(std::move(s));
    }
    if (hidden > 0) parts.push_back("and " + std::to_string(hidden) + " more");
    return parts.empty() ? "no clips" : joined(parts);
}

std::string trackLine(CommandContext& context, const Track& t, const Wanted& wanted, std::set<std::uint32_t>& links, std::map<std::uint32_t, ClipId>& firstOf) {
    const Project& p = context.project();
    std::string s;
    for (TrackId up = t.parent; up; up = p.findTrack(up)->parent) s += "  ";
    std::vector<std::string> cells{trackName(t)};
    if (t.type != TrackType::master) cells.push_back(soundText(context.session, t));
    std::vector<std::string> automated;
    for (const auto& lane : t.automation)
        if (lane->enabled && !lane->points.empty()) automated.push_back(lane->target.device ? lane->target.device.str() + " " + lane->target.param : lane->target.param);
    const auto moving = [&](const char* what) { return std::find(automated.begin(), automated.end(), what) != automated.end() ? "~" : ""; };
    cells.push_back(levelText(t.volumeDb) + moving("volume") + " " + panText(t.pan) + moving("pan"));
    if (t.type == TrackType::instrument || t.type == TrackType::audio) cells.push_back(clipList(p, t, wanted, links, firstOf));
    if (const auto chain = chainText(context.session, p, t, false); !chain.empty()) cells.push_back("fx " + chain);
    std::vector<std::string> sends;
    for (const auto& send : t.sends)
        if (send.enabled) sends.push_back(send.target.str() + " " + levelText(send.levelDb));
    if (!sends.empty()) cells.push_back("to " + joined(sends));
    automated.erase(std::remove_if(automated.begin(), automated.end(), [](const auto& a) { return a == "volume" || a == "pan"; }), automated.end());
    if (!automated.empty()) cells.push_back("~" + joined(automated, " ~"));
    if (t.mute) cells.push_back("MUTED");
    if (t.solo) cells.push_back("SOLO");
    if (t.armed) cells.push_back("armed");
    if (t.frozenMedia) cells.push_back("frozen " + t.frozenMedia.str());
    if (t.locked) cells.push_back("LOCKED by the user");
    return s + joined(cells, " | ");
}

// Every device with the values that differ from its defaults.
void deviceLines(CommandContext& context, const Track& t, std::vector<std::string>& lines) {
    for (const auto& d : t.devices) {
        const DeviceParams params(context.session, *d);
        std::vector<std::string> values;
        for (const auto& spec : params.specs())
            if (params.isChanged(spec)) values.push_back(spec.id + " " + params.text(spec, params.value(spec)));
        std::string s = "  " + deviceText(context.session, context.project(), d->id);
        if (values.size() > 40) {
            values.resize(39);
            values.push_back("...");
        }
        s += values.empty() ? ": all at default" : ": " + joined(values);
        if (d->state->is_object() && !d->state->empty()) {
            const std::string state = d->state->dump(-1, ' ', false, Json::error_handler_t::replace);
            s += state.size() <= 300 ? "; state " + state : "; state with " + plural(static_cast<std::int64_t>(d->state->size()), "entry") + ", see device_info";
        }
        lines.push_back(std::move(s));
    }
}

// "chords verse 9-24: Am | F | C | G (4 times)", one line per section.
void chordLines(CommandContext& context, const Wanted& wanted, std::vector<std::string>& lines) {
    const Project& p = context.project();
    const BarTime time(p);
    std::vector<std::pair<std::string, Span>> parts;
    if (wanted.bars) parts.push_back({{}, *wanted.bars});
    else
        for (const auto& m : p.markers)
            if (m.length > 0) parts.push_back({m.name + " ", {m.pos, m.pos + m.length}});
    if (parts.empty() && time.songEnd() > 0) parts.push_back({{}, {0, time.songEnd()}});
    for (const auto& [name, span] : parts) {
        const auto text = chordsText(context.session, p, span);
        lines.push_back("chords " + name + time.shortText(span) + ": " + (text.empty() ? "none to make out" : text));
    }
}

Json trackJson(CommandContext& context, const Track& t) {
    const Project& p = context.project();
    Json clips = Json::array(), devices = Json::array(), sends = Json::array();
    for (const auto& c : t.clips) {
        Json j = {{"id", c->id.str()}, {"name", c->name}, {"type", toString(c->type)}, {"start", ticksToBeats(c->start)}, {"length", ticksToBeats(c->length)}, {"muted", c->muted}, {"linked", !linkedClips(p, *c).empty()}};
        if (c->type == ClipType::midi) j["notes"] = heardNotes(*c);
        else {
            j["media"] = c->audio.media.str();
            j["offset_seconds"] = c->audio.offsetSeconds;
            j["content_offset"] = ticksToBeats(c->offset);
            j["loop"] = c->loop;
            if (c->loop) j["loop_length"] = ticksToBeats(c->loopLength);
            auto& list = j["anchors"] = Json::array();
            for (std::size_t i = 0; i + 1 < c->audio.warp.size(); ++i) {
                const auto& point = c->audio.warp[i];
                list.push_back({{"source", ticksToBeats(point.source)}, {"at", ticksToBeats(point.at)}});
            }
        }
        clips.push_back(std::move(j));
    }
    for (const auto& d : t.devices) devices.push_back({{"id", d->id.str()}, {"type", d->type}, {"name", d->name}, {"on", d->enabled}});
    for (const auto& s : t.sends) sends.push_back({{"to", s.target.str()}, {"level", s.levelDb}, {"on", s.enabled}});
    return {{"id", t.id.str()}, {"name", t.name}, {"type", toString(t.type)}, {"sound", soundText(context.session, t)}, {"group", t.parent.str()}, {"volume", t.volumeDb}, {"pan", t.pan}, {"mute", t.mute}, {"solo", t.solo},
            {"armed", t.armed}, {"locked", t.locked}, {"frozen", static_cast<bool>(t.frozenMedia)}, {"clips", std::move(clips)}, {"devices", std::move(devices)}, {"sends", std::move(sends)}};
}

CommandResult readSong(CommandContext& context, const Args& args) {
    const Project& p = context.project();
    const BarTime time(p);
    Wanted wanted;
    if (args.has("track")) {
        const auto tracks = findTracks(p, args["track"], "track");
        if (!tracks) return tracks.error();
        wanted.tracks = *tracks;
    }
    if (args.has("bars")) {
        const auto bars = time.range(args["bars"], "bars");
        if (!bars) return bars.error();
        wanted.bars = *bars;
    }
    if (args.has("include"))
        for (const auto& i : args["include"]) {
            if (i == "chords") wanted.chords = true;
            if (i == "devices") wanted.devices = true;
            if (i == "automation") wanted.automation = true;
            if (i == "clips") wanted.clips = true;
            if (i == "files") wanted.media = true;
        }

    std::vector<std::string> lines;
    lines.push_back("\"" + p.name + "\"" + (p.author.empty() ? "" : " by " + p.author) + " rev " + std::to_string(context.doc.revision()) + (context.isProposal() ? " (your proposal, not applied yet)" : "") + " | " + tempoText(p) + " " + metersText(p) + " | " + keyText(p.key)
                    + (p.swing > 0.0 ? " | swing " + numberText(p.swing * 100.0, 0) + "%" : "") + " | " + songLengthText(p) + " | C4 = 60");
    if (std::any_of(p.meters.begin(), p.meters.end(), [](const Meter& m) { return m.den == 8 || m.den == 16; })) lines.push_back("In x/8 meters a beat in bar:beat is an eighth note.");
    if (const auto sections = sectionsText(p); !sections.empty()) lines.push_back("sections: " + sections);
    lines.push_back(userLine(context));

    std::set<std::uint32_t> links;
    std::map<std::uint32_t, ClipId> firstOf;
    Json tracks = Json::array();
    const auto add = [&](const Track& t) {
        if (!wanted.has(t.id)) return;
        lines.push_back(trackLine(context, t, wanted, links, firstOf));
        if (wanted.devices) deviceLines(context, t, lines);
        if (wanted.automation)
            for (const auto& lane : t.automation) lines.push_back("  " + laneText(context.session, p, lane->id, wanted.bars.value_or(Span{}), 24));
        tracks.push_back(trackJson(context, t));
    };
    if (p.tracks.empty()) lines.push_back("no tracks yet; track_edit adds some");
    else lines.push_back("track | sound | level, pan | clips: bars (notes) | effects, sends; ~ = automated");
    for (const auto& t : p.tracks) add(*t);
    add(*p.master);

    if (wanted.chords) chordLines(context, wanted, lines);
    if (wanted.media)
        for (const auto& m : p.media) lines.push_back("file " + m.id.str() + " \"" + m.name + "\" " + clockText(m.seconds()) + (m.bpm > 0.0 ? ", " + numberText(m.bpm, 2) + " BPM" : "") + ", " + pathText(context.session.engine().media().fileOf(m)));
    if (!p.notes.empty()) lines.push_back("project notes: " + p.notes);

    Warnings warnings;
    checkSong(context.session, p, !context.isProposal(), warnings);
    Json data = {{"name", p.name}, {"author", p.author}, {"notes", p.notes}, {"revision", context.doc.revision()}, {"bpm", p.tempo.front().bpm}, {"meter", meterText(p.meters.front())}, {"key", keyText(p.key)}, {"swing", p.swing},
                 {"beats", ticksToBeats(p.contentEnd())}, {"seconds", time.map().ticksToSeconds(static_cast<double>(p.contentEnd()))}, {"tracks", std::move(tracks)}};
    Json sections = Json::array();
    for (const auto& m : p.markers) sections.push_back({{"id", m.id.str()}, {"name", m.name}, {"start", ticksToBeats(m.pos)}, {"length", ticksToBeats(m.length)}});
    data["sections"] = std::move(sections);
    return answer(std::move(data), joined(lines, "\n"), &warnings);
}

}  // namespace

void addOverviewCommands(CommandRegistry& registry, const MemoryPtr&) {
    Command c;
    c.name = "song_read";
    c.title = "Read song";
    c.titleZh = "读取歌曲";
    c.description = "Start here. Shows the song on one page: tempo, key, sections, what the user has selected (\"this\", \"here\"), and one line per track with sound, level, clips (c14 9-16 (52) = clip id, bars, notes) and effects. "
                    "Notes are read with notes_read. Ask for more only when you need it: {\"include\":[\"devices\"],\"track\":\"Bass\"}.";
    c.kind = CommandKind::query;
    c.params = {optional("include", schema::list(schema::oneOf({"chords", "devices", "automation", "clips", "files"}, {}), "chords = harmony per section, devices = parameter values, automation = points, clips = all clips, files = audio files")), untyped("track", "Only these tracks"),
                untyped("bars", "Only clips in \"9-16\"")};
    c.run = readSong;
    registry.add(std::move(c));
}

}  // namespace bitlody::cmd
