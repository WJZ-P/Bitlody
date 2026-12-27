// The panel of a plug-in: its parameters to search, with favourites and those that were moved last, and the
// button that opens its own window. While it is loading, missing or broken the panel says so, and what to do.
#include "core/Document.h"
#include "engine/Engine.h"
#include "ui/Overlay.h"
#include "ui/controls/Button.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Indicators.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/TextField.h"
#include "ui/controls/Value.h"
#include "ui/devices/DeviceActions.h"
#include "ui/devices/ChainTiles.h"
#include "ui/devices/DeviceCard.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/overlay/Search.h"
#include "ui/song/DevicePicker.h"
#include "ui/song/SongMenus.h"
#include "ui/song/SongParam.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

namespace fonts = gfx::fonts;

constexpr const char* kFavourites = "plugins.favourite_params";        // {"identifier of the plug-in": ["cutoff", ...]}
constexpr int kRowHeight = 25;

// ------------------------------------------------------------------------------------ parameters
// What the panel knows about the parameters. Shared by the list and its rows.
class PluginModel {
public:
    explicit PluginModel(DeviceLink& link) : link(link) { reload(); }
    DeviceLink& link;
    std::vector<ParamSpec> params;
    std::vector<SearchText> texts;                          // of the names, for searching
    std::vector<bool> favourite;
    std::vector<int> moved;                                 // the last ones that were changed in the window of the plug-in, newest first

    void reload() {
        params = link.ui.engine().deviceParams(link.id);
        texts.clear();
        for (const auto& p : params) texts.emplace_back(p.name + (p.group.empty() ? "" : " " + p.group));
        favourite.assign(params.size(), false);
        const Json all = link.ui.session.settings().get<Json>(kFavourites, Json::object());
        if (const auto mine = all.find(link.device().plugin.identifier); all.is_object() && mine != all.end() && mine->is_array())
            for (const auto& id : *mine)
                for (std::size_t i = 0; i < params.size(); ++i)
                    if (id.is_string() && params[i].id == id.get<std::string>()) favourite[i] = true;
    }
    void setFavourite(int i, bool on) {
        favourite[static_cast<std::size_t>(i)] = on;
        Json all = link.ui.session.settings().get<Json>(kFavourites, Json::object());
        if (!all.is_object()) all = Json::object();
        Json mine = Json::array();
        for (std::size_t k = 0; k < params.size(); ++k)
            if (favourite[k]) mine.push_back(params[k].id);
        if (mine.empty()) all.erase(link.device().plugin.identifier);
        else all[link.device().plugin.identifier] = std::move(mine);
        link.ui.session.settings().set(kFavourites, std::move(all));
    }
    void touched(int i) {
        if (i < 0 || i >= static_cast<int>(params.size())) return;
        moved.erase(std::remove(moved.begin(), moved.end(), i), moved.end());
        moved.insert(moved.begin(), i);
        if (moved.size() > 8) moved.resize(8);
    }
};

// One parameter: name, slider, value and star. The rows are used again for others while the list scrolls.
class ParamRow final : public View {
public:
    ParamRow(PluginModel& model, int param) : View(model.link.ui), model_(model), slider_(model.link.ui, spec(model, param)), star_(model.link.ui, "star", {"Favourite", "收藏"}, Button::Look::flat), song_(slider_, model.link.track, {model.link.id, spec(model, param).id}) {
        setInterceptsMouseClicks(false, true);
        slider_.gripRadius = 4.5f;
        slider_.tint = model.link.tint;
        slider_.format = [this](double v) { return ui.engine().paramText(model_.link.id, slider_.spec().id, v); };
        star_.toggles = true;
        star_.iconSize = 12.0f;
        star_.onToggle = [this](bool on) {
            model_.setFavourite(param_, on);
            star_.setIcon(on ? "star.fill" : "star");
        };
        addAndMakeVisible(slider_);
        addAndMakeVisible(star_);
        bind(param);
    }
    int param() const noexcept { return param_; }
    void bind(int param) {
        if (param_ == param) return;
        param_ = param;
        const ParamSpec& s = spec(model_, param);
        slider_.setSpec(s);
        slider_.id = "device." + model_.link.id.str() + "." + s.id;
        song_.setTarget(model_.link.track, {model_.link.id, s.id});
        const bool on = model_.favourite[static_cast<std::size_t>(param)];
        star_.setOn(on);
        star_.setIcon(on ? "star.fill" : "star");
        shownValue_ = -1.0;
        requestFrame();
    }
    void tick(double) override {
        song_.update();
        const double now = ui.engine().paramValue(model_.link.id, slider_.spec().id);
        if (now != shownValue_) {
            shownValue_ = now;
            value_ = ui.engine().paramText(model_.link.id, slider_.spec().id, now);
            requestFrame();
        }
        // The star shows up under the pointer, and stays where it is lit.
        star_.opacity = star_.isOn() || isHovered() ? 1.0f : 0.0f;
    }
    void resized() override {
        const int w = getWidth(), h = getHeight();
        star_.setBounds(0, (h - 20) / 2, 20, 20);
        slider_.setBounds(static_cast<int>(static_cast<float>(w) * 0.48f), 1, static_cast<int>(static_cast<float>(w) * 0.28f), h - 2);
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        if (isHovered()) c.box(area().inset(0.0f, 1.0f), t.raised.withAlpha(0.45f), t.controlRadius);
        const gfx::ScopedVerbatim literal(c);
        c.textIn(fonts::small, {22.0f, 0.0f, area().w * 0.48f - 26.0f, area().h}, slider_.spec().name, t.text.mix(t.textDim, 0.25f));
        c.textIn(fonts::small, {area().w * 0.77f, 0.0f, area().w * 0.23f - 6.0f, area().h}, value_, t.textDim, Align::right);
        c.rect({22.0f, area().h - c.hairline(), area().w - 28.0f, c.hairline()}, t.lineSoft.fade(0.6f));
    }

private:
    static const ParamSpec& spec(const PluginModel& model, int param) { return model.params[static_cast<std::size_t>(param)]; }
    class RowSlider final : public Slider {
    public:
        using Slider::Slider;
        void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
            if (e.mods.isAltDown()) Slider::mouseWheelMove(e, wheel);
            else View::mouseWheelMove(e, wheel);            // the list scrolls
        }
    };
    PluginModel& model_;
    RowSlider slider_;
    IconButton star_;
    SongParam song_;
    int param_ = -1;
    double shownValue_ = -1.0;
    std::string value_;
};

// The list makes rows only for what is visible: some plug-ins have thousands of parameters.
class ParamList final : public View {
public:
    explicit ParamList(PluginModel& model) : View(model.link.ui), model_(model) {
        id = "device." + model.link.id.str() + ".params";
        addAndMakeVisible(bar_);
        bar_.onMove = [this] { requestFrame(); };
    }
    Caption emptyText;
    void show(std::vector<int> params) {
        if (shown_ == params) return;
        const bool same = shown_.size() == params.size();
        shown_ = std::move(params);
        if (!same) scroll_.moveTo(0.0, false);
        stale_ = true;
        requestFrame();
    }
    void rebuild() {                                        // the parameters are others now
        rows_.clear();
        shown_.clear();
        stale_ = true;
    }
    int size() const noexcept { return static_cast<int>(shown_.size()); }
    void resized() override {
        bar_.setBounds(getWidth() - ScrollBar::kThickness, 0, ScrollBar::kThickness, getHeight());
        stale_ = true;
        requestFrame();
    }
    void tick(double dt) override {
        scroll_.setExtent(static_cast<double>(size()) * kRowHeight, getHeight());
        if (scroll_.step(dt)) requestFrame();
        if (!stale_ && scroll_.position() == placedAt_) return;
        stale_ = false;
        placedAt_ = scroll_.position();
        const int first = std::max(0, static_cast<int>(scroll_.position() / kRowHeight)), last = std::min(size(), static_cast<int>((scroll_.position() + getHeight()) / kRowHeight) + 1);
        const auto wanted = static_cast<std::size_t>(std::max(0, last - first));
        // A row keeps its parameter while it is in sight, so that a slider under the hand does not change.
        std::vector<std::unique_ptr<ParamRow>> rows(wanted), spare;
        for (auto& row : rows_) {
            const auto at = std::find(shown_.begin() + first, shown_.begin() + last, row->param());
            if (at != shown_.begin() + last && rows[static_cast<std::size_t>(at - shown_.begin()) - static_cast<std::size_t>(first)] == nullptr) rows[static_cast<std::size_t>(at - shown_.begin()) - static_cast<std::size_t>(first)] = std::move(row);
            else spare.push_back(std::move(row));
        }
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const int param = shown_[static_cast<std::size_t>(first) + i];
            if (rows[i] == nullptr && !spare.empty()) {
                rows[i] = std::move(spare.back());
                spare.pop_back();
                rows[i]->bind(param);
            } else if (rows[i] == nullptr) {
                rows[i] = std::make_unique<ParamRow>(model_, param);
                addAndMakeVisible(*rows[i], 0);
            }
            rows[i]->setBounds(4, juce::roundToInt(static_cast<double>((first + static_cast<int>(i)) * kRowHeight) - scroll_.position()), getWidth() - 12, kRowHeight);
        }
        rows_ = std::move(rows);
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        c.box(area(), t.inset, t.controlRadius + 1.0f);
        if (shown_.empty()) c.textIn(fonts::small, area().inset(10.0f), emptyText.in(ui), t.textFaint, Align::center);
    }
    void drawOver(Canvas& c) override { c.outline(area(), theme().line.withAlpha(0.5f), theme().controlRadius + 1.0f); }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        const float distance = wheelDistance(wheel.deltaY, wheel);
        if (ui.pressed != nullptr && isParentOf(ui.pressed)) return;        // a slider is held: its row must not leave
        if (!scroll_.canScroll() || distance == 0.0f || e.mods.isAnyModifierKeyDown()) {
            View::mouseWheelMove(e, wheel);
            return;
        }
        scroll_.moveBy(-distance, !wheel.isSmooth && !ui.reducedMotion);
        bar_.wake();
        requestFrame();
    }

private:
    PluginModel& model_;
    std::vector<int> shown_;
    std::vector<std::unique_ptr<ParamRow>> rows_;
    Scroller scroll_;
    ScrollBar bar_{ui, scroll_, true};
    double placedAt_ = -1.0;
    bool stale_ = true;                                     // the rows have to be put in their places again
};

// ---------------------------------------------------------------------------------------- trouble
// Instead of the parameters: loading, missing with similar plug-ins, or an error.
class TroubleView final : public View {
public:
    explicit TroubleView(DeviceLink& link)
        : View(link.ui), link_(link), spinner_(link.ui), again_(link.ui, {"Try again", "重试"}, "arrow-clockwise"), replace_(link.ui, {"Replace…", "替换…"}, "arrows-left-right"), remove_(link.ui, {"Remove", "移除"}, "trash", Button::Look::flat) {
        setInterceptsMouseClicks(false, true);
        const std::string id = "device." + link.id.str();
        again_.id = id + ".retry";
        replace_.id = id + ".replace";
        remove_.id = id + ".remove";
        again_.onClick = [this] {
            if (status_.state == DeviceState::missing) ui.run("plugin_scan");       // it may have been installed since
            else devices::reload(ui, link_.id);
        };
        replace_.onClick = [this] {
            const auto role = devices::roleOf(ui, link_.device());
            const DeviceKind kind = role == edit::DeviceRole::instrument ? DeviceKind::instrument : role == edit::DeviceRole::noteEffect ? DeviceKind::noteEffect : DeviceKind::audioEffect;
            UiContext* context = &ui;
            showDevicePicker(ui, replace_, replace_.area(), {kind}, [context, device = link_.id](const PickedDevice& picked) { devices::replace(*context, device, picked.params({})); });
        };
        remove_.onClick = [this] { devices::remove(ui, {link_.id}); };
        for (View* v : {static_cast<View*>(&spinner_), static_cast<View*>(&again_), static_cast<View*>(&replace_), static_cast<View*>(&remove_)}) addAndMakeVisible(*v);
        catalog_ = ui.engine().plugins().catalogChanged.connect([this] { findSimilar(); });
    }
    void show(const DeviceStatus& status) {
        if (status_.state != status.state) since_ = ui.now;
        status_ = status;
        findSimilar();
        resized();
        requestFrame();
    }
    void tick(double) override {
        const bool loading = status_.state == DeviceState::loading;
        // Most plug-ins are there at once; a picture that only flashes would be a nuisance.
        const bool late = loading && ui.now - since_ > 0.25;
        spinner_.setVisible(late);
        if (loading) requestFrame();
        if (std::exchange(late_, late) != late) requestFrame();
    }
    void resized() override {
        const int w = getWidth(), h = getHeight(), y = std::min(h - 28, textTop() + 62 + static_cast<int>(similar_.size()) * 26);
        spinner_.setBounds(w / 2 - 12, h / 2 - 30, 24, 24);
        const bool trouble = status_.state != DeviceState::loading;
        for (View* v : {static_cast<View*>(&again_), static_cast<View*>(&replace_), static_cast<View*>(&remove_)}) v->setVisible(trouble);
        const int a = again_.idealWidth(), r = replace_.idealWidth(), d = remove_.idealWidth(), all = a + r + d + 12;
        int x = std::max(0, (w - all) / 2);
        again_.setBounds(x, y, a, 26);
        replace_.setBounds(x += a + 6, y, r, 26);
        remove_.setBounds(x += r + 6, y, d, 26);
        for (std::size_t i = 0; i < similar_.size(); ++i) similar_[i]->setBounds(std::max(0, w / 2 - 130), textTop() + 54 + static_cast<int>(i) * 26, std::min(w, 260), 24);
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const std::string name = link_.device().plugin.name.empty() ? link_.device().name : link_.device().plugin.name;
        const float w = area().w;
        if (status_.state == DeviceState::loading) {
            if (late_) c.textIn(fonts::body, {0.0f, area().cy() + 4.0f, w, 20.0f}, ui.tr("Loading ", "正在加载 ") + name + "…", t.textDim, Align::center);
            return;
        }
        const bool missing = status_.state == DeviceState::missing;
        const auto top = static_cast<float>(textTop());
        if (top >= 40.0f) c.iconIn(missing ? "plugs" : "warning", {0.0f, top - 40.0f, w, 32.0f}, 28.0f, t.warn);
        c.textIn(fonts::strong, {8.0f, top, w - 16.0f, 20.0f}, missing ? name + ui.tr(" is not installed", " 没有安装") : name + ui.tr(" could not be loaded", " 加载失败"), t.text, Align::center);
        const std::string more = missing ? (similar_.empty() ? ui.tr("The song keeps its settings until it is back", "歌曲会保留它的设置，装好后自动恢复") : ui.tr("Something similar is there:", "有相近的插件可以代替：")) : status_.message;
        more_.draw(c, more, w / 2.0f, top + 21.0f, std::min(w - 16.0f, 340.0f), top + 53.0f, t.textDim);
    }

private:
    int textTop() const { return std::max(4, (getHeight() - 100 - static_cast<int>(similar_.size()) * 26) / 2 + (getHeight() > 170 ? 26 : 0)); }
    // The same name from another format or vendor, or a name with a word in common.
    void findSimilar() {
        std::vector<PluginInfo> best;
        if (status_.state == DeviceState::missing) {
            const auto& wanted = link_.device().plugin;
            const bool instrument = devices::roleOf(ui, link_.device()) == edit::DeviceRole::instrument;
            const auto terms = searchTerms(wanted.name.empty() ? link_.device().name : wanted.name);
            std::vector<std::pair<float, PluginInfo>> found;
            for (const auto& p : ui.engine().plugins().plugins()) {
                if (p.isInstrument != instrument) continue;
                const SearchText name(p.ref.name);
                float fit = 0.0f;
                for (const auto& term : terms) fit += term.size() > 2 ? name.match(term) : 0.0f;
                if (fit > 7.0f) found.emplace_back(fit + (p.ref.vendor == wanted.vendor ? 2.0f : 0.0f), p);
            }
            std::stable_sort(found.begin(), found.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
            for (std::size_t i = 0; i < found.size() && i < 3; ++i) best.push_back(std::move(found[i].second));
        }
        // The buttons stay while they say the same: this can be the answer to a click on one of them.
        std::vector<std::string> names;
        for (const auto& p : best) names.push_back(p.ref.identifier);
        if (names == names_) return;
        names_ = std::move(names);
        similar_.clear();
        for (const auto& p : best) {
            const std::string text = p.ref.name + "  ·  " + p.ref.format;
            auto button = std::make_unique<Button>(ui, Caption{text, text}, "arrow-elbow-down-right");
            button->id = "device." + link_.id.str() + ".similar." + std::to_string(similar_.size());
            button->setTip({"Use this one instead", "改用这个插件"});
            UiContext* context = &ui;
            button->onClick = [context, device = link_.id, plugin = p.ref.identifier] { devices::replace(*context, device, {{"device", plugin}}); };
            addAndMakeVisible(*button);
            similar_.push_back(std::move(button));
        }
        resized();
        requestFrame();
    }
    DeviceLink& link_;
    DeviceStatus status_;
    Spinner spinner_;
    Button again_, replace_, remove_;
    StackedText more_;
    std::vector<std::unique_ptr<Button>> similar_;
    std::vector<std::string> names_;                        // identifiers of those
    Connection catalog_;
    double since_ = 0.0;
    bool late_ = false;
};

// ------------------------------------------------------------------------------------------- panel
class PluginBody final : public DeviceBody {
public:
    explicit PluginBody(DeviceLink& link)
        : DeviceBody(link), model_(link), open_(link.ui, {"Open window", "打开窗口"}, "arrow-square-out"), search_(link.ui, {"Search parameters", "搜索参数"}),
          filter_(link.ui, {wordSegment({"All", "全部"}), pictureSegment("star", {"Favourites", "收藏的参数"}), pictureSegment("clock-counter-clockwise", {"Moved last in the window of the plug-in", "最近在插件窗口里动过的参数"})}), list_(model_), trouble_(link) {
        const std::string id = "device." + link.id.str();
        open_.id = id + ".window";
        open_.setTip({"Opens the window of the plug-in\nOr double click its title", "打开插件自己的窗口\n也可以双击标题"});
        open_.onClick = [this] {
            if (auto* card = findParentComponentOfClass<DeviceCard>()) card->openPluginWindow();
        };
        search_.id = id + ".search";
        search_.onChange = [this](const std::string&) { filter(); };
        filter_.id = id + ".filter";
        filter_.onChange = [this](int) { filter(); };
        for (View* v : {static_cast<View*>(&open_), static_cast<View*>(&search_), static_cast<View*>(&filter_), static_cast<View*>(&list_), static_cast<View*>(&trouble_)}) addAndMakeVisible(*v);
        deviceChanged();
    }
    float widthFor(float) override { return 344.0f; }
    void deviceChanged() override {
        const auto status = ui.engine().deviceStatus(link_.id);
        const bool ready = status.state == DeviceState::ready && ui.engine().plugin(link_.id) != nullptr;
        for (View* v : {static_cast<View*>(&open_), static_cast<View*>(&search_), static_cast<View*>(&filter_), static_cast<View*>(&list_)}) v->setVisible(ready);
        trouble_.setVisible(!ready);
        if (!ready) trouble_.show(status);
        auto* plugin = ready ? ui.engine().plugin(link_.id) : nullptr;
        if (plugin == plugin_) return;
        plugin_ = plugin;
        edited_ = {};
        if (plugin != nullptr)
            edited_ = plugin->edited.connect([this](int param) {
                model_.touched(param);
                if (filter_.index() == 2) filter();
            });
        list_.rebuild();                                    // its rows refer to the old parameters
        model_.reload();
        filter();
    }
    void tick(double dt) override {
        DeviceBody::tick(dt);
        if (auto* card = findParentComponentOfClass<DeviceCard>()) open_.setOn(card->isPluginWindowOpen());
        // Automation moves parameters of plug-ins without telling anybody.
        if (link_.isActive()) requestFrame();
    }
    void resized() override {
        const int w = getWidth(), h = getHeight(), button = std::min(open_.idealWidth(), w / 2);
        open_.setBounds(0, 0, button, 26);
        filter_.setBounds(w - 104, 1, 104, 24);
        search_.setBounds(0, 31, w, 24);
        list_.setBounds(0, 60, w, std::max(20, h - 60));
        trouble_.setBounds(getLocalBounds());
    }

private:
    void filter() {
        const auto terms = searchTerms(search_.text());
        std::vector<int> shown;
        const auto fits = [&](int i) { return std::all_of(terms.begin(), terms.end(), [&](const std::u32string& term) { return model_.texts[static_cast<std::size_t>(i)].match(term) > 0.0f; }); };
        if (filter_.index() == 2) {
            for (const int i : model_.moved)
                if (fits(i)) shown.push_back(i);
        } else {
            for (int i = 0; i < static_cast<int>(model_.params.size()); ++i)
                if ((filter_.index() == 0 || model_.favourite[static_cast<std::size_t>(i)]) && fits(i)) shown.push_back(i);
        }
        list_.emptyText = !terms.empty() ? Caption{"No parameter with this name", "没有这个名字的参数"} : filter_.index() == 1 ? Caption{"Click the star of a parameter to keep it here", "点击参数旁的星标，就会出现在这里"}
                          : filter_.index() == 2 ? Caption{"Move something in the window of the plug-in", "在插件窗口里动一下旋钮，就会出现在这里"} : Caption{"This plug-in has no parameters", "这个插件没有参数"};
        list_.show(std::move(shown));
    }
    PluginModel model_;
    PluginProcessor* plugin_ = nullptr;                     // only to notice that it is another one
    Button open_;
    SearchField search_;
    Segmented filter_;
    ParamList list_;
    TroubleView trouble_;
    Connection edited_;
};

}  // namespace

Body plugin(DeviceLink& link) { return std::make_unique<PluginBody>(link); }

}  // namespace bitlody::ui::bodies
