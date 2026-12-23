#pragma once
// The whole window: places the panels and moves them, owns the services above them, knows which panel was used last,
// and does what only the window can do: song files, settings, zoom, playing with the computer keyboard.
#include "ui/Input.h"
#include "ui/Panels.h"
#include "ui/controls/Controls.h"
#include "ui/main/AiAccess.h"
#include "ui/main/Dock.h"
#include "ui/main/PanelFocus.h"
#include "ui/main/SongFiles.h"
#include "ui/main/TypingKeyboard.h"
#include "ui/main/WindowMarks.h"
#include "ui/main/WindowPlan.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody { struct Activity; }

namespace bitlody::ui {

struct DialogSize;
struct PaletteOffer;

// The gap between two panels, to be dragged. The window is calm at rest: the handle appears under the pointer.
class Divider final : public Splitter {
public:
    using Splitter::Splitter;
    bool away = false;                              // the panels beside it are moving
    void tick(double dt) override {
        Splitter::tick(dt);
        opacity = away && !isPressed() ? 0.0f : std::clamp(std::max(hover(), press()), 0.0f, 1.0f);
    }
};

class MainView final : public View, public ShortcutTarget, public DropTarget {
public:
    explicit MainView(UiContext& context);
    ~MainView() override;

    SongFiles& files() noexcept { return files_; }
    TypingKeyboard& typing() noexcept { return typing_; }
    Dock& dock() noexcept { return *dock_; }
    const WindowMarks& marks() const noexcept { return *marks_; }
    const View* activePanel() const noexcept { return focus_.active(); }
    const PanelSizes& sizes() const noexcept { return sizes_; }

    // Points the user to an object: opens the panel that shows it, scrolls there and draws a ring around it.
    void reveal(TrackId track, ClipId clip, DeviceId device);
    void showSettings(const std::string& page);
    void showWelcome();

    // Fills the screen with the window or gives it back. Tests, which have no window, put their own in place.
    std::function<void()> toggleFullScreen;

    // ---- View
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    std::string hintText() override { return typing_.hint(); }
    bool keyPressed(const juce::KeyPress& key) override;
    bool keyStateChanged(bool isKeyDown) override;
    // Keys that no panel may take first: notes of the typing keyboard and the answer to a proposal. PanelFocus asks
    // before the focused view gets the key.
    bool firstLook(const juce::KeyPress& key);

    // ---- ShortcutTarget: what belongs to the window; the rest goes on to the panel used last.
    std::function<void()> actionFor(const std::string& id) override;

    // ---- DropTarget: files dropped where no panel wants them.
    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override { marks_->hideDrop(); }
    void drop(const DragItem& item, float x, float y) override;

private:
    struct Action { const char* id; void (*run)(MainView&); };
    static const std::vector<Action>& actions();
    struct Place { TrackId track; ClipId clip; DeviceId device; };

    // ---- Layout
    void loadLayout();
    void saveLayout();
    void createSidePanels();
    void makeSplitters();
    void dragSide(bool browser, float width);
    void editorChanged();
    void refreshPlan(bool animated);                // what is open or how large has changed
    void finishMove();                              // everything has arrived
    void placePanels();
    void slidePanels();
    bool isMoving() const noexcept { return left_.moving() || right_.moving() || dockTop_.moving() || browserOut_.moving() || aiOut_.moving(); }

    // ---- Panels
    View* panelOf(const juce::Component& c) const;  // null for the bars and everything above the panels
    void openEditor(DockTab tab);                   // shows it and gives it the keyboard; closes it when it has that already
    void toggleDock();
    void toggleFullDock();
    void showArrangement();
    void toggleBrowser();
    void toggleAiPanel();
    void setOpen(bool& flag, bool open);
    void showFirstClip();
    void searchBrowser();
    void ask(std::vector<std::string> subject, std::string text);
    void askAboutSelection();

    // ---- Keys and actions
    bool isTyping() const;
    void changeEditor(void (*change)(EditorState&));
    void acceptProposal();
    void rejectProposal();
    void showContextMenu();
    void exportSong();
    void offerPalette(PaletteOffer& offer);

    // ---- Dialogs that depend on the size of the window and on the language
    void openBig(std::string title, std::unique_ptr<View> content, std::vector<DialogButton> buttons, std::function<void()> again, DialogSize (*size)(int, int));
    void refitDialog();
    void greet();                                   // the welcome page, once in a life

    // ---- Pointing
    std::optional<RectF> find(View& panel, const Place& place, bool scrollThere);
    std::optional<RectF> findVisible(const Place& place);
    void pointWhenReady();
    void followAi(const Activity& activity);
    void placeAiCursor();

    OverlayLayer overlay_;
    AiAccess access_;
    TypingKeyboard typing_;
    SongFiles files_;
    PointerTracker pointer_;

    std::unique_ptr<View> top_, browser_, arrangement_, ai_, status_;
    std::unique_ptr<Dock> dock_;
    class Shade;
    std::unique_ptr<Shade> shade_;
    std::unique_ptr<WindowMarks> marks_;
    Divider browserSplit_, aiSplit_, dockSplit_;
    PanelFocus focus_;
    juce::Component::SafePointer<View> lastEditor_; // the arrangement or a panel of the dock
    std::function<void(std::vector<std::string>, std::string)> askPanel_;     // what the AI panel does with a question

    PanelSizes sizes_;
    WindowPlan plan_;
    DockTab tab_ = DockTab::none, lastTab_ = DockTab::pianoRoll;     // as the editor state has it; what opens when the dock is opened again
    // Animated: how far the middle is from the sides and how high the dock is, in units; how far the side panels are out, 0..1.
    Spring left_, right_, dockTop_, browserOut_, aiOut_;
    // While something moves the panels keep the larger one of their two sizes and are only pushed along, so that each
    // of them is laid out once for every change and not once per frame.
    int laidLeft_ = 0, laidRight_ = 0, laidDock_ = 0, coveredBelow_ = 0;
    bool sizesDirty_ = false;                       // a handle was dragged: laying out once per frame is enough
    float grabbed_ = 0.0f;                          // the size at the beginning of the drag

    struct Pointing { Place place; bool scroll = false; int framesLeft = 0; };
    std::optional<Pointing> pointing_;
    Place aiPlace_;                                 // where an AI has worked last
    std::string aiLabel_;
    int aiFrames_ = 0;                              // more tries to find that place on the screen
    double aiRest_ = 0.0;                           // seconds until its cursor may go elsewhere
    bool aiBusy_ = false;

    struct BigDialog {
        juce::Component::SafePointer<View> content;
        std::function<void()> again;
        DialogSize (*size)(int, int) = nullptr;
        double checkAt = 0.0;                       // the window has changed; look when it has come to rest
        bool chinese = false;                       // the language it was opened in
    } big_;
    bool greeted_ = false;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui
