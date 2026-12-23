#pragma once
// The cells of the step grid: every row a pad or a pitch, every column a step. A cell is lit when a note starts in it.
//
//   left click     a dark cell lights up at once and is heard; a lit one goes out when the button is let go
//   and drag       sideways lights up or clears the cells it passes, up and down changes the velocity of this step
//   right          clears, also while dragging and in all rows
//   Ctrl/Cmd+drag  selects; what is selected can be dragged to another place, with Alt it is copied
//   Alt+click      a lit step repeats twice, three times, four times, then once again
//   Alt+wheel, Ctrl/Cmd+Shift+drag     velocity
#include "ui/DragGesture.h"
#include "ui/View.h"
#include "ui/controls/Scroll.h"
#include "ui/stepgrid/StepModel.h"

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody { struct NoteChanges; }

namespace bitlody::ui::stepgrid {

struct Cell {
    int row = -1, column = -1;
    explicit operator bool() const noexcept { return row >= 0 && column >= 0; }
    friend bool operator==(Cell a, Cell b) noexcept { return a.row == b.row && a.column == b.column; }
    friend bool operator!=(Cell a, Cell b) noexcept { return !(a == b); }
};

class StepCells final : public View {
public:
    static constexpr float kPad = 6.0f;                 // room left and right of the cells for shadows and glows

    StepCells(UiContext& context, StepModel& model, Scroller& scroll);

    int rowHeight = 38;
    std::function<void(int by)> onTurn;                 // the wheel or a drag to the edge asks for another page
    std::function<void(int by)> onZoom;                 // 1: fewer columns on a page, -1: more

    RectF cellArea(int row, int column) const;          // as drawn, without the gaps between cells
    // What a change of the song did to the notes of this clip: new steps flash, removed ones crumble.
    void showChanges(const NoteChanges& changes, const StepLayout& before, bool undone);
    void clearEffects();                                // another clip is shown

    // ---- Keyboard
    Cell cursor{0, 0};
    bool showsCursor = false;
    void moveCursor(int rows, int columns);
    void toggle(Cell cell);
    void changeVelocity(Cell cell, int by);
    void letGo();                                       // the song was changed by somebody else: what was done so far stays
    bool cancelDrag();                                  // takes back what the mouse is doing; false: it does nothing

    std::string hintText() override;
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void modifierKeysChanged(const juce::ModifierKeys& mods) override;

private:
    // What the mouse is doing. press: on a lit step, and not yet clear whether it is a click or a drag.
    enum class Stroke { none, light, press, clear, erase, velocity, frame, move, repeat, pan };
    struct Column { Color face; float lamp; };          // of a dark cell; how much of the light of the playhead is there
    struct Frame;

    // ---- Drawing
    float scrolled() const;
    float rowTop(int row) const { return static_cast<float>(row * rowHeight) - scrolled(); }
    void drawRow(Canvas& c, int row, const Frame& frame);
    void drawDarkCells(Canvas& c, int row, const Frame& frame);
    void drawTails(Canvas& c, int row, const Frame& frame);
    void drawLitCells(Canvas& c, int row, const Frame& frame);
    void drawGhosts(Canvas& c, const Frame& frame);
    void drawEffects(Canvas& c, const Frame& frame);
    void drawSelectionFrame(Canvas& c);
    float lampAt(Cell cell) const noexcept;
    float hoverAt(Cell cell) const noexcept;

    // ---- Gestures
    Cell cellAt(float x, float y) const;
    const Step* stepAt(Cell cell) const { return model_.table().find(cell.row, cell.column); }
    void beginLeft(const juce::MouseEvent& e, Cell cell);
    void decide();                                      // the press has become a drag
    void follow();                                      // the pointer or the modifier keys moved during a drag
    void paintTo(Cell to, bool light);                  // along the row of the press
    void eraseTo(Cell to);
    void light(Cell cell);
    void clear(Cell cell);
    void beginVelocity(Cell cell);
    void dragVelocity();
    void beginMove(Cell cell);
    void dragMove();
    void dragFrame();
    void repeatMore(Cell cell);
    void finish();
    void end();                                         // of any gesture: also after cancelDrag()
    void hover(Cell cell);
    void showNumber(Cell cell, const std::string& text);
    void updateCursor(juce::ModifierKeys mods);

    // ---- Every frame
    void walk(double dt);                               // the light under the playhead
    void turnAtEdge(double dt);

    StepModel& model_;
    Scroller& scroll_;

    DragGesture drag_;
    Stroke stroke_ = Stroke::none;
    Cell from_, last_;                                  // of the press, and the last one that a stroke has reached
    int startVelocity_ = 100;
    std::vector<std::pair<std::uint32_t, int>> velocities_;     // notes that a velocity drag changes, as they were, sorted by id
    std::vector<NoteId> picked_;                        // selected before the frame was opened
    Cow<MidiContent> content_;                          // when a move began
    std::vector<Note> moved_;                           // the notes on their way, as they were
    std::vector<NoteId> copies_;                        // ids for them while they are copied
    double edge_ = 0.0;                                 // seconds that a drag has been resting at the edge
    double startScroll_ = 0.0;
    int startPage_ = 0;

    double numberUntil_ = 0.0, wheelUntil_ = 0.0;       // the bubble and the gesture of the wheel end then
    float notches_ = 0.0f, sideways_ = 0.0f, zoom_ = 0.0f;
    double turned_ = -1.0;

    std::vector<Column> columns_;                       // those on screen, made again for every picture

    // ---- Motion
    struct Hover { Cell cell; Spring glow{0.0f, 0.08f}; };
    std::array<Hover, 6> hovers_;                       // the pointer leaves a short trail
    Spring sink_{0.0f, 0.16f, 0.6f};
    struct Lamp { Cell cell; float light = 0.0f; };     // row -1: a whole column
    std::vector<Lamp> lamps_;
    int playing_ = -1;
    struct Effect {
        enum class Kind { on, off, undone } kind = Kind::on;
        int pitch = 0, column = 0, velocity = 100;
        bool muted = false;
        Progress age;
    };
    void addEffect(Effect::Kind kind, int pitch, int column, int velocity, bool muted, float seconds);
    std::vector<Effect> effects_;
    Progress ghostsIn_{0.16f};
    Connection proposals_;
};

}  // namespace bitlody::ui::stepgrid
