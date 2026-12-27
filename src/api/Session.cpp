#include "api/Session.h"

#include "api/ErrorText.h"
#include "api/SongFile.h"
#include "api/Recovery.h"
#include "core/Diff.h"
#include "core/ProjectJson.h"

#include <juce_events/juce_events.h>

#include <condition_variable>
#include <mutex>

namespace bitlody {

namespace {
double nowSeconds() { return static_cast<double>(juce::Time::currentTimeMillis()) / 1000.0; }
}  // namespace

bool CommandContext::isProposal() const noexcept { return &doc != &session.document(); }

// ---------------------------------------------------------------------------------------- settings
Settings::Settings(juce::File file) : file_(std::move(file)) {
    if (file_ == juce::File() || !file_.existsAsFile()) return;
    Json j = Json::parse(file_.loadFileAsString().toStdString(), nullptr, false);
    if (j.is_object()) values_ = std::move(j);
}

void Settings::set(const std::string& key, Json value) {
    if (const auto it = values_.find(key); it != values_.end() && *it == value) return;
    values_[key] = std::move(value);
    flush();
    changed(key);
}

void Settings::flush() {
    if (file_ == juce::File()) return;
    file_.getParentDirectory().createDirectory();
    file_.replaceWithText(juce::String::fromUTF8(prettyJson(values_).c_str()), false, false, "\n");
}

// ---------------------------------------------------------------------------------------- activity
std::uint64_t ActivityLog::begin(Activity a) {
    a.id = next_++;
    a.time = nowSeconds();
    a.running = true;
    items_.push_back(std::move(a));
    if (items_.size() > 500) items_.pop_front();
    changed(items_.back());
    return items_.back().id;
}

void ActivityLog::finish(std::uint64_t id, const std::function<void(Activity&)>& update) {
    for (auto it = items_.rbegin(); it != items_.rend(); ++it)
        if (it->id == id) {
            it->running = false;
            it->durationMs = (nowSeconds() - it->time) * 1000.0;
            update(*it);
            const Activity copy = *it;   // slots may add entries
            changed(copy);
            return;
        }
}

// --------------------------------------------------------------------------------------- proposals
Proposal& ProposalStore::begin(const std::string& title, Actor author) {
    auto p = std::make_unique<Proposal>();
    p->id = "p" + std::to_string(next_++);
    p->title = title;
    p->author = std::move(author);
    p->time = nowSeconds();
    p->base = session_.document().snapshot();
    Project branch = *p->base;
    branch.nextId += 10000;     // keeps ids apart from what the user creates meanwhile
    p->doc = std::make_unique<Document>(std::move(branch));
    items_.push_back(std::move(p));
    changed(*items_.back());
    return *items_.back();
}

Proposal* ProposalStore::find(const std::string& id) {
    for (auto& p : items_)
        if (p->id == id) return p.get();
    return nullptr;
}

Proposal* ProposalStore::pending() {
    for (auto it = items_.rbegin(); it != items_.rend(); ++it)
        if ((*it)->state == Proposal::State::ready || (*it)->state == Proposal::State::drafting) return it->get();
    return nullptr;
}

Result<void> ProposalStore::accept(const std::string& id) {
    Proposal* p = find(id);
    if (!p) return makeError("not_found", "There is no proposal \"" + id + "\".");
    if (p->state == Proposal::State::accepted || p->state == Proposal::State::rejected) return makeError("already_decided", "Proposal " + id + " was already " + (p->state == Proposal::State::accepted ? "accepted." : "rejected."));
    const ProjectPtr theirs = p->doc->snapshot();
    auto r = session_.document().edit({p->title, p->author}, [&](Project& mine) -> Result<void> {
        auto merged = mergeProjects(*p->base, mine, *theirs);
        if (!merged) return merged.error();
        carrySessionState(mine, *merged);
        mine = std::move(*merged);
        return {};
    });
    if (!r) return r;
    p->state = Proposal::State::accepted;
    changed(*p);
    return {};
}

Result<void> ProposalStore::reject(const std::string& id) {
    Proposal* p = find(id);
    if (!p) return makeError("not_found", "There is no proposal \"" + id + "\".");
    if (p->state == Proposal::State::accepted) return makeError("already_decided", "Proposal " + id + " was already accepted; use history_undo.");
    p->state = Proposal::State::rejected;
    changed(*p);
    return {};
}

void ProposalStore::touched(Proposal& p) { changed(p); }

void ProposalStore::clear() { items_.clear(); }

// ----------------------------------------------------------------------------------------- session
Session::Session(SessionOptions options) : options_(std::move(options)) {
    const bool persistent = options_.settingsDir != juce::File();
    settings_ = std::make_unique<Settings>(persistent ? options_.settingsDir.getChildFile("settings.json") : juce::File());
    document_ = std::make_unique<Document>();
    engine_ = std::make_unique<Engine>(*document_, Engine::Options{options_.settingsDir, options_.scannerProgram, options_.openAudioDevice});
    if (persistent)
        engine_->media().neededForRecovery = [settings = options_.settingsDir](const juce::File& folder) { return recovery::references(settings, folder); };
    midiMapper_ = std::make_unique<MidiMapper>(*this);
    proposals_ = std::make_unique<ProposalStore>(*this);
    connections_.push_back(document_->changed.connect([this](const DocumentChange& c) {
        const bool resetNotes = c.kind == DocumentChange::Kind::load && (!editor_.notes.empty() || !editor_.jointSelection().empty());
        if (resetNotes) editor_.setNotesByClip({});   // ids can occur again in a different song
        if (editor_.prune(*c.after) || resetNotes) editor_.notify();
    }));
    connections_.push_back(editor_.changed.connect([this] { engine_->setKeyboardFocus(editor_.track); }));
}

Session::~Session() {
    server_.reset();            // no more calls from outside
    connections_.clear();
    midiMapper_.reset();
    commands_ = CommandRegistry{};   // finish command workers before destroying the media pool they use
    engine_.reset();
}

std::string Session::systemLanguage() {
    if (!juce::SystemStats::getUserLanguage().startsWithIgnoreCase("zh") && !juce::SystemStats::getDisplayLanguage().startsWithIgnoreCase("zh")) return "en";
    const auto shown = "-" + juce::SystemStats::getDisplayLanguage().replaceCharacter('_', '-') + "-";       // "zh-Hant-TW", "zh-TW", "zh-CN"
    if (shown.containsIgnoreCase("-hans-")) return "zh";
    for (const char* traditional : {"-hant-", "-tw-", "-hk-", "-mo-"})
        if (shown.containsIgnoreCase(traditional)) return "zh-Hant";
    return "zh";
}

std::string Session::language() const {
    const auto id = settings_->get<std::string>("ui.language", options_.settingsDir != juce::File() ? systemLanguage() : "en");
    if (id == "zh-Hans") return "zh";
    return id == "zh" || id == "zh-Hant" ? id : "en";
}

CommandResult Session::run(const std::string& command, Json params) {
    CommandContext context{*this, *document_, Actor::user()};
    CommandResult result = CommandOutput();
    const Command* c = commands_.find(command);
    const auto report = [this](const Error& e) {
        if (ui.toast) ui.toast(errorText(e, chinese()), "error");
    };
    if (c && c->runAsync) {
        commands_.execute(context, command, std::move(params), [report](CommandResult r) { if (!r) report(r.error()); });
        return result;
    }
    result = commands_.executeNow(context, command, std::move(params));
    if (!result) report(result.error());
    return result;
}

void Session::runAs(const Actor& actor, const std::string& proposalId, const std::string& name, Json params, CommandDone done) {
    Proposal* proposal = proposalId.empty() ? nullptr : proposals_->find(proposalId);
    if (!proposalId.empty() && (!proposal || proposal->state != Proposal::State::drafting)) {
        done(makeError("proposal_closed", "Proposal " + proposalId + " is no longer open for changes.", "Start a new one with proposal_begin."));
        return;
    }
    Document& doc = proposal ? *proposal->doc : *document_;
    const Command* command = commands_.find(name);

    Activity a;
    a.client = actor.name;
    a.command = name;
    a.title = command ? command->title : name;
    a.params = params;
    const auto locate = [&](const char* key) { return params.is_object() && params.contains(key) && params[key].is_string() ? params[key].get<std::string>() : std::string(); };
    a.track = TrackId::parse(locate("track")).value_or(TrackId{});
    a.clip = ClipId::parse(locate("clip")).value_or(ClipId{});
    a.device = DeviceId::parse(locate("device")).value_or(DeviceId{});
    const auto id = activity_.begin(std::move(a));

    const ProjectPtr before = doc.snapshot();
    const std::string proposalKey = proposalId;
    CommandContext context{*this, doc, actor};
    commands_.execute(context, name, params, [this, id, before, proposalKey, name, params, command, done = std::move(done)](CommandResult r) {
        // The proposal may be gone when a long job ends.
        Proposal* p = proposalKey.empty() ? nullptr : proposals_->find(proposalKey);
        Document* d = proposalKey.empty() ? document_.get() : p ? p->doc.get() : nullptr;
        activity_.finish(id, [&](Activity& item) {
            item.ok = r.ok();
            if (!r) {
                item.error = r.error().message;
                return;
            }
            if (!command || command->kind != CommandKind::edit || !d) return;
            const ProjectPtr after = d->snapshot();
            const ProjectDiff diff = diffProjects(*before, *after);
            item.summary = diff.summary(*before, *after);
            if (d == document_.get() && !d->history().empty() && after != before) item.historyEntry = d->history()[d->historyPosition() > 0 ? d->historyPosition() - 1 : 0].id;
            // Where it happened, when the parameters did not say so: names, lists of operations, new things.
            if (!item.clip && !item.device) {
                if (!diff.notes.empty()) item.clip = diff.notes.front().clip;
                else if (!diff.clipsAdded.empty()) item.clip = diff.clipsAdded.front();
                else if (!diff.clipsChanged.empty()) item.clip = diff.clipsChanged.front();
                else if (!diff.devicesAdded.empty()) item.device = diff.devicesAdded.front();
                else if (!diff.devicesChanged.empty()) item.device = diff.devicesChanged.front();
            }
            if (!item.track && !diff.tracksAdded.empty()) item.track = diff.tracksAdded.front();
            if (!item.track && !diff.tracksChanged.empty()) item.track = diff.tracksChanged.front();
        });
        if (r && p && command && command->kind == CommandKind::edit) {
            p->commands.emplace_back(name, params);
            proposals_->touched(*p);
        }
        done(std::move(r));
    });
}

// ------------------------------------------------------------------------------------------- files
void Session::newSong() {
    engine_->stop();
    proposals_->clear();
    songFile_ = juce::File();
    engine_->media().setFolder(juce::File(), false);
    document_->load(Project::createEmpty());
    songFileChanged();
}

Result<void> Session::openSong(const juce::File& file, bool bypassPlugins) {
    const auto j = SongFile::readSong(file);
    if (!j) return j.error();
    auto project = projectFromJson(*j);
    if (!project) return project.error();
    juce::File media = file.getSiblingFile("Media");            // of songs from before there was one file for everything
    if (SongFile::isContainer(file)) {
        const auto folder = engine_->media().newWorkingFolder();
        if (!folder) return folder.error();
        media = *folder;
        if (auto r = SongFile::extractMedia(file, media); !r) {
            media.deleteRecursively();
            return r;
        }
    }
    engine_->stop();
    proposals_->clear();
    project->bypassPlugins = bypassPlugins;
    // A safe copy gets Save As, keeping the original file intact.
    songFile_ = bypassPlugins ? juce::File() : file;
    engine_->media().setFolder(media, false);
    for (auto& track : project->tracks)
        if (const auto* render = project->findMedia(track->frozenMedia); render && !engine_->media().fileOf(*render).existsAsFile())
            track.edit().frozenMedia = {};          // a missing render must not silence a playable instrument
    document_->load(std::move(*project));
    rememberRecent(file);
    songFileChanged();
    return {};
}

Result<void> Session::saveSong(const juce::File& file) {
    engine_->capturePluginStates();
    auto& media = engine_->media();
    if (!media.isWorkingFolder()) media.setFolder(juce::File(), true);      // the folder of an old song stays as it was
    if (file != songFile_) {
        if (const auto name = file.getFileNameWithoutExtension().toStdString(); document_->project().name == "Untitled")
            if (auto r = document_->edit({"Name song", Actor::system(), {}, false}, [&](Project& p) -> Result<void> { p.name = name; return {}; }); !r) return r;
    }
    file.getParentDirectory().createDirectory();
    Project song = *document_->settled();
    song.name = document_->project().name;
    SongFile::MediaFiles files;
    for (const auto& m : song.media) files.emplace_back(m.file, media.fileOf(m));
    if (auto r = SongFile::write(file, song, files); !r) return r;
    document_->markSaved();
    songFile_ = file;
    rememberRecent(file);
    songFileChanged();
    return {};
}

void Session::rememberRecent(const juce::File& file) {
    Json list = Json::array({file.getFullPathName().toStdString()});
    for (const auto& f : settings_->get("recent", Json::array()))
        if (f.is_string() && f != list[0] && list.size() < 12) list.push_back(f);
    settings_->set("recent", std::move(list));
}

std::vector<juce::File> Session::recentSongs() const {
    std::vector<juce::File> out;
    for (const auto& f : settings_->get("recent", Json::array()))
        if (f.is_string())
            if (const juce::File file(juce::String::fromUTF8(f.get<std::string>().c_str())); file.existsAsFile()) out.push_back(file);
    return out;
}

bool Session::callOnMessageThread(std::function<void()> fn, int timeoutMs) {
    auto* mm = juce::MessageManager::getInstanceWithoutCreating();
    if (!mm) return false;
    if (mm->isThisTheMessageThread()) {
        fn();
        return true;
    }
    struct Shared {
        std::mutex mutex;
        std::condition_variable ready;
        bool done = false, abandoned = false;
    };
    const auto shared = std::make_shared<Shared>();
    const bool posted = juce::MessageManager::callAsync([shared, fn = std::move(fn)] {
        {
            const std::lock_guard<std::mutex> lock(shared->mutex);
            if (shared->abandoned) return;      // the caller gave up: its captured references may be gone
            // Hold the lock while running, so that the caller cannot leave half-way.
            fn();
            shared->done = true;
        }
        shared->ready.notify_all();
    });
    if (!posted) return false;
    std::unique_lock<std::mutex> lock(shared->mutex);
    if (shared->ready.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] { return shared->done; })) return true;
    shared->abandoned = true;
    return false;
}

}  // namespace bitlody
