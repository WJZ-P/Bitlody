#pragma once
// What can be done with the things in the browser: put them into the song, drag them out, and their context menu.
// Everything ends in commands or in the shared functions of ui/song, so it does the same as elsewhere.
#include "ui/browser/Shelves.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::browser {

class Actions {
public:
    Actions(UiContext& context, Shelves& shelves) : ui_(context), shelves_(shelves) {}

    // Set by the browser.
    std::function<void(const Entry&)> listen;               // play or stop
    std::function<bool(const Entry&)> isPlaying;
    std::function<void()> addFolder;                        // asks for it

    bool canLoad(const Entry& entry) const;
    // Double click and Enter: a sample goes to the playhead of the selected audio track, an instrument to the selected
    // instrument track, an effect to the end of the chain. When the selected track cannot take it, a new one is made.
    void load(const Entry& entry);

    std::optional<DragItem> drag(const std::vector<Entry>& entries);        // files can be dragged together, others one by one
    std::vector<MenuItem> menu(const std::vector<Entry>& entries);

    // The Delete key: takes a folder out of the library, a star off, or deletes an own preset or unused audio.
    bool canRemove(const Entry& entry) const;
    std::string removeText(const Entry& entry) const;
    void remove(const std::vector<Entry>& entries);
    void removeUnused();                                    // all audio files of the song that nothing uses
    void copy(const std::vector<Entry>& entries);           // names or paths, to the clipboard
    void rename(const Entry& entry);
    void rescanPlugins();

private:
    enum class Where { best, newTrack, master };
    void put(const Entry& entry, Where where);
    void putAll(const std::vector<Entry>& entries, Where where);
    void playWithSampler(const Entry& entry);
    void useInstrument(const Entry& entry);
    void linkRack(const Entry& entry, DeviceId device);
    void removeMedia(const std::vector<MediaId>& media);
    void showInSong(ClipId clip);
    Tick playhead() const;
    void addPlacing(const Entry& entry, const std::vector<Entry>& entries, std::vector<MenuItem>& items);   // the ways into the song
    void addClip(const Entry& entry, std::vector<MenuItem>& items);
    void addKeeping(const Entry& entry, const std::vector<Entry>& entries, std::vector<MenuItem>& items);   // favourites, files

    // Menus, messages and dialogs belong to the window and can outlive the browser.
    template <class F>
    std::function<void()> safely(F action) {
        return [alive = std::weak_ptr<int>(alive_), action = std::move(action)] { if (!alive.expired()) action(); };
    }

    UiContext& ui_;
    Shelves& shelves_;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
};

}  // namespace bitlody::ui::browser
