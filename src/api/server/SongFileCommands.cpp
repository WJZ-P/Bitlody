#include "api/SongFile.h"
#include "api/Recovery.h"
#include "api/ApiServer.h"
#include "engine/Background.h"
#include "api/server/Commands.h"
#include "api/server/Text.h"
#include "core/TempoMap.h"

#include <algorithm>
#include <exception>
#include <memory>
#include <utility>
#include <vector>

namespace bitlody::server {

namespace {

constexpr const char* kExtension = ".bitlody";

// Forward slashes work on every system and need no escaping in JSON.
std::string pathText(const juce::File& f) { return fromJuce(f.getFullPathName().replaceCharacter('\\', '/')); }

// Where songs go when only a name is given: next to the open one, else the music folder.
juce::File songFolder(const Session& session) {
    if (const auto open = session.songFile(); open != juce::File()) return open.getParentDirectory();
    return juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile("Bitlody");
}

// Windows and macOS find "Night Bus" also as "night bus". Taking the name the file really has keeps one
// song from appearing twice in the list of recent songs.
juce::File asOnDisk(const juce::File& file) {
    juce::File found = file;
    for (const auto& f : file.getParentDirectory().findChildFiles(juce::File::findFiles, false, juce::String("*") + kExtension)) {
        if (f.getFileName() == file.getFileName()) return f;
        if (f.getFileName().equalsIgnoreCase(file.getFileName())) found = f;
    }
    return found;
}

// A full path, "~/..." or just a name.
Result<juce::File> songPath(const Session& session, const std::string& given) {
    juce::String path = toJuce(trimmed(given)).unquoted();
    if (path.isEmpty()) return makeError("invalid_params", "path is empty.");
    if (!path.endsWithIgnoreCase(kExtension)) path << kExtension;
    if (path.startsWith("~/") || path.startsWith("~\\")) return asOnDisk(juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile(path.substring(2)));
    if (juce::File::isAbsolutePath(path)) return asOnDisk(juce::File(path));
    if (path.containsAnyOf("/\\")) return makeError("invalid_params", "path: \"" + given + "\" is a relative path.", "Give the full path, or only a name such as \"Night Bus\": that goes to " + pathText(songFolder(session)) + ".");
    return asOnDisk(songFolder(session).getChildFile(juce::File::createLegalFileName(path)));
}

Error unsavedError(const std::string& what) {
    return makeError("unsaved_changes", "The open song has unsaved changes that would be lost. " + what, "Save it first with song_save, or ask the user whether it may be thrown away and repeat with \"discard\": true.");
}

Json songData(const Session& session, const Project& song) {
    const auto file = session.songFile();
    return {{"name", song.name}, {"bypass_plugins", song.bypassPlugins}, {"path", file == juce::File() ? Json() : Json(pathText(file))}};
}

std::string songText(const Session& session, const Project& song) {
    const int bars = song.contentEnd() > 0 ? TempoMap(song).barIndexAt(song.contentEnd() - 1) + 1 : 0;
    const auto file = session.songFile();
    return "\"" + song.name + "\", " + counted(static_cast<std::int64_t>(song.tracks.size()), "track") + ", " + counted(bars, "bar") + (file == juce::File() ? ", not saved yet" : ", " + pathText(file));
}

CommandResult newSong(CommandContext& context, const Args& args) {
    Session& s = context.session;
    if (s.document().isModified() && !args.boolean("discard")) return unsavedError("No new song was started.");
    s.newSong();
    return answer("ok new song", songData(s, s.document().project()));
}

CommandResult openSong(CommandContext& context, const Args& args) {
    Session& s = context.session;
    auto file = songPath(s, args.text("path"));
    if (!file) return file.error();
    if (!file->existsAsFile()) {
        // Songs that were open before can be named without their folder.
        std::vector<std::string> known;
        for (const auto& recent : s.recentSongs()) {
            if (recent.getFileName().equalsIgnoreCase(file->getFileName())) file = recent;
            known.push_back(pathText(recent));
        }
        if (!file->existsAsFile()) return makeError("not_found", "There is no song " + pathText(*file) + ".", known.empty() ? "" : "Songs that were open before: " + joined(known) + ".");
    }
    if (s.document().isModified() && !args.boolean("discard")) return unsavedError("Nothing was opened.");
    if (auto r = s.openSong(*file, args.boolean("bypass_plugins")); !r) return r.error();
    return answer("ok opened " + songText(s, s.document().project()) + ". Ids and names are those of this song now.", songData(s, s.document().project()));
}

CommandResult recoveryPoints(CommandContext& context, const Args&) {
    Json list = Json::array();
    for (const auto& file : recovery::points(context.session.options().settingsDir))
        list.push_back({{"id", fromJuce(file.getFileName())}, {"time", fromJuce(file.getLastModificationTime().toISO8601(true))}, {"bytes", file.getSize()}});
    return success({{"copies", list}});
}

void recoverSong(CommandContext& context, const Args& args, CommandDone done, const std::shared_ptr<engine::Background>& jobs) {
    auto& session = context.session;
    if (context.isProposal() || context.doc.inGroup() || session.engine().transport().recording) return done(makeError("busy", "Finish editing before restoring a copy."));
    if (session.document().isModified() && !args.boolean("discard")) return done(unsavedError("Nothing was restored."));
    const auto work = session.engine().media().newWorkingFolder();
    if (!work) return done(work.error());
    const auto result = std::make_shared<recovery::Prepared>();
    result->work = *work;
    const auto call = currentCall();
    const auto finish = [&session, alive = std::weak_ptr<engine::Background>(jobs), before = context.doc.snapshot(), call, result, done] {
        if (alive.expired()) return;
        if (call->cancelled) return done(makeError("cancelled", "Recovery cancelled."));
        if (session.document().snapshot() != before || session.document().inGroup() || session.engine().transport().recording)
            return done(makeError("source_changed", "The song changed while the recovery copy was opening. Nothing was replaced."));
        if (auto r = result->publish(session); !r) return done(r.error());
        done(success(songData(session, session.document().project())));
    };
    jobs->add([result, settings = session.options().settingsDir, id = args.text("id"), safe = args.boolean("bypass_plugins", true), finish] {
        try { result->song = recovery::prepare(settings, id, safe, result->work); }
        catch (const std::exception&) { result->song = makeError("bad_file", "Could not read this recovery point. Choose an earlier copy."); }
        juce::MessageManager::callAsync(finish);
    });
}

CommandResult saveSong(CommandContext& context, const Args&) {
    Session& s = context.session;
    if (s.songFile() == juce::File()) return makeError("no_file", "This song has never been saved, so it has no file yet.", "Use song_save_as with a name or a path.");
    if (auto r = s.saveSong(s.songFile()); !r) return r.error();
    return answer("ok saved " + pathText(s.songFile()), songData(s, s.document().project()));
}

CommandResult saveSongAs(CommandContext& context, const Args& args) {
    Session& s = context.session;
    const auto file = songPath(s, args.text("path"));
    if (!file) return file.error();
    if (file->exists() && *file != s.songFile() && !args.boolean("overwrite"))
        return makeError("exists", "There is already a file " + pathText(*file) + ". Nothing was written.", "Choose another name, or ask the user whether it may be replaced and repeat with \"overwrite\": true.");
    if (auto r = s.saveSong(*file); !r) return r.error();
    return answer("ok saved " + pathText(*file), songData(s, s.document().project()));
}

CommandResult recentSongs(CommandContext& context, const Args&) {
    std::string text;
    Json songs = Json::array();
    for (const auto& f : context.session.recentSongs()) {
        const auto summary = SongFile::summary(f);
        text += pathText(f) + (summary.empty() ? "" : "  (" + summary + ")") + "\n";
        songs.push_back({{"name", fromJuce(f.getFileNameWithoutExtension())}, {"path", pathText(f)}, {"modified", static_cast<double>(f.getLastModificationTime().toMilliseconds()) / 1000.0}});
    }
    return answer(text.empty() ? "No song has been saved or opened yet." : trimmed(text), {{"songs", std::move(songs)}});
}

}  // namespace

void addSongFileCommands(CommandRegistry& registry) {
    const auto add = [&](const char* name, const char* title, const char* titleZh, const char* description, CommandKind kind, bool destructive, bool palette, std::vector<CommandParam> params, CommandResult (*run)(CommandContext&, const Args&)) {
        Command c;
        c.name = name;
        c.title = title;
        c.titleZh = titleZh;
        c.description = description;
        c.kind = kind;
        c.destructive = destructive;
        c.advanced = true;
        c.palette = palette;
        c.params = std::move(params);
        c.run = run;
        registry.add(std::move(c));
    };
    const auto discard = optional("discard", schema::boolean("Throw away unsaved changes of the open song. Only when the user agrees"));
    add("song_new", "New song", "新建歌曲", "Closes the open song and starts an empty one. Fails when the open song has unsaved changes.", CommandKind::file, true, true, {discard}, newSong);
    add("song_open", "Open song", "打开歌曲", "Opens a .bitlody file in place of the open song. Fails when the open song has unsaved changes.", CommandKind::file, true, false,
        {required("path", schema::text("Full path, or the name of a song that was open before (song_recent)")), discard, optional("bypass_plugins", schema::boolean("Open a detached copy without instantiating external plug-ins"))}, openSong);
    add("song_recovery", "Recovery points", "恢复点", "Lists available crash recovery copies, newest first.", CommandKind::query, false, false, {}, recoveryPoints);
    Command recover;
    recover.name = "song_recover";
    recover.title = "Restore a copy";
    recover.titleZh = "恢复副本";
    recover.description = "Restore an unsaved song from an id returned by song_recovery. Skip external plug-ins by default.";
    recover.kind = CommandKind::file;
    recover.destructive = recover.advanced = true;
    recover.params = {required("id", schema::text("Recovery point id from song_recovery")), discard, optional("bypass_plugins", schema::boolean("Skip external plug-ins, default true"))};
    recover.runAsync = [jobs = std::make_shared<engine::Background>("Bitlody restore", 1)](CommandContext& context, const Args& args, CommandDone done) {
        recoverSong(context, args, std::move(done), jobs);
    };
    registry.add(std::move(recover));
    add("song_save", "Save song", "保存歌曲", "Writes the song to its file. A song that was never saved needs song_save_as.", CommandKind::file, false, true, {}, saveSong);
    add("song_save_as", "Save song as", "歌曲另存为", "Writes the song to a new file and goes on working with that one. The file holds everything, including the audio.", CommandKind::file, true, false,
        {required("path", schema::text("Full path, or only a name, e.g. \"Night Bus\": then it goes next to the open song or into Music/Bitlody")), optional("overwrite", schema::boolean("Replace an existing file. Only when the user agrees"))}, saveSongAs);
    add("song_recent", "Recent songs", "最近的歌曲", "Lists songs that were opened or saved lately, newest first.", CommandKind::query, false, false, {}, recentSongs);
}

}  // namespace bitlody::server
