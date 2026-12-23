#include "Rig.h"

#include "core/Edit.h"
#include "ui/overlay/Menu.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cmath>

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

std::vector<Note> sorted(std::vector<Note> notes) {
    std::sort(notes.begin(), notes.end(), [](const Note& a, const Note& b) { return a.start != b.start ? a.start < b.start : a.pitch != b.pitch ? a.pitch < b.pitch : a.id < b.id; });
    return notes;
}

}  // namespace

gfx::Resources& resources() {
    if (shared == nullptr) shared = std::make_unique<gfx::Resources>();
    return *shared;
}

std::string text(const std::vector<Note>& notes, bool velocity) {
    std::string out;
    for (const auto& n : sorted(notes)) {
        if (!out.empty()) out += " ";
        out += std::to_string(n.pitch) + "@" + std::to_string(n.start) + "+" + std::to_string(n.length);
        if (velocity) out += "v" + std::to_string(n.velocity);
    }
    return out;
}

Rig::Rig(int width, int height) : session(createSession(quiet())), ui(*session, resources()), root(ui), layer(ui, root), frames(ui, root), input(ui, root) {
    ui.chinese = false;
    // The settings of whoever runs the tests must not matter.
    for (const char* key : {"roll.lanes", "roll.lanesOpen", "roll.scaleHighlight", "roll.chords", "input.rightClickNotes"}) session->settings().set(key, nullptr);
    root.setBounds(0, 0, width, height);
    root.setVisible(true);
    editor().grid = kStep;
    panel = std::make_unique<PianoRoll>(ui);
    root.addAndMakeVisible(*panel);
    panel->setBounds(root.getLocalBounds());
    layer.attach();
    layer.resize();
    session->ui.toast = [this](const std::string& message, const std::string&) { toasts.push_back(message); };
    settle();
}

Rig::~Rig() { session->ui.toast = nullptr; }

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
        if (session->engine().transport().playing && n >= 60) break;      // then it never ends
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

TrackId Rig::addTrack(const std::string& name, const std::string& type) {
    const auto id = TrackId::parse(command("track_add", {{"name", name}, {"type", type}}).data.at("track").get<std::string>());
    REQUIRE(id.has_value());
    return *id;
}

ClipId Rig::addClip(TrackId track, int bar, int bars, std::initializer_list<Written> notes) {
    ClipId id;
    const auto done = doc().edit(EditInfo("Test"), [&](Project& p) -> Result<void> {
        const auto made = edit::addMidiClip(p, track, bar * kBar, bars * kBar, "Clip");
        if (!made) return made.error();
        id = *made;
        MidiContent& content = p.editClip(id)->midi.edit();
        for (const auto& w : notes) {
            Note n;
            n.id = p.makeId<NoteId>();
            n.start = w.start;
            n.length = w.length;
            n.pitch = static_cast<std::uint8_t>(w.pitch);
            n.velocity = static_cast<std::uint8_t>(w.velocity);
            content.notes.push_back(n);
        }
        std::sort(content.notes.begin(), content.notes.end(), noteOrder);
        return {};
    });
    REQUIRE(done.ok());
    return id;
}

void Rig::show(ClipId clip) {
    editor().clip = clip;
    editor().clips = {clip};
    editor().notes.clear();
    editor().notify();
    settle();
}

ClipId Rig::open(std::initializer_list<Written> notes, int bars, int bar) {
    const ClipId id = addClip(addTrack(), bar, bars, notes);
    show(id);
    panel->notes().takeFocus();
    settle();
    return id;
}

const Clip& Rig::clip() const {
    const Clip* c = song().findClip(editor().clip);
    REQUIRE(c != nullptr);
    return *c;
}

std::string Rig::text(bool velocity) const { return testing::text(notes(), velocity); }

std::string Rig::selected() const {
    std::vector<Note> out;
    for (const auto& n : notes())
        if (std::find(editor().notes.begin(), editor().notes.end(), n.id) != editor().notes.end()) out.push_back(n);
    return testing::text(out);
}

void Rig::select(std::initializer_list<std::size_t> indices) {
    const auto all = sorted(notes());
    std::vector<NoteId> ids;
    for (const std::size_t i : indices) ids.push_back(all.at(i).id);
    roll().select(ids);
    settle();
}

// ---------------------------------------------------------------------------------------- looking
RectF Rig::where(const std::string& id) const {
    const View* v = find(id);
    INFO("view " << id);
    REQUIRE(v != nullptr);
    return v->areaIn(root);
}

gfx::Point Rig::at(double tick, int pitch) const {
    const RectF r = panel->notes().areaIn(root);
    return {r.x + roll().time.toView(static_cast<double>(clip().start) + tick), r.y + roll().rowTop(pitch) + roll().rowHeight() * 0.5f};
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

void Rig::press(gfx::Point p, int mods, int clicks) {
    held_ = p;
    input.press(p.x, p.y, juce::ModifierKeys(mods), clicks);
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
