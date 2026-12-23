#pragma once
// What a song without tracks shows instead of the timeline: three ways to begin. Sounds and instruments can be
// dropped anywhere on it.
#include "ui/Overlay.h"
#include "ui/View.h"
#include "ui/controls/Button.h"

#include <functional>
#include <string>

namespace bitlody::ui::arrange {

class EmptySong final : public View, public DropTarget {
public:
    explicit EmptySong(UiContext& context);

    std::function<void()> onPress;                  // the user works here: the panel gets the keyboard

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    std::string hintText() override;
    void mouseDown(const juce::MouseEvent& e) override;

    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override;
    void drop(const DragItem& item, float x, float y) override;

private:
    struct Layout { float picture, title, text, buttons; bool showsPicture; };
    Layout layout() const;
    Button add_, import_, ask_;
    bool chinese_ = true, asks_ = false;
    bool dropping_ = false;
    Spring light_{0.0f, 0.12f};
};

}  // namespace bitlody::ui::arrange
