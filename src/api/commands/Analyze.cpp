// analyze: how the song sounds, in numbers. An AI cannot listen, so this is its ear: it renders the song or a
// part of it, measures the mix and every track, and says what has changed since the last time.
#include "api/ApiServer.h"
#include "api/commands/Commands.h"
#include "api/commands/transcription/Transcription.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/Paths.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace bitlody::cmd {

namespace {

// ----------------------------------------------------------------------------------------- targets
// Medians of finished masters with the middle half in brackets, from a set of 314,876 releases; crest factors
// from 151 masters, so only a hint.
struct Genre {
    const char* id;
    const char* others;                 // other names, separated by blanks
    double lufs, low, high;
    double crest;                       // 0 = unknown
};
constexpr std::array<Genre, 11> kGenres{{
    {"pop", "kpop jpop synthpop disco", -9.5, -11.2, -8.1, 10.6},
    {"edm", "dance trance dnb dubstep", -8.7, -10.4, -7.4, 10.2},
    {"house", "techno", -9.1, -10.4, -8.0, 0.0},
    {"electronic", "chiptune 8bit synthwave", -9.3, -11.0, -8.0, 10.4},
    {"hiphop", "trap lofi rap", -9.7, -11.2, -8.5, 11.0},
    {"rnb", "soul", -9.6, -11.2, -8.3, 11.8},
    {"rock", "indie punk", -9.2, -11.0, -7.8, 11.7},
    {"metal", "", -8.4, -9.7, -7.3, 14.7},
    {"jazz", "bossa blues", -12.8, -15.2, -10.8, 12.5},
    {"score", "classical soundtrack orchestral", -12.9, -16.5, -10.1, 0.0},
    {"ambient", "drone", -14.1, -17.4, -11.4, 0.0},
}};

Result<const Genre*> findGenre(const std::string& text) {
    std::string wanted = lowerCase(text);
    wanted.erase(std::remove_if(wanted.begin(), wanted.end(), [](char c) { return c == ' ' || c == '-' || c == '_' || c == '&'; }), wanted.end());
    std::vector<std::string> names;
    for (const auto& g : kGenres) {
        std::string_view all = g.others;
        if (wanted == g.id) return &g;
        while (!all.empty()) {
            const auto end = std::min(all.find(' '), all.size());
            if (wanted == all.substr(0, end)) return &g;
            all.remove_prefix(std::min(end + 1, all.size()));
        }
        names.emplace_back(g.id);
    }
    return makeError("not_found", "genre: there are no values for \"" + text + "\".", "Known: " + joined(names) + ".");
}

// Share of each band of dsp::kFrequencyBands in the energy of an average pop master, in dB. Integrated from the
// average spectrum of 12,345 recordings: 63 Hz -4, 125 Hz +1, 250 Hz +2, 500 Hz +2, 2 kHz -3, 4 kHz -7, 8 kHz -13,
// 16 kHz -20 dB per octave against 1 kHz.
constexpr std::array<double, dsp::kNumBands> kUsualTone{-16.6, -4.6, -6.0, -5.0, -11.9, -21.3, -29.2};

// ------------------------------------------------------------------------------------------- texts
// " (+1.2)", or nothing when hardly anything changed or there is nothing to compare with
std::string change(double now, std::optional<double> before, int decimals = 1) {
    if (!before || now <= kSilenceDb || *before <= kSilenceDb) return {};
    const double by = now - *before;
    const std::string text = numberText(by, decimals);
    if (std::abs(by) < 0.25 || text == "0") return {};
    return " (" + std::string(by > 0 ? "+" : "") + text + ")";
}

std::string signedText(double db) {
    const std::string t = numberText(db, 0);
    return db > 0 && t != "0" ? "+" + t : t;
}

// The bands that make up most of a sound, the strongest first.
std::string mainBands(const dsp::AudioReport& r) {
    std::vector<std::size_t> order;
    for (std::size_t b = 0; b < dsp::kNumBands; ++b) order.push_back(b);
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) { return r.bandDb[a] > r.bandDb[b]; });
    std::vector<std::string> names;
    for (const std::size_t b : order)
        if (names.size() < 3 && r.bandDb[b] > r.bandDb[order.front()] - 6.0) names.push_back(lowerCase(dsp::kFrequencyBands[b].name));
    return joined(names, " + ");
}

std::string hertz(double hz) { return hz >= 1000.0 ? numberText(hz / 1000.0, 1) + " kHz" : numberText(hz, 0) + " Hz"; }

std::string toneText(const dsp::AudioReport& r, const std::array<double, dsp::kNumBands>& usual) {
    std::vector<std::string> parts;
    for (std::size_t b = 0; b < dsp::kNumBands; ++b) {
        const double off = r.bandDb[b] - usual[b];
        const bool edge = b == 0 || b + 1 == dsp::kNumBands;
        parts.push_back(lowerCase(dsp::kFrequencyBands[b].name) + " " + (r.bandDb[b] <= -90.0 ? "nothing" : signedText(off)) + (std::abs(off) > (edge ? 8.0 : 5.0) ? "!" : ""));
    }
    return joined(parts);
}

// "A minor, 120 BPM", as far as the sound tells
std::string musicText(const dsp::AudioReport& r) {
    std::vector<std::string> parts;
    if (r.keyConfidence >= 0.35) parts.push_back(keyText(r.key) + (r.keyConfidence < 0.6 ? " (unsure)" : ""));
    if (r.bpm > 0.0 && r.bpmConfidence >= 0.5) parts.push_back(numberText(r.bpm, 1) + " BPM" + (r.bpmAlternative > 0.0 ? " or " + numberText(r.bpmAlternative, 1) : ""));
    return joined(parts);
}

Json reportJson(const Sounding& s) {
    const auto& r = s.report;
    Json bands = Json::object();
    for (std::size_t b = 0; b < dsp::kNumBands; ++b) bands[dsp::kFrequencyBands[b].id] = roundTo(r.bandDb[b], 1);
    Json j = {{"name", s.name}, {"lufs", roundTo(r.integratedLufs, 2)}, {"short_term_max", roundTo(r.maxShortTermLufs, 2)}, {"range_lu", roundTo(r.loudnessRange, 1)}, {"true_peak", roundTo(r.truePeakDb, 2)}, {"rms", roundTo(r.rmsDb, 2)}, {"crest", roundTo(r.crestDb, 1)},
            {"clipped_samples", r.clippedSamples}, {"correlation", roundTo(r.correlation, 2)}, {"width", roundTo(r.width, 3)}, {"pan", roundTo(s.pan, 2)}, {"centroid_hz", roundTo(r.centroidHz, 0)}, {"bands", std::move(bands)}};
    if (!s.track) {         // not measured for single tracks
        j["bpm"] = roundTo(r.bpm, 2);
        j["bpm_confidence"] = roundTo(r.bpmConfidence, 2);
        j["key"] = keyText(r.key);
        j["key_confidence"] = roundTo(r.keyConfidence, 2);
    }
    return j;
}

// "-14.2 LUFS (+1.2) | peak -1.3 dBTP | crest 11.2 dB | range 6.1 LU | width 22%"
std::string mixText(const Sounding& s, const Sounding* before) {
    const auto& r = s.report;
    const auto old = [&](double dsp::AudioReport::* value) { return before ? std::optional(before->report.*value) : std::nullopt; };
    std::string text = numberText(r.integratedLufs, 1) + " LUFS" + change(r.integratedLufs, old(&dsp::AudioReport::integratedLufs)) + " | true peak " + numberText(r.truePeakDb, 1) + " dBTP" + change(r.truePeakDb, old(&dsp::AudioReport::truePeakDb))
        + " | crest " + numberText(r.crestDb, 1) + " dB" + change(r.crestDb, old(&dsp::AudioReport::crestDb));
    if (r.loudnessRange >= 0.5) text += " | loudness range " + numberText(r.loudnessRange, 1) + " LU";
    text += r.width < 0.01 ? " | mono" : " | stereo width " + numberText(r.width * 100.0, 0) + "%";
    return text;
}

// ---------------------------------------------------------------------------------------- warnings
void warnAbout(Session& session, const Project& p, const Hearing& h, Warnings& warnings) {
    const BarTime time(p);
    const auto& mix = h.mix.report;
    for (const auto& n : h.notices) warnings.add(n, Warnings::Level::serious);
    if (mix.invalidSamples > 0) warnings.add("The sound contains " + withCommas(mix.invalidSamples) + " broken samples (not a number or far too loud): an effect or plug-in runs away. Bypass devices one by one with device_edit to find it.", Warnings::Level::serious);
    if (h.mix.silent()) {
        warnings.add("Nothing can be heard in " + time.text(h.range) + ".", Warnings::Level::serious);
    } else if (mix.truePeakDb > 0.0) {
        const Sounding* loudest = nullptr;
        for (const auto& t : h.tracks)
            if (!loudest || t.report.truePeakDb > loudest->report.truePeakDb) loudest = &t;
        warnings.add("The mix clips: its true peak is +" + numberText(mix.truePeakDb, 1) + " dBTP. Lower the master by " + numberText(std::ceil((mix.truePeakDb + 1.0) * 2.0) / 2.0, 1) + " dB or put a limiter on it" + (loudest ? "; " + loudest->name + " has the highest peaks" : "") + ".", Warnings::Level::serious);
    }
    std::vector<std::string> silent;
    for (const auto& s : h.tracks) {
        const Track* t = p.findTrack(s.track);
        if (!s.silent() || !t) continue;
        const bool hasContent = std::any_of(t->clips.begin(), t->clips.end(), [&](const auto& c) { return h.range.overlaps(c->start, c->end()) && (c->type == ClipType::audio || heardNotes(*c) > 0); });
        if (!hasContent) continue;
        const auto why = whySilent(session, p, *t);
        silent.push_back(s.name + (why.empty() ? "" : " (" + why + ")"));
    }
    if (!silent.empty()) warnings.add("Silent although there is something to play: " + joined(silent) + ".", Warnings::Level::serious);
    if (!h.silences.empty()) {
        std::vector<std::string> bars;
        for (const auto& s : h.silences) bars.push_back(time.shortText(s));
        warnings.add("No sound at all in bars " + joined(bars) + ".");
    }
    if (h.mix.silent()) return;
    if (mix.correlation < 0.0) warnings.add("Left and right cancel each other (correlation " + numberText(mix.correlation, 2) + "), so the mix gets thin or vanishes on mono speakers. Reduce stereo widening.");
    if (h.mix.lowCorrelation < 0.8) warnings.add("The bass below 120 Hz is not mono (correlation " + numberText(h.mix.lowCorrelation, 2) + "). Keep kick and bass in the middle.");
    if (std::abs(mix.dcOffset) > 0.01) warnings.add("The mix has a DC offset of " + numberText(mix.dcOffset * 100.0, 1) + "%, which costs headroom.");
}

// ------------------------------------------------------------------------------------- the command
const Sounding* sameTrack(const Hearing* h, TrackId id) {
    if (h)
        for (const auto& t : h->tracks)
            if (t.track == id) return &t;
    return nullptr;
}

struct Question {
    const Genre* genre = nullptr;
    juce::File reference;
    bool whole = false;
    std::uint64_t revision = 0;
    bool proposal = false;
};

std::string revisionText(std::uint64_t revision, bool proposal) { return "rev " + std::to_string(revision) + (proposal ? " of your proposal" : ""); }

CommandOutput describe(Session& session, const Project& p, const Hearing& h, const Question& q, const Memory::Heard* before, const Sounding* reference) {
    const BarTime time(p);
    const Hearing* old = before ? before->hearing.get() : nullptr;
    std::vector<std::string> lines;
    lines.push_back((q.whole ? "whole song, " : "") + time.text(h.range) + " (" + clockText(h.seconds) + "), " + revisionText(q.revision, q.proposal)
                    + (before ? "; in brackets: change since " + revisionText(before->revision, before->proposal) + (before->proposal == q.proposal || before->proposal ? "" : " of the song") : ""));
    lines.push_back("mix | " + (h.mix.silent() ? std::string("silent") : mixText(h.mix, old ? &old->mix : nullptr)));
    if (!h.mix.silent()) {
        if (reference) {
            lines.push_back("tone against " + reference->name + " at equal loudness, dB: " + toneText(h.mix.report, reference->report.bandDb));
            lines.push_back(reference->name + " | " + mixText(*reference, nullptr));
        } else {
            lines.push_back("tone against an average pop master, dB (! = far off): " + toneText(h.mix.report, kUsualTone));
        }
        if (!h.sections.empty()) {
            std::vector<std::string> parts;
            for (const auto& [name, lufs] : h.sections) parts.push_back(name + " " + (lufs <= kSilenceDb ? "silent" : numberText(lufs, 1)));
            lines.push_back("sections, LUFS: " + joined(parts));
        }
        if (const auto music = musicText(h.mix.report); !music.empty()) lines.push_back("sounds like " + music);
        lines.push_back(q.genre ? std::string("typical ") + q.genre->id + " master: " + numberText(q.genre->lufs, 1) + " LUFS (" + numberText(q.genre->low, 1) + " to " + numberText(q.genre->high, 1) + ")" + (q.genre->crest > 0.0 ? ", crest " + numberText(q.genre->crest, 1) + " dB" : "")
                                      + "; streaming services play at -14 LUFS and want true peaks below -1 dBTP"
                                : "for streaming: about -14 LUFS, true peak below -1 dBTP; a mix before mastering: -23 to -16 LUFS");
    }
    if (!h.tracks.empty()) {
        lines.push_back("track before the master | LUFS | true peak dB | strongest bands | spectral centre | pan");
        for (const auto& t : h.tracks) {
            const Sounding* then = sameTrack(old, t.track);
            const auto& r = t.report;
            lines.push_back(t.name + " | " + (t.silent() ? "silent" : numberText(r.integratedLufs, 1) + change(r.integratedLufs, then ? std::optional(then->report.integratedLufs) : std::nullopt) + " | " + numberText(r.truePeakDb, 1) + " | " + mainBands(r) + " | " + hertz(r.centroidHz) + " | " + panText(t.pan)
                                                      + (r.width >= 0.05 ? ", wide " + numberText(r.width * 100.0, 0) + "%" : "")));
        }
    }
    Json masking = Json::array();
    for (const auto& m : h.masking) {
        const Sounding& a = h.tracks[m.first];
        const Sounding& b = h.tracks[m.second];
        lines.push_back("masking: " + a.name + " and " + b.name + " are about equally loud from " + hertz(m.lowHz) + " to " + hertz(m.highHz) + " in " + numberText(m.share * 100.0, 0) + "% of the time both play"
                        + (std::abs(m.louderDb) >= 1.0 ? " (" + (m.louderDb > 0 ? a.name : b.name) + " is " + numberText(std::abs(m.louderDb), 0) + " dB louder)" : ""));
        masking.push_back({{"tracks", {a.track.str(), b.track.str()}}, {"from_hz", roundTo(m.lowHz, 0)}, {"to_hz", roundTo(m.highHz, 0)}, {"share", roundTo(m.share, 2)}});
    }
    Json tracks = Json::array(), sections = Json::array();
    for (const auto& t : h.tracks) {
        Json j = reportJson(t);
        j["track"] = t.track.str();
        tracks.push_back(std::move(j));
    }
    for (const auto& [name, lufs] : h.sections) sections.push_back({{"name", name}, {"lufs", roundTo(lufs, 2)}});
    Warnings warnings;
    warnAbout(session, p, h, warnings);
    Json data = {{"revision", q.revision}, {"start", ticksToBeats(h.range.start)}, {"end", ticksToBeats(h.range.end)}, {"seconds", h.seconds}, {"mix", reportJson(h.mix)}, {"tracks", std::move(tracks)}, {"sections", std::move(sections)}, {"masking", std::move(masking)}};
    if (reference) data["reference"] = reportJson(*reference);
    return answer(std::move(data), joined(lines, "\n"), &warnings);
}

// Decodes and measures a file in the background; null when it cannot be read.
void measureFile(Session& session, Worker& worker, const juce::File& file, std::function<void(std::shared_ptr<Sounding>)> done) {
    const auto result = std::make_shared<std::shared_ptr<Sounding>>();
    MediaPool* media = &session.engine().media();
    worker.run(
        [result, media, file] {
            const auto audio = media->loadFile(file);
            if (!audio || audio->frames() == 0) return;
            *result = std::make_shared<Sounding>(measure(*audio, 1.0));
            (*result)->name = "\"" + fromJuce(file.getFileName()) + "\"";
        },
        [result, done = std::move(done)] { done(*result); });
}

Error unreadable(const juce::File& file) { return makeError("unsupported_format", pathText(file) + " cannot be read as audio."); }

void analyzeFile(Session& session, Memory& memory, const juce::File& file, const CommandDone& done) {
    measureFile(session, memory.worker(), file, [file, done](const std::shared_ptr<Sounding>& s) {
        if (!s) return done(unreadable(file));
        const auto& r = s->report;
        std::string text = s->name + " | " + clockText(r.seconds) + " | " + (s->silent() ? std::string("silent") : mixText(*s, nullptr) + "\ntone against an average pop master, dB: " + toneText(r, kUsualTone));
        if (const auto music = musicText(r); !music.empty()) text += "\nsounds like " + music;
        Json data = reportJson(*s);
        data["seconds"] = r.seconds;
        done(answer(std::move(data), std::move(text)));
    });
}

void analyze(CommandContext& context, const Args& args, const MemoryPtr& memory, const CommandDone& done) {
    Session& session = context.session;
    const Project& p = context.project();
    const BarTime time(p);
    if (args.has("file")) {
        const auto file = readExistingFile(args.text("file"), "file");
        if (!file) return done(file.error());
        return analyzeFile(session, *memory, *file, done);
    }
    Question q;
    q.revision = context.doc.revision();
    q.proposal = context.isProposal();
    if (args.has("genre")) {
        const auto genre = findGenre(args.text("genre"));
        if (!genre) return done(genre.error());
        q.genre = *genre;
    }
    if (args.has("reference")) {
        const auto file = readExistingFile(args.text("reference"), "reference");
        if (!file) return done(file.error());
        q.reference = *file;
    }
    ListenRequest request{context.doc.snapshot(), {}, audibleTracks(p)};
    if (args.has("track")) {
        const auto tracks = findTracks(p, args["track"], "track");
        if (!tracks) return done(tracks.error());
        request.tracks = *tracks;
        // The mix is always measured, so asking for the master alone means: no tracks.
        request.tracks.erase(std::remove(request.tracks.begin(), request.tracks.end(), p.master->id), request.tracks.end());
    }
    if (args.has("bars")) {
        const auto bars = time.range(args["bars"], "bars");
        if (!bars) return done(bars.error());
        request.range = *bars;
    } else {
        if (time.songEnd() <= 0) return done(makeError("empty", "The song has no clips yet, so there is nothing to hear.", "Write notes with notes_write or add clips first."));
        request.range = {0, time.songEnd()};
        q.whole = true;
    }

    const auto call = currentCall();
    const ProjectPtr song = request.project;
    const std::weak_ptr<Memory> weak = memory;
    listen(session, memory->worker(), std::move(request), call, [weak, &session, q, song, done](Result<HearingPtr> h) {
        const auto now = weak.lock();
        if (!h) return done(h.error());
        if (!now) return;
        auto& heard = now->heard(session);
        std::optional<Memory::Heard> before;
        for (auto i = heard.rbegin(); i != heard.rend() && !before; ++i) {
            const bool sameState = i->revision == q.revision && i->proposal == q.proposal;
            const bool samePlace = q.whole ? i->whole : i->hearing->range.start == (*h)->range.start && i->hearing->range.end == (*h)->range.end;
            if (!sameState && samePlace) before = *i;
        }
        heard.push_back({*h, q.revision, q.proposal, q.whole});
        if (heard.size() > 24) heard.erase(heard.begin());
        if (q.reference == juce::File()) return done(describe(session, *song, **h, q, before ? &*before : nullptr, nullptr));
        measureFile(session, now->worker(), q.reference, [&session, song, hearing = *h, q, before, done](const std::shared_ptr<Sounding>& reference) {
            if (!reference) return done(unreadable(q.reference));
            done(describe(session, *song, *hearing, q, before ? &*before : nullptr, reference.get()));
        });
    });
}

}  // namespace

void addAnalyzeCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    addTranscriptionCommands(registry, memory);
    Command c;
    c.name = "analyze";
    c.title = "Analyze sound";
    c.titleZh = "分析声音";
    c.description = "Listen to your work: renders the song, or some bars, and measures it. Returns loudness (LUFS), true peak, tonal balance, stereo width, the same per track, tracks that mask each other, and what changed since the last analysis. "
                    "Use it after writing or mixing, before saying that something sounds right, and to answer \"why is it muddy / quiet / harsh?\". Example: {\"bars\":\"chorus\",\"genre\":\"house\"}. Takes a few seconds.";
    c.kind = CommandKind::query;
    c.params = {untyped("bars", "\"9-16\" or a section; default: the whole song"), untyped("track", "Measure only these tracks besides the mix, e.g. [\"Kick\",\"Bass\"]"), optional("genre", schema::text("Compare with typical masters: pop, edm, house, electronic, hiphop, rock, jazz, ambient...")),
                optional("reference", schema::text("Audio file to compare with")), optional("file", schema::text("Measure this audio file instead of the song"))};
    c.runAsync = [memory](CommandContext& context, const Args& args, CommandDone done) { analyze(context, args, memory, done); };
    registry.add(std::move(c));
}

}  // namespace bitlody::cmd
