#include "ui/overlay/OverlayLayer.h"

#include "ui/overlay/AiCursor.h"
#include "ui/overlay/OverlayView.h"
#include "ui/overlay/ParticleSystem.h"

namespace bitlody::ui {

OverlayLayer::OverlayLayer(UiContext& context, View& root) : ui_(context), root_(root), particles_(std::make_unique<ParticleSystem>(context)), aiCursor_(std::make_unique<AiCursor>(context)) {
    auto overlay = std::make_unique<OverlayView>(context, root);
    overlay->setAiCursor(aiCursor_.get());
    overlay_ = std::move(overlay);
    ui_.overlay = overlay_.get();
    ui_.particles = particles_.get();
}

OverlayLayer::~OverlayLayer() {
    if (ui_.overlay == overlay_.get()) ui_.overlay = nullptr;
    if (ui_.particles == particles_.get()) ui_.particles = nullptr;
}

void OverlayLayer::attach() {
    root_.addAndMakeVisible(*particles_);
    root_.addChildComponent(*aiCursor_);            // shows itself when there is something to show
    root_.addAndMakeVisible(*overlay_);
    for (View* layer : layers()) layer->toFront(false);
    resize();
}

void OverlayLayer::resize() {
    for (View* layer : layers()) layer->setBounds(root_.getLocalBounds());
}

// From back to front: menus and dialogs must not disappear behind decoration.
std::array<View*, 3> OverlayLayer::layers() const noexcept { return {particles_.get(), aiCursor_.get(), overlay_.get()}; }

}  // namespace bitlody::ui
