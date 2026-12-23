#pragma once
// A drag that changes the song all the time, so that one hears and sees the real result. Every step starts from the
// song as it was when the mouse button went down: clips cut what they are dropped on, and adding small steps to the
// present state would cut everything on the way. The whole drag is one step for undo, and Esc brings back the
// song as it was.
//
//     drag_ = std::make_unique<SongDrag>(ui, ui.tr("Move clips", "移动片段"));
//     drag_->step([&](Project& p) { return edit::moveClips(p, targets); });      // with every move of the mouse
//     drag_->finish();                                                           // or cancel()
//
// What others change in the meantime (an AI, a recording) is kept: it goes into the state that the steps start from.
#include "core/Document.h"
#include "core/Result.h"
#include "ui/UiContext.h"

#include <functional>
#include <string>

namespace bitlody::ui::arrange {

class SongDrag {
public:
    using Step = std::function<Result<void>(Project&)>;

    SongDrag(UiContext& ui, std::string label);
    ~SongDrag();                                    // cancels, unless it was finished
    SongDrag(const SongDrag&) = delete;
    SongDrag& operator=(const SongDrag&) = delete;

    const Project& before() const noexcept { return *before_; }

    // False, with the song as it was before this step, when the step is not possible.
    bool step(Step fn);
    void rest();                                    // back to where it began, without ending the drag

    void finish(const std::string& label = {});     // label: when it has turned out to be something else, such as copying
    void cancel();
    void abandon() noexcept { over_ = true; }       // another song was opened: there is nothing to go back to

    // True while any drag writes to the song, so that nobody mistakes its steps for changes made elsewhere.
    static bool isWriting() noexcept { return writing_ > 0; }

private:
    bool apply(const Step& fn);
    void takeInForeignChanges();
    void goBack();                                  // the song as it was, but with what others have done

    UiContext& ui_;
    std::string label_;
    const ProjectPtr start_;                        // the song when the drag began
    ProjectPtr before_;                             // where every step begins: the same, with what others have changed since
    ProjectPtr mine_;                               // what the last step made
    Step last_;
    bool over_ = false;
    static int writing_;
};

}  // namespace bitlody::ui::arrange
