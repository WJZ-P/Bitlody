#pragma once
// The parts of the export dialog that are no everyday controls: the song in miniature with the part that is
// exported, the choice of that part, and the strip at the bottom that says what will be made, how far it is and
// what came out.
#include "core/Model.h"
#include "ui/Anim.h"
#include "ui/controls/Button.h"
#include "ui/controls/Indicators.h"

#include <array>
#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui::topbar {

// Whole song, loop, selection: next to each other with their bars and lengths, so that nobody has to guess.
struct ExportRange {
    Caption name;
    std::string text;                           // "1–72 · 2:22"
    Caption missing;                            // instead, when there is no such range
    Tick start = 0, end = 0;
    double seconds = 0.0;
    bool exists() const noexcept { return end > start; }
    friend bool operator==(const ExportRange& a, const ExportRange& b) noexcept { return a.start == b.start && a.end == b.end && a.text == b.text; }
};

class RangeChoice final : public Control {
public:
    static constexpr std::size_t kRanges = 3;
    using Ranges = std::array<ExportRange, kRanges>;
    explicit RangeChoice(UiContext& context) : Control(context) {}

    std::function<void(int index)> onChange;
    void setRanges(Ranges ranges);
    void setIndex(int index);
    int index() const noexcept { return index_; }
    const ExportRange& range() const noexcept { return ranges_[static_cast<std::size_t>(index_)]; }
    const Ranges& ranges() const noexcept { return ranges_; }

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override;

private:
    RectF card(int index) const noexcept;
    int cardAt(float x) const noexcept;
    void choose(int index);
    Ranges ranges_;
    int index_ = 0, over_ = -1;
    std::array<Spring, kRanges> lit_{Spring(1.0f, 0.12f), Spring(0.0f, 0.12f), Spring(0.0f, 0.12f)}, glow_{Spring(0.0f, 0.09f), Spring(0.0f, 0.09f), Spring(0.0f, 0.09f)};
};

// The clips of the song, bright where they are exported. While it renders, colour spreads over them; then they turn
// into the waveform of the file.
class ExportPicture final : public View {
public:
    explicit ExportPicture(UiContext& context) : View(context) { id = "export.picture"; }

    void setRange(Tick start, Tick end, double tailSeconds);
    void setNotesOnly(bool notesOnly);                          // MIDI: shows the notes, and audio clips stay out
    void showProgress(float progress);                          // 0..1
    void showWaveform(std::vector<float> picture);
    void showSong();                                            // back to the clips

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    struct Block { float x, w; int row, color; bool audio, silent; };    // x and w are parts of the width
    struct Dot { float x, w, y; int row, color; bool silent; };          // a note; y: 0 the lowest of its clip, 1 the highest
    static constexpr std::size_t kMostDots = 6000;              // more would be a grey mass in so small a picture
    void readSong();
    void drawSong(Canvas& c, RectF r);
    void drawWaveform(Canvas& c, RectF r) const;

    std::uint64_t revision_ = 0;
    std::vector<Block> blocks_;
    std::vector<Dot> dots_;
    int rows_ = 0;
    double seconds_ = 1.0;                                      // the whole width
    Tick start_ = 0, end_ = 0;
    double tail_ = 0.0;
    bool notesOnly_ = false, placed_ = false, stale_ = true;
    Spring from_{0.0f, 0.22f, 0.9f}, to_{1.0f, 0.22f, 0.9f}, ring_{0.0f, 0.22f}, progress_{0.0f, 0.25f};     // from_ and to_ are parts of the width, ring_ is the tail
    enum class Show { song, progress, waveform } show_ = Show::song;
    std::vector<float> waveform_;
    Progress grow_{0.55f};
};

// One or two lines above the strip: what the choices mean, or what is wrong with the result. All of it is in the tooltip.
class ExportNote final : public View {
public:
    explicit ExportNote(UiContext& context) : View(context) { id = "export.note"; }
    void set(std::vector<std::string> lines, std::string icon, Tint tint);
    const std::vector<std::string>& lines() const noexcept { return lines_; }

    void draw(Canvas& c) override;
    void resized() override { wrapped_ = false; }

private:
    std::vector<std::string> lines_, rows_;
    std::string icon_;
    Tint tint_ = &Theme::textDim;
    bool wrapped_ = false;
};

class ExportStrip final : public View {
public:
    explicit ExportStrip(UiContext& context);

    enum class State { ready, running, done, failed };
    void show(State state, std::string title, std::string detail);
    void setProgress(float progress);
    State state() const noexcept { return state_; }
    const std::string& title() const noexcept { return title_; }
    const std::string& detail() const noexcept { return detail_; }

    Button main, again;                                         // Export, Cancel, Show in folder; and back to the start

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;

private:
    State state_ = State::ready;
    std::string title_, detail_;
    ProgressBar bar_;
    Progress swap_{0.18f};
    Spring check_{1.0f, 0.3f, 0.45f};
};

}  // namespace bitlody::ui::topbar
