#pragma once
// The settings and the welcome page in a dialog, in a complete session, on a computer that is made up: its sound
// card, its MIDI keyboards and its AI programs are always the same, and nothing here touches the real ones.
#include "api/Session.h"
#include "engine/Engine.h"
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/Panels.h"
#include "ui/controls/Controls.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/overlay/OverlayView.h"
#include "ui/settings/Hardware.h"
#include "ui/settings/Settings.h"

#include <catch_amalgamated.hpp>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::test {

inline gfx::Resources& resources() {
    static gfx::Resources r;
    return r;
}

// A computer to try things on. Replaces hardware() as long as it lives.
struct FakeComputer {
    AudioState audio;
    std::vector<MidiInputInfo> inputs;
    std::vector<Json> asked;                        // every change of the sound card
    int tests = 0, panels = 0, listeners = 0;
    float level = 0.0f;
    std::string failsWith;                          // the next change of the sound card goes wrong
    struct Connect { std::string client; Hardware::Done done; };
    std::vector<Connect> connects;
    std::vector<std::string> pages;                 // opened in the browser

    FakeComputer() : before_(hardware()) {
        audio.systems = {"Windows Audio", "Windows Audio (Exclusive Mode)", "ASIO"};
        audio.outputs = {"Speakers (Focusrite USB Audio)", "Headphones (Realtek Audio)"};
        audio.inputs = {"Microphone Array (Realtek Audio)", "Analogue 1 + 2 (Focusrite USB Audio)"};
        audio.system = "Windows Audio";
        audio.output = audio.outputs[0];
        audio.rates = {44100, 48000, 88200, 96000};
        audio.buffers = {64, 128, 256, 480, 512, 1024};
        audio.rate = 48000;
        audio.buffer = 256;
        audio.latencyMs = 12.4;
        audio.load = 0.23;
        audio.open = true;
        inputs = {{"keystep", "Arturia KeyStep 37", true, true}, {"launchpad", "Launchpad Mini MK3 MIDI", true, true}, {"nano", "nanoKONTROL2", false, false}};
        auto& h = hardware();
        h.audio = [this](UiContext&) { return audio; };
        h.pulse = [this](UiContext&, AudioState& s) { s.load = audio.load, s.dropouts = audio.dropouts, s.latencyMs = audio.latencyMs; };
        h.setAudio = [this](UiContext&, const Json& p) -> CommandResult {
            asked.push_back(p);
            if (!failsWith.empty()) {
                audio.open = false;
                audio.error = failsWith;
                return makeError("device_failed", failsWith);
            }
            audio.open = true;
            audio.error.clear();
            if (p.contains("system")) audio.system = p["system"].get<std::string>();
            if (p.contains("output")) audio.output = p["output"].get<std::string>();
            if (p.contains("input")) audio.input = p["input"] == "none" ? std::string() : p["input"].get<std::string>();
            if (p.contains("buffer")) audio.buffer = p["buffer"].get<int>();
            if (p.contains("sample_rate")) audio.rate = p["sample_rate"].get<double>();
            return CommandOutput{};
        };
        h.playTest = [this](UiContext&) { ++tests; };
        h.showPanel = [this](UiContext&) { ++panels; };
        h.listen = [this](UiContext&) -> std::shared_ptr<void> {
            ++listeners;
            return std::shared_ptr<void>(this, [](void* self) { --static_cast<FakeComputer*>(self)->listeners; });
        };
        h.level = [this](UiContext&, bool) { return level; };
        h.midiInputs = [this](UiContext&) { return inputs; };
        h.connectClient = [this](UiContext&, const std::string&, const std::string& client, Hardware::Done done) { connects.push_back({client, std::move(done)}); };
        h.openPage = [this](const std::string& address) { pages.push_back(address); };
    }
    ~FakeComputer() { hardware() = before_; }
    FakeComputer(const FakeComputer&) = delete;
    FakeComputer& operator=(const FakeComputer&) = delete;

private:
    Hardware before_;
};

inline SessionOptions quiet() {
    SessionOptions o;
    o.openAudioDevice = false;
    o.startServer = false;
    return o;
}

class Root final : public View {
public:
    explicit Root(UiContext& context) : View(context), overlay_(context, *this), pointer_(context, *this) { overlay_.attach(); }
    void draw(Canvas& c) override { c.rect(area(), theme().window); }
    void resized() override { overlay_.resize(); }

private:
    OverlayLayer overlay_;
    PointerTracker pointer_;
};

struct Rig {
    juce::ScopedJuceInitialiser_GUI init;
    FakeComputer computer;
    std::unique_ptr<Session> session;
    std::unique_ptr<UiContext> context;
    std::unique_ptr<Root> root;
    std::unique_ptr<InputSimulator> input;
    std::string copied;                             // instead of the clipboard

    explicit Rig(int width = 1280, int height = 800) : session(createSession(quiet())) {
        clipboard().write = [this](const std::string& text) { copied = text; };
        clipboard().read = [this] { return copied; };
        context = std::make_unique<UiContext>(*session, resources());
        context->chinese = false;
        root = std::make_unique<Root>(*context);
        root->setBounds(0, 0, width, height);
        root->setVisible(true);
        input = std::make_unique<InputSimulator>(*context, *root);
    }
    ~Rig() {
        input.reset();
        root.reset();
        context.reset();
        session.reset();
    }

    UiContext& ui() { return *context; }
    Settings& settings() { return session->settings(); }

    void openSettings(const std::string& page) { open(createSettings(*context, page), settingsSize(root->getWidth(), root->getHeight()), context->tr("Settings", "设置")); }
    void openWelcome() { open(createWelcome(*context), welcomeSize(root->getWidth(), root->getHeight()), context->tr("Welcome to Bitlody", "欢迎使用 Bitlody")); }
    SettingsView& view() {
        auto* const v = dynamic_cast<SettingsView*>(input->findById("settings"));
        REQUIRE(v != nullptr);
        return *v;
    }

    void frames(int count = 30) {
        for (int i = 0; i < count; ++i) {
            context->now += 1.0 / 60.0;
            tickTree(*root, 1.0 / 60.0);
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
    View* find(const std::string& id) { return input->findById(id); }     // only what is on show
    bool shows(const std::string& id) { return find(id) != nullptr; }
    template <class T>
    T& get(const std::string& id) {
        INFO(id);
        auto* const v = dynamic_cast<T*>(find(id));
        REQUIRE(v != nullptr);
        return *v;
    }
    // Scrolls to it when it is further down on the page.
    void show(const std::string& id) {
        View& v = get<View>(id);
        for (auto* c = v.getParentComponent(); c != nullptr; c = c->getParentComponent())
            if (auto* scroll = dynamic_cast<ScrollView*>(c)) {
                scroll->reveal(v.areaIn(*scroll->content()), 12.0f, false);
                frames(2);
                return;
            }
    }
    void click(const std::string& id) {
        show(id);
        const RectF r = get<View>(id).areaIn(*root);
        input->click(r.cx(), r.cy());
        frames(2);
    }
    // One of the parts of a segmented control or a row of a list
    void clickAt(const std::string& id, float xShare, float y = -1.0f) {
        show(id);
        const RectF r = get<View>(id).areaIn(*root);
        input->click(r.x + r.w * xShare, y < 0.0f ? r.cy() : r.y + y);
        frames(2);
    }
    void choose(const std::string& id, int index) {     // from a dropdown, as if picked in its menu
        auto& d = get<Dropdown>(id);
        d.setIndex(index);
        if (d.onChange) d.onChange(index);
        waitUntil([&] { return !computer.asked.empty(); });
        messages(80);
        frames(2);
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
        const bool used = input->key(juce::KeyPress(k->code, juce::ModifierKeys(flags), 0));
        frames(1);
        return used;
    }

private:
    void open(std::unique_ptr<View> content, DialogSize size, std::string title) {
        content->setSize(size.width, size.height);
        std::vector<DialogButton> buttons;
        buttons.push_back({context->tr("Done", "完成"), DialogButton::Role::primary, {}});
        context->overlay->showDialog(std::move(title), std::move(content), std::move(buttons));
        frames();
    }
};

}  // namespace bitlody::ui::test
