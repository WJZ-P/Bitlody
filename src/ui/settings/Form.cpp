#include "ui/settings/Form.h"

#include <algorithm>
#include <cmath>

namespace bitlody::ui {

namespace fonts = gfx::fonts;
using gfx::TextEngine;

namespace {

constexpr float kPadX = 14.0f, kPadY = 10.0f, kRowHeight = 44.0f, kTitle = 20.0f, kIcon = 16.0f;
constexpr int kBetween = 8, kGroupGap = 20, kBarRoom = 12;      // the scroll bar has its own room beside the cards
constexpr float kLabelLine = 17.0f, kNoteLine = 15.0f;

Color cardColor(const Theme& t) { return t.popup.mix(t.text, t.dark ? 0.035f : 0.03f); }

}  // namespace

// ------------------------------------------------------------------------------------------- row
void Form::Row::setLabel(Caption label) {
    if (label_ == label) return;
    label_ = std::move(label);
    form_.dirty();
}

void Form::Row::setNote(Caption note) {
    if (note_ == note) return;
    note_ = std::move(note);
    form_.dirty();
}

void Form::Row::setVisible(bool visible) {
    if (visible_ == visible) return;
    visible_ = visible;
    for (auto& p : pieces_) p.view->setVisible(visible);
    form_.dirty();
}

void Form::Row::setIcon(std::string icon, Tint tint) {
    if (icon_.empty() != icon.empty()) form_.dirty();
    icon_ = std::move(icon);
    iconTint_ = tint;
    form_.requestFrame();
}

// ------------------------------------------------------------------------------------------ form
void Form::group(Caption title, Caption note) {
    nextTitle_ = std::move(title);
    nextNote_ = std::move(note);
    newGroup_ = true;
}

Form::Row& Form::append() {
    rows_.push_back(std::unique_ptr<Row>(new Row(*this, {}, {})));
    Row& r = *rows_.back();
    r.startsCard_ = std::exchange(newGroup_, false);
    r.title_ = std::exchange(nextTitle_, {});
    r.titleNote_ = std::exchange(nextNote_, {});
    dirty();
    return r;
}

Form::Row& Form::row(Caption label, Caption note) {
    Row& r = append();
    r.label_ = std::move(label);
    r.note_ = std::move(note);
    return r;
}

Form::Row* Form::rowOf(const View& control) {
    for (auto& r : rows_)
        for (const auto& p : r->pieces_)
            if (p.view.get() == &control) return r.get();
    return nullptr;
}

void Form::dirty() {
    dirty_ = true;
    requestFrame();
}

void Form::tick(double) {
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        dirty_ = true;
    }
    if (dirty_ && onDirty) onDirty();
}

int Form::layOut(int width) {
    dirty_ = false;
    cards_.clear();
    auto& text = ui.gfx.text;
    const float w = static_cast<float>(std::max(60, width - kBarRoom));
    float y = 0.0f;
    bool first = true, open = false;
    Caption title, titleNote;                       // of a group whose first rows are hidden
    bool starts = false;
    for (auto& owned : rows_) {
        Row& r = *owned;
        if (r.startsCard_) {
            title = r.title_;
            titleNote = r.titleNote_;
            starts = true;
            open = false;
        }
        r.titleLines_.clear();
        if (!r.visible_) continue;
        if (starts) {
            starts = false;
            if (!first) y += static_cast<float>(kGroupGap);
            r.titleY_ = y;
            r.titleLines_.push_back(title.in(ui));
            if (!title.empty()) y += kTitle;
            if (!titleNote.empty()) {
                for (auto& line : text.wrap(fonts::small, titleNote.in(ui), w - 4.0f)) {
                    r.titleLines_.push_back(std::move(line));
                    y += kNoteLine;
                }
                y += 3.0f;
            }
            if (!title.empty()) y += 4.0f;
        }
        first = false;

        const float top = y;
        if (r.height_) {
            const float inner = r.bare_ ? w : w - 2.0f * kPadX, padY = r.bare_ ? 0.0f : kPadY, padTop = r.joined_ ? 0.0f : padY;
            const float h = static_cast<float>(r.height_(static_cast<int>(inner)));
            r.pieces_.front().view->setBounds(static_cast<int>((w - inner) / 2.0f), static_cast<int>(std::lround(top + padTop)), static_cast<int>(inner), static_cast<int>(h));
            y += h + padTop + padY;
        } else {
            int controls = 0, tallest = 0;
            for (const auto& p : r.pieces_) {
                if (!p.view->isVisible()) continue; // one of them may be hidden while its row is not
                controls += p.width + (controls > 0 ? kBetween : 0);
                tallest = std::max(tallest, p.height);
            }
            const float left = kPadX + (r.icon_.empty() ? 0.0f : kIcon + 10.0f);
            const float label = r.literalLabel_ ? text.measureAsIs(fonts::body, r.label_.in(ui)) : text.measure(fonts::body, r.label_.in(ui));
            const float beside = w - left - kPadX - (controls > 0 ? static_cast<float>(controls) + 16.0f : 0.0f);
            const bool below = controls > 0 && beside < std::min(150.0f, label);
            const float room = below ? w - left - kPadX : beside;
            r.noteLines_ = r.note_.empty() ? std::vector<std::string>() : text.wrap(fonts::small, r.note_.in(ui), room);
            const float words = kLabelLine + kNoteLine * static_cast<float>(r.noteLines_.size());
            const float h = below ? std::max(kRowHeight, words + static_cast<float>(tallest) + 2.0f * kPadY + 6.0f) : std::max({kRowHeight, words + 2.0f * kPadY + 2.0f, static_cast<float>(tallest) + 2.0f * 8.0f});
            r.text_ = {left, below ? top + kPadY : top + std::round((h - words) / 2.0f), room, words};
            // From the right end to the left; below the label from its left edge on.
            const float squeeze = std::min(1.0f, (w - left - kPadX) / static_cast<float>(std::max(1, controls)));
            float x = below ? left : w - kPadX - static_cast<float>(controls);
            const float middle = below ? top + h - kPadY - static_cast<float>(tallest) / 2.0f : top + h / 2.0f;
            for (auto& p : r.pieces_) {
                if (!p.view->isVisible()) continue;
                const int pw = static_cast<int>(static_cast<float>(p.width) * squeeze);
                p.view->setBounds(static_cast<int>(std::lround(x)), static_cast<int>(std::lround(middle - static_cast<float>(p.height) / 2.0f)), pw, p.height);
                x += static_cast<float>(pw + kBetween);
            }
            y += h;
        }
        r.area_ = {0.0f, top, w, y - top};
        if (r.bare_) {
            open = false;
        } else if (open) {
            cards_.back().area.h = y - cards_.back().area.y;
        } else {
            cards_.push_back({r.area_});
            open = true;
        }
    }
    return static_cast<int>(std::ceil(y)) + 6;
}

void Form::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF seen = c.clip();
    for (const auto& card : cards_) {
        if (!c.isVisible(card.area)) continue;
        gfx::BoxStyle s;
        s.fill = cardColor(t);
        s.radius = 8.0f;
        s.border = t.line.withAlpha(t.dark ? 0.55f : 0.7f);
        c.box(card.area, s);
    }
    const Row* before = nullptr;
    for (const auto& owned : rows_) {
        const Row& r = *owned;
        if (!r.visible_) continue;
        if (r.area_.y > seen.bottom() + 40.0f) break;
        if (!r.titleLines_.empty()) {
            float y = r.titleY_;
            for (std::size_t i = 0; i < r.titleLines_.size(); ++i) {
                const float h = i == 0 ? kTitle : kNoteLine;
                if (!r.titleLines_[i].empty()) c.textIn(i == 0 ? fonts::strong : fonts::small, {2.0f, y, r.area_.w - 4.0f, h}, r.titleLines_[i], i == 0 ? t.text : t.textDim);
                if (!r.titleLines_[i].empty()) y += h;
            }
        } else if (before != nullptr && !r.bare_ && !before->bare_ && !r.joined_) {
            c.rect({r.area_.x + kPadX, r.area_.y, r.area_.w - 2.0f * kPadX, c.hairline()}, t.line.withAlpha(0.5f));
        }
        before = &r;
        if (r.height_ || r.area_.bottom() < seen.y) continue;
        if (!r.icon_.empty()) c.icon(r.icon_, kPadX, r.text_.y + kLabelLine / 2.0f - kIcon / 2.0f + (r.noteLines_.empty() ? 0.0f : 0.5f), kIcon, r.iconTint_.in(t));
        {
            const gfx::ScopedVerbatim literal(c, r.literalLabel_);
            c.textIn(fonts::body, {r.text_.x, r.text_.y, r.text_.w, kLabelLine}, r.label_.in(ui), t.text);
        }
        float y = r.text_.y + kLabelLine;
        for (const auto& line : r.noteLines_) {
            c.textIn(fonts::small, {r.text_.x, y, r.text_.w + 2.0f, kNoteLine}, line, t.textDim);
            y += kNoteLine;
        }
    }
}

// ------------------------------------------------------------------------------------------ page
Page::Page(UiContext& context) : ScrollView(context), form(*new Form(context)) {
    setContent(std::unique_ptr<View>(&form));
    contentHeight = [this](int width) { return form.layOut(width); };
    form.onDirty = [this] { layOut(); };
    edge = Tint(dialogFace);
}

// The body of a dialog is shaded a little from top to bottom, and the lower edge is the one that is always there.
Color dialogFace(const Theme& t) { return t.dark ? t.popup.darker(0.045f) : t.popup.lighter(0.03f); }

}  // namespace bitlody::ui
