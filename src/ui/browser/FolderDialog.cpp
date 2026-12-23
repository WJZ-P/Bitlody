#include "ui/browser/FolderDialog.h"

#include "ui/View.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <utility>

namespace bitlody::ui::browser {

FolderDialog& folderDialog() {
    static FolderDialog dialog{[](const std::string& title, const juce::File& start, FoldersChosen done) {
        const auto chooser = std::make_shared<juce::FileChooser>(toJuce(title), start);
        const int flags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories | juce::FileBrowserComponent::canSelectMultipleItems;
        // The dialog lives as long as its answer holds it.
        chooser->launchAsync(flags, [chooser, done = std::move(done)](const juce::FileChooser& answer) {
            std::vector<juce::File> folders;
            for (const auto& f : answer.getResults())
                if (f.isDirectory()) folders.push_back(f);
            done(std::move(folders));
        });
    }};
    return dialog;
}

}  // namespace bitlody::ui::browser
