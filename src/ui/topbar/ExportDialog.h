#pragma once
// The dialog that turns the song into files: audio as one mix or one file per track, or MIDI. Renders in the
// background while playback goes on, shows how far it is, and tells afterwards how loud the result is.
//
//     showExportDialog(ui);
//
// Closing it does not stop a render: a message says when the file is there.
#include "ui/UiContext.h"

#include <juce_core/juce_core.h>

#include <functional>

namespace bitlody::ui {

enum class ExportPage { audio, midi };

// What the dialog asks of the system. Tests answer on their own.
struct ExportSystem {
    using Answer = std::function<void(const juce::File& folder)>;           // an empty file: cancelled
    std::function<void(const juce::File& now, Answer answer)> chooseFolder;
    std::function<void(const juce::File& file)> reveal;                     // in the file manager
};

// Does nothing without an overlay, or while another dialog is open.
void showExportDialog(UiContext& ui, ExportPage page = ExportPage::audio, ExportSystem system = {});

}  // namespace bitlody::ui
