#pragma once
// Realtime renderer: draws a DrawList with one instanced draw call through juce::OpenGLContext.
// The message thread calls submit(); drawing happens on JUCE's render thread.
#include "gfx/Atlas.h"
#include "gfx/DrawList.h"
#include "gfx/Image.h"

#include <juce_opengl/juce_opengl.h>

#include <atomic>
#include <functional>
#include <mutex>
#include <string>

namespace bitlody::gfx {

class GLRenderer final : public juce::OpenGLRenderer {
public:
    explicit GLRenderer(Atlas& atlas) : atlas_(atlas) {}

    // Swaps the list with the previous one so that its memory is reused. Call context.triggerRepaint() afterwards.
    void submit(DrawList& list);

    // Renders the last submitted list off screen on the next frame and passes the picture to the
    // callback (on the render thread). Used for comparing with the software renderer.
    void capture(std::function<void(Image)> done);

    enum class State { waiting, running, failed };
    State state() const noexcept { return state_.load(); }
    std::string error() const;                                  // reason when failed
    double lastFrameMs() const noexcept { return frameMs_.load(); }   // CPU time spent on the render thread

    void newOpenGLContextCreated() override;
    void renderOpenGL() override;
    void openGLContextClosing() override;

    // Used by offscreen tests that own a context themselves.
    void drawTo(unsigned int framebuffer, int width, int height, const DrawList& list);

private:
    void fail(const std::string& why);
    unsigned int buildProgram(const char* vertex, const char* fragment);

    Atlas& atlas_;
    std::mutex mutex_;
    DrawList pending_, current_;
    bool hasPending_ = false;
    std::function<void(Image)> capture_;
    std::atomic<State> state_{State::waiting};
    std::string error_;
    std::atomic<double> frameMs_{0.0};

    unsigned int program_ = 0, vao_ = 0, vbo_ = 0, texture_ = 0;
    int uView_ = -1, uCell_ = -1, uAtlas_ = -1;
    std::size_t capacity_ = 0;
    bool uploadAll_ = true;
};

}  // namespace bitlody::gfx
