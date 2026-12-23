#include "ui/song/DevicePicker.h"

#include "api/Session.h"
#include "ui/Overlay.h"
#include "ui/controls/List.h"
#include "ui/controls/TextField.h"
#include "ui/overlay/Search.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace bitlody::ui {

namespace {

constexpr int kWidth = 300, kHeight = 392, kEdge = 8, kField = 28;
constexpr const char* kRecentKey = "ui.recent_devices";

struct Choice {
    PickedDevice pick;
    std::string group;              // heading while nothing is typed
    std::string detail;             // at the right end
    std::string icon;
    SearchText title, other, words;
    bool plain = true;              // no preset: listed while nothing is typed
};

class Picker final : public View {
public:
    Picker(UiContext& context, std::vector<DeviceKind> kinds, std::function<void(const PickedDevice&)> choose)
        : View(context), search_(context, {"Search instruments, effects and presets", "搜索乐器、效果和预设"}), list_(context), choose_(std::move(choose)) {
        id = "device_picker";
        collect(kinds);
        search_.id = "device_picker.search";
        search_.staysOnReturn = true;
        search_.onChange = [this](const std::string& text) { filter(text); };
        search_.onCommit = [this](const std::string&) { take(list_.current()); };
        search_.onKey = [this](const juce::KeyPress& key) {
            const int code = key.getKeyCode();
            const bool moves = code == juce::KeyPress::upKey || code == juce::KeyPress::downKey || code == juce::KeyPress::pageUpKey || code == juce::KeyPress::pageDownKey;
            return moves && list_.keyPressed(key);
        };
        list_.id = "device_picker.list";
        list_.typeToFind = false;
        list_.emptyText = {"Nothing found", "没有找到"};
        list_.emptyIcon = "magnifying-glass";
        list_.rowAt = [this](int i) { return row(rows_[static_cast<std::size_t>(i)]); };
        list_.onActivate = [this](int i) { take(i); };
        list_.onSelect = [this] { requestFrame(); };
        addAndMakeVisible(search_);
        addAndMakeVisible(list_);
        filter({});
        setSize(kWidth, kHeight);
    }

    void resized() override {
        search_.setBounds(kEdge, kEdge, getWidth() - 2 * kEdge, kField);
        list_.setBounds(kEdge / 2, 2 * kEdge + kField, getWidth() - kEdge, getHeight() - 2 * kEdge - kField - kEdge / 2);
    }
    void parentHierarchyChanged() override {
        if (isShowing() || getParentComponent() != nullptr) search_.takeFocus();
    }

private:
    struct Row { int choice = -1; std::string heading; };     // -1: a heading

    void collect(const std::vector<DeviceKind>& kinds) {
        const auto wanted = [&](DeviceKind k) { return std::find(kinds.begin(), kinds.end(), k) != kinds.end(); };
        for (const auto& spec : builtinDevices()) {
            if (!wanted(spec.kind)) continue;
            const std::string name = ui.tr(spec.name, spec.nameZh);
            Choice c;
            c.pick = {spec.type, {}, name, spec.kind};
            c.group = ui.tr(spec.category, spec.categoryZh);
            c.icon = spec.icon;
            c.title = SearchText(name);
            c.other = SearchText(ui.chinese ? spec.name : spec.nameZh);
            c.words = SearchText(spec.type + " " + spec.category + " " + spec.categoryZh);
            all_.push_back(c);
            for (const auto& preset : spec.presets) {
                Choice p;
                p.pick = {spec.type, preset.name, ui.tr(preset.name, preset.nameZh), spec.kind};
                p.detail = name;
                p.icon = spec.icon;
                p.title = SearchText(p.pick.name);
                p.other = SearchText(ui.chinese ? preset.name : preset.nameZh);
                p.words = SearchText(spec.name + " " + spec.nameZh);
                p.plain = false;
                all_.push_back(std::move(p));
            }
        }
        for (const auto& info : ui.engine().plugins().plugins()) {
            const DeviceKind kind = info.isInstrument ? DeviceKind::instrument : info.isNoteEffect ? DeviceKind::noteEffect : DeviceKind::audioEffect;
            if (!wanted(kind)) continue;
            Choice c;
            c.pick = {info.ref.identifier, {}, info.ref.name, kind};
            c.group = info.favourite ? ui.tr("Favourite plug-ins", "收藏的插件") : ui.tr("Plug-ins", "插件");
            c.detail = info.ref.vendor;
            c.icon = "plug";
            c.title = SearchText(info.ref.name);
            c.words = SearchText(info.ref.vendor + " " + info.category + " " + info.ref.format);
            all_.push_back(std::move(c));
        }
        for (const auto& r : ui.session.settings().get(kRecentKey, Json::array()))
            if (r.is_object()) recent_.push_back({r.value("device", std::string()), r.value("preset", std::string())});
    }

    void filter(const std::string& typed) {
        rows_.clear();
        const auto terms = searchTerms(typed);
        if (terms.empty()) {
            const auto heading = [&](const std::string& text) { rows_.push_back({-1, text}); };
            bool any = false;
            for (const auto& [device, preset] : recent_)
                for (std::size_t i = 0; i < all_.size(); ++i)
                    if (all_[i].pick.device == device && all_[i].pick.preset == preset) {
                        if (!std::exchange(any, true)) heading(ui.tr("Recent", "最近用过"));
                        rows_.push_back({static_cast<int>(i), {}});
                    }
            std::vector<std::string> groups;
            for (const auto& c : all_)
                if (c.plain && std::find(groups.begin(), groups.end(), c.group) == groups.end()) groups.push_back(c.group);
            for (const auto& g : groups) {
                heading(g);
                for (std::size_t i = 0; i < all_.size(); ++i)
                    if (all_[i].plain && all_[i].group == g) rows_.push_back({static_cast<int>(i), {}});
            }
        } else {
            std::vector<std::pair<float, int>> hits;
            for (std::size_t i = 0; i < all_.size(); ++i) {
                const Choice& c = all_[i];
                float score = c.plain ? 1.0f : 0.0f;        // the device itself comes before its presets
                bool fits = true;
                for (const auto& term : terms) {
                    const float best = std::max({c.title.match(term), c.other.match(term) * 0.95f, c.words.match(term) * 0.6f});
                    fits &= best > 0.0f;
                    score += best;
                }
                if (fits) hits.emplace_back(score, static_cast<int>(i));
            }
            std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (const auto& h : hits) rows_.push_back({h.second, {}});
        }
        list_.setRowCount(static_cast<int>(rows_.size()));
        list_.scrollToTop();
        const auto first = std::find_if(rows_.begin(), rows_.end(), [](const Row& r) { return r.choice >= 0; });
        if (first != rows_.end()) list_.setCurrent(static_cast<int>(first - rows_.begin()), false);
    }

    ListRow row(const Row& r) const {
        ListRow out;
        if (r.choice < 0) {
            out.header = true;
            out.text = r.heading;
            return out;
        }
        const Choice& c = all_[static_cast<std::size_t>(r.choice)];
        out.text = c.pick.name;
        out.icon = c.icon;
        out.detail = c.detail;
        return out;
    }

    void take(int index) {
        if (index < 0 || index >= static_cast<int>(rows_.size()) || rows_[static_cast<std::size_t>(index)].choice < 0) return;
        const PickedDevice pick = all_[static_cast<std::size_t>(rows_[static_cast<std::size_t>(index)].choice)].pick;
        Json recent = Json::array({Json{{"device", pick.device}, {"preset", pick.preset}}});
        for (const auto& [device, preset] : recent_)
            if (recent.size() < 5 && !(device == pick.device && preset == pick.preset)) recent.push_back({{"device", device}, {"preset", preset}});
        ui.session.settings().set(kRecentKey, std::move(recent));
        const auto choose = std::move(choose_);             // closing deletes this view
        choose_ = nullptr;
        if (ui.overlay != nullptr) ui.overlay->close();
        if (choose) choose(pick);
    }

    SearchField search_;
    ListView list_;
    std::function<void(const PickedDevice&)> choose_;
    std::vector<Choice> all_;
    std::vector<Row> rows_;
    std::vector<std::pair<std::string, std::string>> recent_;
};

}  // namespace

Json PickedDevice::params(TrackId track) const {
    Json p = {{"track", track.str()}, {"device", device}};
    if (!preset.empty()) p["preset"] = preset;
    return p;
}

void showDevicePicker(UiContext& ui, View& owner, RectF anchor, std::vector<DeviceKind> kinds, std::function<void(const PickedDevice&)> choose) {
    if (ui.overlay != nullptr) ui.overlay->showPopup(std::make_unique<Picker>(ui, std::move(kinds), std::move(choose)), owner, anchor);
}

}  // namespace bitlody::ui
