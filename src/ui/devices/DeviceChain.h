#pragma once
// The device chain of the selected track: note effects, instrument, audio effects from left to right, with the
// level between them. Cards are taken by their title and dropped somewhere else, also on another track; sounds
// come from the browser or from the "+". Everything that belongs to a single device is in DeviceCard.
//
// The picture follows the song: sync() compares the cards with the devices of the track after every change, no
// matter who made it, and starts the matching animations.
#include "ui/DragGesture.h"
#include "ui/Overlay.h"
#include "ui/Panels.h"
#include "ui/SongWatch.h"
#include "ui/controls/Indicators.h"
#include "ui/controls/Scroll.h"
#include "ui/devices/ChainTiles.h"
#include "ui/devices/DeviceCard.h"
#include "ui/overlay/Shortcuts.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody { class PluginWindows; }

namespace bitlody::ui {

class DeviceChain final : public View, public DropTarget, public ShortcutTarget, public Locator, public PluginWindowHost, private CardOwner {
public:
    explicit DeviceChain(UiContext& context);
    ~DeviceChain() override;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;
    std::string hintText() override;

    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override;
    void drop(const DragItem& item, float x, float y) override;
    std::function<void()> actionFor(const std::string& id) override;
    std::optional<RectF> locate(TrackId track, ClipId clip, DeviceId device, bool scrollThere) override;

    const devices::Ids& selection() const noexcept { return selected_; }

private:
    // One place in the chain: a device of the song, or one that an AI proposes, with the gap in front of it.
    struct Item {
        DeviceId id;
        edit::DeviceRole role = edit::DeviceRole::audioEffect;
        std::unique_ptr<DeviceCard> card;
        std::unique_ptr<GhostTile> ghost;
        std::unique_ptr<ChainLink> link;
        float x = 0.0f, width = 0.0f;               // as laid out, in the coordinates of the content
        Spring shift{0.0f, 0.14f, 0.9f};            // from where it was before the others moved
        Spring gap{0.0f, 0.14f, 0.9f};              // room for something that is about to be dropped
        bool isLeaving() const { return card != nullptr ? card->isLeaving() : ghost->isLeaving(); }
    };
    // The part of the panel that scrolls. Cuts off what is outside.
    class Lane final : public View {
    public:
        explicit Lane(DeviceChain& chain) : View(chain.ui), chain_(chain) { setInterceptsMouseClicks(false, true); }
        void draw(Canvas& c) override { chain_.drawLane(c); }
        void drawOver(Canvas& c) override { chain_.drawLaneOver(c); }

    private:
        DeviceChain& chain_;
    };
    struct Drop { enum class Kind { none, gap, instrument, nowhere } kind = Kind::none; std::size_t index = 0; };

    // ---- Following the song
    void sync(bool animated);
    void buildItems(const Track& track, bool animated);
    void connectLinks(const Track& track);
    void retire(std::vector<Item> items);
    void editorChanged();
    void songChanged(const DocumentChange& change, const ProjectDiff* diff);
    bool isInstrumentTrack() const;
    bool hasInstrument() const;

    // ---- Layout
    void place(bool measureOnly = false);
    void put(View& view, float x, int width);
    float laneHeight() const noexcept;
    DeviceCard* cardOf(DeviceId device) const;
    void reveal(DeviceId device, bool smooth);

    // ---- CardOwner
    bool isSelected(DeviceId device) const override;
    void press(DeviceCard& card, juce::ModifierKeys mods) override;
    void release(DeviceCard& card, juce::ModifierKeys mods) override;
    devices::Ids actingOn(DeviceId device) const override;
    void setFolded(const devices::Ids& devices, bool folded) override;
    void openPluginWindow(DeviceId device) override;
    void closePluginWindow(DeviceId device) override;
    bool isPluginWindowOpen(DeviceId device) const override;
    devices::Comparisons& comparisons() override { return comparisons_; }
    std::vector<MenuItem> menuFor(DeviceId device) override;
    bool hasKeyboard() const override { return keyboard_; }
    void dragged(juce::ModifierKeys mods) override { dragMods_ = mods; }

    void select(devices::Ids devices, DeviceId first);
    void selectAdded(const std::function<void()>& run);
    void selectNext(int by);
    void moveSelected(int by);
    void add(View& owner, std::vector<DeviceKind> kinds, DeviceId before);
    std::vector<MenuItem> chainMenu();
    std::vector<std::string> foldedNow() const;

    // ---- Drops
    Drop dropFor(const DragItem& item, float x) const;
    devices::Ids draggedDevices() const;                    // cards that are on their way right now
    bool isCopying() const;
    void drawLane(Canvas& c);
    void drawLaneOver(Canvas& c);

    TrackId track_;
    Lane lane_;
    SourceTile source_;
    std::vector<Item> items_;
    std::vector<Item> retired_;                     // gone, but the click that did it may still be on its way through one of them
    ChainLink tail_;
    AddTile instrument_, more_;
    OutputTile output_;
    EmptyState empty_;
    Scroller scroll_;
    ScrollBar bar_{ui, scroll_, false};

    devices::Ids selected_;
    DeviceId anchor_, primary_;
    bool collapseOnRelease_ = false, keyboard_ = false;
    devices::Comparisons comparisons_;
    std::unique_ptr<PluginWindows> windows_;

    Drop drop_;
    bool dropping_ = false;
    float dropX_ = 0.0f, tailX_ = 0.0f;
    juce::ModifierKeys dragMods_;
    Spring tailGap_{0.0f, 0.14f, 0.9f}, dropLight_{0.0f, 0.08f};
    float lineX_ = 0.0f;

    Progress swap_{0.14f};                          // another track
    DeviceId revealNext_;
    float scale_ = 1.0f;
    bool wasDragging_ = false;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui
