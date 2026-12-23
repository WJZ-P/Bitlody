#include "ui/stepgrid/StepRuler.h"

#include "engine/Engine.h"
#include "ui/controls/Control.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui::stepgrid {

// --------------------------------------------------------------------------------------------- ruler
StepRuler::StepRuler(UiContext& context, StepModel& model) : View(context), model_(model) { id = "steps.ruler"; }

int StepRuler::columnAt(float x) const noexcept { return std::clamp(model_.pager.columnAt(x - left), 0, std::max(0, model_.pager.columns() - 1)); }

void StepRuler::draw(Canvas& c) {
    if (!model_.clip()) return;
    const Theme& t = theme();
    const auto& pager = model_.pager;
    const float baseline = area().h - 6.0f;
    const auto playing = model_.playing();
    const int now = playing ? static_cast<int>(*playing) : -1;
    float free = -1.0f;                                         // labels must not run into each other
    for (int column = pager.first(); column <= pager.last(); ++column) {
        const RectF cell{left + pager.xOf(column) + 1.5f, 0.0f, pager.cell() - 3.0f, area().h};
        if (column == now) {
            c.glow({cell.x + 2.0f, area().h - 4.0f, cell.w - 4.0f, 2.0f}, 1.0f, 5.0f, t.play.withAlpha(0.8f * t.glow));
            c.box({cell.x, area().h - 4.0f, cell.w, 2.5f}, t.play, 1.25f);
        } else if (column == over_ && hover_ > 0.02f) {
            c.box({cell.x, area().h - 4.0f, cell.w, 2.5f}, t.textFaint.fade(0.7f * hover_), 1.25f);
        }
        const bool bar = model_.startsBar(column);
        if (!bar && !model_.startsBeat(column)) continue;
        const std::string number = std::to_string(column + 1);
        const float w = c.measure(gfx::fonts::tiny, number);
        if (cell.x < free) continue;
        c.text(bar ? gfx::Font{gfx::Face::bold, gfx::fonts::tiny.size} : gfx::fonts::tiny, cell.x + 1.0f, baseline - 1.0f, number, bar ? t.textDim : t.textFaint);
        free = cell.x + w + 6.0f;
        if (bar && column > 0) c.rect({left + pager.xOf(column) - c.hairline() / 2.0f, 3.0f, c.hairline(), area().h - 3.0f}, t.lineSoft.lighter(t.dark ? 0.10f : 0.0f));
    }
}

void StepRuler::tick(double dt) {
    hover_.set(isHovered() ? 1.0f : 0.0f);
    if (hover_.step(dt)) requestFrame();
}

void StepRuler::mouseMove(const juce::MouseEvent& e) {
    if (const int column = columnAt(mouseX(e)); column != over_) {
        over_ = column;
        requestFrame();
    }
}

void StepRuler::mouseExit(const juce::MouseEvent& e) { View::mouseExit(e); }

void StepRuler::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    View::mouseDown(e);
    if (e.mods.isLeftButtonDown() && !e.mods.isPopupMenu()) locate(mouseX(e));
}

void StepRuler::mouseDrag(const juce::MouseEvent& e) {
    View::mouseDrag(e);
    mouseMove(e);
    if (e.mods.isLeftButtonDown() && !e.mods.isPopupMenu()) locate(mouseX(e));
}

// To the first time the clip plays this step.
void StepRuler::locate(float x) {
    const Clip* clip = model_.clip();
    if (!clip) return;
    const Tick content = model_.layout().startOf(columnAt(x));
    Tick at = clip->start - clip->offset + content;
    if (clip->loop && clip->loopLength > 0)
        while (at < clip->start) at += clip->loopLength;
    at = std::clamp(at, clip->start, std::max(clip->start, clip->end() - 1));
    ui.engine().setPosition(at);
    requestFrame();
}

std::string StepRuler::hintText() {
    if (!model_.clip() || over_ < 0) return {};
    return ui.tr("Step ", "第 ") + std::to_string(over_ + 1) + ui.tr(" · Click or drag to move the playhead here", " 步 · 点击或拖动把播放头放到这里");
}

// --------------------------------------------------------------------------------------------- pages
StepPages::StepPages(UiContext& context, StepModel& model) : View(context), model_(model) { id = "steps.pages"; }

RectF StepPages::barOf(int page) const noexcept {
    const int pages = model_.pager.pages();
    const float room = area().w - 16.0f, gap = pages > 12 ? 1.5f : 3.0f, w = std::clamp((room + gap) / static_cast<float>(pages) - gap, 2.0f, 34.0f);
    return {8.0f + static_cast<float>(page) * (w + gap), area().h - 9.0f, w, 4.0f};
}

int StepPages::pageAt(float x) const noexcept {
    const RectF first = barOf(0), second = barOf(1);
    return std::clamp(static_cast<int>(std::floor((x - first.x) / std::max(1.0f, second.x - first.x))), 0, model_.pager.pages() - 1);
}

void StepPages::draw(Canvas& c) {
    const int pages = model_.pager.pages();
    if (!model_.clip() || pages < 2) return;
    const Theme& t = theme();
    const auto playing = model_.playing();
    for (int page = 0; page < pages; ++page) {
        const RectF r = barOf(page);
        const float lit = static_cast<std::size_t>(page) < lit_.size() ? lit_[static_cast<std::size_t>(page)].value() : 0.0f, grow = page == over_ && isHovered() ? 1.0f : 0.0f;
        const RectF b = r.inset(0.0f, -0.75f * std::max(lit, grow));
        c.box(b, t.raised.mix(t.raisedHover, grow).mix(t.accent, lit), b.h / 2.0f);
        if (playing && model_.pager.pageOf(static_cast<int>(*playing)) == page) {
            const float part = static_cast<float>(std::fmod(*playing, model_.pager.perPage()) / model_.pager.perPage());
            const gfx::ScopedClip clip(c, {b.x, b.y - 1.0f, b.w * part, b.h + 2.0f});
            c.setSnap(false);
            c.box(b, t.play, b.h / 2.0f);
            c.setSnap(true);
        }
    }
}

void StepPages::tick(double dt) {
    lit_.resize(static_cast<std::size_t>(model_.pager.pages()), Spring(0.0f, 0.12f));
    for (std::size_t i = 0; i < lit_.size(); ++i) {
        lit_[i].set(static_cast<int>(i) == model_.pager.page() ? 1.0f : 0.0f);
        if (lit_[i].step(dt)) requestFrame();
    }
}

void StepPages::mouseMove(const juce::MouseEvent& e) {
    if (const int page = pageAt(mouseX(e)); page != over_) {
        over_ = page;
        requestFrame();
    }
}

void StepPages::mouseExit(const juce::MouseEvent& e) {
    over_ = -1;
    View::mouseExit(e);
}

void StepPages::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    View::mouseDown(e);
    if (model_.pager.pages() > 1 && onChoose) onChoose(pageAt(mouseX(e)));
}

std::string StepPages::hintText() {
    if (!model_.clip() || model_.pager.pages() < 2) return {};
    const int page = over_ >= 0 ? over_ : model_.pager.page(), first = page * model_.pager.perPage() + 1, last = std::min(model_.pager.columns(), first + model_.pager.perPage() - 1);
    return ui.tr("Page ", "第 ") + std::to_string(page + 1) + ui.tr(", steps ", " 页，第 ") + std::to_string(first) + ui.tr("-", "–") + std::to_string(last) + ui.tr(" · Click shows it · Page Up/Down or Shift+wheel turns pages", " 步 · 点击翻到这一页 · PageUp/PageDown 或 Shift+滚轮翻页");
}

}  // namespace bitlody::ui::stepgrid
