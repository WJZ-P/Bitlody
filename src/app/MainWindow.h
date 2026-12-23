#pragma once
// The native window: hosts the view tree, produces frames in step with the display and shows them
// with OpenGL, or with the software renderer when OpenGL is not available.
#include "api/Session.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>

namespace bitlody {

class MainWindow final : public juce::DocumentWindow {
public:
    // panel: "main", or any name from ui::panelNames() to look at one panel alone.
    MainWindow(Session& session, const std::string& panel);
    ~MainWindow() override;
    void closeButtonPressed() override;

    // Runs `then` at once when there is nothing to lose, otherwise asks whether to save first.
    void confirmDiscard(std::function<void()> then);
    void offerRecovery(const juce::File& copy);

    // `Bitlody --gl-check <folder>`: draws the current frame with OpenGL and with the software renderer,
    // writes both pictures and a report to the folder, and quits. Exit code 0 when they match.
    void checkRenderer(const juce::File& folder);

private:
    class Content;
    Content& content() noexcept;
    void updateTitle();
    Session& session_;
    std::vector<Connection> connections_;
};

}  // namespace bitlody
