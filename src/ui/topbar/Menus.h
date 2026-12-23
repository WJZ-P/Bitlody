#pragma once
// The menu bar: File, Edit, Add, View, Tools, Help. Every item runs a command or does what a shortcut does, and
// shows the key from the same table; none of the keys is written down here.
#include "ui/controls/Control.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/topbar/SongState.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::topbar {

// The fixed grids: the id of the shortcut, and how many of them make a whole note.
struct GridKey { const char* id; int division; };
inline constexpr GridKey kGridKeys[] = {{"grid.1", 1}, {"grid.2", 2}, {"grid.4", 4}, {"grid.8", 8}, {"grid.16", 16}, {"grid.32", 32}, {"grid.64", 64}};

class MenuTitle final : public Control, public MenuBarTitle {
public:
    MenuTitle(UiContext& context, Caption text, std::function<std::vector<MenuItem>()> items);
    void openMenu() override;
    float textWidth() const;

    void draw(Canvas& c) override;
    void mouseDown(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    const Caption text_;
    const std::function<std::vector<MenuItem>()> items_;     // asked every time it opens
};

class MenuBar final : public View {
public:
    // `bar` can do what neither a command nor the panel with the keyboard can, such as typing the tempo.
    MenuBar(UiContext& context, SongState& state, ShortcutTarget& bar);

    int widthWith(int gap) const;                            // units between two titles
    void setGap(int gap);
    void resized() override;

    // ---- What is in them; also used by tests
    std::vector<MenuItem> fileItems();
    std::vector<MenuItem> editItems();
    std::vector<MenuItem> addItems();
    std::vector<MenuItem> viewItems();
    std::vector<MenuItem> toolItems();
    std::vector<MenuItem> helpItems();

    std::function<void()> onHistory, onExportMidi;

private:
    MenuItem key(const char* id, std::string icon = {}, bool checked = false);
    MenuItem windowItem(const char* en, const char* zh, std::string icon, const std::function<void()>& action);
    std::vector<MenuItem> recentItems();
    std::vector<MenuItem> gridItems();
    std::vector<MenuItem> appearanceItems();
    void openRecent(const juce::File& file);
    void showSongInfo();
    SongState& state_;
    ShortcutTarget& bar_;
    std::vector<std::unique_ptr<MenuTitle>> titles_;
    int gap_ = 15;
};

}  // namespace bitlody::ui::topbar
