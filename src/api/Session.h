#pragma once
// Everything a running Bitlody consists of, apart from the window: the song, the engine, the command
// registry, the API server, settings, proposals and the activity log. The desktop app, headless mode
// and the tests all build on a Session. Message thread only unless noted.
#include "api/Command.h"
#include "api/EditorState.h"
#include "api/MidiMapper.h"
#include "engine/Engine.h"

#include <juce_core/juce_core.h>

#include <deque>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody {

class ApiServer;

// ---------------------------------------------------------------------------------------- settings
// User preferences, stored as JSON in the settings folder.
class Settings {
public:
    explicit Settings(juce::File file);     // an empty File keeps everything in memory (tests)
    const Json& all() const noexcept { return values_; }
    template <class T>
    T get(const std::string& key, T fallback) const {
        const auto it = values_.find(key);
        if (it == values_.end()) return fallback;
        try { return it->template get<T>(); } catch (const std::exception&) { return fallback; }
    }
    void set(const std::string& key, Json value);   // saves shortly afterwards
    void flush();
    Signal<const std::string&> changed;             // argument: the key

private:
    juce::File file_;
    Json values_ = Json::object();
};

// ---------------------------------------------------------------------------------------- activity
// What AIs did (and are doing), for the activity list, the presence cursor and "undo this".
struct Activity {
    std::uint64_t id = 0;
    std::string client;                     // "Claude Code", "Codex", "Built-in assistant"...
    std::string command;                    // command name
    std::string title;                      // human-readable: "Write notes"
    std::string summary;                    // one line about the effect: "+16 notes in \"Bass\""
    Json params;
    double time = 0.0, durationMs = 0.0;
    bool running = false;
    bool ok = true;
    std::string error;
    std::uint64_t historyEntry = 0;         // Document history id of the edit, 0 = none
    // Where it happened, for the presence cursor.
    TrackId track;
    ClipId clip;
    DeviceId device;
};

class ActivityLog {
public:
    std::uint64_t begin(Activity activity);
    void finish(std::uint64_t id, const std::function<void(Activity&)>& update);
    const std::deque<Activity>& items() const noexcept { return items_; }    // oldest first, at most 500
    const Activity* latest() const noexcept { return items_.empty() ? nullptr : &items_.back(); }
    Signal<const Activity&> changed;        // started or finished

private:
    std::deque<Activity> items_;
    std::uint64_t next_ = 1;
};

// --------------------------------------------------------------------------------------- proposals
// A proposal is a branch of the song that an AI works on while the real song stays untouched. The UI
// shows the difference as ghosts; the user accepts or rejects it. Accepting replays the recorded edit
// commands onto the current song, so work done by the user in the meantime is kept.
struct Proposal {
    std::string id;                         // "p1"
    std::string title, note;                // shown to the user
    Actor author;
    double time = 0.0;
    ProjectPtr base;
    std::unique_ptr<Document> doc;          // the branch
    std::vector<std::pair<std::string, Json>> commands;   // edits so far
    enum class State { drafting, ready, accepted, rejected } state = State::drafting;
};

class ProposalStore {
public:
    explicit ProposalStore(Session& session) : session_(session) {}
    Proposal& begin(const std::string& title, Actor author);
    Proposal* find(const std::string& id);
    Proposal* pending();                    // the newest one that is drafting or ready; the UI shows it
    Result<void> accept(const std::string& id);
    Result<void> reject(const std::string& id);
    const std::vector<std::unique_ptr<Proposal>>& all() const noexcept { return items_; }
    void touched(Proposal& proposal);       // after each change to its branch
    void clear();                           // a new song was opened
    Signal<const Proposal&> changed;

private:
    Session& session_;
    std::vector<std::unique_ptr<Proposal>> items_;
    int next_ = 1;
};

// ----------------------------------------------------------------------------------------- session
// Hooks the window installs so that commands can reach it. All empty in headless mode.
struct UiHooks {
    // Renders the window or one panel ("" = everything; names from ui_layout) at `scale` physical pixels per virtual pixel.
    std::function<Result<CommandImage>(const std::string& panel, int scale)> screenshot;
    std::function<Json()> layout;                                       // panels and controls with their rectangles
    std::function<Result<void>(const Json& event)> input;               // synthetic mouse and keyboard input
    std::function<void(const std::string& text, const std::string& kind)> toast;   // kind: info, success, warning, error
    std::function<void(TrackId, ClipId, DeviceId)> reveal;              // scroll to and flash something
    std::function<void(DeviceId, bool open)> pluginWindow;              // the window a plug-in brings along
    std::function<void()> requestQuit;
};

struct SessionOptions {
    juce::File settingsDir;                 // empty: in-memory settings, nothing is written
    juce::File scannerProgram;
    bool openAudioDevice = true;
    bool startServer = true;
    int port = 0;                           // 0 = from the settings, default 8737
};

class Session {
public:
    // Has no commands and no server yet: use createSession() for a complete one.
    explicit Session(SessionOptions options);
    ~Session();

    Document& document() noexcept { return *document_; }
    Engine& engine() noexcept { return *engine_; }
    CommandRegistry& commands() noexcept { return commands_; }
    EditorState& editor() noexcept { return editor_; }
    Settings& settings() noexcept { return *settings_; }
    ActivityLog& activity() noexcept { return activity_; }
    ProposalStore& proposals() noexcept { return *proposals_; }
    MidiMapper& midiMapper() noexcept { return *midiMapper_; }          // MIDI learn
    ApiServer* server() noexcept { return server_.get(); }              // null when not started
    void setServer(std::shared_ptr<ApiServer> server) { server_ = std::move(server); }
    const SessionOptions& options() const noexcept { return options_; }
    // Language of the interface: the setting "ui.language" ("zh", "zh-Hant" or "en"), at first that of the system.
    // English when the settings are only in memory (tests).
    std::string language() const;
    bool chinese() const { return language() != "en"; }                 // labels in the history are in Simplified Chinese or English
    static std::string systemLanguage();
    UiHooks ui;

    // Runs a command as the user, on the open song. Errors are shown as a toast.
    CommandResult run(const std::string& command, Json params = Json::object());
    // Runs a command for an AI client: on its active proposal if there is one, logged in the activity list.
    void runAs(const Actor& actor, const std::string& proposal, const std::string& command, Json params, CommandDone done);

    // ---- Song files, see SongFile.h. The file holds everything; while the song is open its audio is also in a
    // folder of its own, where recordings arrive.
    juce::File songFile() const { return songFile_; }                   // empty for a song that was never saved
    void newSong();
    Result<void> openSong(const juce::File& file, bool bypassPlugins = false);
    Result<void> saveSong(const juce::File& file);                      // also "save as"
    std::vector<juce::File> recentSongs() const;
    Signal<> songFileChanged;                                           // opened, saved or renamed

    // Runs fn on the message thread and waits for it, for server threads. Returns false when the app is
    // shutting down or the timeout passed.
    static bool callOnMessageThread(std::function<void()> fn, int timeoutMs = 10000);

private:
    void rememberRecent(const juce::File& file);
    SessionOptions options_;
    std::unique_ptr<Settings> settings_;
    std::unique_ptr<Document> document_;
    std::unique_ptr<Engine> engine_;
    std::unique_ptr<MidiMapper> midiMapper_;
    CommandRegistry commands_;
    EditorState editor_;
    ActivityLog activity_;
    std::unique_ptr<ProposalStore> proposals_;
    std::shared_ptr<ApiServer> server_;
    juce::File songFile_;
    std::vector<Connection> connections_;
};

// A session with all commands and, if the options ask for it, the running server. (module boot)
std::unique_ptr<Session> createSession(SessionOptions options);

void registerSongCommands(CommandRegistry& registry);   // tracks, clips, notes, devices, transport, analysis... (module commands)
void registerAppCommands(CommandRegistry& registry);    // history, proposals, command search, UI access, files (module server)

}  // namespace bitlody
