#pragma once
// One of several: the segmented tool selector, the tabs of a panel, and the dropdown.
//
//     auto tools = std::make_unique<Segmented>(ui, std::vector<Segmented::Item>{{"select", "cursor", {}, {"Select  V", "选择  V"}}, ...});
//     tools->onChange = [this](int index) { setTool(index); };
//
// They show the new choice at once and then call onChange. setIndex() shows what is true without a callback.
#include "devices/Param.h"
#include "ui/controls/Control.h"

#include <cstddef>
#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui {

// A row of choices in a tray: tools, view modes. The raised marker slides to the new one. Acts on press.
class Segmented : public Control {
public:
    struct Item {
        std::string id;                          // for the owner
        std::string icon;                        // the icon or the text may be empty
        Caption text;
        Caption tip = {};                        // tooltip and hint, needed for items without text
        std::string badge = {};                  // a small number behind the text; for Tabs
    };
    Segmented(UiContext& context, std::vector<Item> items, int index = 0);

    std::function<void(int index)> onChange;
    Tint tint = &Theme::accent;                  // icon of the active item

    void setItems(std::vector<Item> items);
    const std::vector<Item>& items() const noexcept { return items_; }
    void setIndex(int index);
    int index() const noexcept { return index_; }
    virtual int idealWidth() const;
    virtual RectF itemArea(int index) const;     // items share the width in proportion to their content

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseExit(const juce::MouseEvent& e) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override;
    void languageChanged() override;
    void resized() override { placed_ = false; requestFrame(); }

    int count() const noexcept { return static_cast<int>(items_.size()); }
    const Item& item(int index) const noexcept { return items_[static_cast<std::size_t>(index)]; }
    float glow(int index) const noexcept;        // 0..1, the pointer is over it
    float contentWidth(const Item& item) const;
    RectF marker() const noexcept { return {x_, 2.0f, w_, area().h - 4.0f}; }
    bool isSliding() const noexcept { return x_.moving() || w_.moving(); }
    float closeness(int index) const;            // 1: the marker is right behind this item, 0: it is not near
    void drawItem(Canvas& c, int index, RectF r, gfx::Font font, float iconSize) const;

private:
    int itemAt(float x) const;
    void choose(int index, float x);
    void hoverItem(int index);
    std::vector<Item> items_;
    std::vector<Spring> glow_;
    int index_ = 0, over_ = -1;
    Spring x_{0.0f, 0.18f, 0.82f}, w_{0.0f, 0.18f, 0.9f};
    bool placed_ = false;
};

// Tabs above a panel: every item as wide as it needs to be, narrower only when there is no room for all.
class Tabs : public Segmented {
public:
    using Segmented::Segmented;
    int idealWidth() const override;
    RectF itemArea(int index) const override;
    void draw(Canvas& c) override;

private:
    float wish(const Item& item) const;
};

// Shows the current choice and opens a menu with all of them.
class Dropdown : public Control {
public:
    struct Option {
        Caption text;
        std::string icon = {};
        std::string id = {};                     // for the owner
    };
    Dropdown(UiContext& context, std::vector<Option> options, int index = 0);
    static std::vector<Option> optionsOf(const ParamSpec& spec);      // the choices of a parameter

    std::function<void(int index)> onChange;
    // For menus that are more than a list, or that have to be up to date: built when it opens. The items act
    // on their own, and setText() says what the control shows.
    std::function<std::vector<MenuItem>()> makeMenu;

    std::string icon;                            // in front, for all options that have none of their own
    Tint iconTint = &Theme::textDim;
    bool verbatim = false;                       // titles supplied by a user or a file
    bool flat = false;                           // without a face until the pointer comes
    bool wheelChanges = false;                   // the wheel goes through the options: for sounds, not for settings
    gfx::Font font = gfx::fonts::small;

    void setOptions(std::vector<Option> options);
    const std::vector<Option>& options() const noexcept { return options_; }
    void setIndex(int index);                    // -1: none
    int index() const noexcept { return index_; }
    void setText(Caption text);                  // shown instead of the current option
    void open();                                 // the menu
    int idealWidth() const;                      // for the widest option

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;
    bool keyPressed(const juce::KeyPress& key) override;

protected:
    std::string describe() const override;

private:
    const std::string& shownText() const;
    void choose(int index);
    std::vector<Option> options_;
    Caption text_;
    int index_ = 0;
    float notches_ = 0.0f;
    Spring open_{0.0f, 0.12f};
    Progress swap_{0.14f};                       // the new text moves in
};

}  // namespace bitlody::ui
