#pragma once
// The whole window with a complete session, without a real window, a sound card or a graphics card. Things of the
// system that a test must not touch (file choosers, the clipboard, the real keyboard, full screen) are replaced.
#include "ui/controls/Controls.h"
#include "ui/main/MainView.h"
#include "ui/overlay/OverlayView.h"
#include "ui/overlay/Toasts.h"
#include "ui/song/DragItems.h"

#include <juce_events/juce_events.h>

#include <catch_amalgamated.hpp>

#include <functional>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace bitlody::ui::test {

inline gfx::Resources& resources() {
    static gfx::Resources r;
    return r;
}

inline SessionOptions quiet(const juce::File& settings = {}) {
    SessionOptions o;
    o.settingsDir = settings;
    o.openAudioDevice = false;
    o.startServer = false;
    return o;
}

struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    std::unique_ptr<Session> session;
    std::unique_ptr<UiContext> context;
    std::unique_ptr<MainView> window;
    std::unique_ptr<InputSimulator> input;
    std::string copied;                             // instead of the clipboard
    std::set<int> down;                             // keys of the computer that are held
    juce::ModifierKeys mods;
    int fullScreens = 0;
    struct Asked { SongFiles::Question question; SongFiles::Answer answer; };
    std::vector<Asked> asked;                       // file choosers that are open

    explicit Rig(int width = 1720, int height = 968, const juce::File& settings = {}, const std::function<void(Session&)>& prepare = {}) : session(createSession(quiet(settings))) {
        clipboard().write = [this](const std::string& text) { copied = text; };
        clipboard().read = [this] { return copied; };
        if (prepare) prepare(*session);
        context = std::make_unique<UiContext>(*session, resources());
        context->chinese = false;
        window = std::make_unique<MainView>(*context);
        window->toggleFullScreen = [this] { ++fullScreens; };
        window->files().choose = [this](const SongFiles::Question& q, SongFiles::Answer a) { asked.push_back({q, std::move(a)}); };
        window->typing().isDown = [this](int code) { return down.count(code) > 0; };
        window->typing().modifiers = [this] { return mods; };
        window->typing().isInFront = [] { return true; };
        input = std::make_unique<InputSimulator>(*context, *window);
        window->setBounds(0, 0, width, height);
        window->setVisible(true);
        frames(2);
    }
    ~Rig() {
        input.reset();
        window.reset();
        context.reset();
        session.reset();
    }

    UiContext& ui() { return *context; }
    EditorState& editor() { return session->editor(); }
    const Project& song() { return session->document().project(); }

    void frames(int count = 40) {
        for (int i = 0; i < count; ++i) {
            context->now += 1.0 / 60.0;
            tickTree(*window, 1.0 / 60.0);
        }
    }
    void messages(int ms = 5) { juce::MessageManager::getInstance()->runDispatchLoopUntil(ms); }
    bool waitUntil(const std::function<bool()>& there) {
        for (int i = 0; i < 400 && !there(); ++i) {
            messages(5);
            frames(1);
        }
        return there();
    }
    View* find(const std::string& id) { return input->findById(id); }
    RectF area(const std::string& id) {
        View* v = find(id);
        INFO(id);
        REQUIRE(v != nullptr);
        return v->areaIn(*window);
    }
    void click(const std::string& id, int clicks = 1) {
        const RectF r = area(id);
        input->click(r.cx(), r.cy(), {}, clicks);
        frames(1);
    }
    bool key(const std::string& description) {
        const auto k = KeyCombo::parse(description);
        INFO(description);
        REQUIRE(k);
        int flags = 0;
        if (k->main) flags |= juce::ModifierKeys::commandModifier;
        if (k->shift) flags |= juce::ModifierKeys::shiftModifier;
        if (k->alt) flags |= juce::ModifierKeys::altModifier;
        if (k->control) flags |= juce::ModifierKeys::ctrlModifier;
        const bool letter = k->code >= 'A' && k->code <= 'Z';
        const auto character = static_cast<juce::juce_wchar>(k->main || k->alt || k->control || k->code > 126 || k->code < 32 ? 0 : letter && !k->shift ? k->code + 32 : k->code);
        const juce::KeyPress press(k->code, juce::ModifierKeys(flags), character);
        const bool used = window->firstLook(press) || input->key(press);     // in this order, as in a real window
        frames(1);
        return used;
    }
    // Holds or lets go a key of the computer, as the window hears of it.
    void hold(char code) {
        down.insert(code);
        window->keyStateChanged(true);
        input->key(juce::KeyPress(code, mods, static_cast<juce::juce_wchar>(code >= 'A' && code <= 'Z' ? code + 32 : code)));
    }
    void letGo(char code) {
        down.erase(code);
        window->keyStateChanged(false);
    }
    bool sounds(int pitch) { return session->engine().midi().isKeyDown(pitch); }

    TrackId addTrack(const char* name = "Lead", const char* type = "instrument") {
        const auto r = session->run("track_add", {{"name", name}, {"type", type}});
        REQUIRE(r);
        return *TrackId::parse(r->data.at("track").get<std::string>());
    }
    Floater* top() { return dynamic_cast<OverlayView&>(*context->overlay).top(); }
    bool dialogIsOpen() { return context->overlay->isModal(); }

    // The newest message at the lower edge, null when there is none.
    Toast* toast(View* in = nullptr) {
        Toast* last = nullptr;
        for (auto* child : (in != nullptr ? in : window.get())->getChildren()) {
            auto* const v = dynamic_cast<View*>(child);
            if (v == nullptr || !v->isVisible()) continue;
            if (auto* t = dynamic_cast<Toast*>(v)) last = t->isShown() ? t : last;
            else if (auto* deeper = toast(v)) last = deeper;
        }
        return last;
    }
    void clickToast() {                             // its button, which is at the right end
        frames(30);
        auto* const t = toast();
        REQUIRE(t != nullptr);
        const RectF box = t->areaIn(*window).inset(static_cast<float>(kShadowRoom));
        input->click(box.right() - 24.0f, box.cy());
        frames(1);
    }

    // Files dragged in from outside, as the window hears of it.
    void dropFiles(const std::vector<juce::File>& files, float x, float y) {
        context->overlay->startDrag(fileDrag(*context, files), *window);
        context->overlay->dragMoved(x, y);
        frames(2);
        context->overlay->dragEnded(true);
        frames(2);
    }
};

}  // namespace bitlody::ui::test
