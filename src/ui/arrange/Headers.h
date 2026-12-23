#pragma once
// The column to the left of the timeline: a header for every row that can be seen. The list makes the headers when
// their rows come into view, puts them where their rows are, and does what concerns more than one of them: selecting,
// changing the order, heights, and drops between tracks.
#include "ui/DragGesture.h"
#include "ui/Overlay.h"
#include "ui/View.h"
#include "ui/arrange/Stage.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace bitlody::ui::arrange {

class HeaderList;

// The header of one row.
class RowHeader : public View {
public:
    RowHeader(UiContext& context, HeaderList& list, Stage& stage, const Row& row);

    const Row& row() const noexcept { return row_; }
    TrackId trackId() const noexcept { return row_.track; }
    LaneId laneId() const noexcept { return row_.lane; }

    virtual void follow(const Row& row);                    // the row as it is now
    virtual bool rename() { return false; }                 // types the name in the header. False: this one has none
    virtual bool isTyping() const { return false; }

    void mouseMove(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void modifierKeysChanged(const juce::ModifierKeys& mods) override;

    // A plain press on the header itself, at a local position. True: done, it is no selection and no drag.
    virtual bool pressedAt(float /*x*/, float /*y*/, const juce::MouseEvent& /*e*/) { return false; }
    virtual void doubleClickedAt(float /*x*/, float /*y*/) {}

protected:
    float left() const noexcept { return 6.0f + 10.0f * static_cast<float>(row_.depth); }      // members of a group are indented
    RectF box() const noexcept { return {left(), 1.0f, size::headers - 6.0f - left(), area().h - 2.0f}; }
    void drawRails(Canvas& c);                              // the lines that show which group this belongs to
    friend class HeaderList;

    HeaderList& list_;
    Stage& stage_;
    Row row_;
    std::uint64_t seen_ = 0;                                // the last time its row was on show, see placeHeaders()
};

class HeaderList final : public View, public DropTarget {
public:
    HeaderList(UiContext& context, Stage& stage);
    ~HeaderList() override;

    // ---- Told to the panel around it
    std::function<void()> onPress;                          // the user works here: the panel gets the keyboard
    std::function<void(TrackId track, LaneId lane, float x, float y)> onMenu;       // both empty: below the tracks
    std::function<void()> onAddTrack;                       // double click below the tracks
    std::function<void(TrackId track, LaneId lane)> onChooseParam;                  // another parameter for a lane

    void rename(TrackId track);                             // scrolls there and types its name
    void songLoaded();
    bool isBusy() const noexcept { return mode_ != Mode::none || !swept_.empty(); }
    bool cancelDrag();                                      // false: there is none
    RectF areaOf(const Row& row) const noexcept { return {0.0f, stage_.yOf(row), area().w, row.height}; }

    // ---- For the headers. Positions are those of the list.
    void press(RowHeader& header, const juce::MouseEvent& e);
    void drag(const juce::MouseEvent& e);
    void release(const juce::MouseEvent& e);
    void changeModifiers(const juce::ModifierKeys& mods);
    bool isEdge(float y) const;                             // the lower edge of a row, which changes its height
    std::vector<TrackId> meant(TrackId track) const;        // the whole selection when the track is part of it

    enum class Flag { heard, solo, armed };                 // the light, S and R
    void setFlag(TrackId track, Flag flag, bool on, juce::ModifierKeys mods);
    void sweepFlag(TrackId from, Flag flag, float y);       // the mouse goes on over other headers with the button held
    void endSweep() { swept_.clear(); }
    void showLanes(TrackId track, bool on);

    void draw(Canvas& c) override;
    void tick(double dt) override;
    std::string hintText() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

    // ---- DropTarget
    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override;
    void drop(const DragItem& item, float x, float y) override;

private:
    enum class Mode { none, pressed, menu, resize, reorder };
    struct Place {                                          // where moved tracks go
        int index = 0;                                      // in Project::tracks
        TrackId parent;
        float y = 0.0f;                                     // of the line, in the content
        int depth = 0;
        bool into = false;                                  // onto a group: no line, the group lights up
    };
    static std::uint64_t key(const Row& row) noexcept { return row.lane ? (std::uint64_t{1} << 32) | row.lane.value : row.track.value; }
    const Row* edgeAt(float y) const;
    void placeHeaders();
    void scrollAtEdges(double dt);

    void beginResize(const Row& row);
    void resizeTo(float dy, juce::ModifierKeys mods);
    void resetHeight(const Row& row, bool all);
    void beginReorder();
    void reorderTo(float y, juce::ModifierKeys mods);
    void finishReorder();
    std::optional<Place> placeAt(float y, bool returns) const;
    std::optional<Place> dropPlaceAt(const DragItem& item, float y) const;
    float bottomOf(int from, int to) const;                 // of the rows that belong to the tracks [from, to), in the content
    void stop();                                            // whatever goes on is over

    Stage& stage_;
    std::unordered_map<std::uint64_t, std::unique_ptr<RowHeader>> headers_;
    std::uint64_t round_ = 0;                               // counts placeHeaders()
    TrackId renaming_;                                      // waits for its header

    Mode mode_ = Mode::none;
    DragGesture drag_;
    EdgeScroll edge_;
    juce::Component::SafePointer<juce::Component> source_;  // holds the mouse
    TrackId track_;
    LaneId lane_;
    bool onEdge_ = false, wasSelected_ = false;
    float x_ = 0.0f, y_ = 0.0f;
    // resize
    float startHeight_ = 0.0f;
    std::vector<std::pair<TrackId, int>> heights_;          // as they were, for Esc
    // reorder
    std::vector<TrackId> moving_;
    std::unordered_set<TrackId> along_;                     // these and the members of moved groups
    std::optional<Place> place_;
    float grabbedY_ = 0.0f;                                 // where in the content the drag began
    bool copies_ = false;
    Spring below_{0.0f, 0.10f};                             // the pointer is over the empty space below the tracks

    std::vector<TrackId> swept_;                            // of a sweep over lights or letters
    TrackId dropOn_;                                        // something would land on this header
    std::optional<Place> dropPlace_;                        // or between two of them
};

}  // namespace bitlody::ui::arrange
