#include "ui/browser/SampleIndex.h"

#include "core/MidiFile.h"
#include "core/TempoMap.h"
#include "devices/analog/SoundFont.h"
#include "engine/Engine.h"
#include "engine/media/AudioFiles.h"
#include "host/Folders.h"
#include "ui/View.h"
#include "ui/browser/Entry.h"
#include "ui/browser/Letters.h"
#include "ui/overlay/Search.h"

#include <algorithm>
#include <cstddef>
#include <cstring>
#include <utility>

namespace bitlody::ui::browser {

namespace {

constexpr int kDeepest = 24, kMostFiles = 300'000, kMostWatched = 5'000;
constexpr int kWatchMs = 4000, kPublishMs = 900;
constexpr std::size_t kFactsAtOnce = 12, kMostWaiting = 160;
constexpr juce::int64 kLargestMidi = 8 * 1024 * 1024;

char lower(char c) noexcept { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }

// Position of `term` (in lower case) in `text`, npos when it is not there.
std::size_t findIn(std::string_view text, std::string_view term) noexcept {
    if (term.empty() || text.size() < term.size()) return std::string_view::npos;
    for (std::size_t i = 0; i + term.size() <= text.size(); ++i) {
        std::size_t k = 0;
        while (k < term.size() && lower(text[i + k]) == term[k]) ++k;
        if (k == term.size()) return i;
    }
    return std::string_view::npos;
}

bool startsWord(std::string_view text, std::size_t at) noexcept {
    if (at == 0) return true;
    const auto isLetter = [](char c) { return (lower(c) >= 'a' && lower(c) <= 'z') || static_cast<unsigned char>(c) >= 128; };
    return !isLetter(text[at - 1]) || (text[at] >= 'A' && text[at] <= 'Z' && !(text[at - 1] >= 'A' && text[at - 1] <= 'Z'));
}

std::string utf8Of(const std::u32string& text) {
    juce::String out;
    for (const char32_t c : text) out += juce::String::charToString(static_cast<juce::juce_wchar>(c));
    return fromJuce(out);
}

// ---------------------------------------------------------------------------------------- reading
class FolderReader {
public:
    FolderReader(const std::atomic<bool>& stop, std::atomic<int>& found, std::function<void(SampleSetPtr)> publish) : stop_(stop), found_(found), publish_(std::move(publish)) {
        extensions_ = juce::StringArray::fromTokens(MediaPool::supportedPatterns().replace("*", ""), ";", {});
        extensions_.trim();
        extensions_.addArray({".mid", ".midi", ".nki", ".vstpreset", ".sf2"});
    }

    void read(const juce::File& root) {
        const int index = add(root, static_cast<int>(set_.folders.size()));
        set_.roots.push_back(index);
        folder(index).missing = !root.isDirectory();
        if (!folder(index).missing) readInto(index, root, 0);
    }

    SampleSetPtr finished() const {
        auto out = std::make_shared<SampleSet>(set_);
        // Folders come behind the one they are in, so going backwards every total is complete when it is needed.
        for (auto f = out->folders.rbegin(); f != out->folders.rend(); ++f) {
            f->total = f->fileCount;
            for (const int inside : f->folders) f->total += out->folders[static_cast<std::size_t>(inside)].total;
            f->folders.erase(std::remove_if(f->folders.begin(), f->folders.end(), [&](int i) { return out->folders[static_cast<std::size_t>(i)].total == 0; }), f->folders.end());
        }
        for (std::size_t i = 0; i < out->folders.size(); ++i) out->places.emplace(out->folders[i].path, static_cast<int>(i));
        return out;
    }

private:
    SampleFolder& folder(int index) { return set_.folders[static_cast<std::size_t>(index)]; }

    int add(const juce::File& file, int root) {
        SampleFolder f;
        f.path = fromJuce(file.getFullPathName());
        f.name = fromJuce(file.getFileName());
        if (f.name.empty()) f.name = f.path;            // the root of a drive
        f.root = root;
        f.time = file.getLastModificationTime().toMilliseconds();
        const auto& top = root < static_cast<int>(set_.folders.size()) ? set_.folders[static_cast<std::size_t>(root)] : f;
        f.below = f.name;
        if (&top != &f && f.path.size() > top.path.size()) f.below = top.name + f.path.substr(top.path.size());
        std::transform(f.below.begin(), f.below.end(), f.below.begin(), lower);
        set_.folders.push_back(std::move(f));
        return static_cast<int>(set_.folders.size()) - 1;
    }

    void readInto(int index, const juce::File& directory, int depth) {
        if (stop_ || depth > kDeepest) return;
        std::vector<juce::String> files;
        std::vector<juce::File> folders;
        for (const auto& entry : juce::RangedDirectoryIterator(directory, false, "*", juce::File::findFilesAndDirectories)) {
            if (stop_) return;
            if (entry.isHidden()) continue;
            const auto file = entry.getFile();
            if (!entry.isDirectory()) {
                if (extensions_.contains(file.getFileExtension(), true)) files.push_back(file.getFileName());
            } else if (!host::leadsInCircles(file)) {
                folders.push_back(file);
            }
        }
        std::sort(files.begin(), files.end(), [](const juce::String& a, const juce::String& b) { return a.compareNatural(b) < 0; });
        std::sort(folders.begin(), folders.end(), [](const juce::File& a, const juce::File& b) { return a.getFileName().compareNatural(b.getFileName()) < 0; });

        folder(index).firstFile = static_cast<int>(set_.files.size());
        for (const auto& name : files) {
            if (static_cast<int>(set_.files.size()) >= kMostFiles) break;
            SampleFile f;
            f.name = fromJuce(name);
            f.folder = index;
            f.letters = lettersOf(f.name);
            f.instrument = isInstrumentFile(f.name);
            set_.hasInstruments |= f.instrument;
            set_.files.push_back(std::move(f));
            ++folder(index).fileCount;
        }
        found_ = static_cast<int>(set_.files.size());
        publishNowAndThen();
        const int root = folder(index).root;
        for (const auto& f : folders) {
            if (stop_ || static_cast<int>(set_.files.size()) >= kMostFiles) return;
            const int inside = add(f, root);
            folder(index).folders.push_back(inside);
            readInto(inside, f, depth + 1);
        }
    }

    // A first look at a large library takes a while: show what is there already.
    void publishNowAndThen() {
        const auto now = juce::Time::getMillisecondCounter();
        if (now - published_ < static_cast<juce::uint32>(kPublishMs)) return;
        published_ = now;
        publish_(finished());
    }

    const std::atomic<bool>& stop_;
    std::atomic<int>& found_;
    std::function<void(SampleSetPtr)> publish_;
    juce::StringArray extensions_;
    juce::uint32 published_ = juce::Time::getMillisecondCounter();
    SampleSet set_;
};

SampleFacts lookInto(const std::string& path) {
    SampleFacts facts;
    const juce::File file(toJuce(path));
    if (isInstrumentFile(path)) {
        facts.missing = !file.existsAsFile();
        if (facts.missing) return facts;
        if (file.hasFileExtension("sf2")) {
            const auto programs = listSoundFontPresets(path);
            if (!programs || programs->empty()) facts.broken = true;
            else {
                facts.bank = programs->front().bank;
                facts.program = programs->front().program;
            }
        } else if (file.hasFileExtension("vstpreset")) {
            juce::FileInputStream in(file);
            char header[4]{};
            facts.broken = file.getSize() < 48 || file.getSize() > (32 << 20) || in.read(header, 4) != 4 || std::memcmp(header, "VST3", 4) != 0;
        }
        return facts;
    }
    if (isMidiFile(path)) {
        facts.midi = true;
        juce::MemoryBlock bytes;
        if (file.getSize() > kLargestMidi || !file.loadFileAsData(bytes)) {
            facts.broken = true;
            return facts;
        }
        const auto midi = midiFileFromBytes({static_cast<const char*>(bytes.getData()), bytes.getSize()});
        facts.broken = !midi;
        if (!midi) return facts;
        Tick end = 0;
        for (const auto& part : midi->parts)
            for (const auto& note : part.notes) end = std::max(end, note.end());
        facts.channels = static_cast<int>(midi->parts.size());
        facts.bpm = midi->tempo.empty() ? 120.0 : midi->tempo.front().bpm;
        facts.seconds = TempoMap(midi->tempo.empty() ? std::vector<TempoPoint>{TempoPoint{}} : midi->tempo, midi->meters.empty() ? std::vector<Meter>{Meter{}} : midi->meters).ticksToSeconds(static_cast<double>(end));
        return facts;
    }
    const auto reader = engine::openAudioFile(file);
    if (reader == nullptr || reader->sampleRate <= 0.0) {
        facts.broken = true;
        return facts;
    }
    facts.sampleRate = reader->sampleRate;
    facts.seconds = static_cast<double>(reader->lengthInSamples) / reader->sampleRate;
    facts.channels = static_cast<int>(reader->numChannels);
    facts.bpm = engine::loopTempo(*reader, file.getFileNameWithoutExtension(), nullptr);
    return facts;
}

// ---------------------------------------------------------------------------------------- search
struct Term {
    std::u32string text;
    std::string utf8;
    std::uint64_t letters;
};

// How well a file fits, 0 = not at all. What is in the name counts more than what is in the names of its folders;
// a name that only has the letters in the right order comes last.
float rate(const SampleFile& file, const SampleFolder& folder, const std::vector<Term>& terms, int& guesses) {
    float score = 0.0f;
    for (const auto& term : terms) {
        if (const auto at = findIn(file.name, term.utf8); at != std::string_view::npos) {
            score += startsWord(file.name, at) ? 12.0f : 9.0f;
            continue;
        }
        if (folder.below.find(term.utf8) != std::string::npos) {
            score += 6.0f;
            continue;
        }
        if ((file.letters & term.letters) != term.letters || guesses <= 0) return 0.0f;
        --guesses;
        const float found = SearchText(file.name).match(term.text);
        if (found <= 0.0f) return 0.0f;
        score += found * 0.6f;
    }
    // Of equally good names the shorter one is meant.
    return score - std::min(1.0f, static_cast<float>(file.name.size()) * 0.01f);
}

}  // namespace

bool isMidiFile(const std::string& path) {
    const auto dot = path.rfind('.');
    if (dot == std::string::npos) return false;
    std::string end = path.substr(dot);
    std::transform(end.begin(), end.end(), end.begin(), lower);
    return end == ".mid" || end == ".midi";
}

const SampleFolder* SampleSet::find(const std::string& path) const {
    const auto it = places.find(path);
    return it == places.end() ? nullptr : &folders[static_cast<std::size_t>(it->second)];
}

std::string SampleSet::pathOf(const SampleFile& file) const {
    static const std::string separator = fromJuce(juce::File::getSeparatorString());
    const std::string& folder = folders[static_cast<std::size_t>(file.folder)].path;
    return !folder.empty() && folder.back() == separator.front() ? folder + file.name : folder + separator + file.name;
}

// ----------------------------------------------------------------------------------------- folders
SampleIndex::SampleIndex(UiContext& context) : ui_(context) {
    settingsChanged_ = ui_.session.settings().changed.connect([this](const std::string& key) { if (key == kSetting) refresh(); });
}

SampleIndex::~SampleIndex() {
    stopTimer();
    if (reading_ != nullptr) reading_->stop = true;
    cancelSearch();
}

std::vector<juce::File> SampleIndex::roots() const {
    std::vector<juce::File> out;
    for (const auto& path : ui_.session.settings().get<std::vector<std::string>>(kSetting, {}))
        if (juce::File::isAbsolutePath(toJuce(path))) out.emplace_back(toJuce(path));
    return out;
}

void SampleIndex::refresh() {
    if (reading_ != nullptr) reading_->stop = true;
    auto reading = reading_ = std::make_shared<Reading>();
    const auto result = std::make_shared<SampleSetPtr>();
    disk_.run([this, reading, result, folders = roots(), alive = std::weak_ptr<int>(alive_)] {
        FolderReader reader(reading->stop, reading->found, [this, reading, alive](SampleSetPtr part) {
            juce::MessageManager::callAsync([this, reading, alive, part = std::move(part)] {
                if (!alive.expired()) take(reading, part, false);
            });
        });
        for (const auto& f : folders) reader.read(f);
        *result = reader.finished();
    }, [this, reading, result] { take(reading, *result, true); }, true);
    changed();
}

void SampleIndex::take(const std::shared_ptr<Reading>& from, SampleSetPtr set, bool last) {
    if (from != reading_) return;                   // something newer is on its way
    // While folders are read again the old state is more complete than the first parts of the new one.
    if (last || set->files.size() >= set_->files.size()) set_ = std::move(set);
    if (last) {
        reading_.reset();
        ++state_;
    }
    changed();
}

void SampleIndex::setWatching(bool on) {
    if (on == isTimerRunning()) return;
    if (on) startTimer(kWatchMs);
    else stopTimer();
}

void SampleIndex::timerCallback() {
    if (reading_ != nullptr || checking_ || set_->roots.empty()) return;
    checking_ = true;
    const auto differs = std::make_shared<bool>(false);
    disk_.run([set = set_, differs] {
        int left = kMostWatched;
        for (const auto& f : set->folders) {
            if (--left < 0) return;
            const juce::File folder(toJuce(f.path));
            if (folder.isDirectory() == !f.missing && (f.missing || folder.getLastModificationTime().toMilliseconds() == f.time)) continue;
            *differs = true;
            return;
        }
    }, [this, differs] {
        checking_ = false;
        if (*differs && reading_ == nullptr) refresh();
    });
}

// ------------------------------------------------------------------------------------------- facts
const SampleFacts* SampleIndex::facts(const std::string& path) {
    Known& known = facts_[path];
    if (!known.asked && (!known.there || known.state != state_)) {
        known.asked = true;
        wanted_.push_back(path);
        if (wanted_.size() > kMostWaiting) {            // scrolled past long ago
            facts_[wanted_.front()].asked = false;
            wanted_.erase(wanted_.begin());
        }
        readFacts();
    }
    return known.there ? &known.facts : nullptr;
}

void SampleIndex::readFacts() {
    if (readingFacts_ || wanted_.empty()) return;
    readingFacts_ = true;
    const std::size_t n = std::min(kFactsAtOnce, wanted_.size());
    using Batch = std::vector<std::pair<std::string, SampleFacts>>;
    const auto batch = std::make_shared<Batch>();
    for (std::size_t i = 0; i < n; ++i) {
        batch->emplace_back(std::move(wanted_.back()), SampleFacts{});
        wanted_.pop_back();
    }
    quick_.run([batch] {
        for (auto& [path, facts] : *batch) facts = lookInto(path);
    }, [this, batch, state = state_] {
        readingFacts_ = false;
        for (auto& [path, facts] : *batch) facts_[path] = {facts, true, false, state};
        readFacts();
        factsArrived();
    });
}

// ------------------------------------------------------------------------------------------ search
void SampleIndex::search(const std::string& typed, int most, std::function<void(std::vector<SampleHit>, int)> done) {
    const int number = ++*searches_;
    std::vector<Term> terms;
    for (auto& t : searchTerms(typed)) {
        std::string utf8 = utf8Of(t);
        const auto letters = lettersNeeded(utf8);
        terms.push_back({std::move(t), std::move(utf8), letters});
    }
    struct Answer { std::vector<SampleHit> hits; int total = 0; };
    const auto answer = std::make_shared<Answer>();
    quick_.run([set = set_, terms = std::move(terms), most, answer, number, searches = searches_] {
        if (terms.empty()) return;
        std::vector<std::pair<float, int>> found;
        int guesses = 30'000;
        for (std::size_t i = 0; i < set->files.size(); ++i) {
            if ((i & 1023) == 0 && *searches != number) return;
            const auto& file = set->files[i];
            if (file.instrument) continue;      // Finder searches these with library_search
            if (const float score = rate(file, set->folders[static_cast<std::size_t>(file.folder)], terms, guesses); score > 0.0f) found.emplace_back(score, static_cast<int>(i));
        }
        answer->total = static_cast<int>(found.size());
        const auto end = found.begin() + std::min<std::ptrdiff_t>(most, static_cast<std::ptrdiff_t>(found.size()));
        std::partial_sort(found.begin(), end, found.end(), [](const auto& a, const auto& b) { return a.first != b.first ? a.first > b.first : a.second < b.second; });
        for (auto it = found.begin(); it != end; ++it) {
            const auto& file = set->files[static_cast<std::size_t>(it->second)];
            SampleHit hit{set->pathOf(file), file.name, set->folders[static_cast<std::size_t>(file.folder)].name, it->first, {}};
            const SearchText name(file.name);
            for (const auto& term : terms) {
                std::vector<bool> used;
                if (name.match(term.text, &used) <= 0.0f) continue;
                hit.used.resize(used.size(), false);
                for (std::size_t k = 0; k < used.size(); ++k)
                    if (used[k]) hit.used[k] = true;
            }
            answer->hits.push_back(std::move(hit));
        }
    }, [answer, number, searches = searches_, done = std::move(done)] {
        if (*searches == number) done(std::move(answer->hits), answer->total);
    }, true);
}

}  // namespace bitlody::ui::browser
