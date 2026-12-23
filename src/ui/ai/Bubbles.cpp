#include "ui/ai/Bubbles.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::ai {

namespace fonts = gfx::fonts;

namespace {

constexpr float kPadX = 12.0f, kPadY = 7.0f, kAboutLine = 16.0f;
constexpr int kCopy = 22;
constexpr float kLine = 18.0f;

void drawBubble(Canvas& c, RectF r, Color fill, gfx::Corner square) {
    gfx::BoxStyle s;
    s.fill = fill;
    s.radius = Block::kRadius;
    s.corners = static_cast<std::uint8_t>(gfx::allCorners & ~square);
    c.box(r, s);
}

}  // namespace

// ------------------------------------------------------------------------------------------ Bubble
Bubble::Bubble(UiContext& context) : Block(context), copy_(context, "copy", {"Copy", "复制"}, Button::Look::flat) {
    copy_.id = "ai.copy";
    copy_.focusable = false;
    copy_.iconSize = 13.0f;
    copy_.setSize(kCopy, kCopy);
    copy_.setVisible(false);
    copy_.onClick = [this] {
        clipboard().write(textToCopy());
        copy_.setIcon("check");
        juce::Timer::callAfterDelay(1400, [self = juce::Component::SafePointer<Bubble>(this)] { if (self != nullptr) self->copy_.setIcon("copy"); });
    };
    addChildComponent(copy_);
}

void Bubble::placeCopy(RectF bubble, bool onTheRight) {
    const float x = onTheRight ? bubble.right() + 4.0f : bubble.x - 4.0f - static_cast<float>(kCopy);
    copy_.setTopLeftPosition(static_cast<int>(x), static_cast<int>(bubble.y + std::min(4.0f, (bubble.h - static_cast<float>(kCopy)) / 2.0f)));
}

void Bubble::tick(double dt) {
    Block::tick(dt);
    near_.set(isHoveredWithin() ? 1.0f : 0.0f);
    if (ui.reducedMotion) near_.snap(near_.target());
    else if (near_.step(dt)) requestFrame();
    copy_.opacity = near_;
    if (copy_.isVisible() != (near_ > 0.01f)) copy_.setVisible(near_ > 0.01f);
}

void Bubble::mouseUp(const juce::MouseEvent& e) {
    Block::mouseUp(e);
    if (e.mods.isPopupMenu() && ui.overlay != nullptr) ui.overlay->showContextMenu(menu(), *this, mouseX(e), mouseY(e));
}

// -------------------------------------------------------------------------------------- UserBubble
void UserBubble::set(const assistant::Entry& entry) {
    std::string about;
    for (const auto& s : entry.subjects) about += (about.empty() ? "" : " · ") + s.label(ui.chinese);
    if (entry.text == text_ && about == about_ && entry.waiting == waiting_) return;
    text_ = entry.text;
    about_ = std::move(about);
    waiting_ = entry.waiting;
    dim_.set(waiting_ ? 1.0f : 0.0f);
    width_ = -1.0f;
    requestFrame();
}

int UserBubble::heightFor(int width) {
    const float w = static_cast<float>(width), room = w - kSide - kSpare - 2.0f * kPadX;
    if (w != width_) {
        width_ = w;
        lines_ = ui.gfx.text.wrap(fonts::body, text_, room);
    }
    float used = 0.0f;
    const std::size_t shown = isLong() && !open_ ? kFolded : lines_.size();
    for (std::size_t i = 0; i < shown; ++i) used = std::max(used, ui.gfx.text.measure(fonts::body, lines_[i]));
    if (!about_.empty()) used = std::max(used, std::min(room, ui.gfx.text.measure(fonts::small, about_)));
    if (isLong()) used = std::max(used, 60.0f);
    const float h = 2.0f * kPadY + kLine * static_cast<float>(shown) + (about_.empty() ? 0.0f : kAboutLine) + (isLong() ? kLine : 0.0f);
    const float bw = std::ceil(used) + 2.0f * kPadX;
    bubble_ = {w - kSide - bw, 0.0f, bw, h};
    placeCopy(bubble_, false);
    return static_cast<int>(h) + (waiting_ ? 17 : 0);
}

void UserBubble::tick(double dt) {
    Bubble::tick(dt);
    if (ui.reducedMotion) dim_.snap(dim_.target());
    else if (dim_.step(dt)) requestFrame();
}

void UserBubble::draw(Canvas& c) {
    const Theme& t = theme();
    const gfx::ScopedAlpha alpha(c, 1.0f - 0.45f * dim_);
    drawBubble(c, bubble_, t.accent, gfx::bottomRight);
    const float x = bubble_.x + kPadX, w = bubble_.w - 2.0f * kPadX;
    float y = bubble_.y + kPadY;
    if (!about_.empty()) {
        c.textIn(fonts::small, {x, y - 2.0f, w + 1.0f, kAboutLine}, about_, t.textOnAccent.fade(0.72f));
        y += kAboutLine;
    }
    const std::size_t shown = isLong() && !open_ ? kFolded : lines_.size();
    for (std::size_t i = 0; i < shown; ++i, y += kLine)
        if (c.isVisible({x, y, w, kLine})) c.textIn(fonts::body, {x, y, w + 2.0f, kLine}, lines_[i], t.textOnAccent);
    if (isLong()) c.textIn(fonts::small, {x, y, w, kLine}, open_ ? ui.tr("Show less", "收起") : ui.tr("Show all", "展开全部"), t.textOnAccent.fade(0.72f));
    if (waiting_) {
        const float right = bubble_.right();
        const std::string text = ui.tr("Read after this step", "这一步完成后就看");
        const float tw = c.measure(fonts::small, text);
        c.textIn(fonts::small, {right - tw - 1.0f, bubble_.bottom() + 2.0f, tw + 2.0f, 15.0f}, text, t.textFaint);
        c.icon("clock", right - tw - 15.0f, bubble_.bottom() + 4.0f, 11.0f, t.textFaint);
    }
}

void UserBubble::mouseUp(const juce::MouseEvent& e) {
    if (!e.mods.isPopupMenu() && isLong() && bubble_.contains(mouseX(e), mouseY(e)) && !e.mouseWasDraggedSinceMouseDown()) {
        open_ = !open_;
        if (auto* parent = dynamic_cast<View*>(getParentComponent())) parent->resized();
    }
    Bubble::mouseUp(e);
}

std::string UserBubble::hintText() { return isLong() ? ui.tr("Click to show all of it", "点一下显示全部") : std::string(); }

std::vector<MenuItem> UserBubble::menu() {
    std::vector<MenuItem> items = Bubble::menu();
    if (onEdit) {
        MenuItem again;
        again.text = ui.tr("Use this text again", "再次使用这段文字");
        again.icon = "pencil-simple";
        again.action = [edit = onEdit, text = text_] { edit(text); };
        items.push_back(std::move(again));
    }
    return items;
}

// ------------------------------------------------------------------------------------- ReplyBubble
void ReplyBubble::set(const std::string& text, bool writing) {
    if (text == text_ && writing == writing_) return;
    text_ = text;
    writing_ = writing;
    requestFrame();
}

int ReplyBubble::heightFor(int width) {
    const float room = static_cast<float>(width) - kSide - kSpare - 2.0f * kPadX;
    shown_.layOut(ui.gfx.text, text_, room);
    // While it is written the bubble keeps its full width as soon as there is a second line, or it would twitch.
    const float used = writing_ && shown_.height() > 1.5f * kLine ? std::max(shown_.width(), room - 24.0f) : shown_.width() + (writing_ ? 9.0f : 0.0f);
    bubble_ = {kSide, 0.0f, std::ceil(std::max(8.0f, std::min(used, room))) + 2.0f * kPadX, std::ceil(shown_.height()) + 2.0f * kPadY};
    placeCopy(bubble_, true);
    return static_cast<int>(bubble_.h);
}

void ReplyBubble::tick(double dt) {
    Bubble::tick(dt);
    if (writing_ && !ui.reducedMotion) requestFrame();
}

void ReplyBubble::draw(Canvas& c) {
    const Theme& t = theme();
    drawBubble(c, bubble_, t.raised, gfx::bottomLeft);
    shown_.draw(c, t, bubble_.x + kPadX, bubble_.y + kPadY, t.text, link_);
    if (!writing_) return;
    // A square that blinks where the next word is going to be.
    const float blink = ui.reducedMotion || std::fmod(c.time, 0.9) < 0.55 ? 1.0f : 0.25f;
    const auto end = shown_.end();
    const float x = std::min(bubble_.x + kPadX + end.x + 3.0f, bubble_.right() - 7.0f);
    c.rect({std::round(x), std::round(bubble_.y + kPadY + end.y - 9.0f), 5.0f, 10.0f}, t.ai.fade(blink));
}

void ReplyBubble::mouseMove(const juce::MouseEvent& e) {
    const int link = shown_.linkAt(mouseX(e) - bubble_.x - kPadX, mouseY(e) - bubble_.y - kPadY);
    if (link == link_) return;
    link_ = link;
    setMouseCursor(link >= 0 ? juce::MouseCursor::PointingHandCursor : juce::MouseCursor::NormalCursor);
    requestFrame();
}

void ReplyBubble::mouseExit(const juce::MouseEvent& e) {
    link_ = -1;
    Bubble::mouseExit(e);
}

void ReplyBubble::mouseUp(const juce::MouseEvent& e) {
    if (!e.mods.isPopupMenu() && !e.mouseWasDraggedSinceMouseDown())
        if (const int link = shown_.linkAt(mouseX(e) - bubble_.x - kPadX, mouseY(e) - bubble_.y - kPadY); link >= 0) browser()(shown_.address(link));
    Bubble::mouseUp(e);
}

std::string ReplyBubble::hintText() { return link_ >= 0 ? shown_.address(link_) : std::string(); }

// ------------------------------------------------------------------------------------ ThinkingLine
void ThinkingLine::set(const std::string& status, const std::string& thought) {
    if (status == status_ && thought == thought_) return;
    status_ = status;
    thought_ = thought;
    width_ = -1.0f;
    requestFrame();
}

int ThinkingLine::heightFor(int width) {
    if (static_cast<float>(width) != width_) {
        width_ = static_cast<float>(width);
        lines_.clear();
        if (!thought_.empty()) {
            std::string plain = thought_;
            plain.erase(std::remove(plain.begin(), plain.end(), '*'), plain.end());
            std::replace(plain.begin(), plain.end(), '\n', ' ');
            lines_ = ui.gfx.text.wrap(fonts::small, plain, width_ - 2.0f * kSide - 26.0f);
            if (lines_.size() > kLines) lines_.erase(lines_.begin(), lines_.end() - static_cast<std::ptrdiff_t>(kLines));
        }
    }
    return 20 + static_cast<int>(lines_.size()) * 15 + (lines_.empty() ? 0 : 3);
}

void ThinkingLine::tick(double dt) {
    Block::tick(dt);
    if (!ui.reducedMotion) requestFrame();
}

void ThinkingLine::draw(Canvas& c) {
    const Theme& t = theme();
    for (int i = 0; i < 3; ++i) {
        const auto wave = static_cast<float>(std::sin(c.time * 6.5 - i * 0.9));
        const float up = ui.reducedMotion ? 0.0f : std::round(std::max(0.0f, wave) * 4.0f);
        c.rect({kSide + 3.0f + static_cast<float>(i) * 6.0f, 10.0f - up, 3.0f, 3.0f}, t.ai.fade(ui.reducedMotion ? 0.8f : 0.55f + 0.45f * std::max(0.0f, wave)));
    }
    c.textIn(fonts::small, {kSide + 26.0f, 1.0f, area().w - 2.0f * kSide - 26.0f, 18.0f}, status_, t.textDim);
    float y = 20.0f;
    for (std::size_t i = 0; i < lines_.size(); ++i, y += 15.0f) {
        const float age = static_cast<float>(lines_.size() - 1 - i) / static_cast<float>(kLines);     // what was thought before fades away
        c.textIn(fonts::small, {kSide + 26.0f, y, area().w - 2.0f * kSide - 24.0f, 15.0f}, lines_[i], t.textFaint.fade(1.0f - 0.65f * age));
    }
}

// ------------------------------------------------------------------------------------- NoticeBlock
NoticeBlock::NoticeBlock(UiContext& context) : Block(context), retry_(context, Caption(), "arrow-clockwise"), help_(context, Caption(), {}, Button::Look::normal) {
    retry_.id = "ai.retry";
    help_.id = "ai.notice.help";
    for (Button* b : {&retry_, &help_}) {
        b->font = fonts::small;
        b->iconSize = 12.0f;
        addChildComponent(*b);
    }
    // The block may be gone after this.
    retry_.onClick = [this] { if (const auto go = onRetry) go(); };
    help_.onClick = [this] {
        const auto go = text_.help == NoticeText::Help::newConversation ? onNew : onSetup;
        if (go) go();
    };
}

void NoticeBlock::set(const NoticeText& text, bool canRetry) {
    text_ = text;
    canRetry_ = canRetry;
    retry_.setText(Caption(text.retry));
    help_.setText(text.help == NoticeText::Help::newConversation ? Caption{"New conversation", "开新对话"} : Caption{"Choose a service", "选择服务"});
    help_.setIcon(text.help == NoticeText::Help::newConversation ? "note-pencil" : "plugs");
    retry_.setVisible(canRetry);
    help_.setVisible(text.help != NoticeText::Help::none);
    requestFrame();
}

int NoticeBlock::heightFor(int width) {
    if (!text_.problem && !canRetry_) {
        box_ = {};
        return 18;
    }
    const float w = static_cast<float>(width) - 2.0f * kSide, room = w - 42.0f;
    title_ = ui.gfx.text.wrap(fonts::body, text_.title, room);
    advice_ = text_.advice.empty() ? std::vector<std::string>() : ui.gfx.text.wrap(fonts::small, text_.advice, room);
    static constexpr std::size_t kMost = 6;         // servers can be talkative
    if (advice_.size() > kMost) {
        advice_.resize(kMost);
        advice_.back() += "…";
    }
    float h = 9.0f + kLine * static_cast<float>(title_.size());
    if (!advice_.empty()) h += 2.0f + 16.0f * static_cast<float>(advice_.size());
    if (retry_.isVisible() || help_.isVisible()) {
        int x = static_cast<int>(kSide) + 32;
        for (Button* b : {&retry_, &help_}) {
            if (!b->isVisible()) continue;
            b->setBounds(x, static_cast<int>(h) + 6, b->idealWidth(), 24);
            x += b->getWidth() + 6;
        }
        h += 6.0f + 24.0f;
    }
    box_ = {kSide, 0.0f, w, h + 9.0f};
    return static_cast<int>(box_.h);
}

void NoticeBlock::draw(Canvas& c) {
    const Theme& t = theme();
    if (box_.empty()) {
        c.textIn(fonts::small, {0.0f, 0.0f, area().w, 18.0f}, text_.title, t.textFaint, Align::center);
        const float half = c.measure(fonts::small, text_.title) / 2.0f + 10.0f, y = 9.0f;
        for (const float from : {kSide + 6.0f, area().w / 2.0f + half}) c.rect({from, y, area().w / 2.0f - half - kSide - 6.0f, 1.0f}, t.lineSoft);
        return;
    }
    const Color tone = text_.problem ? t.warn : t.ai;
    c.box(box_, t.panelHeader, 8.0f);
    c.box({box_.x, box_.y + 7.0f, 2.5f, box_.h - 14.0f}, tone, 1.2f);
    c.icon(text_.problem ? "warning-circle.fill" : "info", box_.x + 11.0f, box_.y + 10.0f, 15.0f, tone);
    const float x = box_.x + 32.0f, room = box_.w - 42.0f;
    float y = box_.y + 9.0f;
    for (const auto& line : title_) {
        c.textIn(fonts::body, {x, y, room + 2.0f, kLine}, line, t.text);
        y += kLine;
    }
    y += 2.0f;
    for (const auto& line : advice_) {
        c.textIn(fonts::small, {x, y, room + 2.0f, 16.0f}, line, t.textDim);
        y += 16.0f;
    }
}

}  // namespace bitlody::ui::ai
