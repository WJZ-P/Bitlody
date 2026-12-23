#include "ui/browser/Favourites.h"

#include "engine/Engine.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui::browser {

namespace {

constexpr const char* kPickerRecent = "ui.recent_devices";          // of the device picker, which shows five
constexpr std::size_t kMostPickerRecent = 5;

std::vector<std::string> keysIn(const Settings& settings, const char* name) {
    std::vector<std::string> out;
    for (const auto& key : settings.get(name, Json::array()))
        if (key.is_string() && Entry::parse(key.get<std::string>()).kind != Entry::Kind::none) out.push_back(key.get<std::string>());
    return out;
}

}  // namespace

bool Favourites::canHold(Entry::Kind kind) noexcept {
    switch (kind) {
        case Entry::Kind::device:
        case Entry::Kind::preset:
        case Entry::Kind::plugin:
        case Entry::Kind::file:
        case Entry::Kind::folder: return true;
        case Entry::Kind::none:
        case Entry::Kind::group:
        case Entry::Kind::failed:
        case Entry::Kind::media:
        case Entry::Kind::clip: break;
    }
    return false;
}

Favourites::Favourites(UiContext& context) : ui_(context) {
    read();
    connections_.push_back(ui_.session.settings().changed.connect([this](const std::string& key) {
        if (key != kStars && key != kRecent) return;
        read();
        changed();
    }));
    connections_.push_back(ui_.engine().plugins().catalogChanged.connect([this] {
        const auto before = all_;
        read();
        if (all_ != before) changed();
    }));
}

void Favourites::read() {
    stars_ = keysIn(ui_.session.settings(), kStars);
    recent_ = keysIn(ui_.session.settings(), kRecent);
    all_ = {stars_.begin(), stars_.end()};
    for (const auto& p : ui_.engine().plugins().plugins())
        if (p.favourite) all_.insert(Entry{Entry::Kind::plugin, p.ref.identifier, {}}.key());
}

void Favourites::set(const Entry& entry, bool on) {
    if (!canHold(entry.kind)) return;
    if (entry.kind == Entry::Kind::plugin) {
        ui_.run("plugin_favourite", {{"plugin", entry.id}, {"on", on}});
        return;
    }
    const std::string key = entry.key();
    std::vector<std::string> next = stars_;
    next.erase(std::remove(next.begin(), next.end(), key), next.end());
    if (on) next.push_back(key);
    if (next != stars_) ui_.session.settings().set(kStars, std::move(next));        // comes back through settings().changed
}

void Favourites::used(const Entry& entry) {
    if (!canHold(entry.kind) || entry.kind == Entry::Kind::folder) return;
    const std::string key = entry.key();
    std::vector<std::string> next = recent_;
    next.erase(std::remove(next.begin(), next.end(), key), next.end());
    next.insert(next.begin(), key);
    if (next.size() > kMostRecent) next.resize(kMostRecent);
    if (next != recent_) ui_.session.settings().set(kRecent, std::move(next));
    if (entry.kind == Entry::Kind::file) return;

    // The popup that adds devices has a short list of its own.
    Json list = Json::array();
    list.push_back({{"device", entry.id}, {"preset", entry.preset}});
    for (const auto& old : ui_.session.settings().get(kPickerRecent, Json::array()))
        if (old.is_object() && list.size() < kMostPickerRecent && !(old.value("device", std::string()) == entry.id && old.value("preset", std::string()) == entry.preset)) list.push_back(old);
    ui_.session.settings().set(kPickerRecent, std::move(list));
}

void Favourites::clearRecent() { ui_.session.settings().set(kRecent, Json::array()); }

}  // namespace bitlody::ui::browser
