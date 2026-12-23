#pragma once
// The small window while the program starts. Most starts take a third of a second and need none, so it only
// appears when there is reason to expect a wait: at the very first start, or when the last one was slow, for
// example because a sound driver takes its time.
#include "core/Json.h"
#include "gfx/Canvas.h"

#include <juce_gui_basics/juce_gui_basics.h>

#include <memory>
#include <string>

namespace bitlody {

class Splash final : public juce::Component {
public:
    // `settings`: what settings.json holds; the session, which normally answers for them, does not exist yet.
    explicit Splash(const Json& settings);

    static bool isWanted(const Json& settings);
    static void remember(double milliseconds, class Session& session);  // how long this start took

    bool chinese() const noexcept { return language_ != "en"; }
    // Shows what is being done now. `done` of `all` steps lie behind.
    void show(const std::string& text, int done, int all);
    void leave();                       // fades out; may be destroyed afterwards at any time

    juce::Image picture(float scale);
    void paint(juce::Graphics& g) override;

private:
    gfx::Resources resources_;
    const Json settings_;
    const std::string language_;
    std::string text_;
    int done_ = 0, all_ = 1;
};

}  // namespace bitlody
