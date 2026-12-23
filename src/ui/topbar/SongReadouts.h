#pragma once
// The values in the display of the top bar: where the playhead is, tempo, meter and key.
#include "ui/topbar/Readout.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::topbar {

// The playhead in bars, or as minutes and seconds.
class PositionReadout final : public Readout {
public:
    PositionReadout(UiContext& context, SongState& state, bool clock);

    void setClock(bool clock);
    bool isClock() const noexcept { return clock_; }
    std::function<void()> onSwitch;                  // the name below was clicked: show the other one

protected:
    void read(Parts& parts) const override;
    Color ink() const override;
    ShortText label() const override;
    void beginSteps() override;
    void step(int part, int count, bool fine) override;
    void endSteps(bool keep) override;
    void labelClicked() override { fire(onSwitch); }
    bool labelCanBeClicked() const override { return onSwitch != nullptr; }
    std::string typedText() const override;
    bool take(const std::string& text) override;
    void reset() override;
    void addMenuItems(std::vector<MenuItem>& items) override;
    std::string describe() const override;

private:
    Tick stepped(Tick at, int part, int count) const;
    bool clock_;
    Tick start_ = 0, at_ = 0;                        // when the drag began, and where it has got to
};

// Finds the tempo of somebody who taps along.
class TapTempo {
public:
    static constexpr double kPause = 2.0;            // seconds without a tap: the next one starts over
    // `now` in seconds. The tempo from the second tap on, as the mean of the last eight.
    std::optional<double> tap(double now) noexcept;
    int count() const noexcept { return count_; }    // since it started over
    bool isOver(double now) const noexcept { return count_ == 0 || now - last_ > kPause; }
    void stop() noexcept { count_ = 0; }

private:
    std::array<double, 8> times_{};
    double last_ = 0.0;
    int count_ = 0;
};

class TempoReadout final : public Readout {
public:
    TempoReadout(UiContext& context, SongState& state);

    void tap();
    std::function<double()> clock;                   // seconds, exact also between two frames; tests have their own

    void tick(double dt) override;

protected:
    void read(Parts& parts) const override;
    Color ink() const override { return theme().lcdText; }
    ShortText label() const override;
    ShortText ghost() const override;
    void beginSteps() override;
    void step(int part, int count, bool fine) override;
    void endSteps(bool keep) override;
    void labelClicked() override { tap(); }
    bool labelCanBeClicked() const override { return true; }
    std::string typedText() const override;
    bool take(const std::string& text) override;
    bool typingKey(const juce::KeyPress& key) override;
    void reset() override;
    void addMenuItems(std::vector<MenuItem>& items) override;
    std::string describe() const override;

private:
    double shown() const;
    void set(double bpm, const std::string& gesture);
    Tick target_ = 0;                                // the tempo change that is being edited
    double start_ = 120.0, bpm_ = 120.0;
    bool edited_ = false;                            // by the drag or the wheel, since it began
    TapTempo tapping_;
    std::uint64_t taps_ = 0;                         // counts the runs of taps: each is one step for undo
    Flash beat_{0.25f};
};

// Opens a popup with the usual meters and a field for the others.
class MeterReadout final : public Readout {
public:
    MeterReadout(UiContext& context, SongState& state);
    void open();

protected:
    void read(Parts& parts) const override;
    ShortText ghost() const override;
    void clicked() override { open(); }
    std::string typedText() const override;
    bool take(const std::string& text) override;
    void addMenuItems(std::vector<MenuItem>& items) override;
    std::string describe() const override;
};

// Opens a popup with a keyboard for the root and a list of scales.
class KeyReadout final : public Readout {
public:
    KeyReadout(UiContext& context, SongState& state);
    void open();

protected:
    void read(Parts& parts) const override;
    ShortText label() const override;
    ShortText ghost() const override;
    void clicked() override { open(); }
    std::string typedText() const override;
    bool take(const std::string& text) override;
    void addMenuItems(std::vector<MenuItem>& items) override;
    std::string describe() const override;
};

std::string scaleName(const UiContext& ui, const Key& key);          // "Natural minor", "自然小调"

}  // namespace bitlody::ui::topbar
