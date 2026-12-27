#pragma once
// The menus of the piano roll. Buttons of the tool bar and the right mouse button show them.
#include "ui/Overlay.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/pianoroll/NotePainter.h"
#include "ui/pianoroll/Roll.h"

#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::roll {

class LaneStack;

class RollMenus {
public:
    RollMenus(Roll& roll, ShortcutTarget& panel, LaneStack& lanes) : roll_(roll), panel_(panel), lanes_(lanes) {}

    using Items = std::vector<MenuItem>;
    // `owner`, `anchor`: where panels with settings open.
    Items context(View& owner, float x, float y, std::optional<NotePainter::Other> other);
    Items transform(View& owner, RectF anchor);
    Items chords();                             // shapes for the pencil
    Items generators();
    Items scale();
    Items grid();
    Items tools();
    Items ruler(Tick at);                       // at: where in the song it was clicked

    // An item for a shortcut of this panel. It works wherever the keyboard is.
    MenuItem mine(const std::string& id, std::string icon = {}) const;

private:
    Items jointActions();
    Items ask();                                // questions to the AI about the clip
    Roll& roll_;
    ShortcutTarget& panel_;
    LaneStack& lanes_;
};

// "A minor", "A 小调"
std::string keyName(const UiContext& ui, const Key& key);

}  // namespace bitlody::ui::roll
