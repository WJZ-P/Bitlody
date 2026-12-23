// notes_transform and the single commands for notes: timing, pitch, loudness and length of notes that are
// already there. Which notes an operation works on is decided in one place, see NoteParts.h.
#include "api/commands/Commands.h"
#include "api/commands/support/Checks.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/NoteParts.h"
#include "api/commands/support/NoteShapes.h"
#include "api/commands/support/Operations.h"
#include "core/Music.h"
#include "music/Drums.h"
#include "music/Generate.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <unordered_set>

namespace bitlody::cmd {

namespace {

// The notes of one clip while an operation works on them.
struct Subject {
    const NotePart& part;
    const Track& track;
    music::NotePlace place;             // where the content sits in the song
    Span window;                        // the part of the content that is heard
    bool loops = false;
};
// Changes the notes and says what it did: "quantized to 1/16".
using NoteEdit = std::function<Result<std::string>(MidiContent&, const Subject&)>;

// What has to be looked after when an operation is done.
enum Effects : unsigned {
    kMovesNotes = 1,                    // a little: none of them must fall out of the clip
    kNeedsRoom = 2,                     // the clip grows when its notes go on behind the end
    kChangesPitch = 4                   // look for clashes
};

std::vector<Note> notesOf(const MidiContent& m, const edit::NoteIds& which) {
    const std::unordered_set<NoteId> wanted(which.begin(), which.end());
    std::vector<Note> out;
    for (const auto& n : m.notes)
        if (wanted.count(n.id) != 0) out.push_back(n);
    return out;
}

// Calls fn(Note&) for each of these notes. fn must not move them.
template <class Fn>
void forNotes(MidiContent& m, const edit::NoteIds& which, Fn&& fn) {
    const std::unordered_set<NoteId> wanted(which.begin(), which.end());
    for (auto& n : m.notes)
        if (wanted.count(n.id) != 0) fn(n);
}

bool sameNote(const Note& a, const Note& b) { return a.pitch == b.pitch && a.velocity == b.velocity && a.chance == b.chance && a.muted == b.muted && a.start == b.start && a.length == b.length; }

// A note that was heard before must be heard afterwards: at the end of a loop it goes round to the start,
// otherwise it stays where it was.
void keepInside(MidiContent& m, const Subject& subject, const NotesById& before) {
    const Span w = subject.window;
    for (auto& n : m.notes) {
        const auto old = before.find(n.id);
        if (old == before.end() || !w.contains(old->second.start) || w.contains(n.start)) continue;
        if (n.start < w.start) n.start = w.start;
        else n.start = subject.loops ? w.start + (n.start - w.end) % w.length() : old->second.start;
    }
    std::sort(m.notes.begin(), m.notes.end(), noteOrder);
}

std::string clipsText(const Project& p, const NoteTarget& target) {
    std::vector<std::string> names;
    for (const auto& part : target.parts) {
        const Track* track = nullptr;
        const Clip* c = p.findClip(part.clip, &track);
        if (c) names.push_back(clipName(*c) + (target.tracks.size() > 1 ? " on " + trackName(*track) : ""));
    }
    std::string text = names.size() > 4 ? joined({names.begin(), names.begin() + 3}) + " and " + std::to_string(names.size() - 3) + " more clips" : joined(names);
    if (target.tracks.size() == 1) text += " on " + trackName(p, target.tracks.front());
    return text;
}

void selectNotes(EditorState& e, ClipId clip, edit::NoteIds notes) {
    e.clip = clip;
    e.notes = std::move(notes);
}

// Runs an operation on everything the arguments name and describes the outcome.
Result<Outcome> transform(EditScope& s, const Args& a, unsigned effects, const NoteEdit& change) {
    const auto target = noteTarget(s, a);
    if (!target) return target.error();
    std::string what;
    int added = 0, removed = 0, changed = 0;
    edit::NoteIds touched;              // of the open clip, to be selected afterwards
    const ClipId open = s.session().editor().notes.empty() ? ClipId{} : s.session().editor().clip;
    for (const auto& part : target->parts) {
        const Track* track = nullptr;
        const Clip& clip = *s.song.findClip(part.clip, &track);
        Subject subject{part, *track, clipPlace(s.session(), s.song, clip, *track), {clip.offset, clip.offset + clip.length}, clip.loop && clip.loopLength > 0};
        if (subject.loops) subject.window = {0, clip.loopLength};
        const auto before = notesById(*clip.midi);
        const auto done = edit::editNotes(s.song, part.clip, [&](MidiContent& m) -> Result<std::string> {
            auto r = change(m, subject);
            if (r && (effects & kMovesNotes) != 0) keepInside(m, subject, before);
            return r;
        });
        if (!done) return done.error();
        what = *done;
        if ((effects & kNeedsRoom) != 0)
            if (auto r = makeRoomFor(s, part.clip, before); !r) return r.error();
        const auto after = notesById(*s.song.findClip(part.clip)->midi);
        const std::unordered_set<NoteId> own(part.notes.begin(), part.notes.end());
        for (const auto& [id, n] : after) {
            const auto old = before.find(id);
            if (old == before.end()) ++added;
            else if (!sameNote(old->second, n)) ++changed;
            if (part.clip == open && (old == before.end() || own.count(id) != 0)) touched.push_back(id);
        }
        for (const auto& [id, n] : before) removed += after.count(id) == 0 ? 1 : 0;
    }
    if ((effects & kChangesPitch) != 0) {
        std::vector<WrittenPart> parts;
        for (const TrackId id : target->tracks) parts.push_back({id, target->range});
        checkNotes(s.session(), s.song, parts, s.warnings);
    }

    Outcome out;
    Json clips = Json::array();
    for (const auto& part : target->parts) clips.push_back(part.clip.str());
    out.data = {{"clip", target->parts.front().clip.str()}, {"clips", std::move(clips)}, {"notes", target->count()}, {"changed", changed}, {"added", added}, {"removed", removed}};
    std::string counts;
    if (added > 0) counts += " +" + withCommas(added);
    if (removed > 0) counts += " -" + withCommas(removed);
    if (changed > 0 && (added > 0 || removed > 0 || changed != target->count())) counts += " ~" + withCommas(changed);
    out.text = [target = *target, what, counts](const Project& p) {
        return what + ": " + plural(target.count(), "note") + (counts.empty() ? "" : " (" + counts.substr(1) + ")") + " in " + clipsText(p, target) + ", " + BarTime(p).text(BarTime(p).wholeBars(target.range));
    };
    if (!touched.empty())
        out.select = [open, touched = std::move(touched)](EditorState& e) { selectNotes(e, open, touched); };
    return out;
}

// Operations that make no sense for drums, where every pitch is another instrument.
void warnAboutDrums(EditScope& s, const Subject& subject, const char* what) {
    if (subject.place.drums) s.warnings.add(trackName(subject.track) + " is a drum kit: " + what + " its notes makes other drums play.", Warnings::Level::serious);
}

Tick editorGrid(const EditScope& s) {
    const EditorState& e = s.session().editor();
    const Tick step = e.grid > 0 ? e.grid : kTicks16th;
    return e.triplets ? step * 2 / 3 : step;
}

Tick ticksIn(const Subject& subject, double ms) {
    const double at = static_cast<double>(subject.place.origin + subject.window.start);
    return static_cast<Tick>(std::llround(subject.place.tempo.secondsToTicks(subject.place.tempo.ticksToSeconds(at) + ms / 1000.0) - at));
}

std::string percentText(double share) { return numberText(share * 100.0, 0) + "%"; }

Result<std::uint32_t> readSeed(const Args& a, std::uint32_t fallback) {
    if (!a.has("seed")) return fallback;
    if (a.number("seed") < 0.0 || a.number("seed") > 4.0e9) return makeError("out_of_range", "seed: expected a whole number from 0 to 4,000,000,000.");
    return static_cast<std::uint32_t>(a.number("seed"));
}

// ----------------------------------------------------------------------------------------- timing
Result<Outcome> quantize(EditScope& s, const Args& a) {
    Grid grid{s.useSelection && s.session().editor().grid > 0 ? s.session().editor().grid : kTicks16th, s.useSelection && s.session().editor().triplets};
    if (a.has("grid")) {
        const auto g = readGrid(a["grid"], "grid");
        if (!g) return g.error();
        grid = *g;
    }
    double strength = 1.0, swing = 0.0;
    for (const auto& [name, value] : {std::pair<const char*, double*>{"strength", &strength}, std::pair<const char*, double*>{"swing", &swing}})
        if (a.has(name)) {
            const auto v = readShare(a[name], name);
            if (!v) return v.error();
            *value = *v;
        }
    const bool ends = a.boolean("ends");
    return transform(s, a, kMovesNotes, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        edit::Quantize q;
        q.grid = grid.step;
        q.triplets = grid.triplets;
        q.strength = strength;
        q.swing = swing;
        q.end = ends;
        q.origin = -subject.place.origin;
        if (auto r = edit::quantizeNotes(m, subject.part.notes, q); !r) return r.error();
        return "quantized to " + gridText(grid) + (strength < 1.0 ? ", " + percentText(strength) : "") + (swing > 0.0 ? ", swing " + percentText(swing) : "");
    });
}

Result<Outcome> humanize(EditScope& s, const Args& a) {
    double amount = 0.5;
    if (a.has("amount")) {
        const auto v = readShare(a["amount"], "amount");
        if (!v) return v.error();
        amount = *v;
    }
    return transform(s, a, kMovesNotes, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        const PartRole role = a.has("role") ? *parsePartRole(a.text("role")) : guessRole(notesOf(m, subject.part.notes), subject.place.drums);
        const auto seed = readSeed(a, seedOf(m, subject.part.notes));
        if (!seed) return seed.error();
        if (auto r = humanizePart(m, subject.part.notes, role, subject.place, amount, *seed); !r) return r.error();
        return std::string("humanized as ") + toString(role) + ", " + percentText(amount) + ", seed " + std::to_string(*seed);
    });
}

Result<Outcome> shiftBy(EditScope& s, const Args& a, const Json& by) {
    return transform(s, a, kNeedsRoom, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        const BarTime time = s.time();
        const Tick at = subject.place.origin + subject.window.start;
        const auto ticks = time.shift(by, at, "by");
        if (!ticks) return ticks.error();
        const auto moved = edit::moveNotes(m, subject.part.notes, {*ticks, 0});
        if (!moved) return moved.error();
        if (notesOf(m, subject.part.notes).front().start < subject.window.start) s.warnings.add("Some notes now start before the clip and are not heard. Pull out the start of the clip with clip_edit resize.", Warnings::Level::serious);
        return std::string("moved ") + (moved->ticks < 0 ? "earlier" : "later") + " by " + edit::beatsText(std::abs(moved->ticks)) + (std::abs(moved->ticks) == kTicksPerBeat ? " beat" : " beats");
    });
}

Result<Outcome> stretch(EditScope& s, const Args& a) {
    const double factor = a.number("factor", 2.0);
    return transform(s, a, kNeedsRoom, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        // From the bar line in front of the first note, so that the beat stays the beat.
        const Tick first = notesOf(m, subject.part.notes).front().start;
        const Tick bar = s.time().barAt(subject.place.origin + first).start - subject.place.origin;
        const Tick anchor = std::max(bar, subject.window.start);
        if (auto r = edit::stretchNotes(m, subject.part.notes, factor, anchor); !r) return r.error();
        return "stretched to " + percentText(factor) + " of the length";
    });
}

// A loop becomes longer or shorter together with its notes.
Result<Outcome> stretchAll(EditScope& s, const Args& a) {
    auto out = stretch(s, a);
    if (!out) return out;
    const double factor = a.number("factor", 2.0);
    for (const auto& name : out->data["clips"]) {
        Clip* c = s.song.editClip(ClipId::parse(name.get<std::string>()).value_or(ClipId{}));
        if (c && c->loop && c->loopLength > 0 && out->data["notes"] == static_cast<int>(c->midi->notes.size()))
            c->loopLength = std::max<Tick>(kTicks16th, static_cast<Tick>(std::llround(static_cast<double>(c->loopLength) * factor)));
    }
    return out;
}

Result<Outcome> reverse(EditScope& s, const Args& a) {
    return transform(s, a, kMovesNotes, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        if (auto r = edit::reverseNotes(m, subject.part.notes); !r) return r.error();
        return std::string("reversed");
    });
}

Result<Outcome> strum(EditScope& s, const Args& a) {
    const bool down = a.boolean("down");
    return transform(s, a, kMovesNotes, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        Tick step = ticksIn(subject, 15.0);
        if (a.has("time")) {
            // A bare number means milliseconds here, because nobody strums in beats.
            const Json value = a["time"].is_number() ? Json(numberText(a["time"].get<double>()) + " ms") : a["time"];
            const auto t = s.time().length(value, subject.place.origin + subject.window.start, "time");
            if (!t) return t.error();
            step = *t;
        }
        if (auto r = edit::strumNotes(m, subject.part.notes, down ? -step : step); !r) return r.error();
        return std::string("strummed ") + (down ? "down" : "up");
    });
}

// ----------------------------------------------------------------------------------------- length
Result<Outcome> legato(EditScope& s, const Args& a) {
    return transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        Tick gap = 0;
        if (a.has("gap") && a["gap"] != 0 && a["gap"] != "0") {
            const auto g = s.time().length(a["gap"], subject.place.origin + subject.window.start, "gap");
            if (!g) return g.error();
            gap = *g;
        }
        if (auto r = edit::legatoNotes(m, subject.part.notes, gap); !r) return r.error();
        return std::string("legato");
    });
}

Result<Outcome> setLength(EditScope& s, const Args& a) {
    const Json& wanted = a["length"];
    const bool isShare = wanted.is_string() && wanted.get_ref<const std::string&>().find('%') != std::string::npos;
    return transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        if (isShare) {
            const auto share = readShare(wanted, "length", 100.0);
            if (!share) return share.error();
            forNotes(m, subject.part.notes, [&](Note& n) { n.length = std::max(edit::kShortest, static_cast<Tick>(std::llround(static_cast<double>(n.length) * *share))); });
            return "length " + percentText(*share) + " of before";
        }
        const auto length = s.time().length(wanted, subject.place.origin + subject.window.start, "length");
        if (!length) return length.error();
        if (auto r = edit::setNoteLength(m, subject.part.notes, *length); !r) return r.error();
        return "length " + gridText(*length);
    });
}

Result<Outcome> resizeBySteps(EditScope& s, const Args& a, int direction) {
    const Tick step = editorGrid(s);
    return transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        if (auto r = edit::resizeNotes(m, subject.part.notes, edit::Edge::end, direction * step); !r) return r.error();
        return std::string(direction > 0 ? "longer" : "shorter") + " by " + gridText(step);
    });
}

Result<Outcome> chop(EditScope& s, const Args& a) {
    std::optional<Tick> grid;
    if (a.has("grid") || !a.has("parts")) {
        const auto g = a.has("grid") ? readGrid(a["grid"], "grid") : Result<Grid>(Grid{editorGrid(s), false});
        if (!g) return g.error();
        grid = g->ticks();
    }
    return transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        if (!grid) {
            if (auto r = edit::chopNotes(m, subject.part.notes, a.integer("parts")); !r) return r.error();
            return "chopped into " + std::to_string(a.integer("parts")) + " parts";
        }
        std::map<int, edit::NoteIds> byParts;
        for (const auto& n : notesOf(m, subject.part.notes)) byParts[static_cast<int>(std::clamp<Tick>((n.length + *grid / 2) / *grid, 1, 128))].push_back(n.id);
        for (const auto& [parts, ids] : byParts)
            if (auto r = edit::chopNotes(m, ids, parts); !r) return r.error();
        return "chopped into " + gridText(*grid);
    });
}

Result<Outcome> glue(EditScope& s, const Args& a) {
    return transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        Tick gap = kTicks16th / 4;
        if (a.has("gap") && a["gap"] != 0 && a["gap"] != "0") {
            const auto g = s.time().length(a["gap"], subject.place.origin + subject.window.start, "gap");
            if (!g) return g.error();
            gap = *g;
        }
        if (auto r = edit::glueNotes(m, subject.part.notes, gap); !r) return r.error();
        return std::string("glued");
    });
}

// ------------------------------------------------------------------------------------------ pitch
Result<Outcome> transposeBy(EditScope& s, const Args& a, std::optional<int> semitones, std::optional<int> steps) {
    return transform(s, a, kChangesPitch, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        warnAboutDrums(s, subject, "transposing");
        const int wanted = semitones.value_or(0) + steps.value_or(0);
        const auto moved = steps ? edit::transposeInScale(m, subject.part.notes, *steps, s.song.key) : edit::transposeNotes(m, subject.part.notes, *semitones);
        if (!moved) return moved.error();
        if (*moved != wanted) s.warnings.add("The notes could only move by " + std::to_string(*moved) + ", because pitches end at " + (wanted > 0 ? "G9." : "C-1."));
        const std::string amount = (*moved > 0 ? "+" : "") + std::to_string(*moved);
        return "transposed " + amount + (steps ? std::string(" steps of ") + keyText(s.song.key) : std::string(std::abs(*moved) == 1 ? " semitone" : " semitones"));
    });
}

Result<Outcome> transpose(EditScope& s, const Args& a) {
    if (a.has("semitones") == a.has("steps")) return makeError("invalid_params", a.has("steps") ? "Give either \"semitones\" or \"steps\", not both." : "How far? \"semitones\" or \"steps\" is missing.", "12 semitones = an octave up; 2 steps = a third up in the scale of the song.");
    return transposeBy(s, a, a.has("semitones") ? std::optional<int>(a.integer("semitones")) : std::nullopt, a.has("steps") ? std::optional<int>(a.integer("steps")) : std::nullopt);
}

Result<Outcome> snapToScale(EditScope& s, const Args& a) {
    Key key = s.song.key;
    if (a.has("key")) {
        const auto k = readKey(a.text("key"), "key");
        if (!k) return k.error();
        key = *k;
    }
    return transform(s, a, kChangesPitch, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        warnAboutDrums(s, subject, "changing the pitch of");
        if (auto r = edit::snapNotesToScale(m, subject.part.notes, key); !r) return r.error();
        return "snapped to " + keyText(key);
    });
}

Result<Outcome> invert(EditScope& s, const Args& a) {
    const bool inKey = a.boolean("in_key", true) && s.song.key.scale != "chromatic";
    return transform(s, a, kChangesPitch, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        warnAboutDrums(s, subject, "inverting");
        if (auto r = edit::invertNotes(m, subject.part.notes); !r) return r.error();
        if (inKey)
            if (auto r = edit::snapNotesToScale(m, subject.part.notes, s.song.key); !r) return r.error();
        return std::string("turned upside down") + (inKey ? " in " + keyText(s.song.key) : "");
    });
}

// ------------------------------------------------------------------------------------------ level
Result<Outcome> setVelocity(EditScope& s, const Args& a) {
    // 90, "+10", "-10", "80%"
    const auto unclear = [&](const char* name) { return makeError("invalid_params", std::string(name) + ": " + a[name].dump() + " is not a velocity.", "Write 1 to 127, a change such as \"+10\" or \"-10\", or a share such as \"80%\"."); };
    struct Level {
        double value = 0.0;
        enum class Kind { set, add, scale } kind = Kind::set;
    };
    const auto read = [&](const char* name) -> Result<Level> {
        Level l;
        if (a[name].is_number()) {
            l.value = a[name].get<double>();
        } else if (a[name].is_string()) {
            const std::string text(trimmed(a[name].get_ref<const std::string&>()));
            std::string_view rest = text;
            const bool isSigned = !text.empty() && (text.front() == '+' || text.front() == '-');
            if (isSigned && text.front() == '+') rest.remove_prefix(1);
            const auto number = takeNumber(rest);
            rest = trimmed(rest);
            if (!number || (rest != "" && rest != "%")) return unclear(name);
            l.value = *number;
            if (rest == "%") {
                l.kind = Level::Kind::scale;
                l.value = isSigned ? 100.0 + *number : *number;     // "+20%" = 120%
            } else if (isSigned) {
                l.kind = Level::Kind::add;
            }
        } else {
            return unclear(name);
        }
        if (l.kind == Level::Kind::set && (l.value < 0.0 || l.value > 127.0)) return unclear(name);
        if (l.kind == Level::Kind::scale && (l.value < 0.0 || l.value > 1000.0)) return unclear(name);
        return l;
    };
    const auto to = read("velocity");
    if (!to) return to.error();
    std::optional<int> from;
    if (a.has("from")) {
        const auto f = read("from");
        if (!f) return f.error();
        if (f->kind != Level::Kind::set || to->kind != Level::Kind::set) return makeError("invalid_params", "A ramp goes from one velocity to another, both 1 to 127.", "Example: \"from\": 60, \"velocity\": 110");
        from = static_cast<int>(std::lround(f->value));
    }
    return transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        const auto& notes = subject.part.notes;
        const int value = static_cast<int>(std::lround(to->value));
        if (from) {
            if (auto r = edit::rampVelocity(m, notes, std::max(1, *from), std::max(1, value)); !r) return r.error();
            return "velocity from " + std::to_string(*from) + " to " + std::to_string(value);
        }
        if (to->kind == Level::Kind::set) {
            if (auto r = edit::setVelocity(m, notes, std::max(1, value)); !r) return r.error();
            return "velocity " + std::to_string(std::max(1, value));
        }
        const bool isShare = to->kind == Level::Kind::scale;
        if (auto r = edit::scaleVelocity(m, notes, isShare ? to->value / 100.0 : 1.0, isShare ? 0 : value); !r) return r.error();
        return "velocity " + (isShare ? numberText(to->value, 1) + "%" : (value > 0 ? "+" : "") + std::to_string(value));
    });
}

// ----------------------------------------------------------------------------------------- musical
// Replaces the notes of the subject by others, keeping the rest of the clip.
void replaceNotes(MidiContent& m, const edit::NoteIds& which, const std::vector<Note>& by) {
    const std::unordered_set<NoteId> gone(which.begin(), which.end());
    m.notes.erase(std::remove_if(m.notes.begin(), m.notes.end(), [&](const Note& n) { return gone.count(n.id) != 0; }), m.notes.end());
    m.notes.insert(m.notes.end(), by.begin(), by.end());
    std::sort(m.notes.begin(), m.notes.end(), noteOrder);
}

Result<Outcome> arpeggiate(EditScope& s, const Args& a) {
    Arpeggio options;
    static constexpr std::pair<const char*, ArpOrder> kOrders[] = {{"up", ArpOrder::up}, {"down", ArpOrder::down}, {"up_down", ArpOrder::upDown}, {"random", ArpOrder::random}, {"played", ArpOrder::played}};
    for (const auto& [name, order] : kOrders)
        if (a.text("order") == name) options.order = order;
    if (a.has("grid")) {
        const auto g = readGrid(a["grid"], "grid");
        if (!g) return g.error();
        options.step = g->ticks();
    } else if (s.useSelection) {
        options.step = editorGrid(s);
    }
    options.octaves = a.integer("octaves", 1);
    if (a.has("gate")) {
        const auto v = readShare(a["gate"], "gate");
        if (!v) return v.error();
        options.gate = *v;
    }
    const auto seed = readSeed(a, 1);
    if (!seed) return seed.error();
    options.seed = *seed;
    return transform(s, a, kChangesPitch, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        if (subject.place.drums) return makeError("wrong_type", trackName(subject.track) + " is a drum kit, which has no chords.");
        replaceNotes(m, subject.part.notes, arpeggiated(notesOf(m, subject.part.notes), options));
        return "arpeggio " + a.text("order", "up") + " in " + gridText(options.step);
    });
}

Result<Outcome> vary(EditScope& s, const Args& a) {
    double amount = 0.4;
    if (a.has("amount")) {
        const auto v = readShare(a["amount"], "amount");
        if (!v) return v.error();
        amount = *v;
    }
    return transform(s, a, kChangesPitch | kMovesNotes, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        if (subject.place.drums) return makeError("wrong_type", trackName(subject.track) + " is a drum kit; this varies melodies.", "For drums use generate with another seed, or thin and velocity.");
        const auto seed = readSeed(a, seedOf(m, subject.part.notes));
        if (!seed) return seed.error();
        auto notes = notesOf(m, subject.part.notes);
        // The generator counts from the start of the motif.
        const BarTime time = s.time();
        const Tick start = std::max(subject.window.start, time.barAt(subject.place.origin + notes.front().start).start - subject.place.origin);
        Tick end = start;
        for (const auto& n : notes) end = std::max(end, n.end());
        end = std::min(subject.window.end, time.wholeBars({subject.place.origin + start, subject.place.origin + end}).end - subject.place.origin);
        for (auto& n : notes) n.start -= start;
        music::MotifOptions options;
        options.key = s.song.key;
        options.keep = a.text("keep", "rhythm") == "contour" ? music::MotifOptions::Keep::contour : music::MotifOptions::Keep::rhythm;
        options.amount = amount;
        options.seed = *seed;
        auto varied = music::varyMotif(notes, std::max<Tick>(1, end - start), options);
        for (auto& n : varied) n.start += start;
        replaceNotes(m, subject.part.notes, varied);
        return "varied by " + percentText(amount) + ", seed " + std::to_string(*seed);
    });
}

// "Drums/kick", "Kick": where the notes of another track start.
Result<std::vector<Tick>> readHits(EditScope& s, const Args& a, const char* name, std::string& label) {
    std::string text = a.text(name);
    std::optional<int> pitch;
    auto track = findTrack(s.song, text);
    if (!track) {
        if (const auto slash = text.rfind('/'); slash != std::string::npos && slash > 0) {
            const std::string sound(trimmed(std::string_view(text).substr(slash + 1)));
            if (const auto other = findTrack(s.song, text.substr(0, slash))) {
                const auto* drum = music::findDrum(sound);
                pitch = drum ? std::optional<int>(drum->pitch) : parseNoteName(sound);
                if (!pitch) return makeError("invalid_params", std::string(name) + ": \"" + sound + "\" is no drum or pitch.", "Example: \"Drums/kick\"");
                track = other;
            }
        }
        if (!track) return makeError(track.error().code, std::string(name) + ": " + track.error().message, track.error().hint.empty() ? "Give a track, or one drum of it: \"Drums/kick\"." : track.error().hint);
    }
    const Track& t = *s.song.findTrack(*track);
    std::vector<Tick> hits, kicks;
    for (const auto& c : t.clips)
        if (!c->muted)
            visitClipNotes(*c, [&](const Note& n, Tick start, Tick) {
                if (n.muted || (pitch && n.pitch != *pitch)) return;
                hits.push_back(start);
                if (n.pitch == music::drum::kick) kicks.push_back(start);
            });
    label = trackName(t) + (pitch ? "/" + pitchText(*pitch, true, s.song.key) : "");
    // With a whole kit as the partner the kick is what bass lines follow.
    if (!pitch && isDrumKit(s.session(), t) && !kicks.empty() && kicks.size() < hits.size()) {
        hits = std::move(kicks);
        label += "/kick";
    }
    std::sort(hits.begin(), hits.end());
    return hits;
}

Result<Outcome> thin(EditScope& s, const Args& a) {
    double share = 0.5;
    if (a.has("share")) {
        const auto v = readShare(a["share"], "share");
        if (!v) return v.error();
        share = *v;
    }
    std::vector<Tick> hits;
    std::string partner;
    if (a.has("keep_with")) {
        auto h = readHits(s, a, "keep_with", partner);
        if (!h) return h.error();
        hits = std::move(*h);
        if (hits.empty()) s.warnings.add("keep_with: " + partner + " has no notes, so nothing was kept because of it.");
    }
    return transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        constexpr Tick kNear = kTicks16th / 4;
        const auto lands = [&](Tick at) {
            const auto next = std::lower_bound(hits.begin(), hits.end(), at - kNear);
            return next != hits.end() && *next <= at + kNear;
        };
        int together = 0;
        for (const auto& n : notesOf(m, subject.part.notes)) together += lands(subject.place.origin + n.start) ? 1 : 0;
        const auto gone = lightest(m, subject.part.notes, share, subject.place, lands);
        if (!gone.empty())
            if (auto r = edit::removeNotes(m, gone); !r) return r.error();
        return "thinned out to " + std::to_string(subject.part.notes.size() - gone.size()) + " of " + std::to_string(subject.part.notes.size()) + (partner.empty() ? "" : ", kept " + std::to_string(together) + " that land with " + partner);
    });
}

Result<Outcome> removeSome(EditScope& s, const Args& a) {
    auto out = transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        if (auto r = edit::removeNotes(m, subject.part.notes); !r) return r.error();
        return std::string("removed");
    });
    if (out) out->select = [](EditorState& e) { e.notes.clear(); };
    return out;
}

// ----------------------------------------------------------------------------------- single notes
Result<Outcome> muteSome(EditScope& s, const Args& a) {
    return transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        // Without a value: toggles, as the first of the notes says.
        const bool mute = a.has("mute") ? a.boolean("mute") : !notesOf(m, subject.part.notes).front().muted;
        if (auto r = edit::setMuted(m, subject.part.notes, mute); !r) return r.error();
        return std::string(mute ? "muted" : "no longer muted");
    });
}

Result<Outcome> setChance(EditScope& s, const Args& a) {
    const auto chance = readShare(a["chance"].is_number() ? Json(numberText(a.number("chance")) + "%") : a["chance"], "chance");
    if (!chance) return chance.error();
    return transform(s, a, 0, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        const int percent = static_cast<int>(std::lround(*chance * 100.0));
        if (auto r = edit::setChance(m, subject.part.notes, percent); !r) return r.error();
        return "chance " + std::to_string(percent) + "%";
    });
}

Result<Outcome> addOne(EditScope& s, const Args& a) {
    const auto pitch = readPitch(a["pitch"], "pitch");
    if (!pitch) return pitch.error();
    const auto at = s.position(a, "at");
    if (!at) return at.error();
    ClipId id;
    if (a.has("clip") || !a.has("track")) {
        const auto clip = s.clip(a);
        if (!clip) return clip.error();
        id = *clip;
    } else {
        const auto track = s.track(a);
        if (!track) return track.error();
        for (const auto& c : s.song.findTrack(*track)->clips)
            if (*at >= c->start && *at < c->end()) id = c->id;
        if (!id) return makeError("empty", trackName(s.song, *track) + " has no clip at " + s.time().text(*at) + ".", "notes_write makes new clips; clip_add makes an empty one.");
    }
    const Track* track = nullptr;
    const Clip& clip = *s.song.findClip(id, &track);
    if (clip.type != ClipType::midi) return makeError("wrong_type", clipName(clip) + " is audio and cannot hold notes.");
    if (*at < clip.start || *at >= clip.end()) return makeError("out_of_range", "at: " + s.time().text(*at) + " is outside of " + clipName(clip) + " (" + s.time().text(Span{clip.start, clip.end()}) + ").");
    const EditorState& editor = s.session().editor();
    Note note;
    note.id = s.song.makeId<NoteId>();
    note.pitch = static_cast<std::uint8_t>(*pitch);
    note.start = *at - clip.start + clip.offset;
    if (clip.loop && clip.loopLength > 0) note.start = floorMod(note.start, clip.loopLength);
    note.velocity = static_cast<std::uint8_t>(a.integer("velocity", s.useSelection ? std::clamp(editor.lastVelocity, 1, 127) : 100));
    note.length = s.useSelection ? std::max(edit::kShortest, editor.lastLength) : kTicks16th;
    if (a.has("length")) {
        const auto l = s.time().length(a["length"], *at, "length");
        if (!l) return l.error();
        note.length = *l;
    }
    if (auto r = edit::editNotes(s.song, id, [&](MidiContent& m) { return edit::addNotes(m, {note}); }); !r) return r.error();
    Outcome out;
    out.data = {{"note", note.id.str()}, {"clip", id.str()}};
    const std::string text = pitchText(*pitch, isDrumKit(s.session(), *track), s.song.key) + " at " + s.time().text(*at) + " in " + clipName(clip) + " on " + trackName(*track);
    out.text = [text](const Project&) { return text; };
    out.select = [id, n = note.id](EditorState& e) { selectNotes(e, id, {n}); };
    return out;
}

Result<Outcome> setSome(EditScope& s, const Args& a) {
    bool any = false;
    for (const char* name : {"pitch", "at", "length", "velocity", "chance", "mute"}) any = any || a.has(name);
    if (!any) return makeError("invalid_params", "What should change?", "Give pitch, at, length, velocity, chance or mute.");
    Args target(a.has("note") ? Json{{"only", a["note"]}} : Json::object());
    return transform(s, target, kNeedsRoom | kChangesPitch, [&](MidiContent& m, const Subject& subject) -> Result<std::string> {
        const auto& notes = subject.part.notes;
        const BarTime time = s.time();
        const Tick songAt = subject.place.origin + notesOf(m, notes).front().start;
        if (a.has("pitch")) {
            const auto p = readPitch(a["pitch"], "pitch");
            if (!p) return p.error();
            forNotes(m, notes, [&](Note& n) { n.pitch = static_cast<std::uint8_t>(*p); });
        }
        if (a.has("at")) {
            const auto p = time.position(a["at"], "at");
            if (!p) return p.error();
            if (*p < subject.place.origin + subject.window.start) return makeError("out_of_range", "at: " + time.text(*p) + " is before the clip, which starts at " + time.text(subject.place.origin + subject.window.start) + ".");
            if (const auto moved = edit::moveNotes(m, notes, {*p - songAt, 0}); !moved) return moved.error();
        }
        if (a.has("length")) {
            const auto l = time.length(a["length"], songAt, "length");
            if (!l) return l.error();
            if (auto r = edit::setNoteLength(m, notes, *l); !r) return r.error();
        }
        if (a.has("velocity"))
            if (auto r = edit::setVelocity(m, notes, a.integer("velocity")); !r) return r.error();
        if (a.has("chance"))
            if (auto r = edit::setChance(m, notes, a.integer("chance")); !r) return r.error();
        if (a.has("mute"))
            if (auto r = edit::setMuted(m, notes, a.boolean("mute")); !r) return r.error();
        return std::string("set");
    });
}

}  // namespace

void addNoteEditCommands(CommandRegistry& registry, const MemoryPtr&) {
    using namespace schema;
    const auto seed = optional("seed", integer("Another number, another result; answers tell the one used", 0, 2000000000));
    Tool tool;
    tool.name = "notes_transform";
    tool.title = "Transform notes";
    tool.titleZh = "变换音符";
    tool.description =
        "Changes notes that are there: timing, pitch, level, length, density. For long passages and exact arithmetic; to rewrite a few bars use notes_write. "
        "\"track\" + \"bars\" changes only what is heard there; \"clip\" changes the clip with all its repeats. "
        "Example: {\"track\": \"Hat\", \"ops\": [{\"op\": \"humanize\"}]}; bass at half density that still follows the kick: {\"track\": \"Bass\", \"bars\": \"49-64\", \"ops\": [{\"op\": \"thin\", \"share\": \"50%\", \"keep_with\": \"Drums/kick\"}]}";
    tool.shared = {untyped("track", "Id or name, or a list"), untyped("clip", "Id, instead of track"), untyped("bars", "\"9-16\", \"chorus\"; default all"),
                   untyped("only", "\"hat snare\", \"C2-C4\", or \"selected\" by the user")};
    tool.operations = {
        {"quantize", "notes_quantize", "Quantize", "量化", "Moves note starts to the grid.",
         {untyped("grid", "\"1/16\" (default), \"1/8t\" = triplets"), untyped("strength", "\"100%\" = all the way"), untyped("swing", "\"0%\" to \"100%\"; 67% = triplet feel"), optional("ends", boolean("Quantize note ends, too"))},
         true, quantize},
        {"humanize", "notes_humanize", "Humanize", "人性化", "Plays notes like a person: the beat stays firm, the backbeat comes a little late, hats and ghost notes are loose, and flat velocities get accents.",
         {untyped("amount", "\"50%\" (default)"), optional("role", oneOf({"drums", "bass", "chords", "lead"}, "How it is played; default: found from the notes")), seed}, true, humanize},
        {"transpose", "notes_transpose", "Transpose", "移调", "Moves pitches by semitones, or by steps of the song's scale (2 steps = a third).",
         {optional("semitones", integer("12 = an octave up")), optional("steps", integer("Steps of the scale instead"))}, false, transpose},
        {"scale_snap", "notes_scale_snap", "Snap to scale", "吸附到音阶", "Moves notes outside of the scale to the nearest note in it.", {optional("key", text("\"A minor\"; default the key of the song"))}, true, snapToScale},
        {"velocity", "notes_velocity", "Set velocity", "设置力度", "Sets, changes or scales velocities, or fades them from one value to another.",
         {untyped("velocity", "90, \"+10\", \"80%\"", true), untyped("from", "Makes a ramp from here to velocity")}, false, setVelocity},
        {"length", "notes_length", "Set note length", "设置音符长度", "Gives notes a length, or a share of the one they have.", {untyped("length", "\"1/8\" or \"50%\" of before", true)}, false, setLength},
        {"legato", "notes_legato", "Legato", "连奏", "Lets every note last until the next one starts.", {untyped("gap", "Silence that stays between notes, beats")}, true, legato},
        {"shift", "notes_shift", "Shift notes", "平移音符", "Moves notes in time.", {untyped("by", "\"-1/16\", \"1 beat\", \"10 ms\"", true)}, false, [](EditScope& s, const Args& a) { return shiftBy(s, a, a["by"]); }},
        {"stretch", "notes_stretch", "Stretch notes", "拉伸音符", "Spreads notes in time: 2 = half the speed, 0.5 = twice as fast.", {optional("factor", number("2 = half the speed (default)", 0.03125, 32))}, true, stretchAll},
        {"reverse", "notes_reverse", "Reverse notes", "反转音符", "Plays the notes in reverse order.", {}, true, reverse},
        {"invert", "notes_invert", "Invert notes", "倒影", "Turns the melody upside down: the highest note becomes the lowest.", {optional("in_key", boolean("Stay in the scale; default true"))}, true, invert},
        {"strum", "notes_strum", "Strum chords", "扫弦", "Lets the notes of each chord start one after the other.", {untyped("time", "From string to string, \"15 ms\""), optional("down", boolean("From the highest note down"))}, true, strum},
        {"chop", "notes_chop", "Chop notes", "切碎音符", "Cuts notes into short repeated ones.", {untyped("grid", {}), optional("parts", integer("Cut each note into so many", 2, 64))}, true, chop},
        {"glue", "notes_glue", "Glue notes", "合并音符", "Joins notes of the same pitch that touch.", {untyped("gap", {})}, true, glue},
        {"arpeggiate", "notes_arpeggiate", "Arpeggiate chords", "琶音", "Plays the notes of each chord one after the other.",
         {untyped("grid", {}), optional("order", oneOf({"up", "down", "up_down", "random", "played"}, {})), optional("octaves", integer({}, 1, 4)), untyped("gate", "Sounding share of a step, \"80%\""), seed}, true, arpeggiate},
        {"variation", "notes_vary", "Vary melody", "变奏", "Changes some notes of a melody within the scale and keeps its rhythm, or keeps the pitches and changes the rhythm.",
         {untyped("amount", {}), optional("keep", oneOf({"rhythm", "contour"}, {})), seed}, true, vary},
        {"thin", "notes_thin", "Thin out notes", "稀疏音符", "Removes the notes that carry the rhythm least.", {untyped("share", "Of notes that stay, \"50%\""), untyped("keep_with", "Keep notes that land with this: \"Kick\", \"Drums/kick\"")}, true, thin},
        {"remove", "note_remove", "Delete notes", "删除音符", "Deletes notes.", {}, false, removeSome},

        // For buttons, shortcuts and scripts only
        {{}, "notes_nudge_left", "Nudge notes left", "音符左移一格", "Moves notes one step of the grid earlier.", {}, true, [](EditScope& s, const Args& a) { return shiftBy(s, a, -ticksToBeats(editorGrid(s))); }},
        {{}, "notes_nudge_right", "Nudge notes right", "音符右移一格", "Moves notes one step of the grid later.", {}, true, [](EditScope& s, const Args& a) { return shiftBy(s, a, ticksToBeats(editorGrid(s))); }},
        {{}, "notes_octave_up", "Transpose an octave up", "升高八度", "Moves notes up by 12 semitones.", {}, true, [](EditScope& s, const Args& a) { return transposeBy(s, a, 12, {}); }},
        {{}, "notes_octave_down", "Transpose an octave down", "降低八度", "Moves notes down by 12 semitones.", {}, true, [](EditScope& s, const Args& a) { return transposeBy(s, a, -12, {}); }},
        {{}, "notes_longer", "Make notes longer", "音符加长一格", "Makes notes longer by one step of the grid.", {}, true, [](EditScope& s, const Args& a) { return resizeBySteps(s, a, 1); }},
        {{}, "notes_shorter", "Make notes shorter", "音符缩短一格", "Makes notes shorter by one step of the grid.", {}, true, [](EditScope& s, const Args& a) { return resizeBySteps(s, a, -1); }},
        {{}, "notes_mute", "Mute or unmute notes", "静音/取消静音音符", "Muted notes stay visible but do not play. Without \"mute\" the state is switched.", {optional("mute", boolean("true or false"))}, true, muteSome},
        {{}, "notes_chance", "Set note probability", "设置触发概率", "How often notes play, rolled anew on every pass.", {untyped("chance", "0 to 100 percent", true)}, false, setChance},
    };
    addTool(registry, std::move(tool));

    Command add;
    add.name = "note_add";
    add.title = "Add note";
    add.titleZh = "添加音符";
    add.description = "Adds one note to a clip. For more than a few notes use notes_write. Example: {\"clip\": \"c14\", \"pitch\": \"C4\", \"at\": \"9:2.5\", \"length\": 0.5}";
    add.kind = CommandKind::edit;
    add.advanced = true;
    add.params = {untyped("pitch", "\"C4\" or 60", true), untyped("at", "Position in the song; default the playhead"), untyped("length", "Beats; default a sixteenth"),
                  optional("velocity", integer("1 to 127", 1, 127)), untyped("clip", "Default the open clip"), untyped("track", "Or the track that has a clip there")};
    add.run = [](CommandContext& context, const Args& args) { return runEdit(context, "Add note", [&](EditScope& s) { return addOne(s, args); }); };
    registry.add(std::move(add));

    Command set;
    set.name = "note_set";
    set.title = "Change note";
    set.titleZh = "修改音符";
    set.description = "Changes the pitch, place, length, velocity, probability or muting of single notes. \"at\" moves several notes together, so that the first one starts there.";
    set.kind = CommandKind::edit;
    set.advanced = true;
    set.params = {untyped("note", "Id such as \"n12\", or a list; default the selected notes"), untyped("pitch", "\"C4\" or 60"), untyped("at", "Position in the song"), untyped("length", "Beats"),
                  optional("velocity", integer("1 to 127", 1, 127)), optional("chance", integer("0 to 100 percent", 0, 100)), optional("mute", boolean("Whether the note is silent"))};
    set.run = [](CommandContext& context, const Args& args) { return runEdit(context, "Change note", [&](EditScope& s) { return setSome(s, args); }); };
    registry.add(std::move(set));

    Command all;
    all.name = "note_select_all";
    all.title = "Select all notes";
    all.titleZh = "全选音符";
    all.description = "Selects all notes of the open clip in the piano roll, or of the clip given.";
    all.kind = CommandKind::control;
    all.advanced = true;
    all.palette = true;
    all.params = {untyped("clip", "Default the open clip")};
    all.run = [](CommandContext& context, const Args& args) -> CommandResult {
        Project song = context.project();
        Warnings warnings;
        EditScope scope{context, song, warnings, true};
        const auto id = scope.clip(args);
        if (!id) return id.error();
        const Clip& clip = *song.findClip(*id);
        if (clip.type != ClipType::midi) return makeError("wrong_type", clipName(clip) + " is audio and has no notes.");
        const auto notes = heardIds(clip, {0, edit::kMaxPosition});
        EditorState& editor = context.session.editor();
        selectNotes(editor, *id, notes);
        editor.notify();
        return answer({{"clip", id->str()}, {"notes", notes.size()}}, plural(static_cast<std::int64_t>(notes.size()), "note") + " selected in " + clipName(clip));
    };
    registry.add(std::move(all));
}

}  // namespace bitlody::cmd
