#include "ui/pianoroll/RollKeys.h"

#include "ui/controls/Paint.h"
#include "ui/pianoroll/Gestures.h"
#include "ui/pianoroll/Navigate.h"

#include <algorithm>
#include <utility>
#include <vector>

namespace bitlody::ui::roll {

RollKeys::RollKeys(UiContext& context, Roll& roll) : PianoKeys(context, true), roll_(roll) {
    id = "roll.keys";
    setTip({});
    inScale = [this](int pitch) { return !roll_.highlightsScale() || roll_.inKey(pitch); };
    onNoteOn = [this](int pitch, int velocity) {
        if (roll_.track() == nullptr) return;
        played_ = roll_.track()->id;
        mine_ = pitch;
        ui.engine().auditionNote(played_, pitch, velocity, true);
    };
    onNoteOff = [this](int pitch) {
        ui.engine().auditionNote(played_, pitch, 0, false);
        mine_ = -1;
    };
}

RollKeys::~RollKeys() {
    if (mine_ >= 0) ui.engine().auditionNote(played_, mine_, 0, false);
}

void RollKeys::follow(const std::bitset<128>& sounding) {
    const auto& midi = ui.engine().midi();
    sounding_ = sounding | roll_.audition.pitches();
    for (int p = 0; p < 128; ++p)
        if (midi.isKeyDown(p)) sounding_.set(static_cast<std::size_t>(p));
    setSounding(sounding_);
    setView(128.0 - roll_.rows.start(), roll_.rowHeight());
}

void RollKeys::draw(Canvas& c) {
    if (roll_.hasRowNames()) drawNames(c);
    else PianoKeys::draw(c);
}

void RollKeys::drawNames(Canvas& c) {
    const RectF r = area();
    const float h = roll_.rowHeight();
    const Theme& t = theme();
    const Color color = t.track(roll_.colorIndex()).base;
    for (int pitch = roll_.pitchAt(roll_.rows.start()), last = roll_.pitchAt(roll_.rows.end()); pitch >= last; --pitch) {
        const RectF row{0.0f, roll_.rowTop(pitch) + 0.5f, r.w, h - 1.0f};
        const bool down = sounding_[static_cast<std::size_t>(pitch)] || pitch == mine_, over = pitch == roll_.hoveredPitch, named = roll_.isNamed(pitch);
        const Color fill = down ? t.keyDown : named ? t.raised.mix(color, 0.12f).lighter(over ? 0.08f : 0.0f) : t.inset.lighter(over ? 0.04f : 0.0f);
        c.box(row, fill, std::min(3.0f, h * 0.3f));
        if (named && !down) c.box({row.x, row.y, 3.0f, row.h}, color.withAlpha(0.8f), 1.5f);
        if (h < 9.0f) continue;
        const gfx::Font font = h > 15.0f ? gfx::fonts::small : gfx::fonts::tiny;
        c.textIn(font, {row.x + 7.0f, row.y, row.w - 9.0f, row.h}, roll_.rowName(pitch), down ? t.textOnAccent : named ? t.text : t.textFaint);
    }
}

std::string RollKeys::hintText() {
    if (roll_.hoveredPitch < 0) return {};
    const auto k = modNames();
    const std::string name = roll_.rowName(roll_.hoveredPitch);
    return ui.chinese ? name + " · 按住试听，越靠右越响 · 拖动滑奏 · " + k.main + " 点击选中该音高的全部音符" : name + " · Hold to hear, louder to the right · Drag to glide · " + k.main + "-click selects all notes of this key";
}

void RollKeys::mouseMove(const juce::MouseEvent& e) {
    const int pitch = roll_.pitchAt(roll_.rows.toContent(mouseY(e)));
    if (pitch != roll_.hoveredPitch) requestFrame();
    roll_.hoveredPitch = pitch;
    PianoKeys::mouseMove(e);
}

void RollKeys::mouseExit(const juce::MouseEvent& e) {
    roll_.hoveredPitch = -1;
    PianoKeys::mouseExit(e);
}

void RollKeys::mouseDown(const juce::MouseEvent& e) {
    selecting_ = e.mods.isCommandDown();
    if (!selecting_) return PianoKeys::mouseDown(e);
    const int pitch = roll_.pitchAt(roll_.rows.toContent(mouseY(e)));
    std::vector<NoteId> ids = e.mods.isShiftDown() ? roll_.selection() : std::vector<NoteId>{};
    for (const auto& n : roll_.notes())
        if (n.pitch == pitch) ids.push_back(n.id);
    roll_.select(std::move(ids));
    requestFrame();
}

void RollKeys::mouseDrag(const juce::MouseEvent& e) {
    if (selecting_) return;
    roll_.hoveredPitch = roll_.pitchAt(roll_.rows.toContent(mouseY(e)));
    PianoKeys::mouseDrag(e);
}

void RollKeys::mouseUp(const juce::MouseEvent& e) {
    if (!selecting_) PianoKeys::mouseUp(e);
    selecting_ = false;
}

void RollKeys::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    // There is no time here: zooming means the rows.
    navigate(roll_, 0.0f, mouseY(e), e.mods.isCommandDown() ? e.mods.withFlags(juce::ModifierKeys::shiftModifier) : e.mods, wheel);
}

}  // namespace bitlody::ui::roll
