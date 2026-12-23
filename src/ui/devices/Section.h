#pragma once
// A part of a device panel: a title, a picture if there is one, and rows of controls below it. Sections adapt
// to the height of the dock: in a low one the rows get longer and the picture smaller or moves beside them, in
// a high one the picture grows.
//
//     auto& filter = section({"Filter", "滤波"}, 6);
//     filter.picture(std::make_unique<FilterPicture>(link), {60, 100, 150});
//     filter.choice("filter_type");
//     filter.knob("cutoff");
//
// Widths are counted in half knobs: a knob or a switch takes 2 of them, a list 3 to 5.
#include "ui/devices/ParamControls.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui {

class Section : public View {
public:
    static constexpr float kUnit = 25.0f, kPad = 7.0f, kTitle = 19.0f, kRow = 48.0f, kHighRow = 58.0f;

    // columns: how wide the rows are when there is enough height, in half knobs
    Section(DeviceLink& link, Caption title, int columns);

    // ---- Content, in this order
    struct PictureSize { float least = 56.0f, best = 96.0f, width = 100.0f; };     // height, height, least width
    void picture(std::unique_ptr<View> view, PictureSize size);
    void put(std::unique_ptr<View> cell, int span);
    template <class V, class... A>
    V& add(int span, A&&... args) {
        auto cell = std::make_unique<V>(std::forward<A>(args)...);
        V& out = *cell;
        put(std::move(cell), span);
        return out;
    }
    ParamKnob& knob(const std::string& param, Caption label = {}) { return add<ParamKnob>(2, link_, need(param), std::move(label)); }
    ParamSwitch& toggle(const std::string& param, Caption label = {}) { return add<ParamSwitch>(2, link_, need(param), std::move(label)); }
    ParamChoice& choice(const std::string& param, int span = 4, Caption label = {}) { return add<ParamChoice>(span, link_, need(param), std::move(label)); }
    // A rate or a time with the control that applies: `free` in Hz or ms, `synced` in note values.
    void either(const std::string& synced, const std::string& free, std::function<bool()> isSynced, Caption label = {}, int span = 3);
    void newRow();                                          // what follows starts a new row
    // The last cell is dimmed while this says that it has no effect.
    void usedWhile(std::function<bool()> used);
    void titleView(std::unique_ptr<View> view, int width, bool atTitle = false);     // beside the title, at the right end; atTitle: right behind it
    void setTitle(Caption title);

    // ---- Layout
    struct Fit { int columns = 0; float width = 0.0f, least = 0.0f; };       // least: the height it needs
    Fit fit(float height) const;                            // the narrowest shape that is not higher than this
    Fit fitWidth(float width) const;                        // as many columns as fit into this width
    float best() const;                                     // the height at which nothing gains from more
    bool stacks = true;                                     // may stand below another section

    void resized() override;
    void draw(Canvas& c) override;
    void tick(double dt) override;

private:
    struct Cell { std::unique_ptr<View> view; int span = 2; bool breaks = false; std::function<bool()> used; Spring there{1.0f, 0.12f}; };
    Param need(const std::string& param) const;
    int rowsAt(int columns) const;
    int evened(int columns) const;                          // fewer, as long as the rows stay as many: then the last one is not left nearly empty
    int widest() const;
    float titleHeight() const noexcept { return title_.empty() && titleView_ == nullptr ? kPad : kTitle; }
    float leastWidth() const;

    DeviceLink& link_;
    Caption title_;
    const int columns_;
    std::unique_ptr<View> picture_, titleView_;
    PictureSize pictureSize_;
    int titleViewWidth_ = 0;
    bool atTitle_ = false, breaks_ = false;
    std::vector<Cell> cells_;
};

}  // namespace bitlody::ui
