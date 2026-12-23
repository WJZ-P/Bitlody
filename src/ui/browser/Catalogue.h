#pragma once
// The sounds of the browser: built-in devices, their presets, presets saved by the user and plug-ins. Knows their
// names, icons and colours, and the folders they are sorted into.
//
// The functions named after a tab answer TreeView::childrenOf(): the rows of a folder, "" for the top level.
#include "core/Signal.h"
#include "devices/Device.h"
#include "host/PluginHost.h"
#include "ui/Overlay.h"
#include "ui/browser/Entry.h"
#include "ui/controls/List.h"

#include <juce_core/juce_core.h>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::browser {

struct UserPreset {
    std::string name, category;
    Device device;                      // without an id
};

class Catalogue {
public:
    explicit Catalogue(UiContext& context);

    std::vector<TreeItem> instruments(const std::string& folder);
    std::vector<TreeItem> effects(const std::string& folder);
    std::vector<TreeItem> presets(const std::string& folder);
    std::vector<TreeItem> plugins(const std::string& folder);

    // ---- One of them. Entries of another kind, and what is not installed any more, give nothing.
    std::optional<ListRow> rowOf(const Entry& entry);       // how it looks anywhere
    std::string kindOf(const Entry& entry);                 // "Chip Synth · Lead", "VST3 · Xfer Records"
    std::string ownerOf(const Entry& entry);                // the shorter one for the end of a row: "Chip Synth", "Xfer Records"
    struct Failure { std::string name, reason; };
    Failure failureOf(const Entry& entry) const;            // of Entry::Kind::failed, in the language of the interface
    std::optional<DragItem> dragOf(const Entry& entry);
    bool isUserPreset(const Entry& entry);
    const PluginInfo* pluginOf(const Entry& entry) const;   // valid until the catalog changes

    // A sound ready to be tried.
    struct Sound {
        Device device;                                      // without an id
        DeviceKind kind = DeviceKind::instrument;
        std::string type, category;                         // of the built-in device; English, "" for plug-ins
        std::string name;                                   // in the language of the interface
    };
    std::optional<Sound> soundOf(const Entry& entry);

    // For the search: everything there is, with the words it is found by.
    struct Item {
        Entry entry;
        ListRow row;                                        // with the kind of the thing as its detail
        std::string other, words;                           // its name in the other language, and what else belongs to it
        DeviceKind kind = DeviceKind::instrument;
    };
    std::vector<Item> everything();

    const std::vector<PluginInfo>& allPlugins() const noexcept { return plugins_; }
    bool hasUserPresets() { return !userPresets().empty(); }

    // Looks for presets that were saved or deleted meanwhile; reads their folder when it has changed. Cheap.
    void refresh();
    Signal<> changed;                                       // presets or plug-ins

    static int colorOf(const DeviceSpec& spec) noexcept;    // palette index
    static constexpr int kPluginColor = 9;

private:
    const std::vector<UserPreset>& userPresets() const noexcept { return mine_; }
    const UserPreset* userPreset(const Entry& entry) const;
    TreeItem presetItem(const DeviceSpec& spec, const DevicePreset& preset) const;
    TreeItem userItem(const UserPreset& preset) const;
    TreeItem pluginItem(const PluginInfo& plugin) const;
    TreeItem folderItem(std::string key, std::string text, int color, std::size_t count) const;
    std::size_t presetCount(const DeviceSpec& spec) const;
    void addPresetsOf(const DeviceSpec& spec, std::vector<TreeItem>& out) const;
    std::vector<TreeItem> pluginItems(bool instruments) const;
    void readPresets();

    UiContext& ui_;
    std::vector<PluginInfo> plugins_;                       // by name
    std::vector<UserPreset> mine_;                          // by name
    juce::File folder_;                                     // of the user presets; none in tests
    juce::int64 read_ = -1;
    Connection pluginsChanged_;
};

}  // namespace bitlody::ui::browser
