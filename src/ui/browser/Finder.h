#pragma once
// The search over everything in the browser at once: sounds, effects, plug-ins, sample files and what is in the song,
// in both languages and by pinyin. Everything but the sample files answers at once; those follow a moment later.
#include "ui/browser/Catalogue.h"
#include "ui/browser/Favourites.h"
#include "ui/browser/SampleIndex.h"
#include "ui/overlay/Search.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <unordered_map>
#include <vector>

namespace bitlody::ui::browser {

class Finder {
public:
    enum class Group { sounds, effects, plugins, samples, song };
    static constexpr std::size_t kGroups = 5;

    Finder(UiContext& context, Catalogue& catalogue, SampleIndex& samples, const Favourites& favourites);

    // `first`: this group is shown before the others, because the user came from its tab.
    void search(const std::string& typed, Group first);
    void clear();
    bool isActive() const noexcept { return !terms_.empty(); }
    bool isWaiting() const noexcept { return waiting_; }            // for the sample files
    void showAll(const std::string& key);                           // the row "120 more" of a group was clicked
    void contentChanged() { stale_ = true; }                        // presets, plug-ins, the song or the language
    void samplesChanged() { if (isActive()) askSamples(); }         // files have been found or have gone

    std::vector<TreeItem> rows() const;                             // headings and hits
    std::unordered_map<std::string, std::vector<bool>> matches() const;     // characters that were typed, by key
    int count() const noexcept;
    std::string first() const;                                      // key of the first hit, empty when there is none

    std::function<void()> onSamples;                                // the sample files have arrived

    static constexpr const char* kMore = "group:more:";

private:
    struct Candidate {
        std::string key, alias;                                     // alias: its name in the other language
        ListRow row;
        SearchText title, other, words;
        std::uint64_t letters = 0;
        Group group = Group::sounds;
        float bonus = 0.0f;                                         // the device itself comes before its presets
    };
    struct Hit { std::string key; ListRow row; std::vector<bool> used; float score = 0.0f; };
    struct Found { std::vector<Hit> hits; int total = 0; bool open = false; };

    void collect();
    void add(std::string key, ListRow row, const std::string& other, const std::string& words, Group group, float bonus);
    void askSamples();
    std::array<Group, kGroups> order() const;
    Found& of(Group g) { return found_[static_cast<std::size_t>(g)]; }
    const Found& of(Group g) const { return found_[static_cast<std::size_t>(g)]; }

    UiContext& ui_;
    Catalogue& catalogue_;
    SampleIndex& samples_;
    const Favourites& favourites_;
    std::vector<Candidate> candidates_;
    std::array<Found, kGroups> found_;
    std::vector<std::u32string> terms_;
    std::string typed_;
    Group first_ = Group::sounds;
    bool stale_ = true, waiting_ = false;
};

}  // namespace bitlody::ui::browser
