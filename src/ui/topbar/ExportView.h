#pragma once
// The content of the export dialog: what is exported, how, where to, and the strip that says what happens.
// Everything the user chooses is remembered in the settings under "export.".
#include "core/TempoMap.h"
#include "ui/controls/Choice.h"
#include "ui/controls/TextField.h"
#include "ui/controls/Value.h"
#include "ui/topbar/ExportDialog.h"
#include "ui/topbar/ExportJob.h"
#include "ui/topbar/ExportParts.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::topbar {

class ExportView final : public View {
public:
    static constexpr int kWidth = 564, kHeight = 426, kPicture = 78;
    ExportView(UiContext& context, ExportPage page, ExportSystem system);
    ~ExportView() override;

    void start();                               // what the button in the strip does before anything has begun
    void leave();                               // the dialog closes; a render goes on, with a message
    std::shared_ptr<ExportJob> job() const noexcept { return job_; }

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    class NameField;
    enum class Phase { ready, running, done, failed };
    enum class Codec { wav, flac, ogg };

    bool isMidi() const noexcept { return tabs_.index() == 1; }
    Codec codec() const noexcept { return static_cast<Codec>(format_.index()); }
    std::string formatId() const;
    juce::String extension() const;
    juce::File target() const;                  // without looking whether it exists
    ExportOrder order() const;

    void optionChanged();                       // back to `ready` after a result
    void updateRanges();
    void updateDepths();
    void updateName();                          // the suggestion follows the range until somebody types
    void updateNote();
    void updateStrip();
    void setFolder(const juce::File& folder);
    void chooseFolder();
    void press();                               // the button in the strip
    void startAudio();
    void startMidi();
    void finished(const ExportResult& result);
    void failed(const std::string& message);
    void remember() const;
    void enableOptions(bool enabled);
    std::vector<MenuItem> folderMenu();
    void caption(Canvas& c, const View& control, const char* english, const char* chinese) const;

    ExportSystem system_;
    Tabs tabs_;
    ExportPicture picture_;
    RangeChoice range_;
    Segmented format_, depth_;
    Dropdown rate_;
    Segmented files_;
    Switch ring_;
    NumberField tail_;
    Dropdown level_;
    Segmented tracks_;                          // MIDI
    Switch swing_;
    std::unique_ptr<NameField> name_;
    Button path_;
    ExportNote note_;
    Switch replace_;
    ExportStrip strip_;

    Phase phase_ = Phase::ready;
    std::shared_ptr<ExportJob> job_;
    ExportResult result_;
    juce::File folder_, taken_;                 // taken_: what is there under this name already
    juce::File written_;                        // what "Show in folder" shows
    std::string suggestion_;                    // the last one; a name that is different was typed
    std::uint64_t revision_ = 0;
    double began_ = 0.0, untilLook_ = 0.0;
    bool chinese_ = false;
    const bool low_;                            // the window has no room for the picture
    bool ringSong_ = true, ringPart_ = false;   // the song rings out, a loop is cut so that it repeats cleanly
};

}  // namespace bitlody::ui::topbar
