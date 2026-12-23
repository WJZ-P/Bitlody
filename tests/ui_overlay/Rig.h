#pragma once
// A small window for the tests: panels that note down what happens to them, the overlay services above, made-up
// input, and a clock that only runs when a test says so.
#include "api/Session.h"
#include "gfx/Image.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/overlay/AiCursor.h"
#include "ui/overlay/OverlayLayer.h"
#include "ui/overlay/OverlayView.h"
#include "ui/overlay/ParticleSystem.h"

#include <catch_amalgamated.hpp>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::testing {

using namespace bitlody::ui;

gfx::Resources& resources();                    // fonts and icons, loaded once for all tests

// A panel or control. `log` gets "down", "up", "key escape"... so that a test sees what came through.
class Probe : public View {
public:
    Probe(UiContext& context, std::string name) : View(context) { id = std::move(name); }
    void draw(Canvas& c) override { c.box(area(), theme().panel, theme().panelRadius); }
    void mouseDown(const juce::MouseEvent& e) override { log.push_back("down"); View::mouseDown(e); if (onDown) onDown(e); }
    void mouseDrag(const juce::MouseEvent& e) override { View::mouseDrag(e); if (onDrag) onDrag(e); }
    void mouseUp(const juce::MouseEvent& e) override { log.push_back("up"); View::mouseUp(e); }
    void mouseWheelMove(const juce::MouseEvent&, const juce::MouseWheelDetails&) override { log.push_back("wheel"); }
    bool keyPressed(const juce::KeyPress& key) override {
        log.push_back("key " + key.getTextDescription().toStdString());
        return false;
    }
    std::vector<std::string> log;
    std::function<void(const juce::MouseEvent&)> onDown, onDrag;
};

// Takes things of one kind, in its right half only when `half` is set.
class Shelf final : public Probe, public DropTarget {
public:
    Shelf(UiContext& context, std::string name, std::string wanted) : Probe(context, std::move(name)), wants(std::move(wanted)) {}
    bool canDrop(const DragItem& item, float x, float y) override {
        ++asked;
        lastX = x;
        lastY = y;
        return item.kind == wants && (!half || x > area().w / 2);
    }
    void dragLeft() override { ++left; }
    void drop(const DragItem& item, float x, float y) override {
        dropped.push_back(item.label);
        lastX = x;
        lastY = y;
        if (onDrop) onDrop();
    }
    std::string wants;
    bool half = false;
    int asked = 0, left = 0;
    float lastX = -1, lastY = -1;
    std::vector<std::string> dropped;
    std::function<void()> onDrop;
};

struct Rig {
    Rig(int width = 900, int height = 600);
    ~Rig();

    // ---- Time. Frames are only produced when somebody asked for one, as in the real window.
    bool frame(double seconds = 1.0 / 60.0);    // false: nobody wanted it
    void run(double seconds);                   // so many seconds of frames, asked for or not
    int settle();                               // until nobody asks any more; returns the number of frames
    void sleepUntilDue();                       // idle until the overlay's own alarm would ring, then one frame

    // ---- Things
    template <class T, class... A>
    T& add(int x, int y, int w, int h, A&&... args) {
        auto view = std::make_unique<T>(ui, std::forward<A>(args)...);
        T& out = *view;
        view->setBounds(x, y, w, h);
        root.addAndMakeVisible(*view);
        views.push_back(std::move(view));
        layer->attach();
        return out;
    }
    void remove(View& view);
    void command(const std::string& name, const std::string& title, const std::string& titleZh, std::vector<CommandParam> params = {}, bool palette = true);
    std::vector<std::pair<std::string, Json>> commandsRun;      // by those made with command()

    // ---- Input
    View* find(const std::string& id) const { return input->findById(id); }
    RectF where(const std::string& id) const;                   // in the window; fails the test when there is no such view
    void hover(const std::string& id) { const RectF r = where(id); input->move(r.cx(), r.cy()); }
    void click(const std::string& id) { const RectF r = where(id); input->click(r.cx(), r.cy()); }
    bool key(const std::string& description);                   // "ctrl+shift+z", "down"
    void type(const std::string& characters);                   // one key after the other, for menus

    OverlayView& overlay() const { return dynamic_cast<OverlayView&>(*ui.overlay); }
    ParticleSystem& particles() const { return dynamic_cast<ParticleSystem&>(*ui.particles); }
    gfx::Image picture(float scale = 1.0f) { return renderView(ui, root, scale); }

    Session session;
    UiContext ui;
    Probe root;
    std::vector<std::unique_ptr<View>> views;
    std::unique_ptr<OverlayLayer> layer;
    std::unique_ptr<FrameMaker> frames;
    std::unique_ptr<InputSimulator> input;
    double now = 100.0;
    std::vector<std::string> toasts;                            // errors of commands

private:
    gfx::DrawList list_;
};

MenuItem item(std::string text, std::function<void()> action = {}, std::vector<MenuItem> submenu = {});

}  // namespace bitlody::testing
