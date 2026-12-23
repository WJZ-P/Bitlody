#pragma once
// What comes out of the master: the picture of the sound, its level and loudness, and how hard the computer
// has to work for it.
#include "engine/Engine.h"
#include "ui/controls/Displays.h"
#include "ui/controls/Meter.h"
#include "ui/topbar/Loudness.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::topbar {

// Where the numbers come from: the engine, unless a test puts something else here.
struct SoundSource {
    explicit SoundSource(Engine& engine);
    std::function<MeterReading()> level;
    std::function<double()> load, sampleRate;                // load: 0..1
    std::function<int()> dropouts;
    std::function<std::string()> problem;                    // why nobody hears anything, empty when all is well
    const ScopeBuffer* scope;
};

// The wave or the spectrum; a click shows the other one. Remembered in the settings.
class SoundDisplay final : public Control {
public:
    SoundDisplay(UiContext& context, const SoundSource& source);

    void draw(Canvas& c) override;
    void drawOver(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool showsSpectrum() const noexcept { return spectrum_.isVisible(); }

protected:
    std::string describe() const override;
    void contextMenu(float x, float y) override;

private:
    void show(bool spectrum);
    void amplify(double dt);
    const SoundSource& source_;
    ScopeBuffer amplified_;                                  // what the wave shows, see amplify()
    std::vector<float> samples_;
    std::uint64_t seen_ = 0;
    float loudest_ = 0.0f, gain_ = 1.0f;
    ScopeDisplay wave_;
    SpectrumDisplay spectrum_;
    Progress wipe_{0.18f};
};

// How hard the computer has worked in the last minute.
struct LoadHistory {
    static constexpr std::size_t kSize = 120;                // two per second
    std::array<float, kSize> values{};
    std::size_t next = 0, count = 0;
    void add(float load) noexcept;
    float ago(std::size_t steps) const noexcept { return steps < count ? values[(next + kSize - 1 - steps) % kSize] : 0.0f; }
};

class MasterPanel final : public View {
public:
    MasterPanel(UiContext& context, const SoundSource& source);
    ~MasterPanel() override;

    void draw(Canvas& c) override;
    void drawOver(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;

    // Twice a second, also while no frames are made. True when there is something new to show.
    bool sample();
    void songChanged();                                      // another song was opened: what was heard before does not count
    void languageChanged();

private:
    class PeakLabel;
    class LoudnessLabel;
    class LoadLabel;
    void resetPeak();
    void showPerformance();

    const SoundSource& source_;
    LedMeter meter_;
    std::unique_ptr<PeakLabel> peakLabel_;
    std::unique_ptr<LoudnessLabel> loudnessLabel_;
    std::unique_ptr<LoadLabel> loadLabel_;
    ShortTermLoudness loudness_;
    std::optional<double> lufs_;
    double lufsAge_ = 1.0;
    float peak_ = 0.0f;                                      // loudest sample since it was reset, as gain
    LoadHistory history_;
    int percent_ = 0, dropouts_ = 0, dropoutsBefore_ = 0;    // dropoutsBefore_: seen and acknowledged
    std::string problem_;
    bool clipped_ = false;
    Progress clipFlash_{0.45f};
    Flash dropout_{0.9f};
};

}  // namespace bitlody::ui::topbar
