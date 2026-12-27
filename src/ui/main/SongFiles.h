#pragma once
// Songs as files: new, open, save, import, with the questions that belong to them. Nothing is ever lost without
// asking, whichever way a song comes in: menu, key, palette, list of recent songs or a file dropped on the window.
#include "ui/UiContext.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

class SongFiles final {
public:
    explicit SongFiles(UiContext& context);
    ~SongFiles();

    void newSong();
    void chooseRecovery();
    void locateMissing();
    void open(bool bypassPlugins = false);                                    // asks for the file
    void open(const juce::File& file, bool bypassPlugins = false);
    void save(std::function<void()> then = {});     // asks for a name the first time
    void saveAs(std::function<void()> then = {});
    void importFiles();                             // audio and MIDI, behind the last track
    void import(const std::vector<juce::File>& files);

    // Asks what to do with changes that are not saved; `then` runs unless the user cancels.
    void confirmDiscard(std::function<void()> then);

    // The file chooser of the system. Tests answer on their own.
    struct Question {
        enum class Kind { openSong, saveSong, import } kind;
        std::string title;
        juce::File start;                           // a folder, or for saving the suggested file
        juce::String patterns;
    };
    using Answer = std::function<void(std::vector<juce::File>)>;      // empty: cancelled
    std::function<void(const Question& question, Answer answer)> choose;

private:
    juce::File folder(const char* key) const;       // where the user was last
    void remember(const char* key, const juce::File& file);
    void write(const juce::File& file, std::function<void()> then);
    void askSystem(const Question& question, Answer answer);

    UiContext& ui_;
    std::unique_ptr<juce::FileChooser> chooser_;    // has to live until it has an answer
};

}  // namespace bitlody::ui
