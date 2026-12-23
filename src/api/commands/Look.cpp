// look: pictures of the song for an AI, and for showing to the user: piano roll, arrangement, spectrogram and
// level balance. Pictures give the shape of things; exact notes and numbers come from notes_read and analyze.
#include "api/ApiServer.h"
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/Pictures.h"
#include "core/Music.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <set>
#include <utility>

namespace bitlody::cmd {

namespace {

struct Subject {
    std::vector<TrackId> tracks;        // empty = all
    Span range;
    bool wholeSong = false;
};

// What the parameters "track", "clip" and "bars" mean together.
Result<Subject> readSubject(const Project& p, const Args& args) {
    const BarTime time(p);
    Subject s;
    std::optional<Span> range;
    if (args.has("track")) {
        const auto tracks = findTracks(p, args["track"], "track");
        if (!tracks) return tracks.error();
        s.tracks = *tracks;
    }
    if (args.has("clip")) {
        const auto id = findClip(p, args.text("clip"), s.tracks.size() == 1 ? s.tracks.front() : TrackId{});
        if (!id) return id.error();
        const Track* owner = nullptr;
        const Clip* clip = p.findClip(*id, &owner);
        s.tracks = {owner->id};
        range = Span{clip->start, clip->end()};
    }
    if (args.has("bars")) {
        const auto bars = time.range(args["bars"], "bars");
        if (!bars) return bars.error();
        range = *bars;
    }
    if (!range) {
        if (time.songEnd() <= 0) return makeError("empty", "The song has no clips yet, so there is nothing to see or hear.", "Write notes with notes_write or add clips first.");
        range = Span{0, time.wholeBars({0, time.songEnd()}).end};
        s.wholeSong = true;
    }
    s.range = *range;
    return s;
}

std::string subjectText(const Project& p, const Subject& s) {
    std::vector<std::string> names;
    for (const TrackId id : s.tracks)
        if (names.size() < 6) names.push_back(trackName(p, id));
    if (s.tracks.size() > names.size()) names.push_back("and " + std::to_string(s.tracks.size() - names.size()) + " more");
    return (names.empty() ? std::string("all tracks") : joined(names)) + ", " + BarTime(p).text(s.range);
}

// ------------------------------------------------------------------------------- pictures of notes
int colorOf(const Track& t, const Clip& c) { return c.color >= 0 ? c.color : t.color; }

std::vector<RollPicture::Note> notesIn(const Track& t, const Span& range) {
    std::vector<RollPicture::Note> out;
    for (const auto& c : t.clips)
        if (range.overlaps(c->start, c->end()))
            visitClipNotes(*c, [&](const Note& n, Tick start, Tick length) {
                if (range.overlaps(start, start + length)) out.push_back({n.pitch, n.velocity, start, length, n.muted || c->muted});
            });
    return out;
}

// The pads of a drum kit that are used, from low to high.
std::vector<std::pair<int, std::string>> drumRows(const Device& kit, const std::vector<RollPicture::Part>& parts) {
    std::set<int> used;
    for (const auto& part : parts)
        for (const auto& n : part.notes) used.insert(n.pitch);
    std::vector<std::pair<int, std::string>> rows;
    const auto* spec = findDeviceSpec(kit.type);
    if (spec && spec->noteNames)
        for (const auto& [pitch, name] : spec->noteNames(*kit.state))
            if (used.erase(pitch) > 0) rows.emplace_back(pitch, name);
    for (const int pitch : used) rows.emplace_back(pitch, noteName(pitch));
    std::sort(rows.begin(), rows.end());
    return rows;
}

Result<std::pair<gfx::Image, std::string>> lookAtRoll(CommandContext& context, Memory& memory, Subject s, const std::string& title) {
    const Project& p = context.project();
    RollPicture picture;
    picture.title = title;
    picture.key = p.key;
    picture.flats = prefersFlats(p.key);
    std::vector<TrackId> tracks = s.tracks;
    if (tracks.empty())
        for (const auto& t : p.tracks)
            if (!t->clips.empty() && t->type == TrackType::instrument && !isDrumKit(context.session, *t)) tracks.push_back(t->id);
    if (tracks.size() > 6) return makeError("too_many", "A piano roll shows at most 6 tracks, these are " + std::to_string(tracks.size()) + ".", "Name the ones you want to compare, or use the view \"arrangement\".");
    bool drums = !tracks.empty();
    const Device* kit = nullptr;
    int count = 0;
    for (const TrackId id : tracks) {
        const Track& t = *p.findTrack(id);
        if (t.type != TrackType::instrument) return makeError("wrong_type", trackName(t) + " has no notes.", "Use the view \"spectrogram\" for audio.");
        RollPicture::Part part;
        part.name = trackName(t);
        part.color = t.color;
        part.notes = notesIn(t, s.range);
        count += static_cast<int>(part.notes.size());
        drums = drums && isDrumKit(context.session, t);
        if (!kit) kit = instrumentOf(context.session, t);
        picture.parts.push_back(std::move(part));
    }
    if (count == 0) return makeError("empty", "There are no notes in " + subjectText(p, s) + ".", "song_read shows where the clips are.");
    if (drums && kit) picture.rows = drumRows(*kit, picture.parts);
    auto image = drawRoll(memory.drawing(), {BarTime(p), s.range}, picture);
    return std::pair(std::move(image), plural(count, "note") + "; brighter = louder. For exact notes use notes_read.");
}

std::pair<gfx::Image, std::string> lookAtArrangement(CommandContext& context, Memory& memory, const Subject& s, const std::string& title) {
    const Project& p = context.project();
    ArrangementPicture picture;
    picture.title = title;
    for (const auto& m : p.markers)
        if (m.length > 0) picture.sections.push_back({m.name, m.pos, m.pos + m.length});
    for (const auto& t : p.tracks) {
        if (!s.tracks.empty() && std::find(s.tracks.begin(), s.tracks.end(), t->id) == s.tracks.end()) continue;
        ArrangementPicture::Row row;
        row.name = trackName(*t);
        row.color = t->color;
        row.muted = t->mute;
        for (TrackId up = t->parent; up; up = p.findTrack(up)->parent) ++row.depth;
        for (const auto& c : t->clips) {
            ArrangementPicture::Block block{c->name, colorOf(*t, *c), c->start, c->end(), c->muted, c->type == ClipType::audio, {}, {}};
            visitClipNotes(*c, [&](const Note& n, Tick start, Tick length) { block.notes.push_back({n.pitch, n.velocity, start, length, n.muted}); });
            if (c->type == ClipType::midi && c->loop && c->loopLength > 0)
                for (Tick at = c->start - floorMod(c->offset, c->loopLength) + c->loopLength; at < c->end(); at += c->loopLength) block.repeats.push_back(at);
            row.blocks.push_back(std::move(block));
        }
        picture.rows.push_back(std::move(row));
    }
    std::string note = "one row per track, clips with their notes; small ticks = the loop starts again.";
    if (picture.rows.size() > kMostRows) note += " " + std::to_string(picture.rows.size() - kMostRows) + " more tracks do not fit; name the ones you need.";
    return {drawArrangement(memory.drawing(), {BarTime(p), s.range}, picture), note};
}

// ------------------------------------------------------------------------------- pictures of sound
BalancePicture balanceOf(const Hearing& h, const std::string& title) {
    BalancePicture picture;
    picture.title = title;
    const auto add = [&](const Sounding& s) {
        BalancePicture::Row row;
        row.name = s.name;
        row.color = s.color;
        row.lufs = s.report.integratedLufs;
        row.peakDb = s.report.truePeakDb;
        row.pan = s.pan;
        for (std::size_t b = 0; b < dsp::kNumBands; ++b) row.bandDb[b] = std::max(kSilenceDb, s.report.rmsDb + s.report.bandDb[b]);
        picture.rows.push_back(std::move(row));
    };
    add(h.mix);
    for (const auto& t : h.tracks) add(t);
    return picture;
}

// Encodes a picture in the background and hands it out.
void deliver(const MemoryPtr& memory, gfx::Image image, std::string title, std::string text, std::vector<std::string> notices, const CommandDone& done) {
    const auto picture = std::make_shared<gfx::Image>(std::move(image));
    const auto output = std::make_shared<CommandOutput>();
    memory->worker().run([picture, output] { output->images.push_back({"image/png", gfx::encodePng(*picture), {}}); },
                         [picture, output, title = std::move(title), text = std::move(text), notices = std::move(notices), done] {
                             output->images.front().caption = title;
                             output->text = title + " (" + std::to_string(picture->width) + " x " + std::to_string(picture->height) + "): " + text;
                             output->data = {{"title", title}, {"width", picture->width}, {"height", picture->height}};
                             output->warnings = notices;
                             done(std::move(*output));
                         });
}

void look(CommandContext& context, const Args& args, const MemoryPtr& memory, const CommandDone& done) {
    const Project& p = context.project();
    const std::string view = args.text("view");
    auto subject = readSubject(p, args);
    if (!subject) return done(subject.error());
    const Subject& s = *subject;
    const std::string title = (view == "piano_roll" ? "Piano roll" : view == "arrangement" ? "Arrangement" : view == "balance" ? "Level balance" : "Spectrogram") + std::string(" of ") + subjectText(p, s);
    if (view == "piano_roll") {
        auto picture = lookAtRoll(context, *memory, s, title);
        if (!picture) return done(picture.error());
        return deliver(memory, std::move(picture->first), title, std::move(picture->second), {}, done);
    }
    if (view == "arrangement") {
        auto picture = lookAtArrangement(context, *memory, s, title);
        return deliver(memory, std::move(picture.first), title, std::move(picture.second), {}, done);
    }

    const auto call = currentCall();
    const ProjectPtr snapshot = context.doc.snapshot();
    // The callbacks belong to jobs of `memory`, so they must not keep it alive themselves.
    const std::weak_ptr<Memory> weak = memory;
    if (view == "balance") {
        ListenRequest request{snapshot, s.range, s.tracks.empty() ? audibleTracks(p) : s.tracks};
        listen(context.session, memory->worker(), std::move(request), call, [weak, title, done](Result<HearingPtr> h) {
            if (!h) return done(h.error());
            const auto now = weak.lock();
            if (!now) return;
            deliver(now, drawBalance(now->drawing(), balanceOf(**h, title)), title, "loudness (bar), true peak (line), position and level per band; tracks are measured before the master effects.", (*h)->notices, done);
        });
        return;
    }
    // Spectrogram
    auto request = rangeRequest(snapshot, s.range, true);
    request.only = s.tracks;
    const double lead = leadInSeconds(p, request, s.range);
    renderSong(context.session, std::move(request), {call, 0.0, 0.8, "rendering"}, [weak, lead, title, done, snapshot, range = s.range](Result<RenderResult> r) {
        const auto now = weak.lock();
        if (!r) return done(r.error());
        if (!now) return;
        const auto sound = std::make_shared<RenderResult>(std::move(*r));
        const auto map = std::make_shared<dsp::Spectrogram>();
        now->worker().run(
            [sound, map, lead] {
                dropFront(sound->mix, lead);
                *map = dsp::spectrogram(sound->mix, spectrogramOptions());
            },
            [weak, sound, map, title, done, snapshot, range] {
                const auto then = weak.lock();
                if (!then) return;
                deliver(then, drawSpectrogram(then->drawing(), {BarTime(*snapshot), range}, title, *map), title, "time from left to right, frequency upwards, brighter = louder. The colours always mean the same levels, so two pictures can be compared.", sound->warnings, done);
            });
    });
}

}  // namespace

void addLookCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    Command c;
    c.name = "look";
    c.title = "Look at song";
    c.titleZh = "查看图像";
    c.description = "Draws a picture (up to about 800 tokens). piano_roll: shape and density of the notes of up to 6 tracks. arrangement: which track plays when. spectrogram: frequencies over time, for before/after comparisons. "
                    "balance: loudness, position and frequency bands of every track. Do not read exact notes or levels from a picture; use notes_read and analyze.";
    c.kind = CommandKind::query;
    c.params = {required("view", schema::oneOf({"piano_roll", "arrangement", "spectrogram", "balance"}, {})), untyped("track", "Track or list; default: all"), optional("clip", schema::text({})), untyped("bars", "\"9-16\"; default: everything")};
    c.runAsync = [memory](CommandContext& context, const Args& args, CommandDone done) { look(context, args, memory, done); };
    registry.add(std::move(c));
}

}  // namespace bitlody::cmd
