#pragma once
// What AIs have done to the song, the built-in one and all that are connected from outside: running and finished, the
// newest at the bottom. A click shows where it happened, the arrow at the end takes just that step back.
#include "api/Session.h"
#include "assistant/Text.h"
#include "ui/ai/LiveEdits.h"
#include "ui/ai/Texts.h"
#include "ui/controls/Controls.h"
#include "ui/View.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

// Words that can be clicked, without a face, in the colour of the AI.
class WordButton final : public Button {
public:
    WordButton(UiContext& context, const Caption& words) : Button(context, words, {}, Look::flat), words_(words) {}
    void draw(Canvas& c) override;

private:
    const Caption words_;
};

class ActivityPanel final : public View, private juce::Timer {
public:
    ActivityPanel(UiContext& context, LiveEdits& edits);
    ~ActivityPanel() override { stopTimer(); }

    std::function<bool(std::uint64_t activity)> isInternal;     // entries that nobody wants to see
    std::function<void()> onResize;                             // opened, closed, or there is something for the first time
    std::function<void()> onResizeEnd;                          // the user has dragged the edge

    static constexpr int kHeader = 30;
    bool isEmpty() const noexcept { return rows_.empty(); }
    std::size_t count() const noexcept { return rows_.size(); }
    bool isOpen() const noexcept { return open_; }
    void setOpen(bool open);
    int listHeight() const noexcept { return listHeight_; }     // as the user has it, without the header
    void setListHeight(int height) { listHeight_ = std::clamp(height, 60, 2000); }
    int idealListHeight() const noexcept;                       // for all that there is
    void refresh();                                             // reads the whole log again: another language
    void leaveOutInternal();                                    // calls turn out to be internal only after they have ended
    void show(std::uint64_t activity);                          // where it happened
    bool hasPlace(std::uint64_t activity) const;                // that is, show() leads somewhere

    bool follows() const noexcept { return follow_.isOn(); }

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { layOut(false); }
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    std::string hintText() override;

private:
    struct Row {
        std::uint64_t id = 0, edit = 0;                         // edit: its entry in the history
        int times = 1;                                          // the same question again, right after the first
        std::string client, command, title, change, error;
        bool running = false, ok = true, reads = true, proposed = false;
        double time = 0.0;
        Spot spot;
        Spring hover{0.0f, 0.09f}, live{0.0f, 0.15f};           // live: it can be taken back
        Progress appear{0.18f};
    };
    static constexpr float kRow = 36.0f, kPitch = 39.0f;
    void changed(const Activity& a);
    void read(Row& row, const Activity& a) const;
    bool sameAgain(const Row& last, const Activity& a) const;
    Spot placeNow(std::uint64_t activity) const;                // only what is in the song now
    std::string detailOf(const Row& row) const;
    RectF listArea() const noexcept { return {0.0f, static_cast<float>(kHeader), area().w, area().h - static_cast<float>(kHeader)}; }
    RectF rowArea(int index) const noexcept;
    int rowAt(float x, float y) const noexcept;
    bool onUndo(const Row& row, float x) const noexcept { return (row.live.target() > 0.0f || row.running) && x > area().w - 44.0f; }
    void takeBack(const Row& row);
    void takeBackTurn();
    std::string lastClient() const;                             // whose last step can be taken back
    void openMenu(int row, float x, float y);
    void updateHeader();
    void layOut(bool smooth);                                   // smooth: new rows push the others up
    void timerCallback() override;

    LiveEdits& edits_;
    std::vector<Row> rows_;
    bool several_ = false;                                      // more than one AI: every row says who it was
    Scroller scroll_;
    ScrollBar bar_{ui, scroll_, true};
    Splitter edge_;
    Button fold_;
    WordButton undoTurn_;
    IconButton follow_;
    bool open_ = true;
    int listHeight_ = 195, heightBefore_ = 0;
    int over_ = -1;
    float pointerX_ = 0.0f;
    bool stick_ = true;
    std::vector<Connection> connections_;
};

}  // namespace bitlody::ui::ai
