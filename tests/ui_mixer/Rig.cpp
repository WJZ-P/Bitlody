#include "Rig.h"

#include "ui/overlay/Bubble.h"
#include "ui/overlay/Menu.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/SongMenus.h"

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

}  // namespace

gfx::Resources& resources() {
    if (shared == nullptr) shared = std::make_unique<gfx::Resources>();
    return *shared;
}

Rig::Rig(int width, int height) : session(createSession(quiet())), ui(*session, resources()), root(ui), layer(ui, root), frames(ui, root), input(ui, root) {
    ui.chinese = false;
    root.setBounds(0, 0, width, height);
    root.setVisible(true);
    panel = std::make_unique<MixerPanel>(ui);
    panel->levels = [this](TrackId id) {
        const auto it = levels.find(id);
        return it != levels.end() ? it->second : MeterReading{};
    };
    root.addAndMakeVisible(*panel);
    panel->setBounds(root.getLocalBounds());
    layer.attach();
    layer.resize();
    session->ui.toast = [this](const std::string& text, const std::string&) { toasts.push_back(text); };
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
        if (n > 900) FAIL("something keeps asking for frames");
    }
    return n;
}

bool Rig::waitUntil(const std::function<bool()>& there) {
    for (int i = 0; i < 1000 && !there(); ++i) juce::MessageManager::getInstance()->runDispatchLoopUntil(10);
    return there();
}

// ------------------------------------------------------------------------------------------- song
const Track& Rig::track(TrackId id) const {
    const Track* t = song().findTrack(id);
    INFO("track " << id.str());
    REQUIRE(t != nullptr);
    return *t;
}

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

TrackId Rig::add(const std::string& name, const std::string& type) {
    const auto id = TrackId::parse(command("track_add", {{"name", name}, {"type", type}}).data.at("track").get<std::string>());
    REQUIRE(id.has_value());
    settle();
    return *id;
}

DeviceId Rig::addDevice(TrackId id, const std::string& type) {
    const auto device = DeviceId::parse(command("device_add", {{"track", id.str()}, {"device", type}}).data.at("device").get<std::string>());
    REQUIRE(device.has_value());
    settle();
    return *device;
}

TrackId Rig::group(const std::vector<TrackId>& tracks, const std::string& name) {
    Json ids = Json::array();
    for (const TrackId t : tracks) ids.push_back(t.str());
    command("track_group", {{"track", ids}, {"name", name}});
    settle();
    const TrackId parent = track(tracks.front()).parent;
    REQUIRE(track(parent).name == name);
    return parent;
}

void Rig::pick(const std::vector<TrackId>& tracks) {
    for (std::size_t i = 0; i < tracks.size(); ++i) selectTrack(ui, tracks[i], juce::ModifierKeys(i == 0 ? 0 : kCtrl));
    settle();
}

std::vector<std::string> Rig::order() const {
    std::vector<std::string> names;
    for (const auto& t : song().tracks) {
        std::string name = t->name;
        for (TrackId up = t->parent; up; up = track(up).parent) name = track(up).name + "/" + name;
        names.push_back(std::move(name));
    }
    return names;
}

// ---------------------------------------------------------------------------------------- looking
Strip& Rig::strip(TrackId id) const {
    Strip* s = panel->strip(id);
    INFO("strip of " << id.str());
    REQUIRE(s != nullptr);
    return *s;
}

gfx::Point Rig::handle(TrackId id) const {
    auto& fader = strip(id).fader();
    const RectF r = fader.areaIn(root);
    return {r.x + fader.centreX(), r.y + fader.yOf(track(id).volumeDb)};
}

std::vector<MenuItem> Rig::menu() const {
    std::vector<const MenuPanel*> panels;
    collect(root, panels);
    return panels.empty() ? std::vector<MenuItem>() : panels.front()->items();
}

int Rig::bubbles() const {
    std::vector<const Bubble*> all;
    collect(root, all);
    return static_cast<int>(std::count_if(all.begin(), all.end(), [](const Bubble* b) { return b->isShown(); }));
}

const MenuItem* Rig::item(const std::vector<MenuItem>& items, const std::string& text) {
    for (const auto& i : items) {
        if (i.text.find(text) != std::string::npos) return &i;
        if (const auto* inside = item(i.submenu, text)) return inside;
    }
    return nullptr;
}

// ------------------------------------------------------------------------------------------ doing
void Rig::click(const std::string& id, int mods, int clicks) {
    const RectF r = where(id);
    input.click(r.cx(), r.cy(), juce::ModifierKeys(mods), clicks);
    settle();
}

void Rig::pressAt(gfx::Point at, int mods, int clicks) {
    downX_ = atX_ = at.x;
    downY_ = atY_ = at.y;
    input.press(at.x, at.y, juce::ModifierKeys(mods), clicks);
    ui.requestFrame();
    frame();
}

void Rig::press(const std::string& id, int mods) {
    const RectF r = where(id);
    pressAt({r.cx(), r.cy()}, mods);
}

void Rig::move(float dx, float dy, int mods) {
    atX_ = downX_ + dx;
    atY_ = downY_ + dy;
    input.drag(atX_, atY_, juce::ModifierKeys(mods));
    ui.requestFrame();
    frame();
}

void Rig::release(int mods) {
    input.release(atX_, atY_, juce::ModifierKeys(mods));
    settle();
}

void Rig::drag(const std::string& id, float dx, float dy, int mods) {
    press(id, mods);
    for (int i = 1; i <= 8; ++i) move(dx * static_cast<float>(i) / 8.0f, dy * static_cast<float>(i) / 8.0f, mods);
    release(mods);
}

void Rig::wheel(const std::string& id, float dy, int mods) {
    const RectF r = where(id);
    input.wheel(r.cx(), r.cy(), 0.0f, dy, juce::ModifierKeys(mods));
    settle();
}

bool Rig::key(const std::string& description) {
    const auto k = KeyCombo::parse(description);
    REQUIRE(k.has_value());
    int mods = 0;
    if (k->main) mods |= juce::ModifierKeys::commandModifier;
    if (k->shift) mods |= juce::ModifierKeys::shiftModifier;
    if (k->alt) mods |= juce::ModifierKeys::altModifier;
    const bool used = input.key(juce::KeyPress(k->code, juce::ModifierKeys(mods), 0));
    ui.requestFrame();
    frame();
    return used;
}

void Rig::choose(const std::string& text) {
    // The rows on the way to the item: "menu.4", "menu.4.1".
    const auto items = menu();
    std::vector<std::string> rows;
    const std::function<bool(const std::vector<MenuItem>&, const std::string&)> search = [&](const std::vector<MenuItem>& list, const std::string& path) {
        for (std::size_t i = 0; i < list.size(); ++i) {
            const std::string row = path + "." + std::to_string(i);
            rows.push_back(row);
            if (list[i].text.find(text) != std::string::npos || search(list[i].submenu, row)) return true;
            rows.pop_back();
        }
        return false;
    };
    INFO("menu item " << text);
    REQUIRE(search(items, "menu"));
    const MenuItem* const chosen = item(items, text);
    REQUIRE(chosen->enabled);
    for (const auto& row : rows) {
        const RectF r = where(row);
        if (root.getComponentAt(juce::Point<int>(static_cast<int>(r.cx()), static_cast<int>(r.cy()))) != find(row)) {
            // A long menu in a low window: the row has been scrolled away.
            REQUIRE(chosen->action);
            ui.overlay->close();
            settle();
            chosen->action();
            break;
        }
        input.click(r.cx(), r.cy());
        settle();
    }
    settle();
}

MeterReading levelOf(double peakDb, double averageDb) {
    const auto peak = static_cast<float>(dbToGain(peakDb)), average = static_cast<float>(dbToGain(averageDb));
    return {peak, peak, average, average};
}

}  // namespace bitlody::testing
