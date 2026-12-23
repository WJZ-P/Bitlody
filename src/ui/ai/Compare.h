#pragma once
// Lets the user hear the bars that a proposal changes: as they are now and as they would be. Both versions are rendered
// in the background and played in a loop; switching goes on at the same place, so that only the difference is heard.
//
//     compare.set(ui.doc().snapshot(), proposed, {start, end});
//     compare.play(Compare::Version::after);
#include "core/Signal.h"
#include "dsp/AudioData.h"
#include "engine/Engine.h"
#include "ui/UiContext.h"
#include "ui/ai/Texts.h"

#include <juce_events/juce_events.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>

namespace bitlody::ui::ai {

class Compare final : private juce::Timer {
public:
    enum class Version { before, after };
    explicit Compare(UiContext& ui) : ui_(ui) {}
    ~Compare() override;

    // What to compare. Stops when it is something else than before.
    void set(ProjectPtr before, ProjectPtr after, TickRange range);
    void play(Version version);                     // or changes over to it
    void stop();
    void toggle() { play(version_ == Version::before ? Version::after : Version::before); }

    Version version() const noexcept { return version_; }
    bool isOn() const noexcept { return on_; }      // plays, or is about to
    bool isRendering() const noexcept { return on_ && take(version_).audio == nullptr; }
    float progress() const noexcept;                // of the rendering, 0..1
    float position() const noexcept;                // 0..1
    const std::string& problem() const noexcept { return problem_; }
    Signal<> changed;                               // also while it plays, for the position

private:
    struct Take {
        ProjectPtr song;
        AudioDataPtr audio;
        std::shared_ptr<RenderJob> job;
    };
    Take& take(Version v) noexcept { return takes_[static_cast<std::size_t>(v)]; }
    const Take& take(Version v) const noexcept { return takes_[static_cast<std::size_t>(v)]; }
    void render(Version version);
    void startAt(double seconds);
    double heard() const noexcept;                  // seconds since the beginning of the range
    void timerCallback() override;

    UiContext& ui_;
    std::array<Take, 2> takes_;
    TickRange range_;
    Version version_ = Version::after;
    bool on_ = false, sounds_ = false;
    double startedAt_ = 0.0, offset_ = 0.0;         // the clock when the file began, and which second of the range that was
    int file_ = 0;                                  // counts the files, so that one that comes late is not played
    juce::File playing_;
    std::string problem_;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
};

}  // namespace bitlody::ui::ai
