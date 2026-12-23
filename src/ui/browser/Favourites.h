#pragma once
// What the user has marked with a star, and what was used last. Both are lists of keys (Entry.h) in the settings,
// "library.favourites" and "library.recent". Plug-ins are the exception: the plug-in catalog knows its favourites
// itself, because commands and AIs see them as well.
#include "core/Signal.h"
#include "ui/UiContext.h"
#include "ui/browser/Entry.h"

#include <functional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::ui::browser {

class Favourites {
public:
    static constexpr const char *kStars = "library.favourites", *kRecent = "library.recent";
    static constexpr std::size_t kMostRecent = 12;

    explicit Favourites(UiContext& context);

    static bool canHold(Entry::Kind kind) noexcept;                 // things of the song belong to the song
    bool contains(std::string_view key) const { return all_.find(bareKey(key)) != all_.end(); }
    void set(const Entry& entry, bool on);
    void toggle(const Entry& entry) { set(entry, !contains(entry.key())); }

    const std::vector<std::string>& stars() const noexcept { return stars_; }       // the newest last, without plug-ins
    const std::vector<std::string>& recent() const noexcept { return recent_; }     // the newest first
    void used(const Entry& entry);                                  // it went into the song
    void clearRecent();

    Signal<> changed;

private:
    void read();
    UiContext& ui_;
    std::vector<std::string> stars_, recent_;
    std::set<std::string, std::less<>> all_;                        // stars and favourite plug-ins
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui::browser
