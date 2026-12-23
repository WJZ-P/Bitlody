// generate: chords, bass lines, drums, rhythms and variations as a starting point. Gives back text that can
// be changed and sent to notes_write, or writes straight into the song when a track is named.
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/NoteParts.h"
#include "api/commands/support/NoteWriting.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/SongChords.h"
#include "core/Edit.h"
#include "music/Drums.h"
#include "music/Generate.h"
#include "music/Harmony.h"
#include "music/NoteText.h"
#include "music/Rhythm.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace bitlody::cmd {

namespace {

constexpr int kMostBars = 256;

// Everything about a request except the seed.
struct Plan {
    std::function<std::vector<Note>(std::uint32_t seed)> make;      // notes from 0 to `length`
    Tick start = 0, length = 0;                                     // where in the song
    bool placed = false;                                            // the caller said where
    bool drums = false;
    std::string about;                                              // "house drums", "bass offbeat over Am | F | C | G"
    std::vector<std::string> remarks;
};

// Melody notes from the song, counted from the start of their first bar.
struct Source {
    std::vector<Note> notes;
    Span bars;
    TrackId track;
    bool drums = false;
};

std::string styleNames(const std::vector<music::StyleInfo>& styles) {
    std::string out;
    for (const auto& s : styles) out += (out.empty() ? "" : " ") + std::string(s.id);
    return out;
}

std::string genreNames() {
    std::string out;
    for (const auto& g : music::drumGenres()) out += (out.empty() ? "" : " ") + std::string(g.id);
    return out;
}

// Letters and digits only: "Drum & Bass", "uk-garage" and "arp up" are written in many ways.
std::string plainWord(std::string_view text) {
    std::string out;
    for (const char c : lowerCase(text))
        if (static_cast<unsigned char>(c) >= 0x80 || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) out += c;
    return out;
}

// The place of a style in its list, by id, name or what else people call it. "deep house" is a kind of house, and
// "walk" the beginning of walking.
template <class Info>
std::optional<std::size_t> findStyle(const std::vector<Info>& styles, const std::string& text) {
    static constexpr std::pair<const char*, const char*> kAlso[] = {
        {"drumandbass", "dnb"}, {"drumbass", "dnb"}, {"jungle", "dnb"}, {"boombap", "hiphop"}, {"rap", "hiphop"}, {"triphop", "hiphop"}, {"rnb", "hiphop"}, {"lofihiphop", "lofi"}, {"phonk", "trap"}, {"drill", "trap"}, {"garage", "ukgarage"}, {"2step", "ukgarage"},
        {"edm", "house"}, {"dembow", "reggaeton"}, {"retrowave", "synthwave"}, {"80s", "synthwave"}, {"8bit", "chiptune"}, {"chip", "chiptune"}, {"nes", "chiptune"}, {"swing", "jazz"}, {"root", "roots"}, {"sustained", "pad"}, {"held", "pad"}, {"arpeggio", "arpup"}};
    std::string wanted = plainWord(text);
    const auto at = [&](const auto& matches) -> std::optional<std::size_t> {
        const auto it = std::find_if(styles.begin(), styles.end(), matches);
        return it == styles.end() ? std::nullopt : std::optional<std::size_t>(static_cast<std::size_t>(it - styles.begin()));
    };
    const auto isIt = [&](const Info& s) { return plainWord(s.id) == wanted || plainWord(s.name) == wanted || plainWord(s.nameZh) == wanted; };
    if (wanted.empty()) return std::nullopt;
    if (const auto i = at(isIt)) return i;
    for (const auto& [said, meant] : kAlso)
        if (wanted == said) {
            wanted = meant;
            if (const auto i = at(isIt)) return i;
            break;
        }
    // The longest name inside of what was asked for: "acoustic pop ballad" is a ballad.
    std::optional<std::size_t> inside;
    for (std::size_t i = 0; i < styles.size(); ++i) {
        const auto id = plainWord(styles[i].id);
        if (wanted.find(id) != std::string::npos && (!inside || id.size() > plainWord(styles[*inside].id).size())) inside = i;
    }
    if (inside) return inside;
    return wanted.size() < 3 ? std::nullopt : at([&](const Info& s) { return plainWord(s.id).compare(0, wanted.size(), wanted) == 0; });
}

template <class Info>
Error unknownStyle(const std::string& wanted, const std::vector<Info>& styles) {
    std::vector<std::string> ids;
    for (const auto& s : styles) ids.emplace_back(s.id);
    if (wanted.empty()) return makeError("invalid_params", "Which style? \"style\" is missing.", "Styles: " + joined(ids) + ".");
    return makeError("not_found", "style: there is no \"" + wanted + "\".", "Styles: " + joined(ids) + ".");
}

// What only some kinds understand. A field that another kind would ignore is a misunderstanding worth an error.
Result<void> checkFields(const Args& a) {
    struct Kind {
        const char *name, *fields, *help;
    };
    static constexpr Kind kKinds[] = {{"chords", " style chords ", "chords takes \"chords\" and \"style\"."},
                                      {"bass", " style chords from from_bars ", "bass takes \"style\" and \"chords\", \"from\" with \"from_bars\", or \"bars\" of the song."},
                                      {"drums", " style density amount fill_every ", "drums takes \"style\", \"density\", \"amount\" and \"fill_every\"."},
                                      {"euclid", " rhythm ", "euclid takes \"rhythm\": \"kick 4/16, hat 7/16\"."},
                                      {"variation", " from from_bars amount keep ", "variation takes \"from\", \"from_bars\", \"amount\" and \"keep\"."},
                                      {"answer", " from from_bars amount keep ", "answer takes \"from\", \"from_bars\", \"amount\" and \"keep\"."},
                                      {"harmony", " from from_bars steps chords ", "harmony takes \"from\", \"from_bars\", \"steps\" (2 = a third above, -2 = a third below, 5 = a sixth above) and \"chords\"."},
                                      {"fit", " from from_bars chords ", "fit takes \"from\", \"from_bars\" and \"chords\"."}};
    const std::string kind = a.text("kind");
    const auto known = std::find_if(std::begin(kKinds), std::end(kKinds), [&](const Kind& k) { return kind == k.name; });
    std::vector<std::string> useless;
    for (const char* field : {"style", "chords", "rhythm", "from", "from_bars", "density", "amount", "fill_every", "keep", "steps"})
        if (a.has(field) && std::string_view(known->fields).find(" " + std::string(field) + " ") == std::string_view::npos) useless.push_back("\"" + std::string(field) + "\"");
    if (useless.empty()) return {};
    return makeError("invalid_params", joined(useless) + (useless.size() == 1 ? " means" : " mean") + " nothing for \"" + kind + "\".", known->help);
}

Result<Source> readSource(EditScope& s, const Args& a, const std::optional<Span>& usual) {
    if (!a.has("from")) return makeError("invalid_params", "Which notes should it start from? \"from\" is missing.", "Give a clip (\"c14\"), or a track and its bars: \"from\": \"Lead\", \"from_bars\": \"1-4\".");
    const BarTime time = s.time();
    std::optional<Span> range = usual;
    if (a.has("from_bars")) {
        const auto r = time.range(a["from_bars"], "from_bars");
        if (!r) return r.error();
        range = *r;
    }
    Source out;
    std::vector<std::pair<Note, Tick>> heard;
    const auto collect = [&](const Clip& c) {
        visitClipNotes(c, [&](const Note& n, Tick start, Tick length) {
            if (range && !range->contains(start)) return;
            Note copy = n;
            copy.id = {};
            copy.length = length;
            heard.emplace_back(copy, start);
        });
    };
    const std::string from = a["from"].is_string() ? a.text("from") : a["from"].dump();
    const Track* track = nullptr;
    if (const auto id = ClipId::parse(std::string_view(from).substr(0, from.find(' ')))) {
        const auto clip = findClip(s.song, from);
        if (!clip) return clip.error();
        const Clip& c = *s.song.findClip(*clip, &track);
        if (c.type != ClipType::midi) return makeError("wrong_type", clipName(c) + " is audio and has no notes.");
        if (!a.has("from_bars")) range = Span{c.start, c.loop && c.loopLength > 0 ? std::min(c.end(), c.start + c.loopLength) : c.end()};
        collect(c);
    } else {
        const auto t = findTrack(s.song, from);
        if (!t) return makeError(t.error().code, "from: " + t.error().message, t.error().hint);
        track = s.song.findTrack(*t);
        for (const auto& c : track->clips)
            if (!c->muted) collect(*c);
    }
    if (heard.empty()) return makeError("empty", "from: there are no notes on " + trackName(*track) + (range ? " in " + time.text(*range) : std::string()) + ".", "notes_read shows what is there.");
    Span span{edit::kMaxPosition, 0};
    for (const auto& [n, start] : heard) span = {std::min(span.start, start), std::max(span.end, start + 1)};
    out.bars = range ? time.wholeBars(*range) : time.wholeBars(span);
    for (auto& [n, start] : heard) {
        n.start = start - out.bars.start;
        out.notes.push_back(n);
    }
    std::sort(out.notes.begin(), out.notes.end(), noteOrder);
    out.track = track->id;
    out.drums = isDrumKit(s.session(), *track);
    return out;
}

// Recognised chords carry the lowest note they were played with ("Am/C"). That is how a part voices them, not what the
// bass should play, unless the note is foreign to the chord ("F/G").
void rootsOnly(music::Progression& p) {
    for (auto& c : p.chords) {
        Chord& chord = c.chord;
        if (chord.bass < 0) continue;
        const auto& tones = chord.intervals;
        if (std::none_of(tones.begin(), tones.end(), [&](int tone) { return (chord.root + tone - chord.bass) % 12 == 0; })) continue;
        chord.bass = -1;
        chord.name = chord.name.substr(0, chord.name.rfind('/'));
    }
}

// Goes on from the start until `length` is full.
void repeatTo(music::Progression& p, Tick length) {
    const auto once = p.chords;
    for (Tick at = p.length(); at < length;)
        for (auto c : once) {
            if (at >= length) break;
            c.start = at;
            c.length = std::min(c.length, length - at);
            at = c.end();
            p.chords.push_back(std::move(c));
        }
}

// "kick 4/16, snare 2/16+4, hat 7/16"
Result<std::vector<music::EuclidLane>> readRhythm(const std::string& text) {
    std::vector<music::EuclidLane> lanes;
    std::string_view rest = text;
    while (!rest.empty()) {
        const auto end = std::min(rest.find_first_of(",;\n"), rest.size());
        const std::string_view item = trimmed(rest.substr(0, end));
        rest.remove_prefix(std::min(end + 1, rest.size()));
        if (item.empty()) continue;
        const auto unclear = [&] { return makeError("invalid_params", "rhythm: \"" + std::string(item) + "\" is unclear.", "Write a drum or pitch, hits/steps and, if you like, a rotation: \"kick 4/16, hat 7/16, rim 3/8+2\"."); };
        const auto space = item.find_last_of(" \t:");
        if (space == std::string_view::npos) return unclear();
        const std::string name(trimmed(item.substr(0, space)));
        std::string_view numbers = item.substr(space + 1);
        music::EuclidLane lane;
        const auto* drum = music::findDrum(name);
        const auto pitch = drum ? std::optional<int>(drum->pitch) : parseNoteName(name);
        const auto hits = takeNumber(numbers);
        const bool slash = !numbers.empty() && numbers.front() == '/';
        if (slash) numbers.remove_prefix(1);
        const auto steps = slash ? takeNumber(numbers) : std::nullopt;
        std::optional<double> rotation = 0.0;
        if (!numbers.empty()) {
            if (numbers.front() == '+') numbers.remove_prefix(1);
            rotation = takeNumber(numbers);
        }
        if (!pitch || !hits || !steps || !rotation || !numbers.empty()) return unclear();
        if (*steps < 1.0 || *steps > 64.0 || *hits < 0.0 || *hits > *steps) return makeError("out_of_range", "rhythm: \"" + std::string(item) + "\" needs 1 to 64 steps and no more hits than steps.");
        lane.pitch = *pitch;
        lane.hits = static_cast<int>(*hits);
        lane.steps = static_cast<int>(*steps);
        lane.rotation = static_cast<int>(*rotation);
        lanes.push_back(lane);
    }
    if (lanes.empty()) return makeError("invalid_params", "Which rhythm? \"rhythm\" is missing.", "Example: \"kick 4/16, hat 7/16, rim 3/8+2\" (hits/steps in sixteenths, + turns it).");
    return lanes;
}

Result<Plan> readPlan(EditScope& s, const Args& a) {
    if (auto r = checkFields(a); !r) return r.error();
    const std::string kind = a.text("kind"), style = a.text("style");
    const BarTime time = s.time();
    Plan plan;

    // Where, and how long
    std::optional<Span> bars;
    std::optional<int> count;
    if (a.has("bars")) {
        const Json& b = a["bars"];
        const double n = b.is_number() ? b.get<double>() : 0.0;
        if (b.is_number() && a.has("track") && n > 1.0)
            return makeError("invalid_params", "bars: " + b.dump() + " could mean bar " + b.dump() + " or so many bars.", "Write \"1-" + b.dump() + "\" for that many bars from the start, or \"" + b.dump() + "-" + b.dump() + "\" for that one bar.");
        if (b.is_number() && !a.has("track")) {
            if (n < 1.0 || n > kMostBars || n != std::floor(n)) return makeError("out_of_range", "bars: expected 1 to " + std::to_string(kMostBars) + " bars, got " + b.dump() + ".");
            count = static_cast<int>(n);
        } else {
            const auto r = time.range(b, "bars");
            if (!r) return r.error();
            if (time.wholeBars(*r).length() != r->length()) return makeError("invalid_params", "bars: only whole bars can be filled, not " + time.text(*r) + ".");
            bars = *r;
        }
    }
    plan.placed = bars.has_value();
    if (bars) plan.start = bars->start;

    const auto fit = [&](Tick usual) -> Result<void> {      // `usual`: the length when the caller gave none
        const Tick bar = time.map().barLengthAt(plan.start);
        plan.length = bars ? bars->length() : count ? *count * bar : usual;
        if (plan.length <= 0 || plan.length > kMostBars * bar) return makeError("out_of_range", "At most " + std::to_string(kMostBars) + " bars can be generated at once.", "Use fewer bars and repeat them.");
        for (Tick at = plan.start; at < plan.start + plan.length; at += bar)
            if (time.map().barLengthAt(at) != bar) return makeError("not_possible", "The meter changes inside of " + time.text(Span{plan.start, plan.start + plan.length}) + ".", "Generate the parts before and after the change on their own.");
        return {};
    };

    std::optional<music::Progression> chords;
    const auto readChords = [&](const Meter& meter) -> Result<void> {
        auto p = music::parseProgression(a.text("chords"), s.song.key, meter);
        if (!p) return makeError(p.error().code, "chords: " + p.error().message, p.error().hint);
        if (p->length() <= 0) return makeError("invalid_params", "chords: there is no chord.", "Example: \"Am F C G\" or \"i VI III VII\", one per bar.");
        chords = std::move(*p);
        return {};
    };

    if (kind == "chords" || kind == "bass") {
        const Meter meter = time.map().meterAt(plan.start);
        const Tick bar = music::barTicks(meter);
        if (a.has("chords")) {
            if (auto r = readChords(meter); !r) return r.error();
            if (auto r = fit(snapTickUp(chords->length(), bar)); !r) return r.error();
            if (chords->length() > plan.length)
                return makeError("out_of_range", "chords: the progression is " + time.lengthText(chords->length(), plan.start) + " long, but there " + (plan.length == bar ? "is" : "are") + " only " + time.lengthText(plan.length, plan.start) + ".", "Leave out chords or give more bars; each chord lasts a bar unless bar lines say otherwise (\"Am F | C G\").");
            repeatTo(*chords, plan.length);
        } else if (kind == "chords") {
            return makeError("invalid_params", "Which chords? \"chords\" is missing.", "Example: \"Am F C G\" or \"i VI III VII\", one per bar; \"Am | F G\" for two in a bar.");
        } else {
            std::optional<Source> source;
            if (a.has("from")) {
                const auto r = readSource(s, a, bars);
                if (!r) return r.error();
                source = *r;
                if (!bars) plan.start = source->bars.start;
            }
            if (!source && !bars) return makeError("invalid_params", "Which chords should the bass follow?", "Give \"chords\" (\"Am F C G\"), \"from\" (a track or clip that plays them), or \"bars\" of the song.");
            if (auto r = fit(source ? source->bars.length() : 0); !r) return r.error();
            const Span range{plan.start, plan.start + plan.length};
            TrackId target;
            if (a.has("track"))
                if (const auto t = s.track(a)) target = *t;
            chords = source ? music::recogniseProgression(source->notes, std::min(source->bars.length(), plan.length), s.song.key, meter) : chordsOfSong(s.session(), s.song, range, meter, target);
            if (!hasChords(*chords)) return makeError("empty", "No chords can be made out in " + time.text(range) + ".", "Give them yourself, e.g. \"chords\": \"Am F C G\".");
            rootsOnly(*chords);
            repeatTo(*chords, plan.length);
            plan.remarks.push_back("chords found: " + shortened(music::printProgression(*chords), 200));
        }
        const std::string over = shortened(music::printProgression(*chords), 160);
        if (kind == "chords") {
            music::ChordOptions options;
            const auto known = findStyle(music::chordStyles(), style.empty() ? "block" : style);
            if (!known) return unknownStyle(style, music::chordStyles());
            options.style = static_cast<music::ChordStyle>(*known);
            plan.about = "chords " + std::string(music::chordStyles()[*known].id) + ": " + over;
            plan.make = [progression = *chords, options](std::uint32_t seed) mutable {
                options.seed = seed;
                return music::chordNotes(progression, options);
            };
        } else {
            music::BassOptions options;
            const auto known = findStyle(music::bassStyles(), style.empty() ? "roots" : style);
            if (!known) return unknownStyle(style, music::bassStyles());
            options.style = static_cast<music::BassStyle>(*known);
            options.key = s.song.key;
            plan.about = "bass " + std::string(music::bassStyles()[*known].id) + " over " + over;
            plan.make = [progression = *chords, options](std::uint32_t seed) mutable {
                options.seed = seed;
                return music::bassNotes(progression, options);
            };
        }
        return plan;
    }

    if (kind == "drums") {
        const auto genre = findStyle(music::drumGenres(), style);
        if (!genre) return unknownStyle(style, music::drumGenres());
        const Meter meter = time.map().meterAt(plan.start);
        if (auto r = fit(4 * music::barTicks(meter)); !r) return r.error();
        music::DrumOptions options;
        options.genre = static_cast<music::DrumGenre>(*genre);
        options.meter = meter;
        options.bars = static_cast<int>(plan.length / music::barTicks(meter));
        for (const auto& [name, value] : {std::pair<const char*, double*>{"density", &options.density}, std::pair<const char*, double*>{"amount", &options.variation}})
            if (a.has(name)) {
                const auto v = readShare(a[name], name);
                if (!v) return v.error();
                *value = *v;
            }
        options.fillEvery = a.integer("fill_every", options.fillEvery);
        // A fill closes a phrase, so a groove of one bar has none. Who asks for a fill in every bar of one bar gets
        // the second of two.
        const bool onlyFill = options.bars == 1 && a.integer("fill_every") == 1;
        if (onlyFill) options.bars = options.fillEvery = 2;
        const auto& info = music::drumGenres()[*genre];
        plan.drums = true;
        plan.about = std::string(info.id) + (onlyFill ? " fill" : " drums");
        const double bpm = time.map().bpmAt(static_cast<double>(plan.start));
        if (bpm < info.bpm * 0.8 || bpm > info.bpm * 1.25) plan.remarks.push_back(std::string(info.name) + " is usually around " + numberText(info.bpm) + " BPM, the song has " + numberText(bpm, 1));
        if (info.swing > 0.0 && s.song.swing == 0.0) plan.remarks.push_back("grooves better with a swing of " + numberText(info.swing * 100.0, 0) + "% (song_edit)");
        plan.make = [options, skipped = onlyFill ? plan.length : 0](std::uint32_t seed) mutable {
            options.seed = seed;
            std::vector<Note> notes;
            for (auto n : music::drumNotes(options))
                if (n.start >= skipped) {
                    n.start -= skipped;
                    notes.push_back(n);
                }
            return notes;
        };
        return plan;
    }

    if (kind == "euclid") {
        const auto lanes = readRhythm(a.text("rhythm"));
        if (!lanes) return lanes.error();
        if (auto r = fit(music::barTicks(time.map().meterAt(plan.start))); !r) return r.error();
        plan.drums = std::all_of(lanes->begin(), lanes->end(), [](const auto& l) { return music::findDrum(l.pitch) != nullptr; });
        plan.about = "euclidean rhythm " + a.text("rhythm");
        plan.make = [lanes = *lanes, length = plan.length](std::uint32_t) { return music::euclidNotes(lanes, length); };
        return plan;
    }

    // ---- From existing notes
    const auto source = readSource(s, a, {});
    if (!source) return source.error();
    if (source->drums) return makeError("wrong_type", "from: " + trackName(s.song, source->track) + " is a drum kit; \"" + kind + "\" works on melodies.", "For drums use \"kind\": \"drums\" with a style and another seed; one bar with \"fill_every\": 1 is a fill.");
    const Tick length = source->bars.length();
    const bool answers = kind == "answer";
    if (!bars) plan.start = answers ? source->bars.end : source->bars.start;
    if (count || (bars && bars->length() != length))
        return makeError("out_of_range", "bars: " + std::string(answers ? "the answer" : "the result") + " is as long as its source, " + time.lengthText(length, source->bars.start) + ".", "Give that many bars, or leave out \"bars\"" + std::string(answers ? "; the answer then follows directly." : "."));
    plan.length = length;
    plan.placed = true;
    music::MotifOptions options;
    options.key = s.song.key;
    options.amount = 0.4;
    if (a.has("amount")) {
        const auto v = readShare(a["amount"], "amount");
        if (!v) return v.error();
        options.amount = *v;
    }
    options.keep = a.text("keep", "rhythm") == "contour" ? music::MotifOptions::Keep::contour : music::MotifOptions::Keep::rhythm;
    const std::string from = trackName(s.song, source->track) + " " + time.text(source->bars);
    if (a.has("chords")) {
        if (auto r = readChords(time.map().meterAt(plan.start)); !r) return r.error();
    }
    if (kind == "variation") {
        plan.about = "variation of " + from;
        plan.make = [notes = source->notes, length, options](std::uint32_t seed) mutable {
            options.seed = seed;
            return music::varyMotif(notes, length, options);
        };
    } else if (answers) {
        plan.about = "answer to " + from;
        plan.make = [notes = source->notes, length, options](std::uint32_t seed) mutable {
            options.seed = seed;
            std::vector<Note> out;
            for (auto n : music::callAndResponse(notes, length, options))
                if (n.start >= length) {            // what comes before is the call itself
                    n.start -= length;
                    out.push_back(n);
                }
            return out;
        };
    } else if (kind == "harmony") {
        const int steps = a.integer("steps", 2);
        if (steps == 0) return makeError("out_of_range", "steps: 0 would double the melody.", "2 = a third above, -2 = a third below, 5 = a sixth above.");
        if (!chords) {
            auto found = chordsOfSong(s.session(), s.song, {plan.start, plan.start + length}, time.map().meterAt(plan.start), source->track);
            if (hasChords(found)) chords = std::move(found);
        }
        plan.about = "second voice " + std::to_string(std::abs(steps)) + (std::abs(steps) == 1 ? " step " : " steps ") + (steps > 0 ? "above " : "below ") + from;
        plan.make = [notes = source->notes, steps, key = s.song.key, chords](std::uint32_t) { return music::harmonise(notes, steps, key, chords ? &*chords : nullptr); };
    } else {
        if (!chords) chords = chordsOfSong(s.session(), s.song, {plan.start, plan.start + length}, time.map().meterAt(plan.start), source->track);
        if (!hasChords(*chords)) return makeError("empty", "Which chords should the melody fit? None can be made out in " + time.text(Span{plan.start, plan.start + length}) + ".", "Give them, e.g. \"chords\": \"Am F C G\".");
        plan.about = "melody of " + from + " fitted to " + shortened(music::printProgression(*chords), 160);
        plan.make = [notes = source->notes, chords = *chords, key = s.song.key](std::uint32_t) { return music::fitToChords(notes, chords, key); };
    }
    return plan;
}

bool sameNotes(const std::vector<Note>& a, const std::vector<Note>& b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](const Note& x, const Note& y) { return x.pitch == y.pitch && x.start == y.start && x.length == y.length && x.velocity == y.velocity; });
}

std::string takeText(EditScope& s, const Plan& plan, const std::vector<Note>& notes, music::NoteDetail detail) {
    music::NotePlace place;
    place.tempo = TempoMap(s.song);
    place.origin = plan.start;
    place.first = plan.placed ? -1 : plan.start;        // -1: every line names its bar
    place.key = s.song.key;
    place.drums = plan.drums;
    return music::printNotes(notes, 0, plan.length, place, detail);
}

CommandResult generate(CommandContext& context, const Args& a) {
    const auto seed = static_cast<std::uint32_t>(a.number("seed", 1.0));
    const int alternatives = a.integer("alternatives", 1);
    if (!a.has("track") || alternatives > 1) {
        // Only text: nothing is written.
        Project song = context.project();
        Warnings warnings;
        EditScope scope{context, song, warnings, false};
        const auto plan = readPlan(scope, a);
        if (!plan) return nothingChanged(plan.error());
        std::vector<std::vector<Note>> takes;
        std::string text;
        Json data = Json::array();
        // Some seeds give the same notes; look a bit further for different ones.
        for (std::uint32_t k = 0; static_cast<int>(takes.size()) < alternatives && k < 24; ++k) {
            auto notes = plan->make(seed + k);
            if (std::any_of(takes.begin(), takes.end(), [&](const auto& t) { return sameNotes(t, notes); })) continue;
            const std::string body = takeText(scope, *plan, notes, music::NoteDetail::readable);
            const std::string number = std::to_string(seed + k);
            text += (alternatives > 1 ? "// ---- " + std::string(1, static_cast<char>('A' + takes.size())) + " (seed " + number + ")\n" : "") + body;
            data.push_back({{"seed", seed + k}, {"notes", notes.size()}, {"text", body}});
            takes.push_back(std::move(notes));
        }
        std::string head = "// " + plan->about + ", " + scope.time().lengthText(plan->length, plan->start) + (alternatives > 1 ? "" : ", seed " + std::to_string(seed)) + ". Nothing is written yet: send it to notes_write, or call again with track, bars and seed.\n";
        for (const auto& r : plan->remarks) head += "// " + r + "\n";
        if (static_cast<int>(takes.size()) < alternatives) head += "// there " + std::string(takes.size() == 1 ? "is only 1 version" : "are only " + std::to_string(takes.size()) + " versions") + " of this\n";
        return answer({{"takes", std::move(data)}}, head + text, &warnings);
    }

    return runEdit(context, "Generate notes", [&](EditScope& s) -> Result<Outcome> {
        s.useSelection = false;
        const auto track = s.track(a);
        if (!track) return track.error();
        auto plan = readPlan(s, a);
        if (!plan) return plan.error();
        const Track& t = *s.song.findTrack(*track);
        if (t.type != TrackType::instrument) return makeError("wrong_type", trackName(t) + " cannot hold notes.", "Add an instrument track with track_edit.");
        if (!plan->placed && !t.clips.empty()) return makeError("invalid_params", "Where? " + trackName(t) + " has clips already, so \"bars\" is needed.", "Example: \"bars\": \"1-8\".");
        if (plan->drums != isDrumKit(s.session(), t)) s.warnings.add(plan->drums ? trackName(t) + " is no drum kit, so these drums are played as pitches." : trackName(t) + " is a drum kit, so these pitches play drums.", Warnings::Level::serious);
        plan->placed = true;
        // The same way as notes_write, with everything else in these bars cleared. A second voice on the track of the
        // melody is added to it.
        const bool adds = a.text("mode") == "merge" || (a.text("kind") == "harmony" && a.has("from") && readSource(s, a, {})->track == *track);
        const Json write{{"track", track->str()}, {"text", takeText(s, *plan, plan->make(seed), music::NoteDetail::exact)}, {"bars", s.time().shortText({plan->start, plan->start + plan->length})}, {"mode", adds ? "merge" : "clear"}};
        auto out = writeNotes(s, Args(write));
        if (!out) return out.error();
        std::vector<std::string> remarks{plan->about + ", seed " + std::to_string(seed)};
        remarks.insert(remarks.end(), plan->remarks.begin(), plan->remarks.end());
        out->text = [written = std::move(out->text), remarks](const Project& p) { return written(p) + "\n// " + joined(remarks, "\n// "); };
        return out;
    });
}

}  // namespace

void addGenerateCommands(CommandRegistry& registry, const MemoryPtr&) {
    using namespace schema;
    Command c;
    c.name = "generate";
    c.title = "Generate notes";
    c.titleZh = "生成音符";
    c.description =
        "Makes chords, bass, drums or a variation as a starting point; change it afterwards, melodies are better written by you. Without \"track\" it returns text for notes_write and changes nothing; "
        "with \"track\" and \"bars\" it replaces those bars. The same seed gives the same notes.\n"
        "- chords: \"chords\" one per bar (\"Am F C G\", \"i VI III VII\", \"Am | F G\"). Styles: " + styleNames(music::chordStyles()) + "\n"
        "- bass: over \"chords\", the notes of \"from\", or what the song plays in \"bars\". Styles: " + styleNames(music::bassStyles()) + "\n"
        "- drums: \"style\" is one of " + genreNames() + "\n"
        "- euclid: \"rhythm\" like \"kick 4/16, hat 7/16, rim 3/8+2\"\n"
        "- variation, answer, harmony (\"steps\" of the scale away), fit (to chords): of the melody in \"from\"";
    c.kind = CommandKind::edit;
    c.params = {required("kind", oneOf({"chords", "bass", "drums", "euclid", "variation", "answer", "harmony", "fit"}, {})),
                optional("style", text({})),
                optional("chords", text("Progression")),
                optional("rhythm", text("For euclid")),
                untyped("from", "Clip, or track with from_bars"),
                untyped("from_bars", {}),
                untyped("track", "Write it here"),
                untyped("bars", "\"9-16\" in the song, or just how many bars when there is no track"),
                untyped("density", "Drums: \"0%\" to \"100%\""),
                untyped("amount", "How much changes: in a variation, or from bar to bar in drums"),
                optional("fill_every", integer("Drums: a fill in every n-th bar, 0 = none; 1 with a single bar gives just a fill", 0, 64)),
                optional("keep", oneOf({"rhythm", "contour"}, "What a variation leaves alone")),
                optional("steps", integer("Harmony: 2 = a third above (default), -2 below", -14, 14)),
                optional("mode", oneOf({"replace", "merge"}, {})),
                optional("alternatives", integer("Returns several versions to choose from", 1, 5)),
                optional("seed", integer({}, 0, 2000000000))};
    c.run = [](CommandContext& context, const Args& args) { return generate(context, args); };
    registry.add(std::move(c));
}

}  // namespace bitlody::cmd
