#pragma once
// The gestures of the note area. What each does with which keys is written down in the interaction rules: Shift
// turns snapping around, Ctrl/Cmd locks an axis, Alt copies or varies. Keys may change while dragging.
#include "ui/pianoroll/Chords.h"
#include "ui/pianoroll/Gesture.h"

#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::roll {

// Takes a note, and with it all selected ones. A click selects, or cuts with Alt.
class MoveNotes final : public Gesture {
public:
    MoveNotes(Roll& roll, const Grab& grab, const Pointer& at);
    void move(const Pointer& p) override;
    void release(const Pointer& p, bool dragged) override;
    void cancel() override;
    juce::MouseCursor cursor() const override { return copying_ ? juce::MouseCursor::CopyingCursor : juce::MouseCursor::DraggingHandCursor; }
    std::string hint() const override;
    Stroke* stroke() override { return &stroke_; }

private:
    void click(const Pointer& p);
    Stroke stroke_;
    const Grab grab_;
    const Pointer press_;
    Note note_;                                 // as it was
    std::vector<NoteId> which_, before_;        // what moves; what was selected before
    bool wasSelected_ = false, copying_ = false;
    Tick start_ = 0;                            // where the grabbed note is now, in the song
    int pitch_ = 0;
};

// Pulls at an edge. Several notes change by the same amount, or are stretched as a whole with Alt.
class ResizeNotes final : public Gesture {
public:
    ResizeNotes(Roll& roll, const Grab& grab, const Pointer& at);
    void move(const Pointer& p) override;
    void release(const Pointer& p, bool dragged) override;
    void cancel() override { stroke_.cancel(); }
    juce::MouseCursor cursor() const override { return juce::MouseCursor::LeftRightResizeCursor; }
    std::string hint() const override;
    Stroke* stroke() override { return &stroke_; }

private:
    Stroke stroke_;
    const Grab grab_;
    const Pointer press_;
    Note note_;
    std::vector<NoteId> which_;
    Tick length_ = 0;                           // of the grabbed note
};

// The pencil: a click sets a note or a chord; dragging changes its pitch and length before letting go.
class DrawNotes final : public Gesture {
public:
    DrawNotes(Roll& roll, const Pointer& at);
    void move(const Pointer& p) override;
    void release(const Pointer& p, bool dragged) override;
    void cancel() override;
    juce::MouseCursor cursor() const override { return juce::MouseCursor::CrosshairCursor; }
    std::string hint() const override;
    Stroke* stroke() override { return &stroke_; }

private:
    void write();
    Stroke stroke_;
    const Pointer press_;
    const ChordShape* const shape_;
    std::vector<NoteId> ids_;
    Tick song_ = 0, content_ = 0, length_ = 0;
    int pitch_ = 0;
    const int velocity_;
    bool pulling_ = false;                      // the length follows the pointer
};

// The brush: a note in every grid cell that is passed.
class PaintNotes final : public Gesture {
public:
    PaintNotes(Roll& roll, const Pointer& at);
    void move(const Pointer& p) override;
    void release(const Pointer& p, bool dragged) override;
    void cancel() override;
    juce::MouseCursor cursor() const override { return juce::MouseCursor::CrosshairCursor; }
    std::string hint() const override;
    Stroke* stroke() override { return &stroke_; }

private:
    void paint(Tick song, int pitch, bool alone);
    void write();
    struct Cell { Tick start, length; int pitch; bool alone; };         // alone: other notes of the column go
    Stroke stroke_;
    const Pointer press_;
    std::vector<Cell> cells_;
    std::vector<NoteId> ids_;
    double last_ = 0.0;                         // where the pointer was: nothing between two mouse events is left out
    int lastPitch_ = 0;
    const int velocity_;
};

// Deletes what it touches.
class EraseNotes final : public Gesture {
public:
    EraseNotes(Roll& roll, const Pointer& at);
    void move(const Pointer& p) override;
    void release(const Pointer& p, bool dragged) override;
    void cancel() override { stroke_.cancel(); }
    juce::MouseCursor cursor() const override { return juce::MouseCursor::CrosshairCursor; }
    std::string hint() const override;
    Stroke* stroke() override { return &stroke_; }
    std::function<void(const Pointer&)> onNothing;      // it was a click, and nothing was there

private:
    void touch(const Pointer& p);
    Stroke stroke_;
    Pointer last_;
    std::vector<NoteId> gone_;                  // sorted
};

// Silences the notes it touches, or lets them sound again: the first one decides.
class MuteNotes final : public Gesture {
public:
    MuteNotes(Roll& roll, const Pointer& at);
    void move(const Pointer& p) override;
    void release(const Pointer& p, bool dragged) override;
    void cancel() override { stroke_.cancel(); }
    juce::MouseCursor cursor() const override { return juce::MouseCursor::CrosshairCursor; }
    Stroke* stroke() override { return &stroke_; }

private:
    void touch(const Pointer& p);
    Stroke stroke_;
    Pointer last_;
    std::vector<NoteId> touched_;
    std::optional<bool> mute_;
};

// The scissors: a click cuts the note there, a line cuts all that it crosses.
class SplitNotes final : public Gesture {
public:
    SplitNotes(Roll& roll, const Pointer& at);
    void move(const Pointer& p) override { now_ = p; roll_.ui.requestFrame(); }
    void release(const Pointer& p, bool dragged) override;
    void cancel() override { stroke_.cancel(); }
    void draw(Canvas& c) const override;
    juce::MouseCursor cursor() const override { return juce::MouseCursor::IBeamCursor; }
    Stroke* stroke() override { return &stroke_; }

private:
    Stroke stroke_;
    const Pointer press_;
    Pointer now_;
};

// A frame around notes. Touching is enough.
class RubberBand final : public Gesture {
public:
    enum class Mode { replace, add, toggle };
    RubberBand(Roll& roll, const Pointer& at, Mode mode);
    void move(const Pointer& p) override;
    void release(const Pointer& p, bool dragged) override;
    void cancel() override { roll_.select(before_); }
    void draw(Canvas& c) const override;
    std::string hint() const override;

private:
    const Pointer press_;
    Pointer now_;
    const Mode mode_;
    std::vector<NoteId> before_;
};

// Selects every note the pointer passes.
class SlideSelect final : public Gesture {
public:
    SlideSelect(Roll& roll, const Pointer& at);
    void move(const Pointer& p) override;
    void release(const Pointer&, bool) override {}
    void cancel() override { roll_.select(before_); }

private:
    Pointer last_;
    std::vector<NoteId> before_;
};

// Up and down for louder and softer.
class DragVelocity final : public Gesture {
public:
    DragVelocity(Roll& roll, const Grab& grab, const Pointer& at, View& area);
    ~DragVelocity() override;
    void move(const Pointer& p) override;
    void release(const Pointer& p, bool dragged) override;
    void cancel() override { stroke_.cancel(); }
    juce::MouseCursor cursor() const override { return juce::MouseCursor::UpDownResizeCursor; }
    bool scrolls() const override { return false; }
    Stroke* stroke() override { return &stroke_; }

private:
    Stroke stroke_;
    const Pointer press_;
    Note note_;
    Tick song_;
    std::vector<NoteId> which_;
    View& area_;
};

// The hand: moves the picture.
class PanView final : public Gesture {
public:
    PanView(Roll& roll, const Pointer& at) : Gesture(roll), last_(at) {}
    void move(const Pointer& p) override;
    void release(const Pointer&, bool) override {}
    void cancel() override {}
    juce::MouseCursor cursor() const override { return juce::MouseCursor::DraggingHandCursor; }
    bool scrolls() const override { return false; }

private:
    Pointer last_;
};

// Puts the playhead under the pointer.
class Scrub final : public Gesture {
public:
    Scrub(Roll& roll, const Pointer& at) : Gesture(roll) { move(at); }
    void move(const Pointer& p) override;
    void release(const Pointer&, bool) override {}
    void cancel() override {}
};

// Cuts notes that go across this place of the song; `which` as in Edit.h, but nothing for an empty list. The parts
// move apart for a moment. Returns whether anything was cut.
bool cutNotes(Roll& roll, Stroke& stroke, const std::vector<std::pair<NoteId, Tick>>& cuts);

// "⌘" or "Ctrl": the keys that are held with the mouse, for hints.
struct ModNames { std::string main, alt, shift; };
ModNames modNames();

}  // namespace bitlody::ui::roll
