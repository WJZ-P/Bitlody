#pragma once
// Turns the song into audio files: renders it in the background, brings it to the wanted loudness, measures it and
// writes it. It knows no views and keeps itself alive, so a dialog may be closed while it goes on.
//
//     auto job = ExportJob::start(ui, order, [](const ExportResult& result) { ... });      // done: on the message thread
//     job->progress();                                                                     // 0..1
//     job->cancel();                                                                       // leaves no files behind
//
// The song may change meanwhile: the files hold what it was at the start.
#include "core/Model.h"
#include "core/Result.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/UiContext.h"
#include "ui/controls/Control.h"

#include <juce_core/juce_core.h>

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::topbar {

struct ExportOrder {
    juce::File file;                            // of the mix, with its extension; stems are called "<name> - <track>"
    bool replace = false;                       // false: a file that is there already stays, and the new one gets another name
    std::string format = "wav24";               // for writeAudioFile()
    double sampleRate = 48000.0;
    Tick start = 0, end = 0;
    double tailSeconds = 0.0;                   // how long it may ring out; silence at the end is cut off
    bool stems = false;                         // one file for every track besides the mix

    // Only the level is changed, never the dynamics: peaks stay below kCeilingDb, even if it gets less loud than wanted.
    enum class Level { asItIs, loudness, peak } level = Level::asItIs;
    double lufs = -14.0;                        // for Level::loudness
    static constexpr double kCeilingDb = -1.0;  // true peak
};

struct ExportResult {
    struct File {
        std::string track;                      // empty: the mix
        juce::File file;
        std::int64_t bytes = 0;
    };
    std::vector<File> files;                    // the mix comes first
    double seconds = 0.0;
    double lufs = 0.0, truePeakDb = 0.0;        // of the mix as it was written; kSilenceDb when there is nothing to hear
    double gainDb = 0.0;                        // applied to reach the wanted level
    std::vector<Caption> warnings;
    std::vector<float> picture;                 // the highest level in each of kColumns parts of the mix, 1 = full scale
    std::optional<Error> error;                 // then there are no files; "cancelled" when somebody stopped it

    static constexpr int kColumns = 512;
    bool isCancelled() const { return error && error->code == "cancelled"; }
    bool isSilent() const noexcept;
    std::int64_t bytes() const noexcept;        // of all files
};

class ExportJob final : public std::enable_shared_from_this<ExportJob> {
public:
    using Done = std::function<void(const ExportResult&)>;
    static std::shared_ptr<ExportJob> start(UiContext& ui, ExportOrder order, Done done);

    void cancel();                              // `done` still comes, with the error
    float progress() const noexcept;
    bool isWriting() const noexcept { return writing_; }     // the sound is complete
    bool isFinished() const noexcept { return finished_; }
    const ExportOrder& order() const noexcept { return order_; }

    // Files that this order makes with this song: the mix, and the stems.
    static int fileCount(const Project& project, const ExportOrder& order);

private:
    struct Work;                                // what goes to the other thread
    ExportJob(UiContext& ui, ExportOrder order, Done done);
    void render();
    void rendered(Result<RenderResult> result);
    void write(Work& work);                     // on the other thread
    void finish(ExportResult result);
    bool windowIsGone() const noexcept { return hadWindow_ && window_ == nullptr; }

    UiContext& ui_;
    const juce::Component::SafePointer<Overlay> window_;     // ui_ is gone together with it
    const bool hadWindow_;
    const ExportOrder order_;
    Done done_;
    std::vector<std::pair<std::string, std::string>> stems_;    // id and name of the tracks
    std::shared_ptr<RenderJob> job_;
    std::atomic<bool> cancelled_{false};
    std::atomic<float> written_{0.0f};          // 0..1 of what follows the rendering
    bool writing_ = false, finished_ = false;
};

}  // namespace bitlody::ui::topbar
