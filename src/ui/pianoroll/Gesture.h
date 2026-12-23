#pragma once
// What happens between pressing a mouse button in the note area and letting it go. The area decides which gesture
// a press begins (NoteArea::mouseDown); each gesture knows what moving the pointer means.
//
// Positions are those of the content, so a gesture goes on correctly while the view scrolls underneath the pointer.
#include "ui/View.h"
#include "ui/pianoroll/Roll.h"
#include "ui/pianoroll/Stroke.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <string>

namespace bitlody::ui::roll {

struct Pointer {
    float x = 0.0f, y = 0.0f;           // in the view
    double tick = 0.0;                  // song position there
    double row = 0.0;                   // as in Roll::rows
    int pitch = 60;
    juce::ModifierKeys mods;
};

enum class Zone { body, start, end };
struct Grab {                           // what the pointer is on
    NoteId id;
    int pass = 0;
    Zone zone = Zone::body;
    explicit operator bool() const noexcept { return static_cast<bool>(id); }
};

class Gesture {
public:
    explicit Gesture(Roll& roll) : roll_(roll) {}
    virtual ~Gesture() = default;

    virtual void move(const Pointer& p) = 0;                    // it has become a drag; again when keys are pressed or the view scrolls
    virtual void release(const Pointer& p, bool dragged) = 0;   // `p` with the keys that count
    virtual void cancel() = 0;                                  // puts everything back
    virtual void draw(Canvas&) const {}
    virtual juce::MouseCursor cursor() const { return juce::MouseCursor::NormalCursor; }
    virtual bool scrolls() const { return true; }               // the view follows when the pointer reaches its edge
    virtual std::string hint() const { return {}; }             // what is happening, for the hint line
    virtual Stroke* stroke() { return nullptr; }                // the change it makes to the song, if it does

protected:
    Roll& roll_;
};

}  // namespace bitlody::ui::roll
