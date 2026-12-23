#pragma once
// Lets the user hear what the browser shows, outside the song. Audio files are played as they are. Sounds, clips and
// MIDI files are first rendered in the background as a small song of their own (Phrases.h) and then played the same
// way; the results are kept for a while, so going back to a sound is instant.
#include "core/Signal.h"
#include "engine/Engine.h"
#include "ui/UiContext.h"
#include "ui/browser/Phrases.h"
#include "ui/browser/Worker.h"

#include <juce_core/juce_core.h>

#include <functional>
#include <list>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace bitlody::ui::browser {

class Audition {
public:
    enum class State { idle, preparing, playing, failed };

    explicit Audition(UiContext& context);
    ~Audition();

    // ---- `key` says what it is, for the rows and the strip (Entry.h). Whatever was playing stops.
    void playFile(std::string key, const juce::File& file, double seconds);
    // `context`: what the phrase depends on besides the key, such as the tempo. Empty: never kept.
    void playPhrase(std::string key, Phrase phrase, std::string context);
    // The same for phrases that take a moment to make: `make` runs in the background.
    void playPhrase(std::string key, std::function<Result<Phrase>()> make, std::string context);
    void fail(std::string key, std::string problem);        // it cannot be played, and why
    void stop();
    void seek(float position);                              // 0..1, goes on from there
    void setVolume(double db);                              // also of what is playing
    double volume() const noexcept { return volume_; }

    State state() const noexcept { return state_; }
    bool isBusy() const noexcept { return state_ == State::preparing || state_ == State::playing; }
    const std::string& key() const noexcept { return key_; }                    // of the last one, also when it has ended
    bool isBusyWith(std::string_view key) const noexcept { return isBusy() && bareKey(key) == key_; }
    std::optional<float> progress() const;                  // 0..1 while it plays
    double waitingFor() const noexcept;                     // seconds since the preparation began
    const std::string& problem() const noexcept { return problem_; }

    // The picture and length of what was rendered last for this key. Null when there is nothing.
    WaveformPeaksPtr peaks() const noexcept { return shown_.peaks; }
    double seconds() const noexcept { return shown_.seconds; }
    void setSeconds(double seconds) noexcept { if (shown_.seconds <= 0.0) shown_.seconds = seconds; }      // the length of a file that was not known yet

    void tick();                                            // once per frame; asks for frames while something plays
    Signal<> changed;                                       // state(), key() or peaks()

private:
    struct Rendered {
        std::string key, context;
        juce::File file;
        WaveformPeaksPtr peaks;
        double seconds = 0.0;
        bool silent = false;
    };
    void begin(std::string key, State state);
    void render(Phrase phrase, std::string context);
    void store(const std::shared_ptr<RenderResult>& result, std::string context);
    void play(const Rendered& sound);
    void start(const juce::File& file);
    void forgetOldest();
    juce::File newFile();

    UiContext& ui_;
    State state_ = State::idle;
    std::string key_, problem_;
    double volume_ = -6.0;
    int number_ = 0;                                        // of the last request: answers to older ones are dropped
    std::shared_ptr<RenderJob> job_;

    Rendered shown_;                                        // what plays or has played
    double offset_ = 0.0;                                   // where in it the playback began, in seconds
    double since_ = -1.0, preparing_ = -1.0;                // times of UiContext::now; negative: the next frame sets it
    bool heard_ = false, cutting_ = false;                  // the engine has begun; the rest behind `offset_` is being written

    std::list<Rendered> kept_;                              // the newest first
    juce::File folder_;                                     // for files that only live as long as this
    int files_ = 0;
    std::shared_ptr<int> alive_ = std::make_shared<int>(0);
    Worker worker_{"Bitlody audition", 1};
};

}  // namespace bitlody::ui::browser
