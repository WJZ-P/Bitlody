#include "Rig.h"

#include "api/ApiServer.h"
#include "ui/controls/Controls.h"
#include "ui/overlay/Floater.h"
#include "ui/overlay/Floating.h"
#include "ui/overlay/Menu.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>

namespace bitlody::testing {

namespace {

std::unique_ptr<gfx::Resources> shared;

class Environment final : public Catch::EventListenerBase {
public:
    using Catch::EventListenerBase::EventListenerBase;
    void testRunStarting(const Catch::TestRunInfo&) override { juce::initialiseJuce_GUI(); }
    void testRunEnded(const Catch::TestRunStats&) override {
        shared.reset();
        juce::shutdownJuce_GUI();
    }
};
CATCH_REGISTER_LISTENER(Environment)

SessionOptions quiet() {
    SessionOptions o;
    o.openAudioDevice = false;
    o.startServer = false;
    return o;
}

}  // namespace

gfx::Resources& resources() {
    if (shared == nullptr) shared = std::make_unique<gfx::Resources>();
    return *shared;
}

Rig::Rig(std::shared_ptr<Script> answers, int width, int height, assistant::AssistantOptions options)
    : session(createSession(quiet())), context(std::make_unique<UiContext>(*session, resources())), ui(*context), root(*context) {
    clipboard().write = [this](const std::string& text) { copied = text; };
    clipboard().read = [this] { return copied; };
    browser() = [this](const std::string& address) { pages.push_back(address); };
    ui.chinese = false;
    session->ui.toast = [this](const std::string& text, const std::string&) { toasts.push_back(text); };
    session->ui.reveal = [this](TrackId t, ClipId c, DeviceId d) { revealed.emplace_back(t, c, d); };
    if (answers != nullptr) {
        options.makeProvider = [answers] { return std::make_unique<assistant::FakeProvider>(answers); };
        assistant::Setup setup;                  // somebody answers
        setup.service = assistant::Service::claudeKey;
        session->settings().set("assistant", setup.toJson());
    }
    if (options.secrets == nullptr) options.secrets = assistant::memorySecrets();
    if (!options.findProgram) options.findProgram = [](const std::function<bool()>&) { return assistant::ClaudeProgram(); };

    root.setBounds(0, 0, width, height);
    root.setVisible(true);
    overlay = std::make_unique<OverlayLayer>(ui, root);
    panel = std::make_unique<AiPanel>(ui, std::move(options));
    root.addAndMakeVisible(*panel);
    panel->setBounds(root.getLocalBounds());
    overlay->attach();
    overlay->resize();
    pointer = std::make_unique<PointerTracker>(ui, root);
    input = std::make_unique<InputSimulator>(ui, root);
    frames = std::make_unique<FrameMaker>(ui, root);
    run(0.3);
}

Rig::~Rig() {
    frames.reset();
    input.reset();
    panel.reset();
    pointer.reset();
    overlay.reset();
    session->ui = {};
    clipboard() = {};
    browser() = [](const std::string&) {};
}

bool Rig::frame(double seconds) {
    now_ += seconds;
    ui.now = now_;
    if (!frames->make(now_, root.getWidth() * 2, root.getHeight() * 2, 2.0f, list_)) return false;
    ++frameCount;
    return true;
}

void Rig::run(double seconds) {
    for (int i = 0, n = static_cast<int>(std::ceil(seconds * 60.0)); i < n; ++i) {
        juce::MessageManager::getInstance()->runDispatchLoopUntil(1);
        ui.requestFrame();
        frame();
    }
}

bool Rig::until(const std::function<bool()>& there, int milliseconds) {
    const auto end = juce::Time::getMillisecondCounter() + static_cast<juce::uint32>(milliseconds);
    while (!there() && juce::Time::getMillisecondCounter() < end) {
        juce::MessageManager::getInstance()->runDispatchLoopUntil(2);
        frame();
    }
    return there();
}

void Rig::settle() {
    REQUIRE(until([this] { return !panel->assistant().isBusy(); }));
    rest();
}

void Rig::rest() {
    const auto end = juce::Time::getMillisecondCounter() + 200;         // some things follow the song after a tenth of a second
    until([&] { return juce::Time::getMillisecondCounter() >= end; });
    run(0.5);
}

bool Rig::sees(const std::string& id) const {
    const View* v = find(id);
    return v != nullptr && isShownIn(*v, &root) && v->opacity > 0.0f && v->getWidth() > 0 && v->getHeight() > 0;
}

void Rig::click(const std::string& id, juce::ModifierKeys mods) {
    const RectF r = where(id);
    input->click(r.cx(), r.cy(), mods);
    run(0.05);
}

void Rig::hover(const std::string& id) {
    const RectF r = where(id);
    input->move(r.cx(), r.cy());
    run(0.05);
}

bool Rig::key(const std::string& description) {
    const auto k = KeyCombo::parse(description);
    INFO(description);
    REQUIRE(k);
    int flags = 0;
    if (k->main) flags |= juce::ModifierKeys::commandModifier;
    if (k->shift) flags |= juce::ModifierKeys::shiftModifier;
    if (k->alt) flags |= juce::ModifierKeys::altModifier;
    const juce::juce_wchar character = k->code >= 32 && k->code < 127 && !k->main ? static_cast<juce::juce_wchar>(k->code) : 0;
    const bool used = input->key(juce::KeyPress(k->code, juce::ModifierKeys(flags), character));
    run(0.05);
    return used;
}

const MenuPanel& Rig::openMenu() {
    run(0.2);
    const auto* const m = dynamic_cast<const MenuPanel*>(find("menu"));
    REQUIRE(m != nullptr);
    return *m;
}

std::vector<std::string> Rig::menu() {
    std::vector<std::string> out;
    for (const auto& i : openMenu().items())
        if (!i.separator) out.push_back(i.text);
    return out;
}

void Rig::choose(const std::string& wanted) {
    const auto& items = openMenu().items();
    INFO("menu item " << wanted);
    const auto it = std::find_if(items.begin(), items.end(), [&](const MenuItem& i) { return i.text.find(wanted) != std::string::npos; });
    REQUIRE(it != items.end());
    REQUIRE(it->enabled);
    click("menu." + std::to_string(it - items.begin()));
    run(0.4);
}

void Rig::clickToast() {
    run(0.4);
    const RectF toast = where("toast");             // with room for its shadow; the button is at the right end
    const float x = toast.right() - static_cast<float>(kShadowRoom) - 22.0f;
    input->move(x, toast.cy());
    input->click(x, toast.cy());
    run(0.4);
}

std::vector<std::string> Rig::suggestions() const {
    std::vector<std::string> out;
    for (int i = 1; i < 10; ++i)
        if (const auto* c = dynamic_cast<const Chip*>(find("ai.suggestion." + std::to_string(i)))) out.push_back(c->text().in(ui));
    return out;
}

Json Rig::command(const std::string& name, Json params, const char* client) {
    CommandResult result = makeError("timeout", "no answer");
    if (client == nullptr) {
        result = session->run(name, std::move(params));
    } else {
        bool finished = false;
        runForAi(*session, Actor::ai(client), name, std::move(params), [&](CommandResult r) {
            result = std::move(r);
            finished = true;
        });
        until([&] { return finished; });
    }
    INFO(name << ": " << (result.ok() ? std::string() : result.error().message));
    REQUIRE(result.ok());
    return result->data;
}

TrackId Rig::track(const std::string& name) const {
    for (const auto& t : song().tracks)
        if (t->name == name) return t->id;
    FAIL("no track " << name);
    return {};
}

ClipId Rig::clip(const std::string& name) const {
    for (const auto& t : song().tracks)
        for (const auto& c : t->clips)
            if (c->name == name) return c->id;
    FAIL("no clip " << name);
    return {};
}

void Rig::picture(const std::string& path, float scale) {
    ui.requestFrame();
    frame();
    REQUIRE(gfx::savePng(renderView(ui, root, scale), path));
}

void makeSong(Rig& r) {
    for (const char* name : {"Drums", "Bass", "Keys"}) r.command("track_add", {{"name", name}});
    const auto clip = [&](const char* track, const char* name, int bar, int bars) {
        r.command("clip_add", {{"track", r.track(track).str()}, {"name", name}, {"at", std::to_string(bar) + ":1"}, {"length", std::to_string(bars) + " bars"}});
    };
    clip("Drums", "Beat", 1, 4);
    clip("Bass", "Bass line", 1, 4);
    clip("Bass", "Bass line 2", 5, 4);
    clip("Keys", "Chords", 1, 8);
    const auto fill = [&](const char* name, int bar) {
        Json notes = Json::array();
        for (int i = 0; i < 8; ++i) notes.push_back({{"p", 36 + 5 * (i % 3)}, {"at", std::to_string(bar + i / 2) + (i % 2 == 0 ? ":1" : ":3")}, {"len", 1.0}, {"v", 96}});
        r.command("notes_write", {{"clip", r.clip(name).str()}, {"notes", notes}});
    };
    fill("Bass line", 1);
    fill("Bass line 2", 5);
    fill("Chords", 1);
    r.run(0.2);
}

}  // namespace bitlody::testing
