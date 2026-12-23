#pragma once
// Creates the overlay services for a root view, puts them on top of its children and registers them
// in the UiContext. Used by the main window and by the single-panel test programs.
#include "ui/Overlay.h"
#include "ui/Particles.h"

#include <array>
#include <memory>

namespace bitlody::ui {

class OverlayLayer {
public:
    OverlayLayer(UiContext& context, View& root);
    ~OverlayLayer();
    void attach();                      // after the root has added its own children: moves the layers to the front
    void resize();                      // from the root's resized()

private:
    std::array<View*, 3> layers() const noexcept;
    UiContext& ui_;
    View& root_;
    std::unique_ptr<Particles> particles_;
    std::unique_ptr<AiCursor> aiCursor_;
    std::unique_ptr<Overlay> overlay_;
};

}  // namespace bitlody::ui
