#pragma once
// The AI panel in a small window, in a complete session, with a model whose answers are written down beforehand: see
// tests/assistant/Fakes.h. Nothing here reaches the network, the keys of the system or its clipboard.
#include "api/Session.h"
#include "assistant/Fakes.h"
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/ai/AiPanel.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/overlay/OverlayView.h"

#include <catch_amalgamated.hpp>

#include <functional>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

namespace bitlody::ui { class MenuPanel; }

namespace bitlody::testing {

using namespace bitlody::ui;
using namespace bitlody::ui::ai;
using assistant::Script;

gfx::Resources& resources();                    // fonts and icons, loaded once for all tests

struct Rig {
    // `answers` null: nobody is set up, the panel shows its first page.
    explicit Rig(std::shared_ptr<Script> answers, int width = 316, int height = 900, assistant::AssistantOptions options = {});
    ~Rig();

    // ---- Time. Frames are only produced when somebody asked for one, as in the real window.
    bool frame(double seconds = 1.0 / 60.0);
    void run(double seconds);                   // so many seconds of frames, asked for or not
    bool until(const std::function<bool()>& there, int milliseconds = 6000);       // messages and frames
    void settle();                              // the turn is over and everything has arrived where it belongs
    void rest();                                // the same for what others have done

    // ---- Things in the window
    View* find(const std::string& id) const { return input->findById(id); }
    bool sees(const std::string& id) const;     // it is there and visible
    template <class T>
    T& get(const std::string& id) const {
        INFO("view " << id);
        auto* const v = dynamic_cast<T*>(find(id));
        REQUIRE(v != nullptr);
        return *v;
    }
    RectF where(const std::string& id) const { return get<View>(id).areaIn(root); }
    void click(const std::string& id, juce::ModifierKeys mods = {});
    void hover(const std::string& id);
    bool key(const std::string& description);   // "ctrl+enter", "esc"
    void type(const std::string& text) { input->type(text); run(0.05); }
    std::string text() const { return get<TextArea>("ai.input").text(); }        // in the field
    std::vector<std::string> menu();            // the texts of the open menu
    void choose(const std::string& item);       // clicks the item that contains this
    void clickToast();                          // the button in the message at the bottom
    std::vector<std::string> suggestions() const;

    // ---- The song and the assistant
    void send(const std::string& text) { type(text); key("enter"); }
    const Project& song() const { return session->document().project(); }
    assistant::Assistant& assistant() const { return panel->assistant(); }
    Json command(const std::string& name, Json params, const char* client = nullptr);      // as the user, or as an AI of this name
    TrackId track(const std::string& name) const;
    ClipId clip(const std::string& name) const;
    void picture(const std::string& path, float scale = 2.0f);

    std::unique_ptr<Session> session;
    std::unique_ptr<UiContext> context;
    UiContext& ui;
    View root;
    std::unique_ptr<OverlayLayer> overlay;
    std::unique_ptr<PointerTracker> pointer;
    std::unique_ptr<AiPanel> panel;
    std::unique_ptr<InputSimulator> input;
    std::unique_ptr<FrameMaker> frames;

    std::vector<std::tuple<TrackId, ClipId, DeviceId>> revealed;       // where the other panels were sent
    std::vector<std::string> toasts;
    std::string copied;
    std::vector<std::string> pages;                                    // shown in the browser
    int frameCount = 0;

private:
    const MenuPanel& openMenu();
    gfx::DrawList list_;
    double now_ = 100.0;
};

// A song with a drum, a bass and a chord track, each with clips, made by the user.
void makeSong(Rig& rig);

}  // namespace bitlody::testing
