#include "Rig.h"

#include "core/Edit.h"
#include "ui/overlay/Menu.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cmath>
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

Rig::Rig(int width, int height) : session(createSession(quiet())), ui(*session, resources()), root(ui), layer(ui, root), frames(ui, root), input(ui, root) {
    ui.chinese = false;
    root.setBounds(0, 0, width, height);
    root.setVisible(true);
    panel = createStepGrid(ui);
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

int Rig::settle() {
    int n = 0;
    while (frame()) {
        ++n;
        if (n > 900) FAIL("something keeps asking for frames");
    }
    return n;
}

void Rig::play(double seconds) {
    for (int i = 0, n = static_cast<int>(std::ceil(seconds * 60.0)); i < n; ++i) {
        session->engine().pump(static_cast<int>(session->engine().sampleRate() / 60.0));
        ui.requestFrame();
        frame();
    }
}

bool Rig::waitUntil(const std::function<bool()>& there) {
    for (int i = 0; i < 1000 && !there(); ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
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

TrackId Rig::addTrack(const std::string& name, const std::string& sound) {
    const auto id = TrackId::parse(command("track_add", {{"name", name}, {"type", "instrument"}, {"sound", sound}}).data.at("track").get<std::string>());
    REQUIRE(id.has_value());
    return *id;
}

ClipId Rig::addClip(TrackId track, int bar, int bars, const std::string& name) {
    ClipId id;
    REQUIRE(doc().edit(EditInfo("Test"), [&](Project& p) -> Result<void> {
        const auto made = edit::addMidiClip(p, track, bar * kBar, bars * kBar, name);
        if (!made) return made.error();
        id = *made;
        return {};
    }).ok());
    return id;
}

ClipId Rig::openDrums(int bars) {
    const ClipId id = addClip(addTrack("Drums", "drums"), 0, bars);
    show(id);
    return id;
}

void Rig::show(ClipId clip) {
    const Track* owner = nullptr;
    REQUIRE(song().findClip(clip, &owner) != nullptr);
    editor().clip = clip;
    editor().track = owner->id;
    editor().clips = {clip};
    editor().notes.clear();
    editor().notify();
    settle();
}

const Clip& Rig::clip() const {
    const Clip* c = song().findClip(editor().clip);
    REQUIRE(c != nullptr);
    return *c;
}

void Rig::note(int pitch, Tick start, Tick length, int velocity) {
    const ClipId id = editor().clip;
    REQUIRE(doc().edit(EditInfo("Test"), [&](Project& p) {
        return edit::editNotes(p, id, [&](MidiContent& m) -> Result<void> {
            Note n;
            n.start = start;
            n.length = length;
            n.pitch = static_cast<std::uint8_t>(pitch);
            n.velocity = static_cast<std::uint8_t>(velocity);
            m.notes.push_back(n);
            return {};
        });
    }).ok());
    settle();
}

std::string Rig::row(int pitch, Tick step) const {
    const auto layout = stepgrid::layoutOf(clip(), step);
    std::string out(static_cast<std::size_t>(layout.columns()), '-');
    for (const auto& n : clip().midi->notes)
        if (n.pitch == pitch)
            if (const int column = layout.columnOf(n.start); column >= 0) out[static_cast<std::size_t>(column)] = 'x';
    return out;
}

std::vector<Note> Rig::notes(int pitch) const {
    std::vector<Note> out;
    for (const auto& n : clip().midi->notes)
        if (n.pitch == pitch) out.push_back(n);
    return out;
}

// ---------------------------------------------------------------------------------------- looking
stepgrid::StepCells& Rig::cells() const {
    auto* cells = dynamic_cast<stepgrid::StepCells*>(find("steps.cells"));
    REQUIRE(cells != nullptr);
    return *cells;
}

RectF Rig::where(const std::string& id) const {
    const View* v = find(id);
    INFO("view " << id);
    REQUIRE(v != nullptr);
    return v->areaIn(root);
}

gfx::Point Rig::at(int row, int column) const {
    const RectF in = cells().areaIn(root), cell = cells().cellArea(row, column);
    return {in.x + cell.cx(), in.y + cell.cy()};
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

void Rig::hover(gfx::Point p, int mods) {
    input.move(p.x, p.y, juce::ModifierKeys(mods));
    settle();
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
