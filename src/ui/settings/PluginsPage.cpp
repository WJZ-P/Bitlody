#include "ui/settings/Pages.h"

#include "engine/Engine.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace bitlody::ui {

namespace {

class PluginsPage final : public Page {
public:
    explicit PluginsPage(UiContext& context) : Page(context) {
        form.group({"Find plug-ins", "查找插件"}, {"Every plug-in is tried in a program of its own, so one that crashes cannot take Bitlody with it.", "每个插件都在单独的进程里试运行，有插件崩溃也不会影响 Bitlody。"});
        auto& line = form.row({}, {});
        summary_ = &line;
        summary_->setIcon("plugs", &Theme::accent);
        search_ = &line.put(std::make_unique<Button>(ui, Caption{"Look for new ones", "查找新插件"}, "magnifying-glass", Button::Look::primary), 146, 28);
        search_->id = "settings.plugins.scan";
        search_->onClick = [this] { scan(false); };
        all_ = &line.put(std::make_unique<Button>(ui, Caption{"Scan all again", "全部重扫"}), 112, 28);
        all_->id = "settings.plugins.rescan";
        all_->onClick = [this] { scan(true); };
        auto& run = form.row({}, {});
        running_ = &run;
        bar_ = &run.put(std::make_unique<ProgressBar>(ui), 170, 20);
        auto& stop = run.put(std::make_unique<Button>(ui, Caption{"Stop", "停止"}), 70);
        stop.id = "settings.plugins.stop";
        stop.onClick = [this] {
            ui.run("plugin_scan", {{"cancel", true}});
            refresh();
        };

        form.group({"Folders", "文件夹"}, {"Where Bitlody looks. Audio Units are registered with the system and need none.", "Bitlody 在这些位置查找插件。"});
        for (int i = 0; i < kMostFolders; ++i) {
            auto& row = form.row({}, {});
            row.setIcon("folder-simple");
            row.setLiteralLabel();
            auto& remove = row.put(std::make_unique<IconButton>(ui, "x", Caption{"Look there no longer", "不再查找这个文件夹"}, Button::Look::flat), 26);
            remove.id = "settings.plugins.remove" + std::to_string(i + 1);
            remove.onClick = [this, i] {
                if (i >= static_cast<int>(folders_.size())) return;
                ui.run("plugin_folder_remove", {{"folder", fromJuce(folders_[static_cast<std::size_t>(i)].path.getFullPathName())}});
                refresh();
            };
            rows_.push_back({&row, &remove});
        }
        auto& more = form.row({"Another folder", "其他文件夹"}, {"For plug-ins that you keep somewhere else", "插件放在别处时，把那个文件夹加进来"});
        auto& add = more.put(std::make_unique<Button>(ui, Caption{"Add folder", "添加文件夹"}, "folder-plus"), 124, 28);
        add.id = "settings.plugins.add_folder";
        add.onClick = [this] { chooseFolder(); };

        form.group({"Did not work", "没能加载"}, {"These crashed, took too long or are made for another system. They are left out until their file changes or everything is scanned again.",
                                              "这些插件崩溃、超时，或不适用于这个系统。它们会被跳过，直到文件更新或全部重扫。"});
        failed_ = &form.block(std::make_unique<ListView>(ui), [this](int) { return static_cast<int>(std::min<std::size_t>(names_.size(), 6)) * 24 + 4; });
        failed_->id = "settings.plugins.failed";
        failed_->rowHeight = 24.0f;
        failed_->rowAt = [this](int i) {
            ListRow r;
            r.text = names_[static_cast<std::size_t>(i)];
            r.icon = "warning";
            r.iconTint = &Theme::warn;
            return r;
        };

        form.group({"Installed", "已找到的插件"});
        filter_ = &form.block(std::make_unique<SearchField>(ui, Caption{"Name or maker", "名称或厂商"}), [](int) { return 28; });
        filter_->id = "settings.plugins.search";
        filter_->onChange = [this](const std::string&) { fill(); };
        list_ = &form.block(std::make_unique<ListView>(ui), [this](int) { return std::clamp(static_cast<int>(shown_.size()), 3, 10) * 26 + 4; });
        list_->id = "settings.plugins.list";
        list_->rowHeight = 26.0f;
        list_->emptyText = {"No plug-in with this name", "没有这个名字的插件"};
        list_->rowAt = [this](int i) {
            const PluginInfo& p = shown_[static_cast<std::size_t>(i)];
            ListRow r;
            r.text = p.ref.name;
            r.verbatim = true;
            r.icon = p.isInstrument ? "piano-keys" : p.isNoteEffect ? "music-notes" : "faders-horizontal";
            r.iconTint = p.isInstrument ? Tint(&Theme::accent) : Tint(&Theme::textDim);
            r.detail = p.ref.vendor.empty() ? p.ref.format : p.ref.vendor + " · " + p.ref.format;
            r.trailing = "star";
            r.trailingOn = p.favourite;
            return r;
        };
        list_->onTrailing = [this](int i) {
            const auto& p = shown_[static_cast<std::size_t>(i)];
            ui.run("plugin_favourite", {{"plugin", p.ref.identifier}, {"on", !p.favourite}});
            refresh();
        };
        changed_ = ui.engine().plugins().catalogChanged.connect([this] { refresh(); });
    }

    void refresh() override {
        const PluginHost& host = ui.engine().plugins();
        plugins_ = host.plugins();
        const auto status = host.scanStatus();
        const auto instruments = std::count_if(plugins_.begin(), plugins_.end(), [](const PluginInfo& p) { return p.isInstrument; });
        const std::string total = std::to_string(plugins_.size()), a = std::to_string(instruments), b = std::to_string(plugins_.size() - static_cast<std::size_t>(instruments));
        summary_->setLabel(plugins_.empty() ? Caption{"No plug-ins yet", "还没有插件"} : Caption{total + (plugins_.size() == 1 ? " plug-in" : " plug-ins"), total + " 个插件"});
        summary_->setNote(plugins_.empty() ? Caption{"Press the button to look for VST3 and other plug-ins on this computer", "点按钮查找这台电脑上的 VST3 等插件"} : Caption{a + " instruments, " + b + " effects", a + " 个乐器，" + b + " 个效果器"});
        search_->setEnabled(!status.running);
        all_->setEnabled(!status.running);
        all_->setVisible(!plugins_.empty() || !status.failed.empty());
        running_->setVisible(status.running);
        if (status.running) {
            running_->setLabel({"Trying " + std::to_string(status.done) + " of " + std::to_string(status.total), "正在检查 " + std::to_string(status.done) + " / " + std::to_string(status.total)});
            running_->setNote(status.current.empty() ? Caption{"Looking for files...", "正在查找文件…"} : Caption(status.current));
            bar_->setValue(status.total > 0 ? std::optional<float>(static_cast<float>(status.done) / static_cast<float>(status.total)) : std::nullopt);
        }

        folders_.clear();
        // For a format that does not exist only the folders of the user are left.
        const auto own = host.searchFolders("");
        for (const auto& f : host.searchFolders("VST3")) folders_.push_back({f, std::find(own.begin(), own.end(), f) != own.end()});
        for (std::size_t i = 0; i < rows_.size(); ++i) {
            auto& [row, remove] = rows_[i];
            row->setVisible(i < folders_.size());
            if (i >= folders_.size()) continue;
            row->setLabel(Caption(fromJuce(folders_[i].path.getFullPathName())));
            row->setNote(!folders_[i].path.isDirectory() ? Caption{"Does not exist on this computer", "这台电脑上没有这个文件夹"} : folders_[i].own ? Caption{"Added by you", "由你添加"} : Caption{"Standard folder", "标准位置"});
            remove->setVisible(folders_[i].own);
        }

        names_ = status.failed;
        failed_->setRowCount(static_cast<int>(names_.size()));
        form.rowOf(*failed_)->setVisible(!names_.empty());
        fill();
    }

private:
    void fill() {
        const juce::String wanted = toJuce(filter_->text()).trim();
        shown_.clear();
        std::copy_if(plugins_.begin(), plugins_.end(), std::back_inserter(shown_), [&](const PluginInfo& p) { return wanted.isEmpty() || toJuce(p.ref.name + " " + p.ref.vendor + " " + p.category).containsIgnoreCase(wanted); });
        list_->setRowCount(static_cast<int>(shown_.size()));
        form.rowOf(*filter_)->setVisible(plugins_.size() > 10);
        form.rowOf(*list_)->setVisible(!plugins_.empty());
        form.dirty();
    }
    void scan(bool everything) {
        ui.run("plugin_scan", {{"all", everything}});
        refresh();
    }
    void chooseFolder() {
        chooser_ = std::make_unique<juce::FileChooser>(toJuce(ui.shown(ui.tr("Folder with plug-ins", "插件所在的文件夹"))), juce::File::getSpecialLocation(juce::File::userHomeDirectory));
        chooser_->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [self = juce::Component::SafePointer<PluginsPage>(this)](const juce::FileChooser& c) {
            if (self == nullptr || c.getResult() == juce::File()) return;
            if (self->ui.run("plugin_folder_add", {{"folder", fromJuce(c.getResult().getFullPathName())}})) self->scan(false);
        });
    }

    static constexpr int kMostFolders = 12;
    struct Folder { juce::File path; bool own; };
    std::vector<Folder> folders_;
    struct Line { Form::Row* row; IconButton* remove; };
    std::vector<Line> rows_;
    std::vector<PluginInfo> plugins_, shown_;
    std::vector<std::string> names_;                // that failed
    Form::Row *summary_ = nullptr, *running_ = nullptr;
    Button *search_ = nullptr, *all_ = nullptr;
    ProgressBar* bar_ = nullptr;
    ListView *failed_ = nullptr, *list_ = nullptr;
    SearchField* filter_ = nullptr;
    std::unique_ptr<juce::FileChooser> chooser_;
    Connection changed_;
};

}  // namespace

std::unique_ptr<Page> createPluginsPage(UiContext& ui) { return std::make_unique<PluginsPage>(ui); }

}  // namespace bitlody::ui
