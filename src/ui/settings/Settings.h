#pragma once
// What the window needs to know about the settings and the welcome page besides how to create them (Panels.h).
#include "ui/View.h"

#include <array>
#include <string>

namespace bitlody::ui {

// The content of the settings dialog: a list of pages on the left, the page on the right. Changes apply at once and
// are stored at once, so the dialog needs no "cancel".
class SettingsView : public View {
public:
    using View::View;
    virtual void showPage(const std::string& page) = 0;     // names as in UiContext::Window::onSettings; "": stays where it is
    virtual std::string page() const = 0;
};

// How large the two dialogs want to be in a window of this size, without title and buttons of the dialog.
struct DialogSize { int width, height; };
DialogSize settingsSize(int windowWidth, int windowHeight) noexcept;
DialogSize welcomeSize(int windowWidth, int windowHeight) noexcept;

// The sizes of the interface in percent, and so many steps larger or smaller from where it is now.
inline constexpr std::array<int, 8> kZoomPercents = {75, 90, 100, 110, 125, 150, 175, 200};
void stepZoom(UiContext& ui, int steps);

}  // namespace bitlody::ui
