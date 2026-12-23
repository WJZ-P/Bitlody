#include "ui/devices/Section.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {
constexpr int kMostColumns = 64;
constexpr float kPictureGap = 5.0f;
}  // namespace

Section::Section(DeviceLink& link, Caption title, int columns) : View(link.ui), link_(link), title_(std::move(title)), columns_(columns) { setInterceptsMouseClicks(false, true); }

Param Section::need(const std::string& param) const {
    const Param p = link_.param(param);
    jassert(p.exists());                                    // a typing error in the panel of a device
    return p;
}

void Section::picture(std::unique_ptr<View> view, PictureSize size) {
    picture_ = std::move(view);
    pictureSize_ = size;
    addAndMakeVisible(*picture_);
}

void Section::put(std::unique_ptr<View> view, int span) {
    addAndMakeVisible(*view);
    cells_.push_back({std::move(view), span, std::exchange(breaks_, false), {}, Spring(1.0f, 0.12f)});
}

void Section::newRow() { breaks_ = true; }
void Section::usedWhile(std::function<bool()> used) {
    if (cells_.empty()) return;
    cells_.back().there.snap(used() ? 1.0f : 0.0f);
    cells_.back().used = std::move(used);
}

void Section::either(const std::string& synced, const std::string& free, std::function<bool()> isSynced, Caption label, int span) {
    auto notes = std::make_unique<ParamChoice>(link_, need(synced), label);
    auto knob = std::make_unique<ParamKnob>(link_, need(free), label);
    add<EitherCell>(span, ui, std::move(notes), std::move(knob), std::move(isSynced));
}

void Section::titleView(std::unique_ptr<View> view, int width, bool atTitle) {
    titleView_ = std::move(view);
    titleViewWidth_ = width;
    atTitle_ = atTitle;
    addAndMakeVisible(*titleView_);
}

void Section::setTitle(Caption title) {
    if (title_ == title) return;
    title_ = std::move(title);
    requestFrame();
}

// ------------------------------------------------------------------------------------------ layout
int Section::rowsAt(int columns) const {
    int rows = 0, used = columns;
    for (const auto& c : cells_) {
        if (c.breaks || used + c.span > columns) {
            ++rows;
            used = 0;
        }
        used += c.span;
    }
    return rows;
}

int Section::evened(int columns) const {
    const int rows = rowsAt(columns), least = widest();
    while (columns > least && rowsAt(columns - 1) == rows) --columns;
    return columns;
}

int Section::widest() const {
    int w = 1;
    for (const auto& c : cells_) w = std::max(w, c.span);
    return w;
}

float Section::leastWidth() const {
    const float title = title_.empty() ? 0.0f : ui.gfx.text.measure(fonts::small, title_.in(ui)) + 6.0f;
    return std::max(picture_ != nullptr ? pictureSize_.width : 0.0f, title + static_cast<float>(titleViewWidth_)) + 2.0f * kPad;
}

Section::Fit Section::fit(float height) const {
    const float picture = picture_ != nullptr ? pictureSize_.least + (cells_.empty() ? kPad : kPictureGap) : 0.0f, frame = titleHeight() + (cells_.empty() ? 0.0f : 4.0f);
    int columns = std::max(columns_, widest());
    if (cells_.empty()) return {0, std::max(leastWidth(), static_cast<float>(columns_) * kUnit + 2.0f * kPad), frame + picture};
    for (; columns < kMostColumns; ++columns) {
        const int rows = rowsAt(columns);
        const float need = frame + picture + static_cast<float>(rows) * kRow;
        if (need <= height) return {columns, std::max(leastWidth(), static_cast<float>(columns) * kUnit + 2.0f * kPad), need};
        if (rows <= 1) break;
    }
    // Too low for a picture above the controls: it stands beside them.
    for (columns = std::max(columns_, widest()); columns < kMostColumns; ++columns)
        if (const int rows = rowsAt(columns); rows <= 1 || frame + static_cast<float>(rows) * kRow <= height)
            return {columns, static_cast<float>(columns) * kUnit + 2.0f * kPad + (picture_ != nullptr ? pictureSize_.width + kPad : 0.0f), std::min(height, frame + static_cast<float>(rows) * kRow)};
    return {columns, leastWidth(), height};
}

Section::Fit Section::fitWidth(float width) const {
    if (cells_.empty()) return {0, width, titleHeight() + (picture_ != nullptr ? pictureSize_.least + kPad : 0.0f)};
    const int columns = std::max(widest(), static_cast<int>((width - 2.0f * kPad + 0.5f) / kUnit));
    const float picture = picture_ != nullptr ? pictureSize_.least + kPictureGap : 0.0f;
    return {columns, width, titleHeight() + picture + static_cast<float>(rowsAt(columns)) * kRow + 4.0f};
}

float Section::best() const {
    const float picture = picture_ != nullptr ? pictureSize_.best + (cells_.empty() ? kPad : kPictureGap) : 0.0f;
    const int columns = std::max(widest(), static_cast<int>((area().w - 2.0f * kPad + 0.5f) / kUnit));
    return titleHeight() + picture + (cells_.empty() ? 0.0f : static_cast<float>(rowsAt(columns)) * kHighRow + 4.0f);
}

void Section::resized() {
    const float w = area().w, h = area().h, top = titleHeight();
    if (titleView_ != nullptr) {
        const float after = kPad + ui.gfx.text.measure(fonts::small, title_.in(ui)) + 6.0f;
        const float x = atTitle_ ? after : std::max(after, w - kPad - static_cast<float>(titleViewWidth_));
        titleView_->setBounds(juce::roundToInt(x), 2, juce::roundToInt(std::min(static_cast<float>(titleViewWidth_), w - x - 2.0f)), 18);
    }
    float x = kPad, y = top, room = w - 2.0f * kPad;
    int columns = std::max(widest(), static_cast<int>((room + 0.5f) / kUnit));
    if (picture_ != nullptr) {
        const float rows = static_cast<float>(cells_.empty() ? 0 : rowsAt(columns));
        const float high = h - top - (cells_.empty() ? kPad : kPictureGap + rows * kRow + 4.0f);
        if (high >= pictureSize_.least - 1.0f || cells_.empty()) {
            // What is left is shared: the picture gets its best height first, then the rows get air, and the picture the rest.
            float extra = std::max(0.0f, high - pictureSize_.best);
            extra = std::max(0.0f, extra - rows * (kHighRow - kRow));
            const float now = std::min(high, pictureSize_.best) + extra;
            picture_->setBounds(juce::roundToInt(x), juce::roundToInt(y), juce::roundToInt(room), std::max(8, juce::roundToInt(now)));
            y += now + kPictureGap;
        } else {
            const float beside = std::min(pictureSize_.width, room * 0.5f);
            picture_->setBounds(juce::roundToInt(x), juce::roundToInt(y), juce::roundToInt(beside), std::max(8, juce::roundToInt(h - y - 4.0f)));
            x += beside + kPad;
            room -= beside + kPad;
            columns = std::max(widest(), static_cast<int>((room + 0.5f) / kUnit));
        }
    }
    if (cells_.empty()) return;
    columns = evened(columns);
    const float rows = static_cast<float>(rowsAt(columns)), pitch = std::clamp((h - y - 3.0f) / std::max(1.0f, rows), 40.0f, kHighRow), unit = room / static_cast<float>(columns);
    int used = columns, row = -1;
    for (auto& c : cells_) {
        if (c.breaks || used + c.span > columns) {
            ++row;
            used = 0;
        }
        const float left = x + static_cast<float>(used) * unit, upper = y + static_cast<float>(row) * pitch;
        const int x0 = juce::roundToInt(left), y0 = juce::roundToInt(upper);
        c.view->setBounds(x0, y0, juce::roundToInt(left + static_cast<float>(c.span) * unit) - x0, juce::roundToInt(upper + pitch) - y0);
        used += c.span;
    }
}

void Section::draw(Canvas& c) {
    const Theme& t = theme();
    c.box(area(), t.panel.mix(t.panelHeader, 0.12f), t.panelRadius - 1.0f);
    if (!title_.empty()) c.textIn(fonts::small, {kPad + 1.0f, 2.0f, area().w - 2.0f * kPad, 17.0f}, title_.in(ui), t.textDim);
}

void Section::tick(double dt) {
    for (auto& c : cells_) {
        if (!c.used) continue;
        c.there.set(c.used() ? 1.0f : 0.0f);
        if (ui.reducedMotion) c.there.snap(c.there.target());
        else if (c.there.step(dt)) requestFrame();
        c.view->opacity = 0.38f + 0.62f * c.there.value();
    }
}

}  // namespace bitlody::ui
