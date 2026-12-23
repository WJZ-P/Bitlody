// export_audio writes the song, a part of it or its tracks to audio files. render_preview does the same into a
// temporary file, to listen to or to hand on to another program.
#include "api/ApiServer.h"
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/OutputFiles.h"
#include "api/commands/support/Paths.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <utility>

namespace bitlody::cmd {

namespace {

// ----------------------------------------------------------------------------------------- formats
struct Format {
    std::string id;                     // for writeAudioFile
    std::string extension;              // ".wav"
    std::string text;                   // "24-bit WAV"
    bool clips = true;                  // cannot hold levels above full scale
};

Result<Format> readFormat(const std::string& text) {
    std::string t = lowerCase(trimmed(text));
    t.erase(std::remove_if(t.begin(), t.end(), [](char c) { return c == ' ' || c == '-' || c == '.'; }), t.end());
    if (t == "wav" || t == "wave" || t == "wav24" || t == "wav24bit" || t == "24bitwav") return Format{"wav24", ".wav", "24-bit WAV", true};
    if (t == "wav16" || t == "wav16bit" || t == "16bitwav") return Format{"wav16", ".wav", "16-bit WAV", true};
    if (t == "wav32" || t == "wav32bit" || t == "wavfloat" || t == "wav32float") return Format{"wav32", ".wav", "32-bit float WAV", false};
    if (t == "flac") return Format{"flac", ".flac", "FLAC", true};
    if (t == "ogg" || t == "oggvorbis" || t == "vorbis") return Format{"ogg", ".ogg", "Ogg Vorbis", true};
    if (t == "mp3" || t == "m4a" || t == "aac" || t == "mp4")
        return makeError("unsupported_format", "Bitlody cannot write " + t + " files.", "Use \"ogg\" for a small file, or \"wav\" or \"flac\" and convert it elsewhere.");
    return makeError("unsupported_format", "\"" + text + "\" is not a format Bitlody can write.", "Use wav (24 bit), wav16, wav32, flac or ogg.");
}

// ------------------------------------------------------------------------------------------- files
struct Destination {
    juce::File file;
    Format format;
};
Result<Destination> readDestination(Session& session, const Project& p, const Args& args) {
    Destination d;
    std::optional<Format> format;
    if (args.has("format")) {
        const auto f = readFormat(args.text("format"));
        if (!f) return f.error();
        format = *f;
    }
    d.file = outputFolder(session).getChildFile(legalFileName(p.name));
    if (args.has("file")) {
        const auto file = readPath(args.text("file"), "file", outputFolder(session));
        if (!file) return file.error();
        d.file = file->isDirectory() ? file->getChildFile(legalFileName(p.name)) : *file;
        // "Mix v1.2" has no extension, only a dot in its name.
        const auto extension = d.file.getFileExtension();
        const bool known = extension.length() >= 3 && extension.length() <= 5 && extension.substring(1).containsAnyOf("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ") && !extension.containsChar(' ');
        if (known) {
            const auto own = readFormat(fromJuce(extension.substring(1)));
            if (!own) return own.error();
            if (format && format->extension != own->extension) return makeError("invalid_params", "The file name ends in \"" + fromJuce(extension) + "\", but the format is " + format->text + ".", "Leave one of them out.");
            if (!format) format = *own;
            d.file = d.file.withFileExtension("");
        }
    }
    d.format = format.value_or(*readFormat("wav"));
    d.file = d.file.getSiblingFile(d.file.getFileName() + toJuce(d.format.extension));
    return d;
}

// --------------------------------------------------------------------------------------- the work
struct Written {
    std::string name;                   // "mix", or the track
    juce::File file;
    AudioData audio;                    // until it is written
    double seconds = 0.0, lufs = kSilenceDb, peakDb = kSilenceDb;
    std::optional<Error> error;
};

// Which part of the song is rendered. Whole songs ring out, bars are cut exactly so that they loop.
Result<RenderRequest> readRequest(CommandContext& context, const Args& args) {
    const Project& p = context.project();
    const BarTime time(p);
    RenderRequest r;
    r.project = context.doc.snapshot();
    if (args.has("bars")) {
        const auto bars = time.range(args["bars"], "bars");
        if (!bars) return bars.error();
        r.start = bars->start;
        r.end = bars->end;
        r.tailSeconds = args.number("tail", 0.0);
    } else {
        if (time.songEnd() <= 0) return makeError("empty", "The song has no clips yet, so there is nothing to render.");
        r.end = time.songEnd();
        r.tailSeconds = args.number("tail", 8.0);
    }
    if (args.has("track")) {
        const auto tracks = findTracks(p, args["track"], "track");
        if (!tracks) return tracks.error();
        r.only = *tracks;
        if (std::find(r.only.begin(), r.only.end(), p.master->id) != r.only.end()) r.only.clear();
    }
    return r;
}

// Measures and writes files in the background.
void writeAll(Worker& worker, std::vector<Written> files, const std::string& format, std::function<void(std::vector<Written>)> done) {
    const auto work = std::make_shared<std::vector<Written>>(std::move(files));
    worker.run(
        [work, format] {
            for (auto& w : *work) {
                dsp::AnalysisOptions options;
                options.rhythm = options.harmony = false;
                options.loudnessInterval = 0.0;
                const auto report = dsp::analyse(w.audio, options);
                w.seconds = report.seconds;
                w.lufs = report.integratedLufs;
                w.peakDb = report.truePeakDb;
                if (const auto r = writeAudioFile(w.audio, w.file, format); !r) w.error = r.error();
                w.audio = AudioData();
            }
        },
        [work, done = std::move(done)] { done(std::move(*work)); });
}

std::string writtenText(const Written& w, const Format& format, double sampleRate) {
    return pathText(w.file) + " | " + clockText(w.seconds) + " | " + format.text + ", " + numberText(sampleRate / 1000.0, 1) + " kHz, " + sizeText(w.file.getSize()) + " | "
        + (w.lufs <= -70.0 ? std::string("silent") : numberText(w.lufs, 1) + " LUFS, true peak " + numberText(w.peakDb, 1) + " dBTP");
}

void exportAudio(CommandContext& context, const Args& args, const MemoryPtr& memory, const CommandDone& done) {
    const Project& p = context.project();
    const auto destination = readDestination(context.session, p, args);
    if (!destination) return done(destination.error());
    auto request = readRequest(context, args);
    if (!request) return done(request.error());
    const bool stems = args.boolean("stems");
    if (args.has("sample_rate")) request->sampleRate = args.number("sample_rate");
    request->stems = stems;

    const auto output = chooseOutput(context, memory->exported, destination->file, args);      // decides for the stems, too
    if (!output) return done(output.error());
    const juce::File file = output->file;

    // Stems are told apart by their names, so these have to be unique.
    std::vector<std::pair<std::string, std::string>> stemNames;     // id, name
    if (stems) {
        auto named = std::make_shared<Project>(p);
        std::set<std::string> taken;
        for (auto& t : named->tracks) {
            std::string name = t->name.empty() ? t->id.str() : t->name;
            if (!taken.insert(lowerCase(name)).second) name += " " + t->id.str();
            stemNames.emplace_back(t->id.str(), name);
            t.edit().name = t->id.str();
        }
        request->project = named;
    }

    const auto call = currentCall();
    const std::weak_ptr<Memory> weak = memory;
    const double rate = request->sampleRate;
    renderSong(context.session, std::move(*request), {call, 0.0, 0.85, "rendering"}, [weak, call, file, stemNames, rate, note = output->note, format = destination->format, done](Result<RenderResult> r) {
        const auto now = weak.lock();
        if (!r) return done(r.error());
        if (!now) return;
        std::vector<Written> files;
        files.push_back({"mix", file, std::move(r->mix)});
        for (auto& [id, audio] : r->stems) {
            const auto name = std::find_if(stemNames.begin(), stemNames.end(), [&, &stemId = id](const auto& n) { return n.first == stemId; });
            if (name == stemNames.end()) continue;
            const auto stemFile = file.getSiblingFile(file.getFileNameWithoutExtension() + " - " + legalFileName(name->second) + file.getFileExtension());
            files.push_back({name->second, unusedFile(stemFile), std::move(audio)});
        }
        call->report(0.9, "writing");
        writeAll(now->worker(), std::move(files), format.id, [weak, format, rate, note, notices = r->warnings, done](std::vector<Written> written) {
            const auto then = weak.lock();
            if (!then) return;
            Warnings warnings;
            for (const auto& n : notices) warnings.add(n, Warnings::Level::serious);
            std::vector<std::string> lines;
            Json list = Json::array();
            for (const auto& w : written) {
                if (w.error) return done(*w.error);
                then->exported.insert(pathText(w.file));
                lines.push_back((written.size() > 1 ? w.name + ": " : "") + writtenText(w, format, rate));
                list.push_back({{"name", w.name}, {"file", pathText(w.file)}, {"seconds", w.seconds}, {"bytes", w.file.getSize()}, {"lufs", roundTo(w.lufs, 2)}, {"true_peak", roundTo(w.peakDb, 2)}});
            }
            const auto& mix = written.front();
            if (mix.lufs <= -70.0) warnings.add("The file is silent.", Warnings::Level::serious);
            else if (mix.peakDb > 0.0 && format.clips) warnings.add("The file is distorted: the mix goes " + numberText(mix.peakDb, 1) + " dB above full scale. Lower the master or add a limiter, and export again.", Warnings::Level::serious);
            if (!note.empty()) warnings.add(note, Warnings::Level::hint);
            done(answer({{"file", pathText(mix.file)}, {"files", std::move(list)}}, "wrote " + joined(lines, "\n"), &warnings));
        });
    });
}

// ----------------------------------------------------------------------------------------- preview
juce::File previewFolder(Session& session) {
    const auto& settings = session.options().settingsDir;
    return settings != juce::File() ? settings.getChildFile("Previews") : juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Bitlody previews");
}

void renderPreview(CommandContext& context, const Args& args, const MemoryPtr& memory, const CommandDone& done) {
    auto request = readRequest(context, args);
    if (!request) return done(request.error());
    const bool play = args.boolean("play");
    const auto folder = previewFolder(context.session);
    // Old ones are of no use to anybody.
    auto old = folder.findChildFiles(juce::File::findFiles, false, "preview-*.wav");
    std::sort(old.begin(), old.end(), [](const juce::File& a, const juce::File& b) { return a.getLastModificationTime() > b.getLastModificationTime(); });
    for (int i = 9; i < old.size(); ++i) old.getReference(i).deleteFile();

    const auto call = currentCall();
    const std::weak_ptr<Memory> weak = memory;
    const double rate = request->sampleRate;
    Session& session = context.session;
    const juce::File file = folder.getChildFile("preview-" + juce::Uuid().toString().substring(0, 8) + ".wav");
    renderSong(session, std::move(*request), {call, 0.0, 0.9, "rendering"}, [weak, &session, file, play, rate, done](Result<RenderResult> r) {
        const auto now = weak.lock();
        if (!r) return done(r.error());
        if (!now) return;
        std::vector<Written> files;
        files.push_back({"mix", file, std::move(r->mix)});
        const Format format = *readFormat("wav16");
        writeAll(now->worker(), std::move(files), format.id, [&session, format, rate, play, notices = r->warnings, done](std::vector<Written> written) {
            const auto& w = written.front();
            if (w.error) return done(*w.error);
            if (play) session.engine().previewFile(w.file, 0.0);
            Warnings warnings;
            for (const auto& n : notices) warnings.add(n, Warnings::Level::serious);
            done(answer({{"file", pathText(w.file)}, {"seconds", w.seconds}, {"playing", play}}, std::string(play ? "playing " : "wrote ") + writtenText(w, format, rate), &warnings));
        });
    });
}

}  // namespace

void addExportCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    const auto bars = untyped("bars", "\"9-16\"; default: the whole song");
    const auto track = untyped("track", "Only these tracks");

    Command c;
    c.name = "export_audio";
    c.title = "Export audio";
    c.titleZh = "导出音频";
    c.description = "Renders the song to an audio file: wav (24 bit), wav16, wav32, flac or ogg; no mp3. \"stems\" adds one file per track. Existing files are kept, the new one gets another name. "
                    "Reports the path, length, loudness and true peak. Example: {\"file\":\"D:/Music/Night Bus.flac\"}; without \"file\" it goes next to the song.";
    c.kind = CommandKind::file;
    c.params = {optional("file", schema::text("Path, or just a name")), optional("format", schema::text("Default: from the file name, else wav")), bars, track, optional("stems", schema::boolean({})),
                optional("sample_rate", schema::integer("Default 48000", 22050, 192000)), optional("tail", schema::number("Seconds to let reverbs ring out", 0, 60)), optional("overwrite", schema::boolean("Replace an existing file")), optional("confirm", schema::text("Code from an earlier refusal"))};
    c.runAsync = [memory](CommandContext& context, const Args& args, CommandDone done) { exportAudio(context, args, memory, done); };
    registry.add(std::move(c));

    Command preview;
    preview.name = "render_preview";
    preview.title = "Render preview";
    preview.titleZh = "渲染试听";
    preview.description = "Renders bars or single tracks into a temporary 16-bit WAV file and returns its path, for programs that want to hear or process the sound. With \"play\" the user hears it at once: useful to let the user listen to a proposal before it is applied.";
    preview.kind = CommandKind::file;
    preview.advanced = true;
    preview.params = {bars, track, optional("play", schema::boolean("Play it to the user")), optional("tail", schema::number("Seconds after the end", 0, 60))};
    preview.runAsync = [memory](CommandContext& context, const Args& args, CommandDone done) { renderPreview(context, args, memory, done); };
    registry.add(std::move(preview));
}

}  // namespace bitlody::cmd
