#pragma once
// The tools of the piano roll: which clip, pencil and friends, grid, scale, transformations, generators, and what is
// shown. The dock can put it next to its tabs (DockTools), otherwise it is the first row of the panel.
//
// Where there is not enough room the pencil and its friends share one button, and what is needed less often goes into
// the menu of the last one.
#include "core/Signal.h"
#include "ui/View.h"
#include "ui/controls/Controls.h"
#include "ui/pianoroll/Menus.h"
#include "ui/pianoroll/ProposalBar.h"
#include "ui/pianoroll/Roll.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::roll {

class LaneStack;
class RollRuler;

class RollToolbar final : public View {
public:
    static constexpr int kHeight = 36;

    RollToolbar(UiContext& context, Roll& roll, RollMenus& menus, LaneStack& lanes, RollRuler& ruler);
    ~RollToolbar() override;

    std::function<void()> onLayout;                             // rows of the panel were switched on or off
    ProposalBar& proposal() noexcept { return *proposal_; }
    MenuItem chordNames();                                      // the switch for the names above the notes

    void refresh();                                             // after a change of the song, the editor state or the view
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { layOut(); }

private:
    class GridChip;
    struct Part {
        Control* view;
        int width;
        int gap;                                                // before it
        int rank;                                               // the higher, the sooner it goes into the menu
    };
    void addTips();                                             // with the keys, which the user can change
    void layOut();
    int chipWidth(const std::string& text, int least, int most) const;
    std::string gridText() const;
    std::vector<MenuItem> clipMenuItems();
    std::vector<MenuItem> moreItems();
    void stepGrid(int steps);                                   // to finer or coarser ones
    IconButton& toggle(const char* name, const char* icon, std::function<void(bool)> act);

    Roll& roll_;
    RollMenus& menus_;
    LaneStack& lanes_;
    RollRuler& ruler_;
    std::unique_ptr<Dropdown> clip_, scale_;
    std::unique_ptr<GridChip> grid_;
    std::unique_ptr<Segmented> tools_;
    std::unique_ptr<IconButton> toolMenu_, transform_, chords_, generate_, more_;
    std::vector<std::unique_ptr<IconButton>> toggles_;
    IconButton *audition_ = nullptr, *others_ = nullptr, *follow_ = nullptr, *bottom_ = nullptr;
    std::unique_ptr<ProposalBar> proposal_;
    std::vector<Control*> all_;                                 // from left to right
    std::vector<Part> parts_;
    std::vector<Control*> hidden_;
    bool chinese_ = true;
    std::string gridText_;
    Connection keysChanged_;
};

}  // namespace bitlody::ui::roll
