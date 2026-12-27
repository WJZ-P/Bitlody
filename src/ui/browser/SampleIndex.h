#pragma once
// The audio, MIDI and instrument files in the sample folders (setting "library.folders"). Everything that touches the
// disk happens in the background, so a slow drive or a hundred thousand files never hold up the window. Folders are
// read again when something in them has changed.
#include "core/Signal.h"
#include "ui/UiContext.h"
#include "ui/browser/Worker.h"

#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bitlody::ui::browser {

struct SampleFile {
    std::string name;
    int folder = 0;
    std::uint64_t letters = 0;              // which ones the name has, to pass over most files in a search
    bool instrument = false;
};

struct SampleFolder {
    std::string path, name;
    std::vector<int> folders;               // those in it that hold files
    int firstFile = 0, fileCount = 0;       // its own files, in the list of all files
    int total = 0;                          // files in it and below
    int root = 0;
    std::string below;                      // path from the root on, in lower case
    juce::int64 time = 0;                   // when something in it changed last
    bool missing = false;                   // a folder of the user that is not there now, such as a disk that was unplugged
};

// Immutable once it is shared.
struct SampleSet {
    std::vector<SampleFolder> folders;
    std::vector<SampleFile> files;
    std::vector<int> roots;                 // the folders the user has chosen
    bool hasInstruments = false;
    std::unordered_map<std::string, int> places;    // path -> folder

    const SampleFolder* find(const std::string& path) const;
    std::string pathOf(const SampleFile& file) const;
};
using SampleSetPtr = std::shared_ptr<const SampleSet>;

// What is known about a file after a look into it.
struct SampleFacts {
    double seconds = 0.0, sampleRate = 0.0;
    double bpm = 0.0;                       // of a loop, 0 = unknown
    int channels = 0;
    bool midi = false, broken = false;
    bool missing = false;
    int bank = 0, program = 0;              // first program in a SoundFont
};

struct SampleHit {
    std::string path, name, folder;         // folder: the name of the one it is in
    float score = 0.0f;
    std::vector<bool> used;                 // characters of the name that were typed
};

bool isMidiFile(const std::string& path);

class SampleIndex final : private juce::Timer {
public:
    static constexpr const char* kSetting = "library.folders";

    explicit SampleIndex(UiContext& context);
    ~SampleIndex() override;

    const SampleSet& set() const noexcept { return *set_; }
    std::vector<juce::File> roots() const;  // as the settings have them
    void refresh();                         // reads everything again; what is known stays until the new state is there
    void setWatching(bool on);              // looks for changes every few seconds
    bool isReading() const noexcept { return reading_ != nullptr; }
    int found() const noexcept { return reading_ != nullptr ? reading_->found.load() : static_cast<int>(set_->files.size()); }
    Signal<> changed;                       // set() or isReading()

    // Null when it is not known yet. Then it is read, and `factsArrived` tells when it is there.
    const SampleFacts* facts(const std::string& path);
    Signal<> factsArrived;

    // The best `most` files, and how many there are. A new search ends the one before: then its `done` is not called.
    void search(const std::string& typed, int most, std::function<void(std::vector<SampleHit> hits, int total)> done);
    void cancelSearch() { ++*searches_; }

private:
    struct Reading { std::atomic<bool> stop{false}; std::atomic<int> found{0}; };
    struct Known { SampleFacts facts; bool there = false, asked = false; int state = 0; };
    void timerCallback() override;
    void take(const std::shared_ptr<Reading>& from, SampleSetPtr set, bool last);
    void readFacts();

    UiContext& ui_;
    SampleSetPtr set_ = std::make_shared<const SampleSet>();
    std::shared_ptr<Reading> reading_;
    std::unordered_map<std::string, Known> facts_;
    std::vector<std::string> wanted_;       // the newest last: those are on the screen now
    bool readingFacts_ = false, checking_ = false;
    int state_ = 0;                         // counts the times the folders have changed: what was read before may be out of date
    std::shared_ptr<std::atomic<int>> searches_ = std::make_shared<std::atomic<int>>(0);
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    Connection settingsChanged_;
    Worker disk_{"Bitlody samples", 1}, quick_{"Bitlody sample search", 1};      // go first: their jobs use what is above
};

}  // namespace bitlody::ui::browser
