#pragma once
// Asks for folders with the dialog of the system. Tests put a function of their own here.
#include <juce_core/juce_core.h>

#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::browser {

using FoldersChosen = std::function<void(std::vector<juce::File> folders)>;        // empty: cancelled

struct FolderDialog {
    std::function<void(const std::string& title, const juce::File& start, FoldersChosen done)> open;
};
FolderDialog& folderDialog();

}  // namespace bitlody::ui::browser
