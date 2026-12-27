#include "api/Recovery.h"

#include "core/ProjectJson.h"

#include <algorithm>
#include <mutex>
#include <set>
#include <utility>

namespace bitlody::recovery {

namespace {

std::mutex liveMutex;
std::set<juce::String> liveWindows;

juce::String windowOf(const juce::File& copy) {
    // Previous versions used just autosave-<window>.bitlody.
    return copy.getFileNameWithoutExtension().upToFirstOccurrenceOf(".", false, false);
}

std::vector<juce::File> copies(const juce::File& settings, const juce::String& window) {
    std::vector<juce::File> out;
    if (settings == juce::File()) return out;
    for (const auto& file : settings.getChildFile("Autosave").findChildFiles(juce::File::findFiles, false, "autosave-*.bitlody")) {
        if (window.isNotEmpty() && windowOf(file) != window) continue;
        if (file.isSymbolicLink()) continue;
        out.push_back(file);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        const auto left = a.getLastModificationTime(), right = b.getLastModificationTime();
        return left != right ? left > right : a.getFileName().compareNatural(b.getFileName()) > 0;
    });
    return out;
}

}  // namespace

juce::String lockName(const juce::String& window) { return "BitlodyAutosave-" + window; }

void markActive(const juce::String& window, bool active) {
    const std::lock_guard lock(liveMutex);
    if (active) liveWindows.insert(window);
    else liveWindows.erase(window);
}

bool references(const juce::File& settings, const juce::File& media) {
    // Recovery metadata is appended last. Avoid reading large projects during a temporary-folder sweep.
    const auto name = Json(media.getFullPathName().toStdString()).dump();
    for (const auto& file : copies(settings, {})) {
        juce::FileInputStream in(file);
        constexpr int kTail = 65536;
        if (!in.openedOk() || !in.setPosition(std::max<juce::int64>(0, in.getTotalLength() - kTail))) return true;
        const auto tail = in.readEntireStreamAsString().toStdString();
        const auto start = tail.rfind("\"autosave\"");
        if (start != std::string::npos && tail.find(name, start) != std::string::npos) return true;
    }
    return false;
}

std::vector<juce::File> points(const juce::File& settings) {
    auto out = copies(settings, {});
    std::erase_if(out, [](const juce::File& file) {
        // POSIX advisory locks belong to the process, not an individual lock object.
        // Re-probing our own window could unlock its files for a second process.
        const std::lock_guard guard(liveMutex);
        if (liveWindows.contains(windowOf(file))) return true;
        juce::InterProcessLock lock(lockName(windowOf(file)));
        if (!lock.enter(0)) return true;
        lock.exit();
        return false;
    });
    return out;
}

bool write(const juce::File& settings, const juce::String& window, std::uint64_t revision, const Project& project, const juce::File& song, const juce::File& media) {
    if (settings == juce::File() || window.isEmpty()) return false;
    const auto folder = settings.getChildFile("Autosave");
    if (!folder.createDirectory()) return false;
    Json j = projectToJson(project);
    j["autosave"] = {{"song", song.getFullPathName().toStdString()}, {"media", media.getFullPathName().toStdString()}};
    const auto file = folder.getChildFile(window + "." + juce::String(static_cast<juce::int64>(revision)) + ".bitlody");
    juce::TemporaryFile temporary(file, juce::TemporaryFile::useHiddenFile);
    const auto bytes = prettyJson(j);
    if (!temporary.getFile().replaceWithData(bytes.data(), bytes.size()) || !temporary.overwriteTargetFileWithTemporary()) return false;
    // Rotate only after the new copy is durable. A failed write never consumes a good point.
    const auto all = copies(settings, window);
    for (std::size_t i = kGenerations; i < all.size(); ++i) all[i].deleteFile();
    return true;
}

void clear(const juce::File& settings, const juce::String& window) {
    if (window.isNotEmpty())
        for (const auto& file : copies(settings, window)) file.deleteFile();
}

Result<Project> prepare(const juce::File& settings, const std::string& id, bool bypassPlugins, const juce::File& work) {
    const auto all = points(settings);
    const auto it = std::find_if(all.begin(), all.end(), [&](const auto& file) { return file.getFileName().toStdString() == id; });
    if (it == all.end()) return makeError("not_found", "That recovery point is no longer available.", "Use song_recovery to list available copies.");
    const auto j = Json::parse(it->loadFileAsString().toStdString(), nullptr, false);
    if (!j.is_object()) return makeError("bad_file", "This recovery point is damaged.", "Choose an earlier copy.");
    auto project = projectFromJson(j);
    if (!project) return project.error();
    project->bypassPlugins = bypassPlugins;
    // Never take ownership of a folder shared by older recovery points.
    const auto info = j.find("autosave");
    if (info != j.end() && info->is_object() && info->contains("media") && info->at("media").is_string()) {
        const auto path = juce::String::fromUTF8(info->at("media").get<std::string>().c_str());
        if (juce::File::isAbsolutePath(path)) {
            const juce::File folder(path);
            for (const auto& m : project->media) {
                const auto name = juce::String::fromUTF8(m.file.c_str());
                if (name.isEmpty() || name.containsAnyOf("/\\:") || name == "." || name == "..") continue;
                const auto from = folder.getChildFile(name), dest = work.getChildFile(name);
                if (from.existsAsFile() && !dest.exists() && !from.copyFileTo(dest)) {
                    return makeError("write_failed", "Could not copy the recovered audio.", "Check free disk space and retry.");
                }
            }
        }
    }
    for (auto& track : project->tracks)
        if (const auto* m = project->findMedia(track->frozenMedia); m && !work.getChildFile(juce::String::fromUTF8(m->file.c_str())).existsAsFile())
            track.edit().frozenMedia = {};
    return project;
}

Prepared::~Prepared() {
    if (work != juce::File()) work.deleteRecursively();
}

Result<void> Prepared::publish(Session& session) {
    if (!song) return song.error();
    session.newSong();
    session.engine().media().setFolder(std::exchange(work, juce::File()), false);
    return session.document().edit({session.chinese() ? "恢复未保存的工作" : "Recover unsaved work", Actor::system()}, [&](Project& p) -> Result<void> {
        p = std::move(*song);
        return {};
    });
}

}  // namespace bitlody::recovery
