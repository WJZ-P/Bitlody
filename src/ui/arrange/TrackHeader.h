#pragma once
// The header of a track: colour, icon and name, the light that mutes it, solo, record arm, volume, pan and level.
// What it shows depends on its height: small ones have one line, tall ones a third with more buttons.
#include "ui/arrange/Headers.h"
#include "ui/controls/Button.h"
#include "ui/controls/Meter.h"
#include "ui/controls/Scroll.h"
#include "ui/controls/TextField.h"
#include "ui/controls/Value.h"
#include "ui/song/SongParam.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>

namespace bitlody::ui::arrange {

// The wheel scrolls the tracks, also over their knobs. With Alt it turns them.
template <class Base>
class QuietWheel final : public Base {
public:
    using Base::Base;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        if (e.mods.isAltDown() && !wheel.isInertial) Base::mouseWheelMove(e, wheel);
        else juce::Component::mouseWheelMove(e, wheel);
    }
};

// A light or a letter. The mouse can go on over the ones of other tracks while the button is held.
template <class Base>
class Sweeping final : public Base {
public:
    using Base::Base;
    std::function<void(const juce::MouseEvent& e)> onSweep;
    std::function<void()> onRelease;
    juce::ModifierKeys mods;                        // of the last press
    void mouseDown(const juce::MouseEvent& e) override {
        mods = e.mods;
        Base::mouseDown(e);
    }
    void mouseDrag(const juce::MouseEvent& e) override {
        Base::mouseDrag(e);
        if (onSweep) onSweep(e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        Base::mouseUp(e);
        if (onRelease) onRelease();
    }
};

class TrackHeader final : public RowHeader {
public:
    TrackHeader(UiContext& context, HeaderList& list, Stage& stage, const Row& row);

    void follow(const Row& row) override;
    bool rename() override;
    bool isTyping() const override { return name_ != nullptr && name_->isVisible(); }
    bool pressedAt(float x, float y, const juce::MouseEvent& e) override;
    void doubleClickedAt(float x, float y) override;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override { layOut(); }
    std::string hintText() override;
    void mouseMove(const juce::MouseEvent& e) override;

private:
    const Track* track() const noexcept { return stage_.index.track(row_.track); }
    void layOut();
    void finishNaming(const std::string& name, int step);           // step: goes on with the next (1) or previous (-1) track
    void chooseColor();
    void fold(bool all);

    // Places, in local units
    struct Layout {
        RectF name, caret, icon, stripe;
        bool volume = false, pan = false, more = false;             // second and third line
    } at_;
    void readTrack(const Track& track);
    std::uint64_t version_ = 0;                                     // of the song that the next three belong to
    bool chinese_ = false;
    std::string icon_, kind_, title_;

    TrackType type_ = TrackType::instrument;
    int color_ = -1;
    bool dim_ = false;

    Sweeping<LedDot> led_;
    Sweeping<TogglePill> solo_, arm_;
    QuietWheel<Slider> volume_;
    QuietWheel<Knob> pan_;
    SongParam volumeParam_, panParam_;
    LedMeter meter_;
    IconButton lock_, lanes_;
    std::unique_ptr<TextField> name_;

    Spring hover_{0.0f, 0.09f}, chosen_{0.0f, 0.11f}, heard_{1.0f, 0.10f}, open_{1.0f, 0.14f, 0.9f};
    bool placed_ = false;
};

// A track that only a pending proposal has.
class ProposedHeader final : public RowHeader {
public:
    using RowHeader::RowHeader;
    void draw(Canvas& c) override;
    std::string hintText() override;
};

}  // namespace bitlody::ui::arrange
