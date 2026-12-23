#pragma once
// Lets you hear a clip alone: with its gain, fades, pitch and speed, but without the rest of the song and without the
// effects of its track. The engine renders it into a temporary file, which is played like a file of the browser.
//
//     audition.play(song, clip, start, end);              // later: isPreparing(), then place() moves on
//     void tick(double) { audition.tick(); }
#include "core/Model.h"
#include "engine/Engine.h"
#include "ui/View.h"

#include <memory>
#include <optional>

namespace bitlody::ui::audioclip {

class ClipAudition {
public:
    explicit ClipAudition(View& owner) : owner_(owner) {}
    ~ClipAudition();
    ClipAudition(const ClipAudition&) = delete;
    ClipAudition& operator=(const ClipAudition&) = delete;

    void play(const Project& song, const Clip& clip, Tick start, Tick end);     // positions in the song
    void playFile(const Project& song, MediaId media);                          // the whole file as it is
    void stop();
    bool isPreparing() const noexcept { return job_ != nullptr || writing_; }
    bool isPlaying() const noexcept { return playing_; }
    bool isActive() const noexcept { return isPreparing() || isPlaying(); }

    void tick();                                            // once per frame
    std::optional<double> seconds() const;                  // heard since the beginning, while it plays
    std::optional<double> songTick() const;                 // the same as a position in the song; nothing for a whole file

private:
    // What was rendered last: as long as it is still right it can be played again at once.
    struct Recipe {
        std::vector<TempoPoint> tempo;
        Clip clip;
        std::string file;
        Tick start = 0, end = 0;
        bool operator==(const Recipe& other) const;
    };
    void rendered(Result<RenderResult> result);
    void begin();
    void forgetFile();

    View& owner_;
    Recipe recipe_;
    std::shared_ptr<RenderJob> job_;
    juce::File file_;
    bool writing_ = false, playing_ = false, whole_ = false;
    int request_ = 0;                                       // answers to older ones are ignored
    double beganAt_ = 0.0;
};

}  // namespace bitlody::ui::audioclip
