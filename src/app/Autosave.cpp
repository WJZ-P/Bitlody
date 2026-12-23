#include "app/Autosave.h"

#include "core/ProjectJson.h"

namespace bitlody {

namespace {

constexpr const char* kPrefix = "autosave-";
constexpr const char* kSuffix = ".bitlody";

juce::File folderIn(const juce::File& settingsDir) { return settingsDir.getChildFile("Autosave"); }

// The running program holds this lock; a copy whose lock is free was abandoned.
juce::String lockName(const juce::File& copy) { return "BitlodyAutosave-" + copy.getFileNameWithoutExtension(); }

std::unique_ptr<juce::InterProcessLock>& heldLock() {
    static std::unique_ptr<juce::InterProcessLock> lock;
    return lock;
}

}  // namespace

Autosave::Autosave(Session& session) : session_(session) {
    if (session.options().settingsDir == juce::File()) return;
    file_ = folderIn(session.options().settingsDir).getChildFile(kPrefix + juce::Uuid().toDashedString().substring(0, 8) + kSuffix);
    heldLock() = std::make_unique<juce::InterProcessLock>(lockName(file_));
    heldLock()->enter(0);
    startTimer(20000);
}

Autosave::~Autosave() {
    stopTimer();
    if (file_ != juce::File()) file_.deleteFile();
    heldLock().reset();
}

void Autosave::timerCallback() {
    if (++ticks_ % 180 == 0) session_.engine().media().keepWorkingFolder();      // once an hour
    auto& doc = session_.document();
    if (juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()) return;    // not in the middle of a movement; the timer comes back
    session_.engine().capturePluginStates();                                    // what was changed in the windows of plug-ins
    if (!doc.isModified()) {
        file_.deleteFile();
        savedRevision_ = doc.revision();
        return;
    }
    if (doc.revision() == savedRevision_ || doc.inGroup()) return;
    savedRevision_ = doc.revision();
    // Writing happens in the background from an immutable snapshot, so a large song never stalls the window.
    juce::Thread::launch([project = doc.snapshot(), file = file_, song = session_.songFile().getFullPathName(), media = session_.engine().media().folder().getFullPathName()] {
        Json j = projectToJson(*project);
        j["autosave"] = {{"song", song.toStdString()}, {"media", media.toStdString()}};
        file.getParentDirectory().createDirectory();
        file.replaceWithText(juce::String::fromUTF8(prettyJson(j).c_str()), false, false, "\n");
    });
}

juce::File Autosave::findAbandoned(const juce::File& settingsDir) {
    juce::File newest;
    for (const auto& f : folderIn(settingsDir).findChildFiles(juce::File::findFiles, false, juce::String(kPrefix) + "*" + kSuffix)) {
        juce::InterProcessLock lock(lockName(f));
        if (!lock.enter(0)) continue;       // another window is still working on it
        lock.exit();
        if (newest == juce::File() || f.getLastModificationTime() > newest.getLastModificationTime()) newest = f;
    }
    return newest;
}

Result<void> Autosave::recover(Session& session, const juce::File& copy) {
    const Json j = Json::parse(copy.loadFileAsString().toStdString(), nullptr, false);
    if (j.is_discarded()) return makeError("bad_file", "The recovered copy is damaged.");
    auto project = projectFromJson(j);
    if (!project) return project.error();
    session.newSong();
    if (const auto info = j.find("autosave"); info != j.end())
        if (const auto media = info->value("media", std::string()); !media.empty()) session.engine().media().setFolder(juce::File(juce::String::fromUTF8(media.c_str())), false);
    // As an edit, so that the song counts as unsaved.
    auto r = session.document().edit({session.chinese() ? "恢复未保存的工作" : "Recover unsaved work", Actor::system()}, [&](Project& p) -> Result<void> {
        p = std::move(*project);
        return {};
    });
    if (r) copy.deleteFile();
    return r;
}

}  // namespace bitlody
