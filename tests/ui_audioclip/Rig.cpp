#include "Rig.h"

#include "core/Edit.h"
#include "engine/Engine.h"
#include "ui/overlay/Menu.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace bitlody::testing {

namespace {

SessionOptions quiet() {
    SessionOptions o;
    o.openAudioDevice = false;
    o.startServer = false;
    return o;
}

// JUCE lives as long as the test program, and so do the fonts that depend on it.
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

template <class T>
void collect(const juce::Component& from, std::vector<const T*>& found) {
    if (!from.isVisible()) return;
    if (const auto* one = dynamic_cast<const T*>(&from)) found.push_back(one);
    for (const auto* child : from.getChildren()) collect(*child, found);
}

}  // namespace

gfx::Resources& resources() {
    if (shared == nullptr) shared = std::make_unique<gfx::Resources>();
    return *shared;
}

AudioData hits(double seconds, int channels) {
    AudioData out;
    out.sampleRate = 44100.0;
    const auto frames = static_cast<std::size_t>(seconds * out.sampleRate);
    std::vector<float> x(frames, 0.0f);
    const auto apart = static_cast<std::size_t>(out.sampleRate / 2.0);
    for (std::size_t start = 0, n = 0; start < frames; start += apart, ++n) {
        const double level = n % 2 == 0 ? 0.5 : 0.12;
        for (std::size_t i = 0; i < 6000 && start + i < frames; ++i) {
            const double t = static_cast<double>(i) / out.sampleRate;
            x[start + i] += static_cast<float>(level * std::exp(-t * 30.0) * std::sin(2.0 * std::numbers::pi * 700.0 * t));
        }
    }
    for (int c = 0; c < channels; ++c) out.channels.push_back(x);
    return out;
}

Rig::Rig(int width, int height) : session(createSession(quiet())), ui(*session, resources()), root(ui), layer(ui, root), frames(ui, root), input(ui, root) {
    ui.chinese = false;
    root.setBounds(0, 0, width, height);
    root.setVisible(true);
    panel = createAudioEditor(ui);
    root.addAndMakeVisible(*panel);
    panel->setBounds(root.getLocalBounds());
    layer.attach();
    layer.resize();
    panel->takeFocus();
    settle();
}

Rig::~Rig() = default;

// ------------------------------------------------------------------------------------------- time
bool Rig::frame(double seconds) {
    now += seconds;
    return frames.make(now, root.getWidth(), root.getHeight(), 1.0f, list_);
}

void Rig::run(double seconds) {
    for (int i = 0, n = static_cast<int>(std::ceil(seconds * 60.0)); i < n; ++i) {
        ui.requestFrame();
        frame();
    }
}

void Rig::settle() {
    const double start = juce::Time::getMillisecondCounterHiRes();
    for (int n = 0; frame(); ++n) {
        if (n % 10 == 9) juce::MessageManager::getInstance()->runDispatchLoopUntil(2);     // recordings come from another thread
        if (juce::Time::getMillisecondCounterHiRes() - start > 20000.0) FAIL("something keeps asking for frames");
    }
}

bool Rig::waitUntil(const std::function<bool()>& there) {
    // Listening to a long recording takes a second, on a busy machine a lot more.
    const double start = juce::Time::getMillisecondCounterHiRes();
    while (!there() && juce::Time::getMillisecondCounterHiRes() - start < 90000.0) {
        juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
        frame(0.01);
    }
    return there();
}

// ------------------------------------------------------------------------------------------- song
CommandOutput Rig::command(const std::string& name, Json params) {
    auto r = session->run(name, std::move(params));
    INFO(name << ": " << (r ? std::string("ok") : r.error().message));
    REQUIRE(r.ok());
    settle();
    return std::move(*r);
}

void Rig::ai(const std::string& name, Json params) {
    bool done = false;
    std::string error;
    session->runAs(Actor::ai("Claude"), {}, name, std::move(params), [&](CommandResult r) {
        done = true;
        if (!r) error = r.error().message;
    });
    REQUIRE(waitUntil([&] { return done; }));
    INFO(name << ": " << error);
    REQUIRE(error.empty());
}

MediaId Rig::addMedia(const AudioData& audio, const std::string& name) {
    auto stored = session->engine().media().store(audio, name);
    REQUIRE(stored.ok());
    MediaId id;
    REQUIRE(doc().edit(EditInfo("Test"), [&](Project& p) -> Result<void> {
        stored->id = id = p.makeId<MediaId>();
        p.media.push_back(*stored);
        return {};
    }).ok());
    return id;
}

ClipId Rig::open() {
    const MediaId media = addMedia(hits(), "Hits");
    ClipId id;
    REQUIRE(doc().edit(EditInfo("Test"), [&](Project& p) -> Result<void> {
        edit::NewTrack options;
        options.type = TrackType::audio;
        options.name = "Audio";
        const auto track = edit::addTrack(p, options);
        if (!track) return track.error();
        edit::NewAudioClip clip;
        clip.media = media;
        clip.start = kBar;
        clip.name = "Hits";
        const auto made = edit::addAudioClip(p, *track, clip);
        if (!made) return made.error();
        id = *made;
        return {};
    }).ok());
    show(id);
    return id;
}

void Rig::show(ClipId clip) {
    const Track* owner = nullptr;
    REQUIRE(song().findClip(clip, &owner) != nullptr);
    editor().clip = clip;
    editor().track = owner->id;
    editor().clips = {clip};
    editor().notify();
    settle();
}

const Clip& Rig::clip() const {
    const Clip* c = song().findClip(editor().clip);
    REQUIRE(c != nullptr);
    return *c;
}

// ---------------------------------------------------------------------------------------- looking
audioclip::WaveView& Rig::wave() const {
    auto* wave = dynamic_cast<audioclip::WaveView*>(find("audio.wave"));
    REQUIRE(wave != nullptr);
    return *wave;
}

bool Rig::isShown(const std::string& id) const {
    return find(id) != nullptr;                             // finds only what is visible; isShowing() needs a real window
}

RectF Rig::where(const std::string& id) const {
    const View* v = find(id);
    INFO("view " << id);
    REQUIRE(v != nullptr);
    return v->areaIn(root);
}

float Rig::xOf(Tick tick) const { return wave().areaIn(root).x + wave().xOf(tick); }

gfx::Point Rig::at(Tick tick) const {
    const RectF r = wave().areaIn(root), window = wave().windowArea();
    return {xOf(tick), r.y + window.cy() + 12.0f};
}

std::vector<MenuItem> Rig::menu() const {
    std::vector<const MenuPanel*> panels;
    collect(root, panels);
    return panels.empty() ? std::vector<MenuItem>() : panels.front()->items();
}

const MenuItem* Rig::item(const std::vector<MenuItem>& items, const std::string& wanted) {
    for (const auto& i : items)
        if (i.text == wanted) return &i;
    for (const auto& i : items)
        if (const auto* inside = item(i.submenu, wanted)) return inside;
    return nullptr;
}

// ------------------------------------------------------------------------------------------ doing
void Rig::click(gfx::Point p, int mods, int clicks) {
    input.click(p.x, p.y, juce::ModifierKeys(mods), clicks);
    settle();
}

void Rig::click(const std::string& id, int mods, int clicks) {
    const RectF r = where(id);
    click(gfx::Point{r.cx(), r.cy()}, mods, clicks);
}

void Rig::press(gfx::Point p, int mods) {
    held_ = p;
    input.press(p.x, p.y, juce::ModifierKeys(mods));
    ui.requestFrame();
    frame();
}

void Rig::move(gfx::Point p, int mods) {
    held_ = p;
    input.drag(p.x, p.y, juce::ModifierKeys(mods));
    ui.requestFrame();
    frame();
}

void Rig::release(int mods) {
    input.release(held_.x, held_.y, juce::ModifierKeys(mods));
    settle();
}

void Rig::drag(gfx::Point from, gfx::Point to, int mods) {
    press(from, mods);
    for (int i = 1; i <= 8; ++i) move({from.x + (to.x - from.x) * static_cast<float>(i) / 8.0f, from.y + (to.y - from.y) * static_cast<float>(i) / 8.0f}, mods);
    release(mods);
}

void Rig::wheel(gfx::Point p, float dx, float dy, int mods) {
    constexpr float kNotch = 120.0f / 256.0f;
    input.wheel(p.x, p.y, dx * kNotch, dy * kNotch, juce::ModifierKeys(mods));
    settle();
}

bool Rig::key(const std::string& description) {
    const auto k = KeyCombo::parse(description);
    INFO("key " << description);
    REQUIRE(k.has_value());
    int mods = 0;
    if (k->main) mods |= juce::ModifierKeys::commandModifier;
    if (k->shift) mods |= juce::ModifierKeys::shiftModifier;
    if (k->alt) mods |= juce::ModifierKeys::altModifier;
    const bool used = input.key(juce::KeyPress(k->code, juce::ModifierKeys(mods), 0));
    settle();
    return used;
}

void Rig::choose(const std::string& wanted) {
    const auto items = menu();
    const MenuItem* const chosen = item(items, wanted);
    INFO("menu item " << wanted);
    REQUIRE(chosen != nullptr);
    REQUIRE(chosen->enabled);
    REQUIRE(chosen->action);
    const auto action = chosen->action;
    ui.overlay->close();
    settle();
    action();
    settle();
}

}  // namespace bitlody::testing
