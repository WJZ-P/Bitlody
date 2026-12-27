#pragma once
// The bar at the top of the window: the logo, menus and hint line, transport, the display with position, tempo,
// meter and key, the master, and the switches for the panels. createTopBar() makes it.
//
// It is `metrics::topBar` units high, whatever its bounds are: below that it neither draws nor takes the mouse.
#include "ui/Panels.h"
#include "ui/SongWatch.h"
#include "ui/controls/Button.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/topbar/NoteLogo.h"
#include "ui/topbar/HintLine.h"
#include "ui/topbar/Layout.h"
#include "ui/topbar/Master.h"
#include "ui/topbar/Menus.h"
#include "ui/topbar/SongReadouts.h"
#include "ui/topbar/SongState.h"
#include "ui/topbar/TransportButtons.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::topbar {

class TopBar final : public View, public ShortcutTarget, private juce::Timer {
public:
    explicit TopBar(UiContext& context);
    ~TopBar() override;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    bool hitTest(int x, int y) override;
    bool keyPressed(const juce::KeyPress& key) override;
    std::function<void()> actionFor(const std::string& id) override;

    // Looks a few times per second whether something has begun that nobody asked a frame for: playback started by an
    // AI, sound from a keyboard. Public for tests; otherwise a timer calls it.
    void poll();

    // ---- For tests
    SoundSource& soundSource() noexcept { return source_; }
    MenuBar& menus() noexcept { return menus_; }
    TempoReadout& tempo() noexcept { return tempo_; }
    NoteLogo& logo() noexcept { return logo_; }
    const Layout& layout() const noexcept { return layout_; }

    static constexpr const char* kReturnOnStop = "transport.returnOnStop";       // a setting: Space goes back to where playback began
    static constexpr const char* kClockFirst = "topbar.clock_first";

private:
    void timerCallback() override;
    class Display;
    void placeParts();
    void updateTexts();                                      // language, keys and what undo would do
    void songChanged(const DocumentChange& change);
    void swapPositions();
    void openHistory();
    bool showsEditor() const;
    void toggleDock(bool mixer);
    void toggle(bool EditorState::*what);
    void clearSolo();
    void clearMute();
    void clickWhileRecording();
    std::vector<MenuItem> playMenu();
    std::vector<MenuItem> loopMenu();
    std::vector<MenuItem> recordMenu();
    const HintLine::Line& idleLine();
    HintLine::Line writeIdleLine() const;
    View* viewOf(Part part) noexcept;
    float barHeight() const noexcept;

    SongState state_;
    SoundSource source_;
    Layout layout_;

    NoteLogo logo_;
    MenuBar menus_;
    IconButton undo_, redo_, history_;
    HintLine hintLine_;
    IconButton stop_;
    PlayButton play_;
    RecordButton record_;
    IconButton loop_;
    MetronomeButton metronome_;
    LampSwitch follow_, typing_;
    std::unique_ptr<Display> display_;
    PositionReadout position_, clock_;
    TempoReadout tempo_;
    MeterReadout meter_;
    KeyReadout key_;
    TogglePill soloLamp_, muteLamp_;
    SoundDisplay sound_;
    MasterPanel master_;
    Button export_;
    LampSwitch browser_, dock_, mixer_, ai_;

    // What the text of the hint line depends on while the pointer is over nothing.
    struct Situation {
        std::uint64_t revision = 0, activity = 0;
        Tick recordedTo = -1;                                // in sixteenths; -1: no recording
        int octave = -1;                                     // of the typing keyboard; -1: off
        bool countIn = false, chinese = false;
        friend bool operator==(const Situation& a, const Situation& b) noexcept {
            return a.revision == b.revision && a.activity == b.activity && a.recordedTo == b.recordedTo && a.octave == b.octave && a.countIn == b.countIn && a.chinese == b.chinese;
        }
    };
    Situation situation_;
    HintLine::Line idle_;

    DockTab lastEditor_ = DockTab::pianoRoll;                // what the switch for the editors opens
    TransportInfo drawn_;                                    // what the last frame showed
    juce::Component::SafePointer<juce::Component> lastHovered_;
    std::uint64_t textsFor_ = 0;                             // revision of the song
    const Shortcuts* keysOf_ = nullptr;
    bool chinese_ = false, placed_ = false, recording_ = false, clickIsOurs_ = false;
    int polls_ = 0, modifiers_ = 0;
    std::vector<Connection> connections_;
    Connection keysChanged_;
};

}  // namespace bitlody::ui::topbar
