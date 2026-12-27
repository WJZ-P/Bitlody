#pragma once
// The large area with the notes. Decides which gesture a press begins, scrolls and zooms, and says what is under
// the pointer.
#include "ui/DragGesture.h"
#include "ui/View.h"
#include "ui/pianoroll/Gesture.h"
#include "ui/pianoroll/NotePainter.h"
#include "ui/pianoroll/Roll.h"

#include <array>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::roll {

class NoteArea final : public View {
public:
    NoteArea(UiContext& context, Roll& roll, NotePainter& painter);
    ~NoteArea() override;

    std::function<void(View& owner, float x, float y)> onMenu;          // the context menu is wanted here

    // ---- Gestures
    bool isBusy() const noexcept { return gesture_ != nullptr; }
    bool cancelGesture();                                               // puts everything back; false when there was none
    void abandonGesture();                                              // the notes it worked on are gone
    void showChange(const NoteChanges& changes);                        // undo and redo: points to what happens outside of the view
    void refreshHover();

    void draw(Canvas& c) override;
    void tick(double dt) override;
    std::string hintText() override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDrag(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    void mouseMagnify(const juce::MouseEvent& e, float factor) override;
    void modifierKeysChanged(const juce::ModifierKeys& mods) override;

private:
    Pointer pointerAt(float x, float y, juce::ModifierKeys mods) const;
    Grab grabAt(float x, float y, ClipId* other = nullptr, NoteId* otherNote = nullptr) const;
    std::unique_ptr<Gesture> begin(const Pointer& p, const juce::MouseEvent& e);
    void hover(const Pointer& p);
    void updateCursor();
    void endGesture();
    bool scrollAtEdges(double dt);
    void changeVelocity(NoteId id, int by);
    void drawPreview(Canvas& c) const;
    void drawKeysHeld(Canvas& c) const;
    void drawArrow(Canvas& c) const;

    Roll& roll_;
    NotePainter& painter_;
    std::unique_ptr<Gesture> gesture_;
    DragGesture drag_;
    juce::ModifierKeys buttons_, keys_;         // of the press; as they are now
    Pointer pointer_;                           // where it was last
    Grab over_;
    ClipId overPart_;
    bool inside_ = false, menuWanted_ = false;
    double watched_ = 0.0;                      // seconds the pointer has been on one note
    double velocityLeft_ = 0.0;                 // seconds until a run of wheel steps ends
    std::array<double, 128> heldSince_{};       // tick at which a key went down while recording, -1: it is up
    enum class Side { none, left, right, up, down } arrow_ = Side::none;
    Progress arrowTime_{0.9f};
};

}  // namespace bitlody::ui::roll
