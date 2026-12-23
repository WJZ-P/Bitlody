#include "ui/arrange/ParamPicker.h"

#include "api/ParamAccess.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/arrange/Lanes.h"
#include "ui/controls/List.h"
#include "ui/controls/TextField.h"
#include "ui/overlay/Search.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::arrange {

namespace {

constexpr int kWidth = 268, kHeight = 340, kEdge = 8, kField = 28;

struct Choice {
    ParamRef target;
    std::string name, group, icon;
    bool automated = false;
    SearchText title, other, words;
};

class Picker final : public View {
public:
    Picker(UiContext& context, TrackId track, const std::optional<std::pair<TrackId, ParamRef>>& lastMoved, const std::optional<ParamRef>& current, std::function<void(const ParamRef&)> choose)
        : View(context), search_(context, {"Search parameters", "搜索参数"}), list_(context), choose_(std::move(choose)) {
        id = "param_picker";
        collect(track);
        if (lastMoved && lastMoved->first == track)
            for (std::size_t i = 0; i < all_.size(); ++i)
                if (all_[i].target == lastMoved->second) last_ = static_cast<int>(i);
        search_.id = "param_picker.search";
        search_.staysOnReturn = true;
        search_.onChange = [this](const std::string& text) { filter(text); };
        search_.onCommit = [this](const std::string&) { take(list_.current()); };
        search_.onKey = [this](const juce::KeyPress& key) {
            const int code = key.getKeyCode();
            const bool moves = code == juce::KeyPress::upKey || code == juce::KeyPress::downKey || code == juce::KeyPress::pageUpKey || code == juce::KeyPress::pageDownKey;
            return moves && list_.keyPressed(key);
        };
        list_.id = "param_picker.list";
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
        for (std::size_t i = 0; current && i < rows_.size(); ++i)
            if (rows_[i].choice >= 0 && all_[static_cast<std::size_t>(rows_[i].choice)].target == *current) list_.setCurrent(static_cast<int>(i));
    }

    void resized() override {
        search_.setBounds(kEdge, kEdge, getWidth() - 2 * kEdge, kField);
        list_.setBounds(kEdge / 2, 2 * kEdge + kField, getWidth() - kEdge, getHeight() - 2 * kEdge - kField - kEdge / 2);
    }
    void parentHierarchyChanged() override {
        if (isShowing() || getParentComponent() != nullptr) search_.takeFocus();
    }

private:
    struct Row { int choice = -1; std::string heading; };       // -1: a heading

    void add(const Project& song, const Track& track, const ParamRef& target, const ParamSpec& spec, const std::string& group, const std::string& icon) {
        Choice c;
        c.target = target;
        c.name = nameOfParam(ui, song, target, spec).first;
        c.group = group;
        c.icon = icon;
        c.automated = std::any_of(track.automation.begin(), track.automation.end(), [&](const auto& l) { return l->target == target && !l->points.empty(); });
        c.title = SearchText(c.name);
        c.other = SearchText(ui.chinese ? spec.name : spec.nameZh);
        c.words = SearchText(group + " " + spec.group + " " + spec.groupZh + " " + spec.id);
        all_.push_back(std::move(c));
    }

    void collect(TrackId id) {
        const Project& song = ui.project();
        const Track* track = song.findTrack(id);
        if (track == nullptr) return;
        const std::string mixer = ui.tr("Mixer", "混音");
        for (const char* name : {"volume", "pan", "mute"})
            if (const ParamSpec* spec = mixerParam(name)) add(song, *track, ParamRef{{}, name}, *spec, mixer, "faders");
        for (const auto& send : track->sends) {
            const std::string name = "send:" + send.target.str();
            if (const ParamSpec* spec = mixerParam(name)) add(song, *track, ParamRef{{}, name}, *spec, mixer, "arrow-elbow-down-right");
        }
        for (const auto& d : track->devices) {
            const std::string group = d->name.empty() ? deviceKind(ui, *d) : deviceName(ui, *d);
            for (const ParamSpec& spec : ui.engine().deviceParams(d->id)) add(song, *track, ParamRef{d->id, spec.id}, spec, group, deviceIcon(*d));
        }
    }

    void filter(const std::string& typed) {
        rows_.clear();
        const auto terms = searchTerms(typed);
        if (terms.empty()) {
            if (last_ >= 0) {
                rows_.push_back({-1, ui.tr("Moved last", "最后动过的参数")});
                rows_.push_back({last_, {}});
            }
            // Two devices of the same kind have the same name but lists of their own, so the device decides as well.
            DeviceId device;
            for (std::size_t i = 0; i < all_.size(); ++i) {
                if (i == 0 || all_[i].target.device != device) rows_.push_back({-1, all_[i].group});
                device = all_[i].target.device;
                rows_.push_back({static_cast<int>(i), {}});
            }
        } else {
            std::vector<std::pair<float, int>> hits;
            for (std::size_t i = 0; i < all_.size(); ++i) {
                const Choice& c = all_[i];
                float score = 0.0f;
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
        out.text = c.name;
        out.icon = c.automated ? "bezier-curve" : c.icon;
        if (c.automated) out.iconTint = &Theme::accent;
        if (!search_.isEmpty()) out.detail = c.group;
        return out;
    }

    void take(int index) {
        if (index < 0 || index >= static_cast<int>(rows_.size()) || rows_[static_cast<std::size_t>(index)].choice < 0) return;
        const ParamRef target = all_[static_cast<std::size_t>(rows_[static_cast<std::size_t>(index)].choice)].target;
        const auto choose = std::exchange(choose_, nullptr);        // closing deletes this view
        if (ui.overlay != nullptr) ui.overlay->close();
        if (choose) choose(target);
    }

    SearchField search_;
    ListView list_;
    std::function<void(const ParamRef&)> choose_;
    std::vector<Choice> all_;
    std::vector<Row> rows_;
    int last_ = -1;
};

}  // namespace

void showParamPicker(UiContext& ui, View& owner, RectF anchor, TrackId track, const std::optional<std::pair<TrackId, ParamRef>>& lastMoved, const std::optional<ParamRef>& current, std::function<void(const ParamRef&)> choose) {
    if (ui.overlay != nullptr) ui.overlay->showPopup(std::make_unique<Picker>(ui, track, lastMoved, current, std::move(choose)), owner, anchor);
}

}  // namespace bitlody::ui::arrange
