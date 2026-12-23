#pragma once
// The strip above the timeline: tools, the grid, automation and follow, the map of the song and the zoom.
#include "core/Signal.h"
#include "ui/View.h"
#include "ui/arrange/Overview.h"
#include "ui/arrange/Stage.h"
#include "ui/controls/Button.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Value.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::arrange {

// The menu of the grid; the magnet in front of the text switches snapping without opening it.
class GridChip final : public Dropdown {
public:
    explicit GridChip(UiContext& context);
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    std::function<void(int steps)> onStep;              // Alt and the wheel: coarser or finer
    std::function<void()> onMagnet;
};

class Toolbar final : public View {
public:
    Toolbar(UiContext& context, Stage& stage);

    std::function<void(double factor)> onZoom;          // > 1: closer
    // Does what a shortcut does, here and not in the panel that has the keyboard at the moment.
    std::function<void(const std::string& id)> onAction;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;

private:
    std::vector<MenuItem> gridMenu();
    void stepGrid(int steps);
    void act(const std::string& id) { if (onAction) onAction(id); }
    void writeTips();                                   // with the keys that are set at the moment
    void showState();                                   // what the editor says
    float titleWidth() const;
    struct Range { double widest, closest; };           // units per beat: from the whole song to as close as it gets
    Range zoomRange() const;

    Stage& stage_;
    Segmented tools_;
    GridChip grid_;
    IconButton automation_, follow_;
    Overview overview_;
    IconButton zoomOut_, zoomIn_;
    Slider zoom_;
    Caption gridText_;
    bool chinese_ = true, compact_ = false, hasTips_ = false;
    Connection keysChanged_;
};

}  // namespace bitlody::ui::arrange
