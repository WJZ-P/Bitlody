// Files that become part of the song, and MIDI files that leave it: media_import, midi_import, midi_export.
#include "api/commands/Commands.h"
#include "api/commands/support/ClipEdits.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/GeneralMidi.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/OutputFiles.h"
#include "api/commands/support/Paths.h"
#include "core/MidiFile.h"

#include <algorithm>
#include <optional>

namespace bitlody::cmd {

namespace {

constexpr std::int64_t kLargestMidiFile = 64 * 1024 * 1024;

bool isMidiFile(const juce::File& file) { return file.hasFileExtension("mid;midi;kar;rmi"); }

// "path" is what many programs call it.
std::string fileArgument(const Args& a) { return a.has("file") ? a.text("file") : a.text("path"); }

Result<juce::File> readSource(EditScope& s, const Args& a) {
    if (fileArgument(a).empty()) return makeError("invalid_params", "Which file? \"file\" is missing.", "Give the whole path. library_search finds files in the user's sample folders.");
    return readExistingFile(fileArgument(a), "file", s.session().songFile().getParentDirectory());
}

Result<Outcome> importMidi(EditScope& s, const Args& a, const juce::File& file) {
    if (file.getSize() > kLargestMidiFile) return makeError("too_large", pathText(file) + " has " + sizeText(file.getSize()) + ", which is no usual MIDI file.");
    juce::MemoryBlock bytes;
    if (!file.loadFileAsData(bytes)) return makeError("read_failed", "Could not read " + pathText(file) + ".", "Check that the file is not open in another program.");
    const auto content = midiFileFromBytes({static_cast<const char*>(bytes.getData()), bytes.getSize()});
    if (!content) return makeError(content.error().code, pathText(file) + ": " + content.error().message, content.error().hint);

    MidiImport options;
    if (a.has("at")) {
        const auto at = s.time().position(a["at"], "at");
        if (!at) return at.error();
        options.at = *at;
    }
    // Tempo and meter of the file belong to a new song, but must not change one that is there.
    const bool isEmpty = std::all_of(s.song.tracks.begin(), s.song.tracks.end(), [](const auto& t) { return t->clips.empty(); });
    options.settings = options.markers = a.boolean("tempo", isEmpty);
    options.chinese = s.session().chinese();
    options.devices = [](const MidiPart& part) {
        std::vector<Device> chain;
        if (Device d = instrumentFor(part); !d.type.empty()) chain.push_back(std::move(d));
        return chain;
    };
    const auto tracks = addMidiFile(s.song, *content, options);
    if (!tracks) return makeError(tracks.error().code, pathText(file) + ": " + tracks.error().message, tracks.error().hint);
    if (tracks->empty()) return makeError("empty", pathText(file) + " has no notes.");
    for (const auto& w : content->warnings) s.warnings.add(w);

    Outcome out;
    Json ids = Json::array();
    for (const TrackId id : *tracks) ids.push_back(id.str());
    out.data = {{"track", tracks->front().str()}, {"tracks", std::move(ids)}};
    out.text = [tracks = *tracks, settings = options.settings, session = &s.session()](const Project& p) {
        std::vector<std::string> lines;
        for (const TrackId id : tracks) {
            const Track* t = p.findTrack(id);
            if (t && lines.size() < 24) lines.push_back(trackName(*t) + " | " + soundText(*session, *t) + (t->clips.empty() ? "" : " | " + clipText(p, t->clips.front()->id)));
        }
        if (tracks.size() > lines.size()) lines.push_back("and " + std::to_string(tracks.size() - lines.size()) + " more tracks");
        lines.push_back(settings ? "the song now has " + tempoText(p) + ", " + metersText(p) + ", " + keyText(p.key) : "tempo and meter stayed as they are");
        return joined(lines, "\n");
    };
    out.select = [track = tracks->front()](EditorState& e) {
        e.track = track;
        e.tracks.clear();
    };
    return out;
}

Result<Outcome> importFile(EditScope& s, const Args& a) {
    const auto file = readSource(s, a);
    if (!file) return file.error();
    if (isMidiFile(*file)) {
        if (a.has("track")) return makeError("invalid_params", "A MIDI file makes tracks of its own, so \"track\" cannot be given.", "Use midi_import, then move the clips.");
        return importMidi(s, a, *file);
    }
    TrackId track;
    if (a.has("track")) {
        const auto t = s.track(a);
        if (!t) return t.error();
        track = *t;
    } else {
        edit::NewTrack options;
        options.type = TrackType::audio;
        options.name = a.has("name") ? std::string(trimmed(a.text("name"))) : fromJuce(file->getFileNameWithoutExtension());
        const auto t = edit::addTrack(s.song, options);
        if (!t) return t.error();
        track = *t;
    }
    Tick at = 0;
    if (a.has("at")) {
        const auto p = s.time().position(a["at"], "at");
        if (!p) return p.error();
        at = *p;
    } else if (!s.context.actor.isAi()) {
        at = s.time().barAt(static_cast<Tick>(s.session().engine().transport().tick)).start;
    }
    const Project before = s.song;
    const auto clip = addAudioFile(s, a, fromJuce(file->getFullPathName()), track, at);
    if (!clip) return clip.error();
    reportLosses(before, s.song, {*clip}, s.warnings);
    Outcome out = clipsOutcome({*clip});
    out.data["track"] = track.str();
    return out;
}

CommandResult exportMidi(CommandContext& context, const Args& a, const MemoryPtr& memory) {
    Session& session = context.session;
    const Project& p = context.project();
    MidiExport options;
    if (a.has("track")) {
        const auto tracks = findTracks(p, a["track"], "track");
        if (!tracks) return tracks.error();
        options.tracks = *tracks;
    }
    options.swing = a.boolean("swing", true);
    options.sound = [&session](const Track& t, MidiPart& part) { describeSound(session, t, part); };
    const auto content = midiFileFromProject(p, options);
    if (!content) return content.error();
    if (content->parts.empty()) return makeError("empty", options.tracks.empty() ? "The song has no notes that are heard, so there is nothing to write." : "These tracks have no notes.");

    juce::File wanted = outputFolder(session).getChildFile(legalFileName(p.name));
    if (!fileArgument(a).empty()) {
        const auto file = readPath(fileArgument(a), "file", outputFolder(session));
        if (!file) return file.error();
        wanted = file->isDirectory() ? file->getChildFile(legalFileName(p.name)) : *file;
    }
    if (!wanted.hasFileExtension("mid;midi")) wanted = wanted.getSiblingFile(wanted.getFileName() + ".mid");
    const auto output = chooseOutput(context, memory->exported, wanted, a);
    if (!output) return output.error();
    const std::string bytes = midiFileToBytes(*content);
    if (const auto folder = output->file.getParentDirectory(); !folder.createDirectory()) return makeError("write_failed", "Could not make the folder " + pathText(folder) + ".");
    if (!output->file.replaceWithData(bytes.data(), bytes.size())) return makeError("write_failed", "Could not write " + pathText(output->file) + ".", "Check that the folder is writable and the disk is not full.");
    memory->exported.insert(pathText(output->file));

    Warnings warnings;
    for (const auto& w : content->warnings) warnings.add(w);
    if (!output->note.empty()) warnings.add(output->note, Warnings::Level::hint);
    std::int64_t notes = 0;
    for (const auto& part : content->parts) notes += static_cast<std::int64_t>(part.notes.size());
    const auto parts = static_cast<std::int64_t>(content->parts.size());
    return answer({{"file", pathText(output->file)}, {"tracks", parts}, {"notes", notes}}, pathText(output->file) + " | " + plural(parts, "track") + ", " + plural(notes, "note") + ", " + sizeText(output->file.getSize()), &warnings);
}

}  // namespace

void addMediaCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    using namespace schema;
    const auto file = [](const char* description) { return optional("file", text(description)); };
    const auto path = optional("path", text("The same as file"));

    Command import;
    import.name = "media_import";
    import.title = "Import file";
    import.titleZh = "导入文件";
    import.description =
        "Brings an audio file (wav, aiff, flac, ogg, mp3) or a MIDI file into the song. Audio gets a new audio track unless \"track\" names one; loops with a known tempo follow the song unless \"stretch\" is \"off\". "
        "Example: {\"file\": \"D:/Music/Vocals.wav\", \"at\": \"9\", \"gain\": \"-3dB\", \"stretch\": \"off\"}";
    import.kind = CommandKind::edit;
    import.advanced = true;
    import.params = {file("Whole path, with / or \\"), path, untyped("track", "Audio track; default a new one"), untyped("at", "Default the start of the song; for the user the bar of the playhead"), optional("name", text("Of the clip and the new track; default the file name")),
                     untyped("gain", "\"-3dB\""), untyped("pitch", "\"2 st\""), untyped("fade_in", "Beats"), untyped("fade_out", "Beats"), untyped("length", "Default to the end of the file"),
                     optional("stretch", oneOf({"off", "repitch", "stretch"}, "How it follows the tempo of the song")), optional("bpm", number("Tempo of the file, if known", 10, 999)), optional("reverse", boolean("Play backwards")),
                     optional("tempo", boolean("MIDI files: take over tempo, meter, key and markers; default only when the song is empty"))};
    import.run = [](CommandContext& context, const Args& args) { return runEdit(context, "Import file", [&](EditScope& s) { return importFile(s, args); }); };
    registry.add(std::move(import));

    Command midi;
    midi.name = "midi_import";
    midi.title = "Import MIDI file";
    midi.titleZh = "导入 MIDI 文件";
    midi.description = "Adds the parts of a .mid file as instrument tracks and picks a fitting built-in sound for each. In an empty song it also takes over tempo, meter, key and markers.";
    midi.kind = CommandKind::edit;
    midi.advanced = true;
    midi.params = {file("Whole path of the .mid file"), path, untyped("at", "Where its first bar goes; default the start of the song"), optional("tempo", boolean("Take over tempo, meter, key and markers; default only when the song is empty"))};
    midi.run = [](CommandContext& context, const Args& args) {
        return runEdit(context, "Import MIDI file", [&](EditScope& s) -> Result<Outcome> {
            const auto source = readSource(s, args);
            if (!source) return source.error();
            return importMidi(s, args, *source);
        });
    };
    registry.add(std::move(midi));

    Command save;
    save.name = "midi_export";
    save.title = "Export MIDI file";
    save.titleZh = "导出 MIDI 文件";
    save.description = "Writes the notes of the song, or of some tracks, to a .mid file: loops written out, muted parts left out, tempo and meter included. For sound use export_audio. Existing files are kept: the new one then gets another name.";
    save.kind = CommandKind::file;
    save.advanced = true;
    save.palette = true;
    save.params = {file("Path; default the name of the song, next to it"), path, untyped("track", "Id or name, or a list; default all"), optional("swing", boolean("Shift notes like the song's swing does; default true")),
                   optional("overwrite", boolean("Replace an existing file")), optional("confirm", text("Code from the error, once the user has agreed"))};
    save.run = [memory](CommandContext& context, const Args& args) { return exportMidi(context, args, memory); };
    registry.add(std::move(save));
}

}  // namespace bitlody::cmd
