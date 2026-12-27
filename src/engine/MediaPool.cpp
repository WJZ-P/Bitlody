#include "engine/MediaPool.h"

#include "engine/Background.h"
#include "engine/media/AudioFiles.h"
#include "engine/media/Peaks.h"

#include <juce_events/juce_events.h>

#include <algorithm>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <list>
#include <map>
#include <optional>
#include <set>
#include <utility>

namespace bitlody {

using namespace engine;

namespace {

constexpr std::int64_t kMostRecentBytes = 256 << 20;    // decoded audio that nobody uses at the moment
constexpr std::size_t kMostRecent = 32;
constexpr std::size_t kMostOverviews = 1000;
constexpr double kRetryAfter = 3.0, kCheckAfter = 2.0;  // seconds
constexpr int kUnsavedDays = 14;                        // folders left behind by a crash are kept this long
constexpr const char* kUnsavedPrefix = "Song-";
constexpr const char* kArriving = "arriving.part";

double now() noexcept { return juce::Time::getMillisecondCounterHiRes() * 0.001; }
std::string pathOf(const juce::File& f) { return f.getFullPathName().toStdString(); }
juce::String fromUtf8(const std::string& s) { return juce::String::fromUTF8(s.data(), static_cast<int>(s.size())); }

// To notice that another program has changed a file.
struct Stamp {
    std::int64_t size = -1, modified = 0;
    static Stamp of(const juce::File& f) { return f.existsAsFile() ? Stamp{f.getSize(), f.getLastModificationTime().toMilliseconds()} : Stamp{}; }
    bool exists() const noexcept { return size >= 0; }
    friend bool operator==(const Stamp& a, const Stamp& b) noexcept { return a.size == b.size && a.modified == b.modified; }
};

// FNV-1a. Part of the names in the media folder: the same recording always gets the same name and two
// different ones never do, so files of several songs can share a folder and be moved without a clash.
class ContentHash {
public:
    void add(const void* data, std::size_t bytes) noexcept {
        const auto* p = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < bytes; ++i) h_ = (h_ ^ p[i]) * 0x100000001b3ull;
    }
    juce::String text() const { return juce::String::toHexString(static_cast<juce::int64>((h_ ^ (h_ >> 32)) & 0xffffff)).paddedLeft('0', 6); }

private:
    std::uint64_t h_ = 0xcbf29ce484222325ull;
};

juce::String safeStem(const juce::String& name) {
    auto s = juce::File::createLegalFileName(name).trim().substring(0, 80).trimCharactersAtEnd(". ");
    return s.isEmpty() ? juce::String("Audio") : s;
}

// Copies a file while computing the hash of its content.
bool copyFile(const juce::File& from, const juce::File& to, ContentHash& hash) {
    juce::FileInputStream in(from);
    juce::FileOutputStream out(to);
    if (!in.openedOk() || !out.openedOk()) return false;
    std::vector<char> piece(1 << 20);
    for (;;) {
        const int n = in.read(piece.data(), static_cast<int>(piece.size()));
        if (n <= 0) break;
        hash.add(piece.data(), static_cast<std::size_t>(n));
        if (!out.write(piece.data(), static_cast<std::size_t>(n))) return false;
    }
    out.flush();
    return in.getStatus().wasOk() && out.getStatus().wasOk() && out.getPosition() == from.getSize();
}

Error writeError(const juce::File& file) { return makeError("write_failed", "Could not write " + pathOf(file) + ".", "Check that the folder is writable and that there is space on the disk."); }

}  // namespace

struct MediaPool::Impl final : private juce::AsyncUpdater {
    explicit Impl(MediaPool& p) : pool(p), root(juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("Bitlody unsaved")), folder(newUnsavedFolder()) {}

    ~Impl() override {
        quitting = true;
        background.reset();
        cancelPendingUpdate();
        if (isUnsaved(folder)) folder.deleteRecursively();
    }

    // ------------------------------------------------------------------------------------- folder
    juce::File newUnsavedFolder() const { return root.getChildFile(kUnsavedPrefix + juce::Uuid().toDashedString()); }
    bool isUnsaved(const juce::File& f) const { return f.isAChildOf(root) && f.getFileName().startsWith(kUnsavedPrefix); }

    // The folder is only created when something is put into it.
    bool createFolder(const juce::File& f) const {
        if (f.isDirectory()) return true;
        if (isUnsaved(f)) {
            const auto oldest = juce::Time::getCurrentTime() - juce::RelativeTime::days(kUnsavedDays);
            for (const auto& other : root.findChildFiles(juce::File::findDirectories, false, juce::String(kUnsavedPrefix) + "*"))
                if (other != f && other.getLastModificationTime() < oldest && !other.isSymbolicLink() && (!pool.neededForRecovery || !pool.neededForRecovery(other))) other.deleteRecursively();
        }
        return f.createDirectory().wasOk();
    }

    // Removes the folder of an unsaved song that has moved on, unless something is still being written there.
    void leave(const juce::File& old) {
        const bool writing = std::any_of(open.begin(), open.end(), [&](const std::string& path) { return juce::File(fromUtf8(path)).isAChildOf(old); });
        if (isUnsaved(old) && old != leftBehind && !writing) old.deleteRecursively();
    }

    void setFolder(const juce::File& wanted, bool moveFiles) {
        const auto used = moveFiles && pool.filesInUse ? std::optional(pool.filesInUse()) : std::nullopt;
        const std::lock_guard lock(mutex);
        const juce::File next = wanted == juce::File() ? newUnsavedFolder() : wanted, old = folder;
        error.clear();
        if (next == old) return;
        folder = next;
        const auto alsoFrom = std::exchange(leftBehind, juce::File());
        if (moveFiles) {
            bringAll(old, used);
            if (alsoFrom != juce::File()) {
                bringAll(alsoFrom, used);
                leave(alsoFrom);
            }
        }
        leave(old);
    }

    // The files of an unsaved song move on. A saved song keeps its files, and the new one gets copies.
    void bringAll(const juce::File& from, const std::optional<std::vector<std::string>>& used) {
        const bool unsaved = isUnsaved(from);
        juce::Array<juce::File> files;
        if (unsaved || !used) files = from.findChildFiles(juce::File::findFiles, false);
        else for (const auto& name : *used)
            if (!juce::File::isAbsolutePath(fromUtf8(name))) files.add(from.getChildFile(fromUtf8(name)));
        for (const auto& file : files) {
            if (open.count(pathOf(file)) > 0 || !file.existsAsFile()) continue;     // what is still being written comes later, see settle()
            const auto to = folder.getChildFile(file.getFileName());
            if (bring(file, to, unsaved)) {
                rename(pathOf(file), pathOf(to));
            } else {
                error = "Could not write " + pathOf(to) + ".";
                leftBehind = from;
            }
        }
    }

    // Moves or copies a file. One that is there already stays: with this name it is the same.
    bool bring(const juce::File& from, const juce::File& to, bool move) const {
        if (!createFolder(to.getParentDirectory())) return false;
        if (to.existsAsFile()) {
            if (to.getSize() != from.getSize()) return false;
            if (move) from.deleteFile();
            return true;
        }
        if (move) return from.moveFileTo(to);
        if (from.copyFileTo(to) && to.getSize() == from.getSize()) return true;
        to.deleteFile();
        return false;
    }

    // What is known about a file goes with it, so that nothing is decoded again.
    void rename(const std::string& from, const std::string& to) {
        const auto stamp = Stamp::of(juce::File(fromUtf8(to)));
        if (auto known = decoded.extract(from)) {
            known.key() = to;
            known.mapped().stamp = stamp;
            decoded.erase(to);
            decoded.insert(std::move(known));
        }
        if (auto known = overviews.extract(from)) {
            known.key() = to;
            known.mapped().stamp = stamp;
            // A job that is under way will not find it any more: it is measured again when it is asked for.
            if (std::exchange(known.mapped().busy, false)) known.mapped().checkedAt = -1.0e9;
            overviews.erase(to);
            overviews.insert(std::move(known));
        }
    }

    juce::File fileOf(const std::string& name) const {
        const auto path = fromUtf8(name);
        if (juce::File::isAbsolutePath(path)) return juce::File(path);
        const std::lock_guard lock(mutex);
        const auto file = folder.getChildFile(path);
        if (leftBehind != juce::File() && !file.existsAsFile())
            if (const auto other = leftBehind.getChildFile(path); other.existsAsFile()) return other;
        return file;
    }

    // A file on its way into the folder. It gets its name when it is complete: another thread may have
    // changed the folder by then.
    juce::File begin(const juce::String& name) {
        const std::lock_guard lock(mutex);
        createFolder(folder);
        const auto file = folder.getChildFile(name).getNonexistentSibling(false);
        file.create();
        open.insert(pathOf(file));
        return file;
    }
    Result<juce::File> settle(const juce::File& file, const juce::String& name) {
        const std::lock_guard lock(mutex);
        const auto target = folder.getChildFile(name);
        const bool ok = file == target || bring(file, target, true);
        if (!ok) file.deleteFile();
        open.erase(pathOf(file));
        if (file.getParentDirectory() != folder) leave(file.getParentDirectory());
        if (ok) return target;
        return writeError(target);
    }
    Error abandon(const juce::File& file, const juce::String& name) {
        const std::lock_guard lock(mutex);
        file.deleteFile();
        open.erase(pathOf(file));
        return writeError(folder.getChildFile(name));
    }

    // ---------------------------------------------------------------------------------- decoded audio
    struct Decoded {
        std::weak_ptr<const AudioData> audio;
        Stamp stamp;
        bool unreadable = false;
    };

    AudioDataPtr load(const juce::File& file) {
        const auto path = pathOf(file);
        std::unique_lock lock(mutex);
        for (;;) {
            const auto stamp = Stamp::of(file);
            if (!stamp.exists()) return nullptr;
            if (const auto known = decoded.find(path); known != decoded.end() && known->second.stamp == stamp) {
                if (known->second.unreadable) return nullptr;
                if (auto audio = known->second.audio.lock()) {
                    keep(audio);
                    return audio;
                }
            }
            if (loading.insert(path).second) break;     // otherwise another thread is at it
            loaded.wait(lock);
        }
        lock.unlock();
        const auto stamp = Stamp::of(file);
        AudioDataPtr audio;
        if (auto reader = openAudioFile(file)) audio = decodeAudio(*reader);
        lock.lock();
        loading.erase(path);
        remember(path, audio, stamp);
        loaded.notify_all();
        return audio;
    }

    void remember(const std::string& path, const AudioDataPtr& audio, const Stamp& stamp) {
        if (decoded.size() > 1000) std::erase_if(decoded, [](const auto& item) { return item.second.audio.expired(); });
        decoded[path] = {audio, stamp, audio == nullptr};
        if (audio) keep(audio);
    }

    void keep(const AudioDataPtr& audio) {
        recent.remove(audio);
        recent.push_front(audio);
        std::int64_t bytes = 0;
        std::size_t count = 0;
        for (auto i = recent.begin(); i != recent.end(); ++i) {
            bytes += (*i)->frames() * (*i)->numChannels() * static_cast<std::int64_t>(sizeof(float));
            if (++count > 1 && (bytes > kMostRecentBytes || count > kMostRecent)) {
                recent.erase(i, recent.end());
                break;
            }
        }
    }

    // -------------------------------------------------------------------------------------- overviews
    struct Overview {
        WaveformPeaksPtr peaks;
        Stamp stamp;
        bool busy = false;
        double checkedAt = -1.0e9;
        std::uint64_t used = 0;
    };

    WaveformPeaksPtr peaks(const juce::File& file) {
        const auto path = pathOf(file);
        const std::lock_guard lock(mutex);
        Overview& o = overviews[path];
        o.used = ++uses;
        // Asked for in every frame, so the disk is only looked at now and then.
        const double time = now();
        if (o.busy || time - o.checkedAt < (o.peaks ? kCheckAfter : kRetryAfter)) return o.peaks;
        o.checkedAt = time;
        const auto stamp = Stamp::of(file);
        if (!stamp.exists() || (o.peaks && stamp == o.stamp)) return o.peaks;
        o.busy = true;
        o.stamp = stamp;
        AudioDataPtr audio;
        if (const auto known = decoded.find(path); known != decoded.end() && known->second.stamp == stamp) audio = known->second.audio.lock();
        background->add([this, file, path, audio] { measure(file, path, audio); });
        if (overviews.size() > kMostOverviews) {
            const auto oldest = std::min_element(overviews.begin(), overviews.end(), [](const auto& a, const auto& b) { return a.second.used < b.second.used; });
            if (!oldest->second.busy) overviews.erase(oldest);
        }
        return overviews[path].peaks;
    }

    void measure(const juce::File& file, const std::string& path, const AudioDataPtr& audio) {
        WaveformPeaksPtr result;
        if (audio) {
            result = peaksOf(*audio);
        } else if (auto reader = openAudioFile(file)) {
            PeakBuilder builder(static_cast<int>(reader->numChannels), reader->sampleRate);
            readAudio(*reader, [&](const float* l, const float* r, int frames) {
                builder.add(l, r, frames);
                return !quitting;
            });
            result = builder.finish();
        }
        if (quitting) return;
        {
            const std::lock_guard lock(mutex);
            const auto o = overviews.find(path);
            if (o == overviews.end()) return;       // the file was moved meanwhile, it is asked for again
            o->second.busy = false;
            if (result) o->second.peaks = std::move(result);
            newPeaks = true;
        }
        post();
    }

    // --------------------------------------------------------------------------------- message thread
    void post() {
        if (juce::MessageManager::getInstanceWithoutCreating() != nullptr) triggerAsyncUpdate();
    }
    void handleAsyncUpdate() override {
        std::vector<std::function<void()>> ready;
        bool overviewReady = false;
        {
            const std::lock_guard lock(mutex);
            ready.swap(finished);
            overviewReady = std::exchange(newPeaks, false);
        }
        for (const auto& fn : ready) fn();
        if (overviewReady) pool.peaksReady();
    }

    MediaPool& pool;
    mutable std::mutex mutex;
    juce::File root, folder, leftBehind;
    std::string error;
    std::set<std::string> open;                         // see beginFile()
    std::map<std::string, Decoded> decoded;             // by full path
    std::list<AudioDataPtr> recent;                     // newest first
    std::set<std::string> loading;
    std::condition_variable loaded;
    std::map<std::string, Overview> overviews;          // by full path
    std::uint64_t uses = 0;
    std::vector<std::function<void()>> finished;        // for the message thread
    bool newPeaks = false;
    std::atomic<bool> quitting{false};
    std::unique_ptr<Background> background = std::make_unique<Background>("Bitlody media", 2);
};

MediaPool::MediaPool() : impl_(std::make_unique<Impl>(*this)) {}
MediaPool::~MediaPool() = default;

juce::File MediaPool::folder() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->folder;
}
void MediaPool::setFolder(const juce::File& folder, bool moveFiles) { impl_->setFolder(folder, moveFiles); }
Result<juce::File> MediaPool::newWorkingFolder() {
    const std::lock_guard lock(impl_->mutex);
    const auto folder = impl_->newUnsavedFolder();
    if (!impl_->createFolder(folder)) return writeError(folder);
    return folder;
}
void MediaPool::keepWorkingFolder() {
    const std::lock_guard lock(impl_->mutex);
    if (impl_->isUnsaved(impl_->folder) && impl_->folder.isDirectory()) impl_->folder.setLastModificationTime(juce::Time::getCurrentTime());
}
bool MediaPool::isWorkingFolder() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->isUnsaved(impl_->folder);
}
std::string MediaPool::folderError() const {
    const std::lock_guard lock(impl_->mutex);
    return impl_->error;
}
void MediaPool::setUnsavedRoot(const juce::File& root) {
    const std::lock_guard lock(impl_->mutex);
    const bool unused = impl_->isUnsaved(impl_->folder) && !impl_->folder.exists();
    impl_->root = root;
    if (unused) impl_->folder = impl_->newUnsavedFolder();
}

juce::File MediaPool::fileOf(const Media& media) const { return impl_->fileOf(media.file); }

Result<Media> MediaPool::import(const juce::File& file, const Media* missing) {
    const auto name = file.getFileName().toStdString();
    if (!file.existsAsFile()) return makeError("not_found", "There is no file " + pathOf(file) + ".");
    auto reader = openAudioFile(file);
    if (!reader) return makeError("unsupported_format", "\"" + name + "\" is not an audio file that Bitlody can read.", "Supported are " + supportedPatterns().removeCharacters("*").replace(";", " ").toStdString() + ".");
    if (samplesIn(*reader) > kMostSamples) return makeError("too_long", "\"" + name + "\" is too long to be kept in memory.", "Cut it into parts of less than three hours.");

    Media m;
    const auto stem = file.getFileNameWithoutExtension();
    m.name = stem.toStdString();
    m.sampleRate = reader->sampleRate;
    m.channels = reader->numChannels > 1 ? 2 : 1;
    m.frames = reader->lengthInSamples;
    if (missing && missing->frames > 0 && (m.frames != missing->frames || m.sampleRate != missing->sampleRate || m.channels != missing->channels))
        return makeError("media_mismatch", "The file has a different length, sample rate or channel count.", "Choose the original recording.");
    const AudioDataPtr audio = m.seconds() <= 60.0 ? impl_->load(file) : nullptr;       // loops are short
    m.bpm = loopTempo(*reader, stem, audio.get());
    reader.reset();

    const auto arriving = impl_->begin(kArriving);
    ContentHash hash;
    if (!copyFile(file, arriving, hash)) return impl_->abandon(arriving, file.getFileName());
    // Files that come from another media folder already have the hash in their name.
    const auto suffix = "-" + hash.text();
    auto target = (stem.endsWith(suffix) ? stem : safeStem(stem) + suffix) + file.getFileExtension().toLowerCase();
    // Replacing the missing path in place would also change undo snapshots that reference it.
    if (missing && target.equalsIgnoreCase(fromUtf8(missing->file))) target = "relinked-" + target;
    const auto settled = impl_->settle(arriving, target);
    if (!settled) return settled.error();
    if (stem.endsWith(suffix)) m.name = stem.dropLastCharacters(suffix.length()).toStdString();
    m.file = settled->getFileName().toStdString();
    if (audio) {
        const std::lock_guard lock(impl_->mutex);
        impl_->remember(pathOf(*settled), audio, Stamp::of(*settled));
    }
    return m;
}

Result<Media> MediaPool::store(const AudioData& audio, const std::string& name) {
    if (audio.numChannels() == 0 || audio.frames() == 0) return makeError("invalid_params", "There is no audio to store.");
    ContentHash hash;
    hash.add(&audio.sampleRate, sizeof(audio.sampleRate));
    for (const auto& c : audio.channels) hash.add(c.data(), c.size() * sizeof(float));
    const auto fileName = safeStem(fromUtf8(name)) + "-" + hash.text() + ".wav", arriving = juce::String(kArriving);
    const auto file = impl_->begin(arriving);
    if (const auto written = writeAudioFile(audio, file, "wav32"); !written) {
        (void)impl_->abandon(file, fileName);
        return written.error();
    }
    const auto settled = impl_->settle(file, fileName);
    if (!settled) return settled.error();
    Media m;
    m.name = name.empty() ? "Audio" : name;
    m.file = settled->getFileName().toStdString();
    m.sampleRate = audio.sampleRate;
    m.channels = audio.numChannels();
    m.frames = audio.frames();
    return m;
}

juce::File MediaPool::beginFile(const std::string& name) { return impl_->begin(safeStem(fromUtf8(name)) + "-" + juce::Uuid().toString().substring(0, 6) + ".wav"); }

Result<Media> MediaPool::endFile(const juce::File& file, WaveformPeaksPtr peaks) {
    Media m;
    if (const auto reader = openAudioFile(file)) {
        m.sampleRate = reader->sampleRate;
        m.channels = reader->numChannels > 1 ? 2 : 1;
        m.frames = reader->lengthInSamples;
    }
    if (m.frames == 0) return impl_->abandon(file, file.getFileName());
    const auto settled = impl_->settle(file, file.getFileName());
    if (!settled) return settled.error();
    m.name = settled->getFileNameWithoutExtension().upToLastOccurrenceOf("-", false, false).toStdString();
    m.file = settled->getFileName().toStdString();
    if (peaks) {
        const std::lock_guard lock(impl_->mutex);
        auto& o = impl_->overviews[pathOf(*settled)];
        o.peaks = std::move(peaks);
        o.stamp = Stamp::of(*settled);
        o.checkedAt = now();
        o.used = ++impl_->uses;
    }
    return m;
}

AudioDataPtr MediaPool::load(const Media& media) { return impl_->load(fileOf(media)); }
AudioDataPtr MediaPool::loadFile(const juce::File& file) { return impl_->load(file); }

void MediaPool::loadAsync(const Media& media, std::function<void(AudioDataPtr)> done) {
    impl_->background->add([impl = impl_.get(), file = fileOf(media), done = std::move(done)] {
        auto audio = impl->load(file);
        {
            const std::lock_guard lock(impl->mutex);
            impl->finished.push_back([done, audio = std::move(audio)] { done(audio); });
        }
        impl->post();
    });
}

WaveformPeaksPtr MediaPool::peaks(const Media& media) { return impl_->peaks(fileOf(media)); }
WaveformPeaksPtr MediaPool::peaksForFile(const juce::File& file) { return impl_->peaks(file); }

juce::String MediaPool::supportedPatterns() {
    return "*.wav;*.aif;*.aiff;*.flac;*.ogg;*.mp3"
#if JUCE_MAC
           ";*.m4a;*.aac;*.caf"
#elif JUCE_WINDOWS
           ";*.wma"
#endif
        ;
}

}  // namespace bitlody
