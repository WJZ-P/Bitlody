#include "ui/arrange/EmptySong.h"

#include "ui/controls/Control.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace bitlody::ui::arrange {

EmptySong::EmptySong(UiContext& context)
    : View(context), add_(context, {"Add a track", "添加轨道"}, "plus", Button::Look::primary), import_(context, {"Import a sound", "导入声音"}, "file-audio"), ask_(context, {"Ask the AI", "让 AI 来写"}, "sparkle") {
    id = "arrange.empty";
    setMouseClickGrabsKeyboardFocus(false);
    add_.id = "arrange.empty.add";
    add_.onClick = [this] { if (ui.overlay != nullptr) ui.overlay->showMenu(addTrackMenu(ui), add_, add_.area()); };
    import_.id = "arrange.empty.import";
    import_.onClick = [this] { ui.window.importFiles(); };
    ask_.id = "arrange.empty.ask";
    ask_.iconTint = &Theme::ai;
    ask_.onClick = [this] { if (ui.askAi) ui.askAi({}, {}); };
    for (View* v : std::initializer_list<View*>{&add_, &import_, &ask_}) addAndMakeVisible(*v);
}

EmptySong::Layout EmptySong::layout() const {
    const bool picture = area().h >= 210.0f;
    const float height = (picture ? 72.0f : 0.0f) + 26.0f + 22.0f + 16.0f + 32.0f;
    float y = std::max(6.0f, std::round((area().h - height) / 2.0f - 8.0f));
    Layout l{};
    l.showsPicture = picture;
    l.picture = y;
    if (picture) y += 72.0f;
    l.title = y;
    l.text = y + 26.0f;
    l.buttons = l.text + 22.0f + 16.0f;
    return l;
}

void EmptySong::resized() {
    import_.setVisible(static_cast<bool>(ui.window.onImport));
    ask_.setVisible(static_cast<bool>(ui.askAi));
    asks_ = static_cast<bool>(ui.askAi);
    const Layout l = layout();
    int width = 0;
    const std::initializer_list<Button*> buttons = {&add_, &import_, &ask_};
    for (const Button* b : buttons)
        if (b->isVisible()) width += b->idealWidth() + 12 + 10;
    int x = (getWidth() - width + 10) / 2;
    for (Button* b : buttons) {
        if (!b->isVisible()) continue;
        const int w = b->idealWidth() + 12;
        b->setBounds(x, juce::roundToInt(l.buttons), w, 30);
        x += w + 10;
    }
}

void EmptySong::tick(double dt) {
    if (chinese_ != ui.chinese || asks_ != static_cast<bool>(ui.askAi)) {
        chinese_ = ui.chinese;
        resized();
    }
    light_.set(dropping_ ? 1.0f : 0.0f);
    if (ui.reducedMotion) light_.snap(light_.target());
    else if (light_.step(dt)) requestFrame();
}

void EmptySong::draw(Canvas& c) {
    const Theme& t = theme();
    c.box(area(), t.laneA, 5.0f);
    const Layout l = layout();
    const float x = area().cx(), light = std::clamp(light_.value(), 0.0f, 1.0f);
    // Faint lanes behind it: this is where the tracks are going to be.
    for (float y = 0.0f; y < area().h; y += 92.0f) c.rect({0.0f, y + 46.0f, area().w, std::min(46.0f, area().h - y - 46.0f)}, t.laneB.fade(0.7f));
    if (light > 0.01f) {
        c.box(area().inset(6.0f, 6.0f), t.accent.withAlpha(0.10f * light), 8.0f);
        c.outline(area().inset(6.0f, 6.0f), t.accent.withAlpha(0.9f * light), 8.0f, 2.0f);
    }
    if (l.showsPicture && ui.gfx.sprites.has("cat")) {
        const auto& s = ui.gfx.sprites.get("cat");
        const float zoom = std::max(1.0f, std::floor(60.0f / static_cast<float>(std::max(1, s.h))));
        c.sprite("cat", std::round(x - static_cast<float>(s.w) * zoom / 2.0f), std::round(l.picture + 60.0f - static_cast<float>(s.h) * zoom), zoom);
    }
    c.textIn(gfx::fonts::title, {12.0f, l.title, area().w - 24.0f, 22.0f}, dropping_ ? ui.tr("Let go to begin with this", "松手，就从它开始") : ui.tr("What will this song be?", "这首歌从哪里开始？"), t.text, Align::center);
    c.textIn(gfx::fonts::body, {12.0f, l.text, area().w - 24.0f, 20.0f}, ui.tr("Add a track, drop a sound or an instrument here, or tell the AI what you want to hear", "加一条轨道，把声音或乐器拖到这里，或者告诉 AI 你想听什么"), t.textDim, Align::center);
}

std::string EmptySong::hintText() { return ui.tr("Empty song · Add a track, or drop instruments, audio and MIDI files here", "空白歌曲 · 添加轨道，或把乐器、音频、MIDI 文件拖到这里"); }

void EmptySong::mouseDown(const juce::MouseEvent& e) {
    requestFrame();
    const juce::Component::SafePointer<juce::Component> alive(this);
    Control::finishTyping(ui);
    if (alive == nullptr) return;
    if (onPress) onPress();
    if (alive != nullptr && e.mods.isPopupMenu() && ui.overlay != nullptr) ui.overlay->showContextMenu(addTrackMenu(ui), *this, mouseX(e), mouseY(e));
}

bool EmptySong::canDrop(const DragItem& item, float, float) {
    const bool fits = canDropAsNewTrack(ui, item);
    if (fits != dropping_) requestFrame();
    dropping_ = fits;
    return fits;
}

void EmptySong::dragLeft() {
    dropping_ = false;
    requestFrame();
}

void EmptySong::drop(const DragItem& item, float x, float y) {
    const bool fits = canDrop(item, x, y);
    dragLeft();
    if (fits) dropAsNewTrack(ui, item, {}, 0);
}

}  // namespace bitlody::ui::arrange
