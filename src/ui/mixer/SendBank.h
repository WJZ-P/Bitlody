#pragma once
// A knob for every return track. A knob is grey while nothing is sent; turning it switches the send on. In all
// strips the same return has the same place. When there are more returns than places the last one shows the rest in a
// popup, and in a song without returns there is a button that makes one.
#include "core/Model.h"
#include "ui/controls/Button.h"
#include "ui/mixer/StripControls.h"
#include "ui/song/SongParam.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::mixer {

class SendBank final : public View {
public:
    explicit SendBank(UiContext& context, bool showsAll = false);
    ~SendBank() override;

    std::function<void(juce::ModifierKeys)> onPress;
    std::function<std::vector<TrackId>()> partners;          // tracks that move along
    std::function<std::string()> owner;                      // name of the track

    // The room that knobs for so many returns need in this width.
    static int heightFor(int returns, int width, bool all = false) noexcept;

    void setTrack(const Project& song, const Track& track, const Track* proposed);
    void update();                                           // values, automation and MIDI; from tick() of the strip

    void drawOver(Canvas& c) override;
    void resized() override;

private:
    struct Cell {
        TrackId target;
        std::string name;
        int color = 0;
        bool possible = true;                                // not from a return to itself
        bool exists = false;                                 // the track has such a send
        std::optional<double> proposed;                      // what an AI wants to send, -96: nothing
        std::unique_ptr<SendKnob> knob;
        std::unique_ptr<SongParam> param;
    };
    struct Grid { int columns = 1, rows = 1, rowHeight = 0, places = 1; float radius = 9.0f; };
    static Grid gridFor(int returns, int width, bool all) noexcept;
    void makeKnob(Cell& cell);
    void switchOn(TrackId target);
    void addMenuItems(TrackId target, std::vector<MenuItem>& items);
    void addReturn(const std::string& sound, const std::string& name);
    void showAll();
    const bool showsAll_;
    TrackId track_;
    std::vector<std::unique_ptr<Cell>> cells_;               // one for every return, in the order of the song
    std::unique_ptr<Control> more_;                          // "+3"
    std::unique_ptr<Button> first_;                          // for a song without returns
};

}  // namespace bitlody::ui::mixer
