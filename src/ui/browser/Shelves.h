#pragma once
// What the tabs of the browser list, and everything that is said about a row: its look, its details, the hint in the
// status bar and what the preview shows. Owns the sources of the content.
#include "ui/browser/Catalogue.h"
#include "ui/browser/Entry.h"
#include "ui/browser/Favourites.h"
#include "ui/browser/PreviewStrip.h"
#include "ui/browser/SampleIndex.h"
#include "ui/browser/SongShelf.h"

#include <juce_core/juce_core.h>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::ui::browser {

enum Tab : int { instrumentsTab, effectsTab, presetsTab, samplesTab, pluginsTab, songTab, favouritesTab, kTabs };

// The file behind a sample, a folder, a plug-in or audio in the song. File() for everything else.
juce::File fileOf(UiContext& ui, const Entry& entry);

struct InstrumentChoice {
    enum class State { checking, missing, broken, needsLink, needsDevice, ready, verify, replace };
    State state = State::checking;
    std::string status, hint;
    DeviceId target;
    const UserPreset* preset = nullptr;           // only while the catalogue is unchanged
    const PluginInfo* plugin = nullptr;           // from the local catalogue
    bool loadable() const { return state == State::ready || state == State::verify || state == State::replace; }
};

class Shelves {
public:
    explicit Shelves(UiContext& context) : catalogue(context), favourites(context), samples(context), song(context), ui_(context) {}

    std::vector<TreeItem> children(int tab, const std::string& folder);     // for TreeView::childrenOf
    std::optional<ListRow> rowOf(const Entry& entry);                       // how it looks anywhere; nothing: it is gone
    void decorate(const TreeItem& item, ListRow& row);                      // what can change from picture to picture: length, star
    std::string hintOf(const TreeItem& item, bool opensOnClick);
    PreviewStrip::Subject describe(const Entry& entry);
    InstrumentChoice instrument(const Entry& entry);
    std::string presetProblem(const Entry& entry);

    static bool canListen(Entry::Kind kind) noexcept;

    Catalogue catalogue;
    Favourites favourites;
    SampleIndex samples;
    SongShelf song;

private:
    std::vector<TreeItem> sampleRows(const std::string& folder);
    std::vector<TreeItem> favouriteGroups();
    std::vector<TreeItem> favouritesIn(std::string_view group);
    std::string_view groupOf(const Entry& entry);
    std::string factsText(const SampleFacts& facts, bool withChannels) const;
    UiContext& ui_;
};

}  // namespace bitlody::ui::browser
