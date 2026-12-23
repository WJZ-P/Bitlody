#include "api/commands/support/ClipEdits.h"

#include "api/commands/support/Describe.h"
#include "api/commands/support/MediaFiles.h"
#include "api/commands/support/Paths.h"

#include <algorithm>
#include <optional>
#include <utility>

namespace bitlody::cmd {

Json idList(const std::vector<ClipId>& ids) {
    Json list = Json::array();
    for (const ClipId id : ids) list.push_back(id.str());
    return list;
}

Outcome clipsOutcome(const std::vector<ClipId>& ids) {
    Outcome out;
    out.data = {{"clip", ids.empty() ? std::string() : ids.front().str()}};
    if (ids.size() > 1) out.data["clips"] = idList(ids);
    out.text = [ids](const Project& p) { return clipText(p, ids); };
    out.select = [ids](EditorState& e) {
        e.clips = ids;
        if (!ids.empty()) e.clip = ids.front();
        e.notes.clear();
    };
    return out;
}

void reportLosses(const Project& before, const Project& after, const std::vector<ClipId>& mine, Warnings& warnings) {
    std::vector<std::string> lines;
    const BarTime time(before);
    for (const auto& t : before.tracks)
        for (const auto& c : t->clips) {
            if (std::find(mine.begin(), mine.end(), c->id) != mine.end()) continue;
            const Clip* now = after.findClip(c->id);
            if (!now) lines.push_back(clipName(*c) + " (" + time.shortText({c->start, c->end()}) + ") was replaced");
            else if (now->start == c->start && now->length < c->length) lines.push_back(clipName(*c) + " now ends at " + time.text(now->end()));
            else if (now->start > c->start && now->end() == c->end()) lines.push_back(clipName(*c) + " now starts at " + time.text(now->start));
        }
    if (lines.size() > 4) {
        lines.resize(3);
        lines.push_back("and more");
    }
    if (!lines.empty()) warnings.add("Clips under the new place: " + joined(lines, "; ") + ".", Warnings::Level::serious);
}

Result<std::vector<ClipId>> copyRange(Project& song, const std::vector<TrackId>& tracks, const Span& range, Tick to, int times, TrackId target, bool linked) {
    const Project source = song;                // copies may cut the originals
    const TempoMap tempo(source);
    std::vector<ClipId> made;
    for (const TrackId id : tracks)
        for (int i = 0; i < times; ++i) {
            const Tick shift = to - range.start + i * range.length();
            for (const auto& c : source.findTrack(id)->clips) {
                if (!range.overlaps(c->start, c->end())) continue;
                const TrackId goal = target ? target : id;
                const bool isWhole = range.start <= c->start && range.end >= c->end();
                if (linked && isWhole && c->type == ClipType::midi && song.findClip(c->id)) {
                    const auto copy = edit::copyClips(song, {{c->id, goal, c->start + shift}}, true);
                    if (!copy) return copy.error();
                    made.push_back(copy->front());
                    continue;
                }
                Clip part = edit::clipWindow(tempo, *c, range.start, range.end);
                part.start += shift;
                const auto copy = edit::placeClip(song, goal, std::move(part));
                if (!copy) return copy.error();
                made.push_back(*copy);
            }
        }
    return made;
}

Result<AudioSettings> readAudioSettings(EditScope& s, const Args& a, Tick at) {
    static const ParamSpec gain = ParamSpec::db("gain", "Gain", "增益", -96, 24, 0);
    static const ParamSpec pitch = ParamSpec::linear("pitch", "Pitch", "音高", -24, 24, 0, "st");
    AudioSettings f;
    const BarTime time = s.time();
    if (a.has("gain")) {
        const auto v = readValue(a["gain"], gain, "gain", s.warnings);
        if (!v) return v.error();
        f.changes.gainDb = *v;
    }
    if (a.has("pitch")) {
        const auto v = readValue(a["pitch"], pitch, "pitch", s.warnings);
        if (!v) return v.error();
        f.changes.semitones = *v;
    }
    for (const auto& [name, target] : {std::pair<const char*, std::optional<Tick>*>{"fade_in", &f.changes.fadeIn}, std::pair<const char*, std::optional<Tick>*>{"fade_out", &f.changes.fadeOut}})
        if (a.has(name)) {
            const bool none = a[name] == 0 || a[name] == "0";
            const auto v = none ? Result<Tick>(Tick{0}) : time.length(a[name], at, name);
            if (!v) return v.error();
            *target = *v;
        }
    if (a.has("stretch")) f.changes.stretch = *parseStretchMode(a.text("stretch"));
    if (a.has("bpm")) f.changes.bpm = a.number("bpm");
    if (a.has("reverse")) f.changes.reversed = a.boolean("reverse");
    f.any = f.changes.gainDb || f.changes.semitones || f.changes.fadeIn || f.changes.fadeOut || f.changes.stretch || f.changes.bpm || f.changes.reversed;
    return f;
}

Result<ClipId> addAudioFile(EditScope& s, const Args& a, const std::string& path, TrackId track, Tick at) {
    const auto file = readExistingFile(path, "file", s.session().songFile().getParentDirectory());
    if (!file) return file.error();
    const auto settings = readAudioSettings(s, a, at);
    if (!settings) return settings.error();
    const auto media = importMedia(s, *file);
    if (!media) return media.error();
    edit::NewAudioClip options;
    options.media = *media;
    options.start = at;
    options.name = std::string(trimmed(a.text("name")));
    options.stretch = settings->changes.stretch;
    options.bpm = settings->changes.bpm.value_or(0.0);
    if (a.has("length")) {
        const auto length = s.time().length(a["length"], at, "length");
        if (!length) return length.error();
        options.length = *length;
    }
    const auto id = edit::addAudioClip(s.song, track, options);
    if (!id) return id.error();
    edit::ClipChanges rest = settings->changes;
    rest.stretch.reset();
    rest.bpm.reset();
    if (auto r = edit::setClips(s.song, {*id}, rest); !r) return r.error();
    return *id;
}

}  // namespace bitlody::cmd
