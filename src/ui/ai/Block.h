#pragma once
// One thing in the conversation: a bubble, a line, a card. Blocks are as wide as the panel and as high as they say.
#include "ui/View.h"
#include "ui/controls/Controls.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::ai {

class Block : public View {
public:
    using View::View;

    static constexpr float kSide = 12.0f;           // between the edge of the panel and what is in it
    static constexpr float kSpare = 52.0f;          // that bubbles leave free on the other side
    static constexpr float kRadius = 10.0f;

    // Lays the block out for this width; called often, so blocks keep what they have worked out.
    virtual int heightFor(int width) = 0;
    int gap = 8;                                    // in front of it

    // The block is new: it comes in softly.
    void appear() {
        in_.restart();
        opacity = ui.reducedMotion ? 1.0f : 0.0f;
    }

    void tick(double dt) override {
        if (in_.done()) return;
        if (ui.reducedMotion) in_.finish();
        else in_.step(dt);
        opacity = in_.easeOut();
        slideY = 8.0f * (1.0f - in_.easeOut());
        requestFrame();
    }

private:
    Progress in_{0.18f};
};

// Blocks below each other, the content of a ScrollView. A block that wants another height calls resized() of its parent;
// the answer comes with the next frame, when everybody has moved.
class BlockStack final : public View {
public:
    using View::View;
    std::function<void()> onLayout;                 // a block has another height: lay out the scroll view
    std::vector<std::unique_ptr<Block>> blocks;
    int top = 10, bottom = 12;

    void resized() override {
        if (placing_) return;
        dirty_ = true;
        requestFrame();
    }
    void tick(double) override {
        if (std::exchange(dirty_, false) && onLayout) onLayout();
    }
    int heightFor(int width) {
        placing_ = true;
        int y = top;
        for (std::size_t i = 0; i < blocks.size(); ++i) {
            Block& b = *blocks[i];
            const int h = b.heightFor(width);
            if (i > 0) y += b.gap;
            b.setBounds(0, y, width, h);
            y += h;
        }
        placing_ = false;
        return y + bottom;
    }

private:
    bool placing_ = false, dirty_ = false;
};

// A menu to copy a text.
inline MenuItem copyItem(UiContext& ui, std::string text) {
    MenuItem m;
    m.text = ui.tr("Copy", "复制");
    m.icon = "copy";
    m.action = [text = std::move(text)] { clipboard().write(text); };
    return m;
}

// Shows a page in the browser of the system. Tests put a function of their own here.
inline std::function<void(const std::string& address)>& browser() {
    static std::function<void(const std::string&)> show = [](const std::string& address) { juce::URL(toJuce(address)).launchInDefaultBrowser(); };
    return show;
}

}  // namespace bitlody::ui::ai
