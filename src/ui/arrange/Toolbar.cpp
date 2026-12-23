#include "ui/arrange/Toolbar.h"

#include "engine/Engine.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iterator>
#include <utility>

namespace bitlody::ui::arrange {

namespace {

struct ToolInfo { Tool tool; const char *id, *icon, *english, *chinese; };
constexpr ToolInfo kTools[] = {
    {Tool::select, "tool.select", "cursor", "Select: move, copy and resize", "选择：移动、复制、改长度"},
    {Tool::draw, "tool.draw", "pencil-simple", "Pencil: draws clips and automation", "画笔：画片段和自动化"},
    {Tool::erase, "tool.erase", "eraser", "Eraser: wipe over clips to delete them", "橡皮：扫过片段就删除"},
    {Tool::split, "tool.split", "scissors", "Scissors: click to split a clip", "剪刀：点一下切开片段"},
    {Tool::mute, "tool.mute", "speaker-x", "Mute: wipe over clips to silence them", "静音：扫过片段让它们不响"},
};

struct GridInfo { Tick ticks; const char *id, *text; };
constexpr GridInfo kGrids[] = {
    {kTicksPerBeat * 4, "grid.1", "1/1"}, {kTicksPerBeat * 2, "grid.2", "1/2"}, {kTicksPerBeat, "grid.4", "1/4"}, {kTicksPerBeat / 2, "grid.8", "1/8"},
    {kTicksPerBeat / 4, "grid.16", "1/16"}, {kTicksPerBeat / 8, "grid.32", "1/32"}, {kTicksPerBeat / 16, "grid.64", "1/64"},
};

std::vector<Segmented::Item> toolItems() {
    std::vector<Segmented::Item> items;
    for (const auto& t : kTools) items.push_back({t.id, t.icon, {}, {t.english, t.chinese}});
    return items;
}

ParamSpec zoomSpec() {
    ParamSpec s = ParamSpec::linear("zoom", "Zoom", "缩放", 0.0, 1.0, 0.0);
    return s;
}

}  // namespace

// --------------------------------------------------------------------------------------------- grid
GridChip::GridChip(UiContext& context) : Dropdown(context, {}, -1) { icon = "magnet-straight"; }

void GridChip::mouseDown(const juce::MouseEvent& e) {
    if (e.mods.isLeftButtonDown() && !e.mods.isPopupMenu() && mouseX(e) < 27.0f) {
        if (!acceptPress(e)) return;
        sink(mouseX(e), mouseY(e));
        rise();
        if (onMagnet) onMagnet();
        return;
    }
    Dropdown::mouseDown(e);
}

void GridChip::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (e.mods.isAltDown() && !wheel.isInertial) {
        if (const float n = wheelNotches(wheel); n != 0.0f && onStep) onStep(n > 0.0f ? 1 : -1);
        return;
    }
    juce::Component::mouseWheelMove(e, wheel);
}

void Toolbar::stepGrid(int steps) {
    EditorState& e = ui.editor();
    // From adaptive one steps to what it is just now.
    const Tick now = e.grid > 0 ? e.grid : std::max<Tick>(1, stage_.grid.stepAt(stage_.index.tempo(), 0) * (e.triplets ? 3 : 2) / 2);
    int at = 0;
    for (int i = 0; i < static_cast<int>(std::size(kGrids)); ++i)
        if (std::abs(kGrids[i].ticks - now) < std::abs(kGrids[at].ticks - now)) at = i;
    e.grid = kGrids[std::clamp(at + steps, 0, static_cast<int>(std::size(kGrids)) - 1)].ticks;
    e.notify();
}

std::vector<MenuItem> Toolbar::gridMenu() {
    const EditorState& e = ui.editor();
    std::vector<MenuItem> items;
    const auto add = [&](const char* shortcut, bool checked, const char* text = nullptr) {
        items.push_back(shortcutItem(ui, shortcut));
        items.back().checked = checked;
        items.back().enabled = true;
        items.back().action = [self = juce::Component::SafePointer<Toolbar>(this), id = std::string(shortcut)] { if (self != nullptr) self->act(id); };
        if (text != nullptr) items.back().text = text;
    };
    add("grid.snap", e.snap);
    add("grid.adaptive", e.grid <= 0);
    items.push_back(MenuItem::line());
    for (const auto& g : kGrids) add(g.id, e.grid == g.ticks, g.text);
    items.push_back(MenuItem::line());
    add("grid.triplets", e.triplets);
    return items;
}

// ------------------------------------------------------------------------------------------- toolbar
Toolbar::Toolbar(UiContext& context, Stage& stage)
    : View(context), stage_(stage), tools_(context, toolItems()), grid_(context), automation_(context, "bezier-curve", {"Show automation", "显示自动化"}, Button::Look::flat),
      follow_(context, "arrow-line-down", {"Follow the playhead", "画面跟随播放头"}, Button::Look::flat), overview_(context, stage), zoomOut_(context, "magnifying-glass-minus", {"Zoom out", "缩小"}, Button::Look::flat),
      zoomIn_(context, "magnifying-glass-plus", {"Zoom in", "放大"}, Button::Look::flat), zoom_(context, zoomSpec()) {
    id = "arrange.toolbar";
    for (View* v : std::initializer_list<View*>{&tools_, &grid_, &automation_, &follow_, &overview_, &zoomOut_, &zoom_, &zoomIn_}) addAndMakeVisible(*v);
    tools_.id = "arrange.tools";
    tools_.onChange = [this](int i) { act(kTools[i].id); };
    grid_.id = "arrange.grid";
    grid_.makeMenu = [this] { return gridMenu(); };
    grid_.onStep = [this](int steps) { stepGrid(steps); };
    grid_.onMagnet = [this] { act("grid.snap"); };
    automation_.id = "arrange.automation";
    automation_.toggles = true;
    automation_.fireOnPress = true;
    automation_.onToggle = [this](bool) { act("track.automation"); };
    follow_.id = "arrange.follow";
    follow_.toggles = true;
    follow_.fireOnPress = true;
    follow_.tint = &Theme::play;
    follow_.onToggle = [this](bool) { act("transport.follow"); };
    zoomOut_.id = "arrange.zoom_out";
    zoomOut_.onClick = [this] { if (onZoom) onZoom(1.0 / 1.5); };
    zoomIn_.id = "arrange.zoom_in";
    zoomIn_.onClick = [this] { if (onZoom) onZoom(1.5); };
    zoom_.id = "arrange.zoom";
    zoom_.showsBubble = false;
    zoom_.onChange = [this](double v) {
        if (v <= 0.0) {                                 // also after a double click
            act("view.zoom_all");
            return;
        }
        // In equal steps for the eye
        const Range range = zoomRange();
        const double wanted = range.widest * std::pow(range.closest / range.widest, v), now = stage_.axis.width() / stage_.axis.targetSpan() * static_cast<double>(kTicksPerBeat);
        if (onZoom) onZoom(wanted / now);
    };
    keysChanged_ = shortcuts(context).changed.connect([this] {
        hasTips_ = false;
        requestFrame();
    });
}

Toolbar::Range Toolbar::zoomRange() const {
    constexpr double beat = static_cast<double>(kTicksPerBeat);
    const double closest = TimeAxis::kClosest * beat, song = std::max(128.0 * beat, static_cast<double>(stage_.index.end()) * 1.08);
    return {std::min(closest * 0.5, stage_.axis.width() / song * beat), closest};
}

float Toolbar::titleWidth() const { return compact_ ? 26.0f : 32.0f + ui.gfx.text.measure(gfx::fonts::title, ui.tr("Arrangement", "编曲")); }

void Toolbar::resized() {
    const float w = area().w, h = area().h;
    const int y = juce::roundToInt((h - 26.0f) / 2.0f);
    compact_ = w < 620.0f;
    float x = 8.0f + titleWidth() + 8.0f;
    const auto put = [&](juce::Component& c, float width) {
        c.setBounds(juce::roundToInt(x), y, juce::roundToInt(width), 26);
        x += width;
    };
    put(tools_, 158.0f);
    x += 8.0f;
    put(grid_, 104.0f);
    x += 6.0f;
    put(automation_, 28.0f);
    x += 2.0f;
    put(follow_, 28.0f);
    x += 10.0f;
    // The zoom at the right end, the map in between; both give way when the window is small.
    float right = w - 8.0f;
    const bool zooms = right - x > 60.0f, slides = right - x > 140.0f;
    zoomIn_.setVisible(zooms);
    zoomOut_.setVisible(zooms);
    zoom_.setVisible(slides);
    if (zooms) {
        zoomIn_.setBounds(juce::roundToInt(right - 24.0f), y + 1, 24, 24);
        right -= 26.0f;
        if (slides) {
            zoom_.setBounds(juce::roundToInt(right - 88.0f), y, 88, 26);
            right -= 90.0f;
        }
        zoomOut_.setBounds(juce::roundToInt(right - 24.0f), y + 1, 24, 24);
        right -= 34.0f;
    }
    const bool maps = right - x >= 90.0f;
    overview_.setVisible(maps);
    if (maps) overview_.setBounds(juce::roundToInt(x), y, juce::roundToInt(right - x), 26);
}

void Toolbar::showState() {
    const EditorState& e = ui.editor();
    for (int i = 0; i < static_cast<int>(std::size(kTools)); ++i)
        if (kTools[i].tool == e.arrangeTool) tools_.setIndex(i);
    follow_.setOn(e.followPlayhead);
    follow_.opacity = e.followPlayhead && stage_.followPaused && ui.engine().transport().playing ? 0.55f : 1.0f;

    const Track* t = stage_.index.track(e.track);
    automation_.setOn(t != nullptr && std::any_of(t->automation.begin(), t->automation.end(), [](const auto& l) { return l->visible; }));
    automation_.setEnabled(!stage_.index.song().tracks.empty());

    const std::string step = stage_.grid.name(ui.chinese);
    const Caption text = stage_.grid.isAdaptive() ? Caption("Auto " + step, "自动 " + step) : Caption(step);
    if (!(text == gridText_)) {
        gridText_ = text;
        grid_.setText(text);
    }
    grid_.iconTint = e.snap ? Tint(&Theme::accent) : Tint(&Theme::textFaint);
    grid_.icon = e.snap ? "magnet-straight.fill" : "magnet-straight";

    const Range range = zoomRange();
    zoom_.setValue(std::clamp(std::log(static_cast<double>(stage_.axis.perBeat()) / range.widest) / std::log(range.closest / range.widest), 0.0, 1.0));
}

void Toolbar::writeTips() {
    Shortcuts& keys = shortcuts(ui);
    std::vector<Segmented::Item> items;
    for (const auto& t : kTools) items.push_back({t.id, t.icon, {}, {keys.tip(t.english, t.id), keys.tip(t.chinese, t.id)}});
    tools_.setItems(std::move(items));
    automation_.setTip({keys.tip("Show automation of the selected track", "track.automation"), keys.tip("显示选中轨道的自动化", "track.automation")});
    follow_.setTip({keys.tip("Follow the playhead", "transport.follow"), keys.tip("画面跟随播放头", "transport.follow")});
    zoomIn_.setTip({keys.tip("Zoom in", "view.zoom_in"), keys.tip("放大", "view.zoom_in")});
    zoomOut_.setTip({keys.tip("Zoom out", "view.zoom_out"), keys.tip("缩小", "view.zoom_out")});
    grid_.setTip({"Grid and snapping\nClick the magnet to switch snapping", "网格和吸附\n点磁铁开关吸附"});
    zoom_.hint = ui.tr("Zoom · Drag · Double-click shows everything", "缩放 · 拖动 · 双击看全部");
}

void Toolbar::tick(double) {
    if (chinese_ != ui.chinese || !hasTips_) {
        chinese_ = ui.chinese;
        hasTips_ = true;
        writeTips();
        resized();                                      // the title has another width
    }
    showState();
}

void Toolbar::draw(Canvas& c) {
    const Theme& t = theme();
    c.icon("stack", 10.0f, area().cy() - 8.0f, 16.0f, t.accent);
    if (!compact_) c.textIn(gfx::fonts::title, {33.0f, 0.0f, titleWidth(), area().h}, ui.tr("Arrangement", "编曲"), t.text);
}

}  // namespace bitlody::ui::arrange
