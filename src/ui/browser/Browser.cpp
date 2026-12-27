// The browser: tabs, a search over everything, one tree per tab, and the strip for listening. What the trees show is
// in Shelves, what can be done with it in Actions, how it sounds in Listener.
#include "engine/Engine.h"
#include "ui/Panels.h"
#include "ui/Particles.h"
#include "ui/SongWatch.h"
#include "ui/browser/Actions.h"
#include "ui/browser/Audition.h"
#include "ui/browser/BrowserTree.h"
#include "ui/browser/Finder.h"
#include "ui/browser/FolderDialog.h"
#include "ui/browser/Footer.h"
#include "ui/browser/Format.h"
#include "ui/browser/Listener.h"
#include "ui/browser/PreviewStrip.h"
#include "ui/browser/Shelves.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Indicators.h"
#include "ui/controls/TextField.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <initializer_list>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui {

namespace {

using namespace browser;

constexpr int kSide = 8, kTabsY = 8, kTabsHeight = 28, kSearchY = 42, kSearchHeight = 26, kListY = 71;
constexpr int kLowestWithPreview = 300, kLowestWithFooter = 200;
constexpr double kReloadEvery = 0.12, kPresetCheckEvery = 1.0, kDropCountsFor = 15.0, kLoadingAfter = 0.25;
constexpr std::size_t kMostArrivals = 40;
constexpr int kAll = 1000;

struct TabInfo { const char *id, *icon, *en, *zh; int opens; };         // opens: so many of its top folders are open at first
constexpr TabInfo kTabInfo[kTabs] = {
    {"instruments", "piano-keys", "Instruments", "乐器", 1}, {"effects", "equalizer", "Effects", "效果器", kAll}, {"presets", "swatches", "Sounds by kind", "音色分类", 0},
    {"samples", "waveform", "Samples", "采样", 1},           {"plugins", "plugs", "Plug-ins", "插件", kAll},      {"song", "folder", "This song", "工程", 1},
    {"favourites", "star", "Favourites", "收藏", kAll}};

constexpr const char *kTabSetting = "ui.browser_tab", *kOpenSetting = "ui.browser_folders", *kAutoSetting = "library.audition", *kVolumeSetting = "library.audition_volume", *kTempoSetting = "library.audition_in_tempo";

std::vector<Segmented::Item> tabItems() {
    std::vector<Segmented::Item> items;
    for (const auto& t : kTabInfo) items.push_back({t.id, t.icon, {}, {t.en, t.zh}});
    return items;
}

class Browser final : public View, public ShortcutTarget, public DropTarget {
public:
    explicit Browser(UiContext& context);
    ~Browser() override { rememberFolders(); }

    void draw(Canvas& c) override { c.box(area(), theme().panel, theme().panelRadius); }
    void drawOver(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void visibilityChanged() override { if (!isVisible()) hidden(); }
    bool keyPressed(const juce::KeyPress& key) override { return runShortcut(ui, key, scope::everywhere); }
    std::function<void()> actionFor(const std::string& action) override;

    // Folders from the desktop become sample folders.
    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override { welcome_.set(0.0f); requestFrame(); }
    void drop(const DragItem& item, float x, float y) override;

private:
    // ---- Trees
    BrowserTree& tree(int tab) { return *trees_[static_cast<std::size_t>(tab)]; }
    BrowserTree& shown() { return finder_.isActive() ? *results_ : tree(tab_); }
    void prepare(BrowserTree& tree);
    void changed(std::initializer_list<int> tabs);
    void reload(int tab);
    void openTopFolders(int tab);
    void restoreFolders();
    void rememberFolders();
    void hidden();
    void languageChanged();

    // ---- Layout
    void setTab(int tab);
    EmptyState* emptyFor();
    void updateEmpty();
    void setFooterActions();
    void updateFooter();
    bool hasFooter() const noexcept { return !finder_.isActive() && (tab_ == samplesTab || tab_ == pluginsTab || tab_ == songTab || tab_ == presetsTab); }

    // ---- Search
    void searchFor(const std::string& text);
    void showResults(bool keepPlace);
    bool searchKey(const juce::KeyPress& key);
    void openSearch();
    void goIntoList();

    // ---- What the user does
    std::vector<Entry> selected();
    void selectionChanged(BrowserTree& tree);
    void pressed(BrowserTree& tree, int row, bool again);
    void activate(BrowserTree& tree, int row);
    void toggleStar(BrowserTree& tree, int row);
    void openMenu(BrowserTree& tree, int row, float x, float y);
    std::optional<DragItem> beginDrag(BrowserTree& tree, int row);
    bool treeKey(const juce::KeyPress& key);
    void removeSelected();
    void show(const Entry& entry);
    void listen(const Entry& entry);
    void addFolders();
    void savePreset();

    Shelves shelves_{ui};
    Audition audition_{ui};
    Listener listener_{ui, shelves_, audition_};
    Finder finder_{ui, shelves_.catalogue, shelves_.samples, shelves_.favourites};
    Actions actions_{ui, shelves_};

    Segmented tabs_;
    SearchField search_;
    std::array<std::unique_ptr<BrowserTree>, kTabs> trees_;     // all of them, so that every tab keeps its place
    std::unique_ptr<BrowserTree> results_;
    Footer footer_{ui};
    PreviewStrip strip_{ui, audition_};
    EmptyState noSamples_, reading_, noPlugins_, scanning_, noSong_, noStars_, nothing_;
    const std::array<EmptyState*, 7> states_{&noSamples_, &reading_, &noPlugins_, &scanning_, &noSong_, &noStars_, &nothing_};

    int tab_ = instrumentsTab;
    Entry current_;                                 // what the strip shows
    bool auto_ = true, started_ = false, footerStale_ = true;
    std::array<bool, kTabs> stale_{}, filled_{};
    std::array<std::set<std::string>, kTabs> seen_, closed_;    // top folders: met before, and closed by the user in an earlier run
    double nextReload_ = 0.0, nextCheck_ = 0.0, readingSince_ = -1.0;
    std::optional<bool> chinese_;
    Progress wipe_{0.16f};
    Spring welcome_{0.0f, 0.12f};                   // something that can be dropped here is above
    std::string askedPath_;                         // the last thing dragged across, and whether it is a folder
    bool askedFolder_ = false;

    // A drag that began here. It counts as "used" when the song changes because of it.
    struct Gone { std::vector<Entry> entries; bool audio = false; double until = 0.0; };
    std::optional<Gone> gone_;
    std::vector<Connection> connections_;
};

// ------------------------------------------------------------------------------------------- set-up
Browser::Browser(UiContext& context)
    : View(context), tabs_(context, tabItems()), search_(context, {"Search sounds, samples, plug-ins", "搜索音色、采样、插件"}),
      noSamples_(context, "waveform", {"Your own samples", "你的采样"}, {"Add the folders with your sounds, or drag them in here.", "添加存放采样的文件夹，也可以直接拖进来。"}),
      reading_(context, "folder-open", {"Reading your folders...", "正在读取文件夹…"}, {"Large collections take a moment. Everything else works meanwhile.", "文件多的话需要一点时间，不影响其他操作。"}),
      noPlugins_(context, "plugs", {"No plug-ins yet", "还没有插件"}, {"Bitlody finds the VST3 and other plug-ins on this computer. One that crashes does no harm.", "自动查找这台电脑上的 VST3 等插件，有插件崩溃也不会影响程序。"}),
      scanning_(context, "plugs", {"Looking for plug-ins...", "正在扫描插件…"}, {"They appear here one by one.", "找到的插件会陆续出现在这里。"}),
      noSong_(context, "folder-open", {"Nothing in this song yet", "工程还是空的"}, {"Audio files, recordings and clips of the song are listed here.", "歌曲里的音频、录音和片段会列在这里。"}),
      noStars_(context, "star", {"No favourites yet", "还没有收藏"}, {"Click the star at the end of a row to have it at hand here.", "点一下行尾的星标，常用的声音就会出现在这里。"}),
      nothing_(context, "magnifying-glass", {"Nothing found", "没有找到"}, {"Try another word, or the first letters of the pinyin.", "换个词，或试试拼音首字母。"}) {
    id = "browser";
    auto& settings = ui.session.settings();
    const auto wanted = settings.get(kTabSetting, std::string());
    for (int i = 0; i < kTabs; ++i)
        if (wanted == kTabInfo[i].id) tab_ = i;
    auto_ = settings.get(kAutoSetting, true);
    listener_.inTempo = settings.get(kTempoSetting, false);
    audition_.setVolume(std::clamp(settings.get(kVolumeSetting, -6.0), -36.0, 6.0));

    tabs_.id = "browser.tabs";
    tabs_.setIndex(tab_);
    tabs_.onChange = [this](int i) { setTab(i); };
    search_.id = "browser.search";
    search_.staysOnReturn = true;
    search_.onChange = [this](const std::string& text) { searchFor(text); };
    search_.onKey = [this](const juce::KeyPress& key) { return searchKey(key); };
    search_.onCommit = [this](const std::string&) { if (finder_.isActive()) activate(*results_, results_->current()); };
    addAndMakeVisible(tabs_);
    addAndMakeVisible(search_);

    for (int i = 0; i < kTabs; ++i) {
        auto& slot = trees_[static_cast<std::size_t>(i)];
        slot = std::make_unique<BrowserTree>(ui);
        slot->id = std::string("browser.") + kTabInfo[i].id;
        slot->childrenOf = [this, i](const std::string& folder) { return shelves_.children(i, folder); };
        slot->multiSelect = i == samplesTab || i == favouritesTab || i == songTab;
        prepare(*slot);
        addChildComponent(*slot);
    }
    results_ = std::make_unique<BrowserTree>(ui);
    results_->id = "browser.results";
    results_->multiSelect = true;
    results_->childrenOf = [this](const std::string& folder) { return folder.empty() ? finder_.rows() : std::vector<TreeItem>(); };
    prepare(*results_);
    addChildComponent(*results_);
    restoreFolders();

    finder_.onSamples = [this] { if (finder_.isActive()) showResults(true); };
    actions_.listen = [this](const Entry& e) { show(e); listen(e); };
    actions_.isPlaying = [this](const Entry& e) { return audition_.isBusyWith(e.key()); };
    actions_.addFolder = [this] { addFolders(); };

    noSamples_.setAction({"Add folder...", "添加文件夹…"}, "folder-plus", [this] { addFolders(); }).id = "browser.first_folder";
    noPlugins_.setAction({"Look for plug-ins", "开始扫描"}, "magnifying-glass", [this] { ui.run("plugin_scan"); }).id = "browser.first_scan";
    for (EmptyState* e : states_) addChildComponent(*e);

    strip_.setAuto(auto_);
    strip_.setInTempo(listener_.inTempo);
    strip_.onPlay = [this] { listen(current_); };
    strip_.onAuto = [this](bool on) { ui.session.settings().set(kAutoSetting, auto_ = on); };
    strip_.onVolume = [this](double db) {
        audition_.setVolume(db);
        ui.session.settings().set(kVolumeSetting, db);
    };
    strip_.onInTempo = [this](bool on) {
        ui.session.settings().set(kTempoSetting, listener_.inTempo = on);
        if (!audition_.isBusyWith(current_.key())) return;
        audition_.stop();                               // hear the difference at once
        listen(current_);
    };
    addAndMakeVisible(footer_);
    addAndMakeVisible(strip_);

    connections_.push_back(shelves_.catalogue.changed.connect([this] {
        finder_.contentChanged();
        if (current_.instrumentFile()) show(current_);
        changed({instrumentsTab, effectsTab, presetsTab, pluginsTab, favouritesTab});
    }));
    connections_.push_back(ui.editor().changed.connect([this] {
        if (current_.instrumentFile()) show(current_);
    }));
    connections_.push_back(shelves_.favourites.changed.connect([this] { changed({favouritesTab}); }));
    connections_.push_back(shelves_.samples.changed.connect([this] {
        finder_.samplesChanged();
        changed({samplesTab, favouritesTab});
    }));
    connections_.push_back(shelves_.samples.factsArrived.connect([this] {
        if (current_.kind == Entry::Kind::file) {
            if (const auto* facts = shelves_.samples.facts(current_.id); facts != nullptr && audition_.isBusyWith(current_.key())) audition_.setSeconds(facts->seconds);
            show(current_);
        } else if (current_.kind == Entry::Kind::preset) show(current_);
        requestFrame();
    }));
    connections_.push_back(audition_.changed.connect([this] { requestFrame(); }));
    connections_.push_back(ui.watch->songChanged.connect([this](const DocumentChange& change, const ProjectDiff*) {
        if (current_.instrumentFile()) show(current_);
        if (gone_ && (!gone_->audio || change.after->media.size() > change.before->media.size())) {
            for (const auto& e : gone_->entries) shelves_.favourites.used(e);
            gone_.reset();
        }
        if (change.kind != DocumentChange::Kind::load && change.before != nullptr && change.after != nullptr && SongShelf::looksSame(*change.before, *change.after)) return;
        finder_.contentChanged();
        changed({songTab});
    }));
    setFooterActions();
}

void Browser::prepare(BrowserTree& t) {
    BrowserTree* const tree = &t;
    // A row with the picture of a folder is one to look into. A device with a picture of its own is one to try.
    t.opensOnClick = [](const TreeItem& item) {
        const auto kind = Entry::kindOf(item.key);
        return kind == Entry::Kind::group || kind == Entry::Kind::folder || item.row.icon.starts_with("folder");
    };
    t.canLoad = [this](const TreeItem& item) { return item.key.starts_with(Finder::kMore) || actions_.canLoad(Entry::parse(item.key)); };
    t.decorate = [this](const TreeItem& item, ListRow& row) { shelves_.decorate(item, row); };
    t.isSounding = [this](std::string_view key) { return audition_.isBusyWith(key); };
    t.aiGlow = [this](std::string_view key) {
        if (Entry::kindOf(key) != Entry::Kind::clip) return 0.0f;
        const auto clip = ClipId::parse(Entry::parse(key).id);
        return clip ? ui.watch->aiGlow(*clip) : 0.0f;
    };
    t.hintOf = [this, tree](int row) { return shelves_.hintOf(tree->itemAt(row), tree->opensOnClick(tree->itemAt(row))); };
    t.onKey = [this](const juce::KeyPress& key) { return treeKey(key); };
    t.onSelect = [this, tree] { selectionChanged(*tree); };
    t.onPressed = [this, tree](int row, bool again) { pressed(*tree, row, again); };
    t.onActivate = [this, tree](int row) { activate(*tree, row); };
    t.onTrailing = [this, tree](int row) { toggleStar(*tree, row); };
    t.onRowMenu = [this, tree](int row, float x, float y) { openMenu(*tree, row, x, y); };
    t.dragItem = [this, tree](int row) { return beginDrag(*tree, row); };
}

// -------------------------------------------------------------------------------------------- trees
void Browser::changed(std::initializer_list<int> tabs) {
    for (const int tab : tabs) stale_[static_cast<std::size_t>(tab)] = true;
    footerStale_ = true;
    requestFrame();
}

void Browser::reload(int tab) {
    BrowserTree& t = tree(tab);
    const auto i = static_cast<std::size_t>(tab);
    const auto keysOf = [&t] {
        std::set<std::string> keys;
        for (int row = 0; row < t.rowCount(); ++row) keys.insert(t.itemAt(row).key);
        return keys;
    };
    const auto before = keysOf();
    stale_[i] = false;
    t.reload();
    openTopFolders(tab);
    // What has just appeared assembles, unless the whole list is new.
    if (std::exchange(filled_[i], true) && !before.empty()) {
        std::vector<std::string> fresh;
        for (auto& key : keysOf())
            if (before.count(key) == 0) fresh.push_back(key);
        if (fresh.size() <= kMostArrivals) t.arrive(fresh);
    }
}

void Browser::openTopFolders(int tab) {
    const auto i = static_cast<std::size_t>(tab);
    BrowserTree& t = tree(tab);
    std::vector<std::string> fresh;
    int place = 0;
    for (int row = 0; row < t.rowCount(); ++row) {
        const TreeItem& item = t.itemAt(row);
        if (!item.folder || t.rowAt(row).depth > 0) continue;
        // Failed plug-ins are nothing to look at every day.
        const bool opens = place++ < kTabInfo[tab].opens && item.key != "group:failed";
        if (seen_[i].insert(item.key).second && opens && closed_[i].count(item.key) == 0) fresh.push_back(item.key);
    }
    for (const auto& key : fresh) t.setOpen(key, true, false);
}

void Browser::restoreFolders() {
    const Json all = ui.session.settings().get(kOpenSetting, Json::object());
    if (!all.is_object()) return;
    const auto keysIn = [](const Json& of, const char* name) {
        std::vector<std::string> keys;
        if (const auto it = of.find(name); it != of.end() && it->is_array())
            for (const auto& key : *it)
                if (key.is_string()) keys.push_back(key.get<std::string>());
        return keys;
    };
    for (int i = 0; i < kTabs; ++i) {
        const auto it = all.find(kTabInfo[i].id);
        if (it == all.end() || !it->is_object()) continue;
        tree(i).setOpenFolders(keysIn(*it, "open"));
        for (auto& key : keysIn(*it, "closed")) closed_[static_cast<std::size_t>(i)].insert(std::move(key));
    }
}

void Browser::rememberFolders() {
    Json all = Json::object();
    for (int i = 0; i < kTabs; ++i) {
        BrowserTree& t = tree(i);
        auto& closed = closed_[static_cast<std::size_t>(i)];
        for (int row = 0; row < t.rowCount(); ++row) {
            const TreeItem& item = t.itemAt(row);
            if (!item.folder || t.rowAt(row).depth > 0) continue;
            if (t.isOpen(item.key)) closed.erase(item.key);
            else closed.insert(item.key);
        }
        // Tracks have other ids in the next song.
        if (i == songTab) continue;
        all[kTabInfo[i].id] = {{"open", t.openFolders()}, {"closed", std::vector<std::string>(closed.begin(), closed.end())}};
    }
    auto& settings = ui.session.settings();
    if (settings.get(kOpenSetting, Json()) != all) settings.set(kOpenSetting, std::move(all));
}

void Browser::hidden() {
    shelves_.samples.setWatching(false);
    rememberFolders();
}

void Browser::languageChanged() {
    chinese_ = ui.chinese;
    finder_.contentChanged();
    for (int i = 0; i < kTabs; ++i)
        if (filled_[static_cast<std::size_t>(i)]) reload(i);
    if (finder_.isActive()) searchFor(search_.text());
    if (current_.kind != Entry::Kind::none) show(current_);
    footerStale_ = true;
}

// -------------------------------------------------------------------------------------------- layout
void Browser::resized() {
    const int w = getWidth(), h = getHeight();
    tabs_.setBounds(kSide, kTabsY, std::max(0, w - 2 * kSide), kTabsHeight);
    search_.setBounds(kSide, kSearchY, std::max(0, w - 2 * kSide), kSearchHeight);
    const bool preview = h >= kLowestWithPreview, footer = h >= kLowestWithFooter && hasFooter();
    int bottom = h - 4;
    strip_.setVisible(preview);
    if (preview) {
        strip_.setBounds(0, h - PreviewStrip::kHeight, w, PreviewStrip::kHeight);
        bottom = h - PreviewStrip::kHeight - 2;
    }
    footer_.setVisible(footer);
    if (footer) {
        bottom -= Footer::kHeight;
        footer_.setBounds(0, bottom, w, Footer::kHeight);
    }
    const juce::Rectangle<int> list(0, kListY, w, std::max(0, bottom - kListY));
    for (auto& t : trees_) t->setBounds(list);
    results_->setBounds(list);
    for (EmptyState* e : states_) e->setBounds(list);
    updateEmpty();
    requestFrame();
}

void Browser::setTab(int tab) {
    const bool searching = finder_.isActive();
    if (tab == tab_ && !searching) return;
    tab_ = tab;
    tabs_.setIndex(tab);
    ui.session.settings().set(kTabSetting, kTabInfo[tab].id);
    if (searching) {
        finder_.clear();
        search_.setText({});
    }
    if (!filled_[static_cast<std::size_t>(tab)]) reload(tab);
    setFooterActions();
    footerStale_ = true;
    if (!ui.reducedMotion) wipe_.restart();
    resized();
}

EmptyState* Browser::emptyFor() {
    if (finder_.isActive()) return finder_.count() == 0 && !finder_.isWaiting() ? &nothing_ : nullptr;
    if (tree(tab_).rowCount() > 0) return nullptr;
    switch (tab_) {
        case samplesTab: return shelves_.samples.roots().empty() ? &noSamples_ : readingSince_ >= 0.0 && ui.now >= readingSince_ + kLoadingAfter ? &reading_ : nullptr;
        case pluginsTab: return ui.engine().plugins().scanStatus().running ? &scanning_ : &noPlugins_;
        case songTab: return &noSong_;
        case favouritesTab: return &noStars_;
        default: return nullptr;
    }
}

void Browser::updateEmpty() {
    EmptyState* const now = emptyFor();
    for (EmptyState* e : states_) e->setVisible(e == now);
    for (int i = 0; i < kTabs; ++i) tree(i).setVisible(now == nullptr && !finder_.isActive() && i == tab_);
    results_->setVisible(now == nullptr && finder_.isActive());
}

void Browser::setFooterActions() {
    std::vector<Footer::Action> actions;
    if (tab_ == samplesTab) {
        actions.push_back({"browser.refresh", "arrow-clockwise", {"Read the folders again", "重新读取文件夹"}, [this] { shelves_.samples.refresh(); }});
        actions.push_back({"browser.add_folder", "folder-plus", {"Add a folder with samples", "添加采样文件夹"}, [this] { addFolders(); }});
    } else if (tab_ == pluginsTab) {
        if (ui.engine().plugins().scanStatus().running) actions.push_back({"browser.stop_scan", "x", {"Stop looking", "停止扫描"}, [this] { ui.run("plugin_scan", {{"cancel", true}}); }});
        else actions.push_back({"browser.scan", "arrow-clockwise", {"Look for new plug-ins", "扫描新插件"}, [this] { ui.run("plugin_scan"); }});
        actions.push_back({"browser.plugin_settings", "gear-six", {"Plug-in folders and more", "插件文件夹等设置"}, [this] { ui.window.showSettings("plugins"); }});
    } else if (tab_ == songTab) {
        actions.push_back({"browser.remove_unused", "trash", {"Remove unused audio from the song", "移除工程里未使用的音频"}, [this] { actions_.removeUnused(); }});
    } else if (tab_ == presetsTab) {
        actions.push_back({"browser.save_preset", "floppy-disk", {"Save the sound of the selected track", "保存选中轨道的音色"}, [this] { savePreset(); }});
    }
    footer_.setActions(std::move(actions));
}

void Browser::updateFooter() {
    footerStale_ = false;
    std::optional<Footer::Work> work;
    std::string text;
    bool warns = false;
    if (tab_ == samplesTab) {
        const auto& samples = shelves_.samples;
        const auto files = counted(ui, static_cast<std::size_t>(std::max(0, samples.found())), "file", "files", "个文件");
        if (samples.isReading()) work.emplace();
        if (samples.isReading()) text = ui.tr("Reading... ", "正在读取… ") + files;
        else if (!samples.set().roots.empty()) text = files;
    } else if (tab_ == pluginsTab) {
        const auto status = ui.engine().plugins().scanStatus();
        if (status.running) {
            text = (status.total > 0 ? std::to_string(status.done) + "/" + std::to_string(status.total) + " " : std::string()) + status.current;
            work.emplace();
            if (status.total > 0) work->done = static_cast<float>(status.done) / static_cast<float>(status.total);
        } else {
            text = counted(ui, shelves_.catalogue.allPlugins().size(), "plug-in", "plug-ins", "个插件");
            // One that never worked is no reason to worry every day. When none works, something is wrong.
            warns = !status.failed.empty() && shelves_.catalogue.allPlugins().empty();
            if (!status.failed.empty()) text += " · " + std::to_string(status.failed.size()) + ui.tr(" failed", " 个失败");
        }
    } else if (tab_ == songTab) {
        text = shelves_.song.summary();
        footer_.setEnabled("browser.remove_unused", !shelves_.song.unused().empty());
    } else if (tab_ == presetsTab) {
        text = ui.tr("Keep a sound of your own", "把自己的音色存下来");
    }
    footer_.setText(std::move(text), warns);
    footer_.setWork(work);
}

// --------------------------------------------------------------------------------------------- frames
void Browser::tick(double dt) {
    if (!std::exchange(started_, true)) {
        reload(tab_);
        shelves_.samples.refresh();
        resized();
    }
    if (chinese_ != ui.chinese) languageChanged();
    shelves_.samples.setWatching(true);
    // The clock of a window starts again when it is opened again.
    if (ui.now >= nextCheck_ || nextCheck_ > ui.now + kPresetCheckEvery) {
        nextCheck_ = ui.now + kPresetCheckEvery;
        shelves_.catalogue.refresh();
    }
    if (gone_ && ui.overlay != nullptr && ui.overlay->dragging() == nullptr) {
        if (gone_->until <= 0.0) gone_->until = ui.now + (gone_->audio ? kDropCountsFor : 0.0);     // files are copied first
        if (ui.now >= gone_->until) gone_.reset();
    }
    if (stale_[static_cast<std::size_t>(tab_)]) {
        if (ui.now >= nextReload_ || nextReload_ > ui.now + kReloadEvery) {
            nextReload_ = ui.now + kReloadEvery;
            reload(tab_);
            if (tab_ == pluginsTab) setFooterActions();
            footerStale_ = true;
            updateEmpty();
        } else {
            requestFrame();
        }
    }
    const bool reading = shelves_.samples.isReading();
    if (!reading) readingSince_ = -1.0;
    else if (readingSince_ < 0.0 || readingSince_ > ui.now) readingSince_ = ui.now;
    if (reading && tab_ == samplesTab) {
        footerStale_ = true;
        if (tree(samplesTab).rowCount() == 0) updateEmpty();
        requestFrame();
    }
    if (footerStale_ && footer_.isVisible()) updateFooter();
    if (wipe_.step(dt)) requestFrame();
    if (welcome_.step(dt)) requestFrame();
}

void Browser::drawOver(Canvas& c) {
    const Theme& t = theme();
    if (!wipe_.done()) c.wipe({4.0f, static_cast<float>(kListY), area().w - 8.0f, static_cast<float>(shown().getHeight())}, wipe_.linear(), t.panel, Canvas::Wipe::leftToRight);
    if (welcome_ > 0.01f) {
        c.box(area(), t.accent.withAlpha(0.10f * welcome_), t.panelRadius);
        c.outline(area().inset(1.0f), t.accent.fade(welcome_), t.panelRadius, 1.5f);
    }
}

// --------------------------------------------------------------------------------------------- search
void Browser::searchFor(const std::string& text) {
    static constexpr Finder::Group kFirst[kTabs] = {Finder::Group::sounds, Finder::Group::effects, Finder::Group::sounds, Finder::Group::samples, Finder::Group::plugins, Finder::Group::song, Finder::Group::sounds};
    const bool before = finder_.isActive();
    finder_.search(text, kFirst[tab_]);
    if (finder_.isActive()) showResults(false);
    if (before != finder_.isActive()) resized();
}

void Browser::showResults(bool keepPlace) {
    results_->setMatches(finder_.matches());
    results_->reload();
    if (!keepPlace) results_->scrollToTop();
    // The best one is what Return takes. It is not played before somebody goes there.
    if (!keepPlace || results_->current() < 0) results_->setCurrentKey(finder_.first(), false);
    updateEmpty();
    requestFrame();
}

bool Browser::searchKey(const juce::KeyPress& key) {
    if (!key.isKeyCode(juce::KeyPress::downKey)) return false;
    goIntoList();
    return true;
}

void Browser::goIntoList() {
    BrowserTree& t = shown();
    if (t.rowCount() == 0) return;
    t.enterFocus();
    if (t.current() < 0) t.keyPressed(juce::KeyPress(juce::KeyPress::homeKey));
    else selectionChanged(t);
}

void Browser::openSearch() {
    if (!ui.editor().browserOpen) {
        ui.editor().browserOpen = true;
        ui.editor().notify();
    }
    search_.startTyping();
}

// ----------------------------------------------------------------------------------- what the user does
std::vector<Entry> Browser::selected() {
    std::vector<Entry> out;
    for (const auto& key : shown().selectedKeys())
        if (Entry e = Entry::parse(key); e.kind != Entry::Kind::none && e.kind != Entry::Kind::group) out.push_back(std::move(e));
    return out;
}

void Browser::show(const Entry& e) {
    current_ = e;
    strip_.show(shelves_.describe(e));
}

void Browser::listen(const Entry& e) { listener_.toggle(e); }

void Browser::selectionChanged(BrowserTree& t) {
    const auto entries = selected();
    if (entries.size() != 1) {
        current_ = {};
        PreviewStrip::Subject several;
        if (!entries.empty()) {
            several.key = "group:several";
            several.title = counted(ui, entries.size(), "selected", "selected", "项已选中");
        }
        strip_.show(std::move(several));
        return;
    }
    show(entries.front());
    const int row = t.current();
    const bool looksInside = row >= 0 && row < t.rowCount() && t.itemAt(row).folder && t.opensOnClick(t.itemAt(row));
    // Loading a plug-in takes too long to do it for every row somebody passes, and a recording must stay clean.
    if ((current_.instrumentFile() && !fileOf(ui, current_).hasFileExtension("sf2")) || (current_.kind == Entry::Kind::preset && !strip_.subject().canPlay)) {
        if (!audition_.isBusyWith(current_.key())) audition_.stop();
        return;
    }
    if (!auto_ || looksInside || t.pickedForMenu() || current_.kind == Entry::Kind::plugin || ui.engine().transport().recording) return;
    if (!audition_.isBusyWith(current_.key())) listen(current_);
}

void Browser::pressed(BrowserTree& t, int row, bool again) {
    const std::string key = t.itemAt(row).key;
    if (key.starts_with(Finder::kMore)) {
        finder_.showAll(key);
        showResults(true);
    } else if (again) {
        listen(Entry::parse(key));
    }
}

void Browser::activate(BrowserTree& t, int row) {
    if (row < 0 || row >= t.rowCount()) return;
    const std::string key = t.itemAt(row).key;
    if (key.starts_with(Finder::kMore)) pressed(t, row, false);
    else actions_.load(Entry::parse(key));
}

void Browser::toggleStar(BrowserTree& t, int row) {
    const Entry e = Entry::parse(t.itemAt(row).key);
    const bool on = !shelves_.favourites.contains(e.key());
    if (ui.particles != nullptr && !ui.reducedMotion) {
        const RectF origin = t.areaIn(*ui.particles), at = t.rowArea(row);
        if (on) ui.particles->sparkle(origin.x + at.right() - 12.0f, origin.y + at.cy(), theme().accent, 7);
        else if (tab_ == favouritesTab && !finder_.isActive()) ui.particles->crumble({origin.x + at.x + 20.0f, origin.y + at.y + 4.0f, at.w * 0.5f, at.h - 8.0f}, theme().textDim);
    }
    shelves_.favourites.set(e, on);
}

void Browser::openMenu(BrowserTree& t, int row, float x, float y) {
    if (ui.overlay == nullptr) return;
    std::vector<MenuItem> items;
    const std::string key = row >= 0 ? t.itemAt(row).key : std::string();
    if (key == "group:recent") items.push_back({ui.tr("Clear this list", "清空最近使用"), [this] { shelves_.favourites.clearRecent(); }, {}, "trash"});
    else if (key == "group:unused") items.push_back({ui.tr("Remove all from the song", "全部从工程移除"), [this] { actions_.removeUnused(); }, {}, "trash"});
    else if (key == "group:failed") items.push_back({ui.tr("Try all plug-ins again", "重新扫描全部插件"), [this] { actions_.rescanPlugins(); }, {}, "arrow-clockwise"});
    else items = actions_.menu(row >= 0 ? selected() : std::vector<Entry>());
    ui.overlay->showContextMenu(std::move(items), t, x, y);
}

std::optional<DragItem> Browser::beginDrag(BrowserTree& t, int row) {
    const auto entries = t.isSelected(row) ? selected() : std::vector<Entry>{Entry::parse(t.itemAt(row).key)};
    auto item = actions_.drag(entries);
    if (item) {
        const auto kind = entries.front().kind;
        gone_ = Gone{entries, kind == Entry::Kind::file || kind == Entry::Kind::media, 0.0};
    }
    return item;
}

void Browser::removeSelected() {
    if (tab_ != favouritesTab || finder_.isActive()) {
        actions_.remove(selected());
        return;
    }
    for (const auto& e : selected()) shelves_.favourites.set(e, false);
}

bool Browser::treeKey(const juce::KeyPress& key) {
    if (key.getModifiers().isAnyModifierKeyDown()) return false;
    if (key.isKeyCode(juce::KeyPress::escapeKey)) {
        if (audition_.isBusy()) {
            audition_.stop();
        } else if (finder_.isActive()) {
            search_.clear();
            shown().enterFocus();
        } else {
            shown().leaveFocus();
        }
        return true;
    }
    // Up from the first result leads back to what was typed.
    if (key.isKeyCode(juce::KeyPress::upKey) && finder_.isActive() && results_->current() <= 1) {
        search_.startTyping(false);
        return true;
    }
    return false;
}

std::function<void()> Browser::actionFor(const std::string& action) {
    if (action == "view.search_browser") return [this] { openSearch(); };
    if (action == "menu.context") return [this] {
        BrowserTree& t = shown();
        const RectF at = t.current() >= 0 ? t.rowArea(t.current()) : RectF{20.0f, 10.0f, 0.0f, 0.0f};
        openMenu(t, t.current(), at.x + 40.0f, at.bottom() - 4.0f);
    };
    if (!shown().hasFocus()) return {};                 // the keyboard is somewhere else in the panel
    // These always end here: nobody who is looking at a list of samples wants to delete clips of the song.
    if (action == "edit.delete") return [this] { removeSelected(); };
    if (action == "edit.select_all") return [this] { if (shown().multiSelect) shown().selectAll(); };
    if (action == "edit.select_none") return [this] {
        shown().setCurrent(-1);
        selectionChanged(shown());
    };
    if (action == "edit.copy") return [this] { actions_.copy(selected()); };
    if (action == "edit.rename") return [this] { if (const auto e = selected(); e.size() == 1) actions_.rename(e.front()); };
    return {};
}

// ----------------------------------------------------------------------------------- folders and presets
void Browser::addFolders() {
    const auto roots = shelves_.samples.roots();
    const juce::File start = roots.empty() ? juce::File::getSpecialLocation(juce::File::userMusicDirectory) : roots.back().getParentDirectory();
    folderDialog().open(ui.shown(ui.tr("Choose folders with samples", "选择采样文件夹")), start, [self = juce::Component::SafePointer<Browser>(this)](std::vector<juce::File> folders) {
        if (self == nullptr || folders.empty()) return;
        for (const auto& f : folders) self->ui.run("library_folder_add", {{"folder", fromJuce(f.getFullPathName())}});
        self->setTab(samplesTab);
    });
}

void Browser::savePreset() {
    if (ui.overlay == nullptr) return;
    const Track* track = ui.project().findTrack(ui.editor().track);
    const Device* instrument = nullptr;
    if (track != nullptr)
        for (const auto& d : track->devices) {
            const auto* spec = findDeviceSpec(d->type);
            const auto* plugin = spec == nullptr ? ui.engine().plugins().resolve(d->plugin) : nullptr;
            if ((spec != nullptr && spec->kind == DeviceKind::instrument) || (plugin != nullptr && plugin->isInstrument)) instrument = &*d;
        }
    if (instrument == nullptr) {
        ui.overlay->toast(ui.tr("Select a track with an instrument first", "先选中一条乐器轨"), Overlay::Tone::info);
        return;
    }
    ui.overlay->askText(ui.tr("Name of the preset", "音色名称"), ui.shown(instrument->name), [self = juce::Component::SafePointer<Browser>(this), device = instrument->id.str()](std::string name) {
        if (self == nullptr || name.empty() || !self->ui.run("preset_save", {{"device", device}, {"name", name}})) return;
        self->shelves_.catalogue.refresh();
        self->ui.overlay->toast(self->ui.tr("Preset saved: ", "音色已保存：") + name, Overlay::Tone::success);
    });
}

bool Browser::canDrop(const DragItem& item, float, float) {
    bool folder = false;
    if (const auto path = item.kind == "file" ? item.data.value("path", std::string()) : std::string(); !path.empty()) {
        // Asked for every movement of the mouse, and the answer needs the disk.
        if (path != askedPath_) {
            askedPath_ = path;
            askedFolder_ = juce::File::isAbsolutePath(toJuce(path)) && juce::File(toJuce(path)).isDirectory();
        }
        folder = askedFolder_;
    }
    welcome_.set(folder ? 1.0f : 0.0f);
    requestFrame();
    return folder;
}

void Browser::drop(const DragItem& item, float, float) {
    welcome_.set(0.0f);
    std::vector<std::string> paths = item.data.value("paths", std::vector<std::string>());
    if (paths.empty()) paths.push_back(item.data.value("path", std::string()));
    for (const auto& path : paths)
        if (juce::File::isAbsolutePath(toJuce(path)) && juce::File(toJuce(path)).isDirectory()) ui.run("library_folder_add", {{"folder", path}});
    setTab(samplesTab);
}

}  // namespace

std::unique_ptr<View> createBrowser(UiContext& ui) { return std::make_unique<Browser>(ui); }

}  // namespace bitlody::ui
