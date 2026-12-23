#pragma once
// The whole song as a small map, with a frame around the part that the timeline shows. Drag the frame to go
// somewhere else, drag its ends to zoom, click beside it to jump there, double-click to see everything.
#include "ui/DragGesture.h"
#include "ui/View.h"
#include "ui/arrange/Stage.h"

#include <cstdint>
#include <vector>

namespace bitlody::ui::arrange {

class Overview final : public View {
public:
    Overview(UiContext& context, Stage& stage);

    void draw(Canvas& c) override;
    void tick(double dt) override;
    std::string hintText() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    enum class Part { beside, frame, start, end };
    struct Block { float x, y, w, h; int color; };
    double length() const noexcept;                         // of the song on the map, in ticks
    float xOf(double tick) const noexcept;
    double tickAt(float x) const noexcept;
    RectF frame() const noexcept;
    Part partAt(float x) const noexcept;
    void collect();                                         // one block for all clips that touch at this size

    Stage& stage_;
    DragGesture drag_;
    Part part_ = Part::frame;
    bool held_ = false;
    double start_ = 0.0, span_ = 0.0;                       // of the view, when the button went down
    std::vector<Block> blocks_;
    std::uint64_t version_ = 0;
    float width_ = 0.0f, height_ = 0.0f;
    double length_ = 0.0;
    Spring hover_{0.0f, 0.09f};
};

}  // namespace bitlody::ui::arrange
