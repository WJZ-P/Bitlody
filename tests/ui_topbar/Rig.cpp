#include "Rig.h"

#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::testing {

namespace {

std::unique_ptr<gfx::Resources> shared;

// JUCE lives as long as the test program, and so do the fonts that depend on it.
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

Rig::Rig(int width, int height) : session(createSession(quiet())), ui(*session, resources()), root(ui), bar(std::make_unique<TopBar>(ui)) {
    ui.chinese = false;
    root.id = "root";
    root.setBounds(0, 0, width, height);
    root.setVisible(true);
    root.addAndMakeVisible(*bar);
    bar->setBounds(0, 0, width, metrics::topBar);
    layer = std::make_unique<OverlayLayer>(ui, root);
    layer->attach();
    layer->resize();
    maker = std::make_unique<FrameMaker>(ui, root);
    input = std::make_unique<InputSimulator>(ui, root);
    session->ui.toast = [this](const std::string& text, const std::string&) { errors.push_back(text); };
    bar->tempo().clock = [this] { return now; };
    frames(2);
}

Rig::~Rig() { session->ui.toast = nullptr; }

TrackId Rig::addTrack(const std::string& name, bool notes) {
    const auto made = session->run("track_add", {{"name", name}, {"type", notes ? "instrument" : "audio"}});
    REQUIRE(made);
    const auto id = TrackId::parse(made->data.at("track").get<std::string>());
    REQUIRE(id.has_value());
    if (notes)
        REQUIRE(doc().edit(EditInfo("Add notes", Actor::user()), [&](Project& p) -> Result<void> {
            Clip c;
            c.id = p.makeId<ClipId>();
            c.name = name;
            c.length = 16 * kTicksPerBeat;
            for (int i = 0; i < 16; ++i) {
                Note n;
                n.id = p.makeId<NoteId>();
                n.start = i * kTicksPerBeat;
                n.length = kTicksPerBeat * 3 / 4;
                n.pitch = static_cast<std::uint8_t>(48 + (i * 7) % 24);
                n.velocity = 90;
                c.midi.edit().notes.push_back(n);
            }
            p.editTrack(*id)->clips.emplace_back(std::move(c));
            return {};
        }));
    return *id;
}

bool Rig::frame(double seconds, bool force) {
    now += seconds;
    return maker->make(now, root.getWidth(), root.getHeight(), 1.0f, list_, force);
}

void Rig::frames(int count) {
    for (int i = 0; i < count; ++i) frame(1.0 / 60.0, true);
}

int Rig::settle() {
    int n = 0;
    while (frame()) {
        ++n;
        if (n > 1200) FAIL("something keeps asking for frames");
    }
    return n;
}

void Rig::play(double seconds) {
    for (int i = 0, n = static_cast<int>(std::lround(seconds * 60.0)); i < n; ++i) {
        engine().pump(800);                         // a sixtieth of a second at 48 kHz
        frame(1.0 / 60.0, true);
    }
}

bool Rig::waitUntil(const std::function<bool()>& there, int milliseconds) {
    const auto end = juce::Time::getMillisecondCounter() + static_cast<juce::uint32>(milliseconds);
    while (!there() && juce::Time::getMillisecondCounter() < end) {
        juce::MessageManager::getInstance()->runDispatchLoopUntil(5);
        frame(0.005, true);
    }
    return there();
}

RectF Rig::where(const std::string& id) const {
    const View* view = find(id);
    INFO("view " << id);
    REQUIRE(view != nullptr);
    REQUIRE(view->isVisible());
    return view->areaIn(root);
}

bool Rig::shows(const std::string& id) const {
    const View* view = find(id);
    if (view == nullptr) return false;
    for (const juce::Component* c = view; c != nullptr && c != &root; c = c->getParentComponent())
        if (!c->isVisible()) return false;
    return true;
}

void Rig::drag(const std::string& id, float fromX, float up, juce::ModifierKeys mods, bool release) {
    const RectF r = where(id);
    const float x = r.x + fromX, y = r.y + 16.0f;
    input->move(x, y, mods);
    input->press(x, y, mods);
    const int pieces = std::max(1, static_cast<int>(std::abs(up) / 4.0f));
    for (int i = 1; i <= pieces; ++i) {
        input->drag(x, y - up * static_cast<float>(i) / static_cast<float>(pieces), mods);
        frame(1.0 / 60.0, true);
    }
    if (release) input->release(x, y - up, mods);
}

bool Rig::key(const std::string& description) {
    const auto k = KeyCombo::parse(description);
    REQUIRE(k.has_value());
    int mods = 0;
    if (k->main) mods |= juce::ModifierKeys::commandModifier;
    if (k->shift) mods |= juce::ModifierKeys::shiftModifier;
    if (k->alt) mods |= juce::ModifierKeys::altModifier;
    return input->key(juce::KeyPress(k->code, juce::ModifierKeys(mods), description == "space" ? ' ' : static_cast<juce::juce_wchar>(0)));
}

std::string Rig::hint() {
    const auto* view = dynamic_cast<View*>(ui.hovered.getComponent());
    return view != nullptr ? const_cast<View*>(view)->hintText() : std::string();
}

const MenuItem* Rig::item(const std::vector<MenuItem>& items, const std::string& path) {
    const auto end = path.find('>');
    const std::string first = path.substr(0, end);
    for (const auto& i : items) {
        if (i.separator || i.text.find(first) == std::string::npos) continue;
        return end == std::string::npos ? &i : item(i.submenu, path.substr(end + 1));
    }
    return nullptr;
}

}  // namespace bitlody::testing
