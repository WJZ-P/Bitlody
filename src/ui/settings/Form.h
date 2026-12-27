#pragma once
// What the pages of the settings are made of: groups with a title above a soft card, and in the card rows with a
// label on the left and controls on the right. When a page is narrow the controls go below their label.
//
//     form.group({"Output", "输出"});
//     auto& line = form.row({"Device", "设备"}, {"Where you hear the song", "从哪里发声"});
//     device_ = &line.put(std::make_unique<Dropdown>(ui, options), 240);
//
// Texts and visibility may change at any time; the page is laid out again before the next frame.
#include "ui/controls/Controls.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui {

class Form : public View {
public:
    explicit Form(UiContext& context) : View(context), chinese_(context.chinese) {}

    class Row {
    public:
        // Adds a control at the right end of the row, behind those that are there already.
        template <class T>
        T& put(std::unique_ptr<T> control, int width, int height = 26) {
            T& it = *control;
            form_.addAndMakeVisible(it);
            pieces_.push_back({std::move(control), width, height});
            form_.dirty();
            return it;
        }
        void setLabel(Caption label);
        void setLiteralLabel() { literalLabel_ = true; form_.dirty(); }
        void setNote(Caption note);
        void setVisible(bool visible);
        bool isVisible() const noexcept { return visible_; }
        // A mark in front of the label: an icon in a colour, for states and for things that have a picture.
        void setIcon(std::string icon, Tint tint = &Theme::textDim);
        // Goes with the row above: no line between them and less room.
        Row& join() { joined_ = true; return *this; }
        void setHeight(std::function<int(int width)> height) { height_ = std::move(height); }     // of a block
        RectF area() const noexcept { return area_; }

    private:
        friend class Form;
        struct Piece { std::unique_ptr<View> view; int width, height; };
        Row(Form& form, Caption label, Caption note) : form_(form), label_(std::move(label)), note_(std::move(note)) {}
        Form& form_;
        Caption label_, note_;
        std::string icon_;
        Tint iconTint_ = &Theme::textDim;
        std::vector<Piece> pieces_;
        std::function<int(int width)> height_;      // a block instead of a row: one view over the whole width
        bool literalLabel_ = false;
        bool visible_ = true, startsCard_ = false, bare_ = false, joined_ = false;
        Caption title_, titleNote_;                 // of the group that begins here
        // Results of the layout
        RectF area_, text_;
        std::vector<std::string> noteLines_, titleLines_;
        float titleY_ = 0.0f;
    };

    void group(Caption title, Caption note = {});   // the next row starts a new card
    Row& row(Caption label, Caption note = {});
    // One view over the whole width of the card. `height` answers how high it is for a width. bare: without the card.
    template <class T>
    T& block(std::unique_ptr<T> view, std::function<int(int width)> height, bool bare = false) {
        T& it = *view;
        addAndMakeVisible(it);
        Row& r = append();
        r.pieces_.push_back({std::move(view), 0, 0});
        r.height_ = std::move(height);
        r.bare_ = bare;
        return it;
    }
    Row* rowOf(const View& control);                // the row that a control is in
    Row& last() { return *rows_.back(); }

    int layOut(int width);                          // for ScrollView::contentHeight; returns the height
    void dirty();                                   // something has changed its size
    std::function<void()> onDirty;                  // the page then asks its scroll view to lay out again

    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    Row& append();
    std::vector<std::unique_ptr<Row>> rows_;
    struct Card { RectF area; };
    std::vector<Card> cards_;
    Caption nextTitle_, nextNote_;
    bool newGroup_ = true, dirty_ = true, chinese_;
};

// What a dialog looks like at its lower end, for content that fades out there.
Color dialogFace(const Theme& theme);

// A page: a form that scrolls when it is longer than the dialog.
class Page : public ScrollView {
public:
    explicit Page(UiContext& context);

    // Called when the page comes on show and whenever the facts may have changed.
    virtual void refresh() {}
    virtual void shown(bool /*visible*/) {}         // it was opened, or another page was

protected:
    Form& form;
};

// A plain text at the right end of a row: a number, a state.
class Fact final : public View {
public:
    explicit Fact(UiContext& context, Align align = Align::right) : View(context), align_(align) {}
    void setText(std::string text) {
        if (text_ == text) return;
        text_ = std::move(text);
        requestFrame();
    }
    void setTint(Tint tint) {
        tint_ = tint;
        requestFrame();
    }
    void draw(Canvas& c) override { c.textIn(gfx::fonts::body, area(), text_, tint_.in(theme()), align_); }

private:
    std::string text_;
    Align align_;
    Tint tint_ = &Theme::text;
};

}  // namespace bitlody::ui
