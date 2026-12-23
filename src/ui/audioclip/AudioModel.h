#pragma once
// What the parts of the audio editor share: the clip that is shown, its recording and what was found out about it, the
// part on screen, the selection, the places where it can be sliced, and the way changes get into the song.
//
// The panel calls refresh() and tick() once per frame, and whoever has changed the song calls refresh() to go on with
// the new state. As long as the song stays the same it compares a few numbers.
#include "core/Edit.h"
#include "core/Model.h"
#include "core/TempoMap.h"
#include "dsp/AudioData.h"
#include "ui/View.h"
#include "ui/audioclip/ClipAudition.h"
#include "ui/audioclip/ClipTime.h"
#include "ui/audioclip/Slicing.h"
#include "ui/audioclip/WaveAxis.h"
#include "ui/audioclip/WavePicture.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bitlody::ui::audioclip {

// One movement of the mouse, or one click, that changes the song: a single step for undo, and cancel() takes it back.
class Gesture {
public:
    explicit Gesture(UiContext& context) : ui_(context) {}
    ~Gesture() { end(); }
    Gesture(const Gesture&) = delete;
    Gesture& operator=(const Gesture&) = delete;

    // The first edit names the step in the undo history.
    Result<void> edit(const std::string& label, const std::function<Result<void>(Project&)>& fn) {
        if (!std::exchange(open_, true)) ui_.doc().beginGroup(EditInfo(label));
        return ui_.doc().edit(EditInfo(label), fn);
    }
    void end() { if (std::exchange(open_, false)) ui_.doc().endGroup(); }
    void cancel() { if (std::exchange(open_, false)) ui_.doc().cancelGroup(); }
    bool isOpen() const noexcept { return open_; }

private:
    UiContext& ui_;
    bool open_ = false;
};

// A part of the song, in ticks.
struct Range {
    Tick start = 0, end = 0;
    bool empty() const noexcept { return end <= start; }
    Tick length() const noexcept { return end - start; }
    friend bool operator==(const Range& a, const Range& b) noexcept { return a.start == b.start && a.end == b.end; }
};

class AudioModel {
public:
    AudioModel(UiContext& context, View& owner);
    ~AudioModel();
    AudioModel(const AudioModel&) = delete;
    AudioModel& operator=(const AudioModel&) = delete;

    UiContext& ui;

    // ---- What is shown
    enum class Content { nothing, midi, emptyTrack, clip };
    void refresh();
    std::uint64_t changes() const noexcept { return changes_; } // another number after everything that is different
    void tick(double dt);
    Content content() const noexcept { return content_; }
    const Clip* clip() const noexcept { return clip_; }         // as of the last refresh(); null unless there is an audio clip
    const Track* track() const noexcept { return track_; }      // of the clip, or the selected one while there is no clip
    const Media* media() const noexcept { return media_; }      // null when the song has lost it
    const Project& song() const noexcept { return *song_; }
    const TempoMap& tempo() const noexcept { return *tempo_; }
    const ClipTime& time() const noexcept { return time_; }
    int color() const noexcept { return clip_ && clip_->color >= 0 ? clip_->color : track_ ? track_->color : 0; }
    void openClip(ClipId id);                                   // shows another one

    // ---- The recording. It is read in the background: at first only an overview, then all of it.
    enum class Recording { loading, ready, missing };
    Recording recording() const noexcept { return recording_; }
    double loadingSince() const noexcept { return loadingSince_; }              // UiContext::now
    juce::File file() const;
    WavePicture picture;
    WavePicture overview;                                       // the same recording; keeps its own columns
    const AudioDataPtr& audio() const noexcept { return audio_; }

    // ---- What was found out about it, also in the background
    struct Level { double lufs = kSilenceDb, truePeakDb = kSilenceDb, samplePeakDb = kSilenceDb; };
    std::optional<Level> level() const;                         // of what the clip plays, with its gain and fades
    bool isMeasuring() const noexcept { return measuring_ || !(measured_ == wantedLevel()); }
    double foundBpm() const noexcept { return findings_ ? findings_->bpm : 0.0; }
    bool knowsTransients() const noexcept { return findings_ != nullptr; }

    // ---- On screen
    WaveAxis axis;
    float zoomY() const noexcept { return zoomY_; }             // height of the wave
    void setZoomY(float zoom) noexcept;
    Range selection;                                            // in the song, inside of the clip

    // ---- Slices
    enum class CutBy { transients, bar, beat, eighth, sixteenth };
    bool showsCuts = false;
    CutBy cutBy() const noexcept { return cutBy_; }
    double sensitivity() const noexcept { return sensitivity_; }
    void setCutBy(CutBy by);
    void setSensitivity(double value);                          // 0..1
    const std::vector<double>& cuts() const noexcept { return cuts_; }          // seconds of the file, inside of what the clip plays
    void toggleCut(double place, double reach);                 // removes the one within reach, or adds one
    int moveCut(int index, double place);                       // returns its new index
    std::vector<Tick> cutTicks() const;

    // ---- Changing the clip. Everything until gesture.end() is one step for undo.
    Gesture gesture{ui};
    bool edit(const std::string& label, const std::function<Result<void>(Project&, ClipId)>& fn);
    bool editNow(const std::string& label, const std::function<Result<void>(Project&, ClipId)>& fn);      // a step of its own
    bool change(const std::string& label, const edit::ClipChanges& changes);
    bool changeNow(const std::string& label, const edit::ClipChanges& changes);

    // ---- Sound
    ClipAudition audition;
    void toggleAudition();                                      // of the selection, or of the whole clip
    std::optional<double> playhead() const;                     // position in the song that is heard now, or where playing begins

private:
    struct Findings {                                           // about a file
        std::vector<Transient> transients;
        double bpm = 0.0;
    };
    // The part of the file whose loudness is measured.
    struct Part {
        MediaId media;
        double from = 0.0, to = 0.0, fadeAtFrom = 0.0, fadeAtTo = 0.0;          // seconds of the file
        friend bool operator==(const Part& a, const Part& b) noexcept { return a.media == b.media && a.from == b.from && a.to == b.to && a.fadeAtFrom == b.fadeAtFrom && a.fadeAtTo == b.fadeAtTo; }
    };
    struct Section { double start = 0.0, end = 0.0; };

    bool read();
    void choose();
    void readClip(bool otherClip, bool turned);
    void readFile();
    void lookForPeaks();
    void analyse();
    void measure();
    void findCuts();
    Part wantedLevel() const;

    View& owner_;
    ProjectPtr song_;
    std::shared_ptr<const TempoMap> tempo_;
    const Clip* clip_ = nullptr;
    const Track* track_ = nullptr;
    const Media* media_ = nullptr;
    Content content_ = Content::nothing;
    ClipTime time_;

    // What the last refresh() has seen
    ClipId wanted_, shown_, editorClip_;
    TrackId editorTrack_;
    std::uint64_t revision_ = 0, changes_ = 0;
    bool automatic_ = false, wasReversed_ = false;              // automatic_: the clip was picked here, not by the user

    // The recording
    MediaId loaded_;
    std::string loadedFile_;
    Recording recording_ = Recording::loading;
    WaveformPeaksPtr peaks_;
    AudioDataPtr audio_;
    double loadingSince_ = 0.0, lookedAt_ = -1.0;
    int request_ = 0;                                           // answers to older ones are ignored
    std::unordered_map<std::string, std::shared_ptr<const Findings>> known_;    // by file
    std::shared_ptr<const Findings> findings_;
    Connection peaksReady_, editorChanged_;

    Part measured_, asked_;
    double askedAt_ = 0.0;
    Level level_;
    bool measuring_ = false;

    Spring zoomY_{1.0f, 0.12f, 0.9f};
    std::unordered_map<ClipId, Section> views_;                 // what was on screen when another clip was opened

    CutBy cutBy_ = CutBy::transients;
    double sensitivity_ = 0.5;
    std::vector<double> cuts_, added_, removed_;                // the last two: by hand
};

}  // namespace bitlody::ui::audioclip
