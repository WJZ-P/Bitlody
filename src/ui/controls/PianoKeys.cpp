#include "ui/controls/PianoKeys.h"

#include "core/Music.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <string>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

constexpr float kFade = 0.16f;                   // seconds

// White keys below a pitch, counted from pitch 0.
int whitesBelow(int pitch) noexcept {
    static constexpr int inOctave[] = {0, 1, 1, 2, 2, 3, 4, 4, 5, 5, 6, 6};
    return pitch / 12 * 7 + inOctave[pitch % 12];
}

}  // namespace

PianoKeys::PianoKeys(UiContext& context, bool vertical) : Control(context), vertical_(vertical) { focusable = false; }
PianoKeys::~PianoKeys() = default;

void PianoKeys::setView(double topPitch, float rowHeight) {
    if (top_ == topPitch && rowHeight_ == rowHeight) return;
    top_ = topPitch;
    rowHeight_ = rowHeight;
    requestFrame();
}

void PianoKeys::setRange(int lowest, int highest) {
    // A keyboard begins and ends with white keys.
    lowest_ = std::clamp(lowest, 0, 126);
    highest_ = std::clamp(highest, lowest_ + 1, 127);
    if (isBlackKey(lowest_)) --lowest_;
    if (isBlackKey(highest_)) ++highest_;
    requestFrame();
}

void PianoKeys::setLabels(bool labels) {
    labels_ = labels;
    requestFrame();
}

void PianoKeys::setSounding(const std::bitset<128>& notes) {
    if (notes == sounding_) return;
    sounding_ = notes;
    requestFrame();
}

bool PianoKeys::isDown(int pitch) const noexcept { return pitch >= 0 && pitch < 128 && (pitch == played_ || sounding_.test(static_cast<std::size_t>(pitch))); }

float PianoKeys::whiteWidth() const noexcept { return area().w / static_cast<float>(std::max(1, whitesBelow(highest_) - whitesBelow(lowest_) + 1)); }

RectF PianoKeys::keyArea(int pitch) const noexcept {
    pitch = std::clamp(pitch, 0, 127);
    const bool black = isBlackKey(pitch);
    if (vertical_) return {0.0f, static_cast<float>((top_ - 1.0 - pitch) * rowHeight_), black ? std::round(area().w * 0.64f) : area().w, rowHeight_};
    const float w = whiteWidth(), x = w * static_cast<float>(whitesBelow(pitch) - whitesBelow(lowest_));
    if (!black) return {x, 0.0f, w, area().h};
    // The black keys of a piano do not sit exactly between the white ones.
    const int c = pitch % 12;
    const float lean = c == 1 || c == 6 ? -0.08f : c == 3 || c == 10 ? 0.08f : 0.0f, width = w * 0.6f;
    return {x - width / 2.0f + lean * w, 0.0f, width, area().h * 0.62f};
}

int PianoKeys::pitchAt(float x, float y) const noexcept {
    if (vertical_) {
        const int pitch = static_cast<int>(std::ceil(top_ - y / rowHeight_)) - 1;
        return pitch >= 0 && pitch < 128 ? pitch : -1;
    }
    for (const bool black : {true, false})
        for (int p = lowest_; p <= highest_; ++p)
            if (isBlackKey(p) == black && keyArea(p).contains(x, y)) return p;
    return -1;
}

std::string PianoKeys::describe() const { return over_ < 0 ? tooltip : noteName(over_) + ui.tr("   ·   Click to play", "   ·   点击试听"); }

// ----------------------------------------------------------------------------------------- mouse
void PianoKeys::play(int pitch, float x, float y) {
    const RectF k = keyArea(pitch);
    const float along = vertical_ ? (x - k.x) / std::max(1.0f, k.w) : (y - k.y) / std::max(1.0f, k.h);
    played_ = pitch;
    requestFrame();
    fire(onNoteOn, pitch, static_cast<int>(std::lround(127.0f * std::clamp(0.45f + 0.55f * along, 0.45f, 1.0f))));
}

void PianoKeys::release() {
    const int pitch = std::exchange(played_, -1);
    if (pitch < 0) return;
    requestFrame();
    fire(onNoteOff, pitch);
}

void PianoKeys::mouseMove(const juce::MouseEvent& e) {
    if (const int at = pitchAt(mouseX(e), mouseY(e)); at != over_) {
        over_ = at;
        requestFrame();
    }
}

void PianoKeys::mouseExit(const juce::MouseEvent& e) {
    over_ = -1;
    Control::mouseExit(e);
}

void PianoKeys::mouseDown(const juce::MouseEvent& e) {
    if (!acceptPress(e)) return;
    const juce::Component::SafePointer<juce::Component> alive(this);
    release();
    if (alive == nullptr) return;
    if (const int at = pitchAt(mouseX(e), mouseY(e)); at >= 0) play(at, mouseX(e), mouseY(e));
}

void PianoKeys::mouseDrag(const juce::MouseEvent& e) {
    if (played_ < 0) return;
    const int at = pitchAt(std::clamp(mouseX(e), 0.0f, area().w - 1.0f), std::clamp(mouseY(e), 0.0f, area().h - 1.0f));
    if (at < 0 || at == played_) return;
    const juce::Component::SafePointer<juce::Component> alive(this);
    release();
    if (alive != nullptr) play(at, mouseX(e), mouseY(e));
}

void PianoKeys::mouseUp(const juce::MouseEvent&) { release(); }

// ---------------------------------------------------------------------------------------- drawing
void PianoKeys::tick(double dt) {
    Control::tick(dt);
    for (int p = 0; p < 128; ++p) {
        float& v = light_[static_cast<std::size_t>(p)];
        const float before = v;
        v = isDown(p) ? 1.0f : ui.reducedMotion ? 0.0f : std::max(0.0f, v - static_cast<float>(dt) / kFade);
        if (v != before) requestFrame();
    }
}

void PianoKeys::drawKey(Canvas& c, int pitch) const {
    const Theme& t = theme();
    const bool black = isBlackKey(pitch), scaled = !inScale || inScale(pitch);
    RectF k = keyArea(pitch);
    const float lit = light_[static_cast<std::size_t>(pitch)], h = pitch == over_ && isEnabled() ? hover() : 0.0f, down = lit * lit;
    Color base = black ? t.keyBlack.mix(t.raisedHover, 0.35f * h) : t.keyWhite.mix(t.raised, scaled ? 0.12f * h : 0.38f);
    if (black && !scaled) base = base.mix(t.inset, 0.45f);
    const Color fill = base.mix(tint.in(t), down);
    gfx::BoxStyle s;
    s.fill = fill;
    s.radius = std::min(3.0f, (vertical_ ? k.h : k.w) * 0.25f);
    if (vertical_) {
        s.corners = gfx::topRight | gfx::bottomRight;
        c.box({k.x, k.y + 0.5f, k.w - (black ? 0.0f : 2.0f) - 1.5f * down, k.h - 1.0f}, s);
        // Enough room for a letter, but not on every row when they are flat.
        if (pitch % 12 == 0 && labels_ && k.h >= 8.0f) c.textIn({gfx::Face::regular, std::min(9.5f, k.h - 1.0f)}, {k.x, k.y, k.w - 7.0f, k.h}, noteName(pitch), down > 0.5f ? t.textOnAccent : t.keyText, Align::right);
        return;
    }
    s.corners = gfx::bottomCorners;
    if (black) {
        s.fill = fill.lighter(0.10f * (1.0f - down));
        s.fillBottom = fill;
        s.shadow = t.shadow.fade(0.8f);
        s.shadowBlur = 3.0f;
        s.shadowY = 1.5f * (1.0f - down);
        c.box({k.x, k.y, k.w, k.h - 1.5f * (1.0f - down)}, s);
        // The front edge that catches the light, gone while the key is down.
        c.box({k.x + 1.5f, k.bottom() - 6.0f + 1.5f * down, k.w - 3.0f, 3.0f}, t.highlight.fade(0.8f * (1.0f - down)), 1.5f);
        return;
    }
    s.fillBottom = fill.darker(0.05f + 0.04f * down);
    c.box({k.x + 0.5f, k.y, k.w - 1.0f, k.h - (down > 0.5f ? 0.0f : 1.0f)}, s);
    if (pitch % 12 == 0 && labels_ && k.w >= 14.0f) c.textIn(fonts::tiny, {k.x, k.bottom() - 15.0f, k.w, 12.0f}, noteName(pitch), down > 0.5f ? t.textOnAccent : t.keyText, Align::center);
}

void PianoKeys::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha dim(c, fade());
    if (vertical_) {
        c.rect(area(), t.inset);
        const int first = std::clamp(static_cast<int>(std::ceil(top_)) - 1, 0, 127), last = std::clamp(static_cast<int>(std::floor(top_ - area().h / rowHeight_)) - 1, 0, 127);
        for (int p = first; p >= last; --p) drawKey(c, p);
        return;
    }
    c.box(area(), t.keyBlack.darker(0.3f), {});
    for (const bool black : {false, true})
        for (int p = lowest_; p <= highest_; ++p)
            if (isBlackKey(p) == black) drawKey(c, p);
}

}  // namespace bitlody::ui
