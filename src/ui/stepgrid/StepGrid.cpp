// The step grid: a MIDI clip as the channel rack of a drum machine. This file puts the parts together and gives them
// the keys, the menus and the drops of the panel. What a step is: StepPattern.h; what the parts share: StepModel.h.
#include "core/Diff.h"
#include "core/Music.h"
#include "devices/chip/ChipInstruments.h"
#include "engine/Engine.h"
#include "ui/Panels.h"
#include "ui/SongWatch.h"
#include "ui/controls/Indicators.h"
#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"
#include "ui/stepgrid/StepCells.h"
#include "ui/stepgrid/StepEuclid.h"
#include "ui/stepgrid/StepHeads.h"
#include "ui/stepgrid/StepLane.h"
#include "ui/stepgrid/StepModel.h"
#include "ui/stepgrid/StepQuantize.h"
#include "ui/stepgrid/StepRuler.h"
#include "ui/stepgrid/StepTools.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::stepgrid {

namespace {

constexpr int kRuler = 20, kLane = 62, kLaneGap = 8, kBottom = 8, kRight = 8;

class StepGrid final : public View, public ShortcutTarget, public DropTarget, public DockTools, public Locator {
public:
    explicit StepGrid(UiContext& context);
    ~StepGrid() override;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    std::string hintText() override { return {}; }
    bool keyPressed(const juce::KeyPress& key) override;
    void mouseDown(const juce::MouseEvent& e) override;

    std::function<void()> actionFor(const std::string& id) override;

    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override { heads_.showDrop(-1); }
    void drop(const DragItem& item, float x, float y) override;

    View* dockTools() override;
    std::optional<RectF> locate(TrackId track, ClipId clip, DeviceId device, bool scrollThere) override;

private:
    void takeSong(const DocumentChange& change, const ProjectDiff* diff);
    void showEmpty();
    void followPlayhead();
    void turn(int by);
    void zoom(int by);
    int rowAt(float x, float y) const;                          // -1: beside them; their number: below them
    int rowForSample(float x, float y) const;
    bool hasLane() const { return tools_.showsLane && getHeight() >= 200; }

    // ---- What keys and menus do
    std::vector<MenuItem> rowMenu(int row);
    std::vector<MenuItem> soundMenu(int pad);
    std::vector<MenuItem> laneMenu();
    void openRowMenu(int row, View& at, float x, float y);
    void editRow(const char* en, const char* zh, int row, const std::function<Result<void>(MidiContent&, int pitch)>& fn);
    void renameRow(int row);
    void rotate(int by);
    void quantize();
    void paste();
    void duplicateSelection();
    void deleteSelection();
    void loadSample(int pad, const std::string& sample, const std::string& name);
    std::uint32_t nextSeed() { return seed_ = seed_ * 1664525u + 1013904223u; }

    StepModel model_{ui};
    Scroller scroll_;
    StepTools tools_{ui, model_};
    StepPages pages_{ui, model_};
    StepRuler ruler_{ui, model_};
    StepHeads heads_{ui, model_, scroll_};
    StepCells cells_{ui, model_, scroll_};
    StepLane lane_{ui, model_};
    Segmented laneValue_;
    ScrollBar bar_{ui, scroll_, true};
    std::unique_ptr<EmptyState> empty_;
    StepModel::Content emptyFor_ = StepModel::Content::pattern;
    std::uint64_t changes_ = 0, rowsRevision_ = 0;              // of the model, as last seen
    ClipId clip_;
    bool docked_ = false, chinese_ = true, waits_ = false;      // waits_: the user turned the page, the playhead has to come back first
    bool laneIcons_ = false;
    int zoom_ = 0;
    std::uint32_t seed_ = 20240501u;
    std::vector<Note> copiedRow_;
    Connection song_;
};

// What the lane can show. Beside the narrow heads of melodic patterns there is only room for icons.
std::vector<Segmented::Item> laneItems(bool icons) {
    std::vector<Segmented::Item> items = {{"velocity", {}, {"Vel", "力度"}, {"Velocity", "力度"}}, {"chance", {}, {"Prob", "概率"}, {"How often a step plays", "这一步触发的概率"}}, {"repeats", {}, {"Rep", "连击"}, {"Repeats within the step", "一步里重复几次"}}};
    if (!icons) return items;
    static constexpr const char* kIcons[] = {"equalizer", "dice-five", "repeat"};
    for (std::size_t i = 0; i < items.size(); ++i) {
        items[i].icon = kIcons[i];
        items[i].text = {};
    }
    return items;
}

StepGrid::StepGrid(UiContext& context) : View(context), laneValue_(context, laneItems(false)) {
    id = "step_grid";
    setWantsKeyboardFocus(true);
    laneValue_.id = "steps.lane.value";
    laneValue_.focusable = false;
    laneValue_.onChange = [this](int index) {
        model_.lane = static_cast<steps::Value>(index);
        requestFrame();
    };
    tools_.onLane = [this] { resized(); };
    pages_.onChoose = [this](int page) { turn(page - model_.pager.page()); };
    cells_.onTurn = [this](int by) { turn(by); };
    cells_.onZoom = [this](int by) { zoom(by); };
    lane_.onMenu = [this](float x, float y) { if (ui.overlay != nullptr) ui.overlay->showContextMenu(laneMenu(), lane_, x, y); };
    heads_.onMenu = [this](int row, View& at, float x, float y) { openRowMenu(row, at, x, y); };
    heads_.onRename = [this](int row) { renameRow(row); };
    for (View* v : {static_cast<View*>(&heads_), static_cast<View*>(&cells_), static_cast<View*>(&ruler_), static_cast<View*>(&pages_), static_cast<View*>(&lane_), static_cast<View*>(&laneValue_), static_cast<View*>(&tools_), static_cast<View*>(&bar_)})
        addAndMakeVisible(v);
    song_ = ui.watch->songChanged.connect([this](const DocumentChange& change, const ProjectDiff* diff) { takeSong(change, diff); });
}

StepGrid::~StepGrid() {
    if (ui.overlay != nullptr && ui.overlay->isOpenFor(*this)) ui.overlay->close();
}

View* StepGrid::dockTools() {
    if (!std::exchange(docked_, true)) resized();
    return &tools_;
}

std::optional<RectF> StepGrid::locate(TrackId, ClipId clip, DeviceId device, bool) {
    if (device || !clip || !model_.clip() || clip != model_.clip()->id) return std::nullopt;
    const RectF cells = cells_.areaIn(*this);
    return RectF{cells.x, cells.y, std::min(cells.w, model_.pager.width() + 2.0f * StepCells::kPad), std::min(cells.h, static_cast<float>(model_.rows().count() * cells_.rowHeight))};
}

// --------------------------------------------------------------------------------------------- layout
void StepGrid::resized() {
    if (getWidth() <= 0 || getHeight() <= 0) return;
    auto r = getLocalBounds();
    if (!docked_) tools_.setBounds(r.removeFromTop(metrics::dockTabs));
    const bool pattern = model_.content() == StepModel::Content::pattern;
    for (View* v : {static_cast<View*>(&heads_), static_cast<View*>(&cells_), static_cast<View*>(&ruler_), static_cast<View*>(&pages_), static_cast<View*>(&bar_)}) v->setVisible(pattern);
    lane_.setVisible(pattern && hasLane());
    laneValue_.setVisible(pattern && hasLane());
    if (empty_) empty_->setBounds(r);
    if (!pattern) return;

    const int headWidth = StepHeads::widthFor(model_.rows(), getWidth());
    r.removeFromRight(kRight);
    auto top = r.removeFromTop(kRuler);
    pages_.setBounds(top.removeFromLeft(headWidth));
    ruler_.setBounds(top);
    r.removeFromBottom(kBottom);
    if (hasLane()) {
        auto lane = r.removeFromBottom(kLane);
        r.removeFromBottom(kLaneGap);
        const auto left = lane.removeFromLeft(headWidth);
        if (const bool icons = headWidth < 150; icons != laneIcons_) {
            laneIcons_ = icons;
            laneValue_.setItems(laneItems(icons));
        }
        laneValue_.setBounds(left.withTrimmedLeft(10).withTrimmedRight(8).withSizeKeepingCentre(std::max(40, left.getWidth() - 18), 24));
        lane_.setBounds(lane);
    }
    // Whole rows, so that nothing is cut off: as high as the reference when there is room, lower when there are many.
    const int count = std::max(1, model_.rows().count()), best = model_.rows().kind == StepRows::Kind::melodic ? 30 : 40, least = model_.rows().kind == StepRows::Kind::melodic ? 24 : 32;
    const int visible = std::max(1, r.getHeight() / least);
    const int height = count * best <= r.getHeight() ? best : std::max(least, r.getHeight() / std::min(visible, count));
    r.setHeight(std::min(r.getHeight(), visible * height));
    cells_.rowHeight = heads_.rowHeight = height;
    scroll_.setExtent(count * height, r.getHeight());
    heads_.setBounds(r.removeFromLeft(headWidth));
    heads_.rebuild();
    bar_.setBounds(getWidth() - ScrollBar::kThickness, r.getY(), ScrollBar::kThickness, r.getHeight());
    cells_.setBounds(r);
    model_.pager.lay(model_.layout().columns(), model_.columnsPerBar(), static_cast<float>(cells_.getWidth()) - 2.0f * StepCells::kPad, zoom_);
    requestFrame();
}

void StepGrid::draw(Canvas& c) {
    if (docked_) {
        c.rect({0.0f, 0.0f, area().w, area().h - theme().panelRadius}, theme().panel);
        gfx::BoxStyle foot;
        foot.fill = theme().panel;
        foot.radius = theme().panelRadius;
        foot.corners = gfx::bottomCorners;
        c.box({0.0f, area().h - 2.0f * theme().panelRadius, area().w, 2.0f * theme().panelRadius}, foot);
    } else {
        c.box(area(), theme().panel, theme().panelRadius);
    }
}

// What stands here while there is no pattern, and what to do about it.
void StepGrid::showEmpty() {
    const auto content = model_.content();
    if (content == emptyFor_ && chinese_ == ui.chinese) return;
    emptyFor_ = content;
    empty_.reset();
    UiContext* u = &ui;
    if (content == StepModel::Content::pattern) return;
    if (content == StepModel::Content::audio) {
        empty_ = std::make_unique<EmptyState>(ui, "waveform", Caption{"This clip is audio", "这是一个音频片段"}, Caption{"Steps belong to MIDI clips. Its transients can be sliced in the audio editor.", "步进格用于 MIDI 片段；可以在音频编辑器里按瞬态切片。"});
        empty_->setAction({"Open the audio editor", "打开音频编辑器"}, "waveform", [u] { u->run("ui_show", {{"panel", "audio_clip"}}); });
    } else if (content == StepModel::Content::emptyTrack) {
        empty_ = std::make_unique<EmptyState>(ui, "grid-four", Caption{"No pattern on this track yet", "这条轨道还没有图案"}, Caption{"A pattern is a MIDI clip: draw steps here and place it in the arrangement.", "图案就是一个 MIDI 片段：在这里点格子，在编曲里摆放它。"});
        empty_->setAction({"New pattern", "新建图案"}, "plus", [this] { if (model_.track()) StepTools::newPattern(ui, model_.track()->id); });
    } else {
        empty_ = std::make_unique<EmptyState>(ui, "drum", Caption{"Pick a MIDI clip to see its steps", "选一个 MIDI 片段，就能看到它的步进格"}, Caption{"Or start with a drum kit and an empty pattern.", "也可以从一套鼓和一个空图案开始。"});
        empty_->setAction({"New drum track", "新建鼓轨"}, "drum.fill", [u] {
            const auto made = u->ask("track_add", {{"type", "instrument"}, {"sound", "drums"}, {"name", u->tr("Drums", "鼓组")}});
            if (!made) return;
            if (const auto id = TrackId::parse(made->data.value("track", std::string()))) StepTools::newPattern(*u, *id);
        });
    }
    empty_->id = "steps.empty";
    addAndMakeVisible(*empty_);
    resized();
}

void StepGrid::tick(double dt) {
    model_.refresh();
    const bool changed = std::exchange(changes_, model_.changes()) != model_.changes();        // also by what refreshed it in between
    const ClipId shown = model_.clip() ? model_.clip()->id : ClipId{};
    const bool language = chinese_ != ui.chinese;
    if (shown != clip_) {
        clip_ = shown;
        cells_.clearEffects();
        cells_.cursor = {0, 0};
        cells_.showsCursor = false;
        waits_ = false;
        model_.pager.go(0, false);
    }
    // Rows are views of their own: they stay as long as one of them is held by the mouse.
    const bool held = ui.pressed != nullptr && heads_.isParentOf(ui.pressed), rows = rowsRevision_ != model_.rowsRevision();
    if (changed || language) showEmpty();
    if (!held && (rows || language || model_.pager.columns() != model_.layout().columns() || cells_.isVisible() != (model_.content() == StepModel::Content::pattern))) {
        rowsRevision_ = model_.rowsRevision();
        resized();
        if (rows && shown) scroll_.reveal(model_.row * cells_.rowHeight, (model_.row + 1) * cells_.rowHeight, 0.0, false);
    }
    if (changed || language) tools_.refresh();
    chinese_ = ui.chinese;
    if (scroll_.step(dt)) {
        bar_.wake();
        requestFrame();
    }
    if (ui.reducedMotion) model_.pager.finish();
    if (model_.pager.step(dt)) requestFrame();
    followPlayhead();
    model_.tickAudition();
}

// Effects for what has just happened to the pattern, whoever did it.
void StepGrid::takeSong(const DocumentChange& change, const ProjectDiff* diff) {
    if (change.kind == DocumentChange::Kind::edit && model_.gesture.isOpen() && !model_.gesture.isApplying()) {
        cells_.letGo();                                         // or Esc would take back what the other one did, too
        lane_.letGo();
    }
    const StepLayout before = model_.layout();
    const ClipId was = model_.clip() ? model_.clip()->id : ClipId{};
    model_.refresh();
    if (!model_.clip() || model_.clip()->id != was) {
        cells_.letGo();
        lane_.letGo();
    }
    if (!diff) {
        cells_.clearEffects();
        return;
    }
    if (!was || !model_.clip() || model_.clip()->id != was || !isShowing()) return;
    for (const auto& n : diff->notes)
        if (n.clip == was) cells_.showChanges(n, before, change.kind != DocumentChange::Kind::edit);
}

// --------------------------------------------------------------------------------------------- pages
void StepGrid::turn(int by) {
    const int page = std::clamp(model_.pager.page() + by, 0, model_.pager.pages() - 1);
    if (page == model_.pager.page()) return;
    model_.pager.go(page, !ui.reducedMotion);
    waits_ = true;
    requestFrame();
}

void StepGrid::zoom(int by) {
    const int column = model_.pager.page() * model_.pager.perPage();
    zoom_ = std::clamp(zoom_ + by, 0, 3);
    model_.pager.lay(model_.layout().columns(), model_.columnsPerBar(), static_cast<float>(cells_.getWidth()) - 2.0f * StepCells::kPad, zoom_);
    model_.pager.go(model_.pager.pageOf(column), false);
    requestFrame();
}

void StepGrid::followPlayhead() {
    const auto at = model_.playing();
    if (!at) {
        waits_ = false;
        return;
    }
    if (!ui.editor().followPlayhead || model_.pager.pages() < 2 || cells_.isMouseButtonDown() || lane_.isMouseButtonDown()) return;
    // A little early, so that the first step of the next page is there when it sounds.
    const int page = model_.pager.pageOf(static_cast<int>(std::min(*at + 0.4, static_cast<double>(model_.pager.columns() - 1))));
    if (page == model_.pager.page()) {
        waits_ = false;
        return;
    }
    if (waits_) return;
    model_.pager.go(page, !ui.reducedMotion);
    requestFrame();
}

// ---------------------------------------------------------------------------------------------- keys
bool StepGrid::keyPressed(const juce::KeyPress& key) {
    using K = juce::KeyPress;
    const auto mods = key.getModifiers();
    if (key.isKeyCode(K::escapeKey) && (cells_.cancelDrag() || lane_.cancelDrag())) return true;
    if (model_.clip() && !mods.isCommandDown() && !mods.isCtrlDown()) {
        const bool up = key.isKeyCode(K::upKey), down = key.isKeyCode(K::downKey), left = key.isKeyCode(K::leftKey), right = key.isKeyCode(K::rightKey);
        if (mods.isAltDown() && (up || down)) {
            cells_.changeVelocity({cells_.cursor.row, cells_.cursor.column}, (up ? 1 : -1) * (mods.isShiftDown() ? 1 : 5));
            return true;
        }
        if (!mods.isAltDown() && (up || down || left || right)) {
            const int by = mods.isShiftDown() ? 4 : 1;         // with Shift from beat to beat
            cells_.moveCursor(down - up, (right - left) * by);
            return true;
        }
        if (key.isKeyCode(K::returnKey) && !mods.isAnyModifierKeyDown()) {
            if (cells_.showsCursor) cells_.toggle(cells_.cursor);
            else cells_.moveCursor(0, 0);
            return true;
        }
        if (key.isKeyCode(K::pageUpKey) || key.isKeyCode(K::pageDownKey)) {
            turn(key.isKeyCode(K::pageDownKey) ? 1 : -1);
            return true;
        }
    }
    return runShortcut(ui, key, scope::steps | (ui.watch->proposal() ? static_cast<unsigned>(scope::proposal) : 0u));
}

std::function<void()> StepGrid::actionFor(const std::string& action) {
    if (!model_.clip()) return {};
    const bool selected = model_.hasSelection();
    if (action == "edit.quantize") return [this] { quantize(); };
    if (action == "edit.quantize_options" && ui.overlay != nullptr) return [this] {
        const RectF cells = cells_.areaIn(*this);
        ui.overlay->showPopup(std::make_unique<StepQuantize>(*this, model_), *this, {cells.x + 40.0f, cells.y, 60.0f, 4.0f});
    };
    if (action == "note.rotate_left") return [this] { rotate(-1); };
    if (action == "note.rotate_right") return [this] { rotate(1); };
    if (action == "edit.select_all") return [this] {
        std::vector<NoteId> notes;
        for (int row = 0; row < model_.rows().count(); ++row)
            for (const auto& s : model_.table().row(row)) model_.addNotesOf(s, notes);
        model_.select(std::move(notes));
    };
    if (action == "edit.select_none" && selected) return [this] { model_.select({}); };
    if (action == "edit.delete" && (selected || (cells_.showsCursor && model_.table().find(cells_.cursor.row, cells_.cursor.column)))) return [this] { deleteSelection(); };
    if (action == "edit.copy" && selected) return [this] { ui.run("edit_copy", {{"what", "notes"}}); };
    if (action == "edit.cut" && selected) return [this] { ui.run("edit_cut", {{"what", "notes"}}); };
    if (action == "edit.paste") return [this] { paste(); };
    if (action == "edit.duplicate" && selected) return [this] { duplicateSelection(); };
    if (action == "edit.rename") return [this] { renameClip(ui, model_.clip()->id); };
    if (action == "grid.adaptive") return [this] { model_.setSize({}); };
    if (action == "grid.triplets") return [this] {
        const auto& now = model_.size();
        const std::string id = now.id;
        model_.setSize(now.triplet ? id.substr(0, id.size() - 1) : id + "t");
    };
    if (action.rfind("grid.", 0) == 0)
        for (const auto& s : stepSizes())
            if (action == std::string("grid.") + s.id) return [this, id = s.id] { model_.setSize(id); };
    if (action == "menu.context") return [this] {
        const RectF row = heads_.areaIn(*this);
        openRowMenu(model_.row, *this, row.x + 90.0f, row.y + static_cast<float>((model_.row + 1) * cells_.rowHeight) - static_cast<float>(scroll_.position()));
    };
    return {};
}

void StepGrid::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    takeFocus();
    View::mouseDown(e);
}

// --------------------------------------------------------------------------------------------- edits
void StepGrid::editRow(const char* en, const char* zh, int row, const std::function<Result<void>(MidiContent&, int)>& fn) {
    if (!model_.clip() || row < 0 || row >= model_.rows().count()) return;
    const int pitch = model_.rows()[row].pitch;
    model_.editNow(std::string(ui.tr(en, zh)) + " \xC2\xB7 " + model_.rows()[row].name, [&](MidiContent& m) { return fn(m, pitch); });
}

void StepGrid::rotate(int by) {
    const StepLayout layout = model_.layout();
    const std::vector<NoteId> selected = ui.editor().notes;
    model_.editNow(by < 0 ? ui.tr("Rotate left", "整体左移一步") : ui.tr("Rotate right", "整体右移一步"), [&](MidiContent& m) -> Result<void> {
        if (selected.empty()) return steps::rotate(m, layout, -1, by);
        for (auto& n : m.notes)
            if (std::find(selected.begin(), selected.end(), n.id) != selected.end() && layout.columnOf(n.start) >= 0)
                n.start = layout.origin + floorMod(n.start - layout.origin + layout.step * by, layout.span);
        return {};
    });
}

// Puts every note on the line of its step, or only the selected ones.
void StepGrid::quantize() {
    const StepLayout layout = model_.layout();
    const std::vector<NoteId> selected = ui.editor().notes;
    model_.editNow(ui.tr("Quantize", "量化"), [&](MidiContent& m) -> Result<void> {
        edit::Quantize q;
        q.grid = layout.step;
        q.origin = layout.origin;
        std::vector<NoteId> which = selected;
        if (which.empty())
            for (const auto& n : m.notes)
                if (layout.columnOf(n.start) >= 0) which.push_back(n.id);
        return which.empty() ? Result<void>() : edit::quantizeNotes(m, which, q);
    });
}

void StepGrid::deleteSelection() {
    if (!model_.hasSelection()) {
        if (model_.table().find(cells_.cursor.row, cells_.cursor.column)) cells_.toggle(cells_.cursor);
        return;
    }
    const std::vector<NoteId> selected = ui.editor().notes;
    model_.editNow(ui.tr("Delete steps", "删除步进格"), [&](MidiContent& m) { return edit::removeNotes(m, selected); });
    model_.select({});
}

// The notes come from the clipboard that all editors share. Without a cursor to paste at they go to the same steps that
// they were taken from, which is how a figure gets from one pattern into another.
void StepGrid::paste() {
    const StepLayout layout = model_.layout();
    const ClipId clip = model_.clip()->id;
    if (ui.editor().clip != clip) model_.openClip(clip);        // it was only suggested so far
    Json where = {{"what", "notes"}};
    if (cells_.showsCursor) {
        const Clip& c = *model_.clip();
        Tick at = c.start + layout.startOf(cells_.cursor.column) - (c.loop && c.loopLength > 0 ? floorMod(c.offset, c.loopLength) : c.offset);
        if (at < c.start) at += layout.span;                    // the first time of a loop may be cut off
        where["at"] = barBeat(ui.project(), at);
    } else {
        where["in_place"] = true;
    }
    ui.doc().beginGroup(EditInfo(ui.tr("Paste steps", "粘贴步进格")));
    const auto revision = ui.doc().revision();
    const bool ran = ui.run("edit_paste", std::move(where)), pasted = ran && ui.doc().revision() != revision;
    // A step has room for one of them: what was there before gives way, and what would lie outside is not kept.
    if (pasted) {
        const std::vector<NoteId> fresh = ui.editor().notes;
        ui.edit(ui.tr("Paste steps", "粘贴步进格"), {}, [&](Project& p) {
            (void)edit::editNotes(p, clip, [&](MidiContent& m) -> Result<void> {
                std::vector<std::pair<int, int>> taken;         // pitch, column
                const auto isFresh = [&](const Note& n) { return std::find(fresh.begin(), fresh.end(), n.id) != fresh.end(); };
                for (const auto& n : m.notes)
                    if (isFresh(n)) taken.emplace_back(n.pitch, layout.columnOf(n.start));
                std::erase_if(m.notes, [&](const Note& n) {
                    const int column = layout.columnOf(n.start);
                    if (isFresh(n)) return column < 0;
                    return column >= 0 && std::find(taken.begin(), taken.end(), std::pair<int, int>(n.pitch, column)) != taken.end();
                });
                return {};
            }).ok();
        });
    }
    ui.doc().endGroup();
    // Something else was copied: it goes where it belongs.
    if (ran && !pasted) ui.run("edit_paste", {{"what", "clips"}});
    model_.refresh();
}

// The selected steps once more, behind themselves.
void StepGrid::duplicateSelection() {
    const StepLayout layout = model_.layout();
    std::vector<Note> notes;
    int first = layout.columns(), last = 0;
    for (const auto& n : model_.clip()->midi->notes) {
        const int column = layout.columnOf(n.start);
        if (!ui.editor().isSelected(n.id) || column < 0) continue;
        first = std::min(first, column);
        last = std::max(last, column);
        notes.push_back(n);
    }
    if (notes.empty()) return;
    // By whole beats if it is about one or more, otherwise by what was selected.
    const int perBeat = static_cast<int>(std::max<Tick>(1, kTicksPerBeat / layout.step)), length = last - first + 1, by = length >= perBeat ? (length + perBeat - 1) / perBeat * perBeat : length;
    std::vector<NoteId> placed;
    const ClipId clip = model_.clip()->id;
    ui.edit(ui.tr("Duplicate steps", "重复步进格"), {}, [&](Project& p) {
        std::vector<Note> copies;
        for (Note n : notes) {
            n.start += layout.step * by;
            if (layout.columnOf(n.start) < 0) continue;
            n.id = p.makeId<NoteId>();
            placed.push_back(n.id);
            copies.push_back(n);
        }
        (void)edit::editNotes(p, clip, [&](MidiContent& m) -> Result<void> {
            std::erase_if(m.notes, [&](const Note& n) { return std::any_of(copies.begin(), copies.end(), [&](const Note& o) { return o.pitch == n.pitch && layout.columnOf(o.start) == layout.columnOf(n.start); }); });
            m.notes.insert(m.notes.end(), copies.begin(), copies.end());
            return {};
        }).ok();
    });
    model_.refresh();
    if (!placed.empty()) model_.select(std::move(placed));
}

void StepGrid::renameRow(int row) {
    if (ui.overlay == nullptr || row < 0 || row >= model_.rows().count() || model_.rows()[row].pad < 0) return;
    UiContext* u = &ui;
    const int pad = model_.rows()[row].pad;
    const DeviceId drums = model_.rows().device;
    ui.overlay->askText(ui.tr("Name of the pad", "鼓垫名称"), ui.shown(model_.rows()[row].name), [u, pad, drums](std::string name) {
        u->edit(u->tr("Rename pad", "鼓垫改名"), {}, [&](Project& p) { setPad(p, drums, pad, "name", name); });
    });
}

// --------------------------------------------------------------------------------------------- menus
void StepGrid::openRowMenu(int row, View& at, float x, float y) {
    if (ui.overlay == nullptr || row < 0 || row >= model_.rows().count()) return;
    model_.row = row;
    ui.overlay->showContextMenu(rowMenu(row), at, x, y);
}

std::vector<MenuItem> StepGrid::rowMenu(int row) {
    const StepRow r = model_.rows()[row];
    const StepLayout layout = model_.layout();
    std::vector<MenuItem> items;
    std::vector<MenuItem> fills, dice;
    for (const int every : {1, 2, 3, 4, 8}) {
        const std::string text = every == 1 ? std::string(ui.tr("Every step", "每一步")) : ui.chinese ? "每 " + std::to_string(every) + " 步" : "Every " + std::to_string(every) + " steps";
        fills.push_back(item(text, {}, [this, row, layout, every] {
            const auto options = model_.newStep(row);
            editRow("Fill", "填充", row, [&](MidiContent& m, int pitch) { return steps::fillRow(m, layout, pitch, every, options); });
        }));
    }
    struct Density { const char *en, *zh; double value; };
    static constexpr Density kDensities[] = {{"Sparse", "稀疏", 0.2}, {"Medium", "适中", 0.4}, {"Dense", "密集", 0.65}};
    for (const auto& d : kDensities)
        dice.push_back(item(ui.tr(d.en, d.zh), {}, [this, row, layout, density = d.value] {
            const auto options = model_.newStep(row);
            const auto seed = nextSeed();
            editRow("Random steps", "随机步进", row, [&](MidiContent& m, int pitch) { return steps::randomise(m, layout, pitch, density, seed, options); });
        }));
    dice.push_back(MenuItem::line());
    dice.push_back(item(ui.tr("Only the velocities", "只随机力度"), {}, [this, row, layout] {
        const auto seed = nextSeed();
        editRow("Random velocities", "随机力度", row, [&](MidiContent& m, int pitch) { return steps::randomiseVelocity(m, layout, pitch, 24, seed); });
    }));
    items.push_back(submenu(ui.tr("Fill", "填充"), "steps", std::move(fills)));
    items.push_back(item(ui.tr("Euclidean rhythm...", "欧几里得节奏…"), "circle-notch", [this, row] {
        if (ui.overlay == nullptr || !model_.clip() || row >= model_.rows().count()) return;
        const RectF heads = heads_.areaIn(*this);
        ui.overlay->showPopup(std::make_unique<StepEuclid>(*this, model_, row), *this,
                              {heads.x + 90.0f, heads.y + static_cast<float>(row * cells_.rowHeight) - static_cast<float>(scroll_.position()), 100.0f, static_cast<float>(cells_.rowHeight)});
    }));
    items.push_back(submenu(ui.tr("Random", "随机"), "dice-five", std::move(dice)));
    items.push_back(item(ui.tr("One step earlier", "左移一步"), "arrow-left", [this, row, layout] { editRow("Rotate left", "左移一步", row, [&](MidiContent& m, int pitch) { return steps::rotate(m, layout, pitch, -1); }); }));
    items.push_back(item(ui.tr("One step later", "右移一步"), "arrow-right", [this, row, layout] { editRow("Rotate right", "右移一步", row, [&](MidiContent& m, int pitch) { return steps::rotate(m, layout, pitch, 1); }); }));
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Copy row", "复制这一行"), "copy", [this, layout, pitch = r.pitch] { if (model_.clip()) copiedRow_ = steps::copyRow(*model_.clip()->midi, layout, pitch); }));
    items.push_back(item(ui.tr("Paste into this row", "粘贴到这一行"), "clipboard", [this, row, layout] { editRow("Paste row", "粘贴一行", row, [&](MidiContent& m, int pitch) { return steps::pasteRow(m, layout, pitch, copiedRow_); }); }));
    items.back().enabled = !copiedRow_.empty();
    items.push_back(item(ui.tr("Clear row", "清空这一行"), "eraser", [this, row, layout] { editRow("Clear row", "清空一行", row, [&](MidiContent& m, int pitch) { return steps::clearRow(m, layout, pitch); }); }));
    items.back().enabled = !model_.table().row(row).empty();
    items.push_back(MenuItem::line());
    MenuItem mute = item(ui.tr("Mute", "静音"), "speaker-slash", [this, row] { model_.setRowMuted(row, !model_.isRowMuted(row)); });
    mute.checked = model_.isRowMuted(row);
    items.push_back(std::move(mute));
    MenuItem solo = item(ui.tr("Play alone", "独奏"), "headphones", [this, row] { model_.toggleSolo(row); });
    solo.checked = model_.isSolo(row);
    items.push_back(std::move(solo));
    if (r.pad >= 0) {
        items.push_back(MenuItem::line());
        items.push_back(item(ui.tr("Rename...", "改名…"), "pencil-simple", [this, row] { renameRow(row); }));
        items.push_back(submenu(ui.tr("Sound", "音色"), "waveform", soundMenu(r.pad)));
        items.push_back(item(ui.tr("Edit the sound", "编辑音色"), "sliders-horizontal", [this, track = model_.track()->id, drums = model_.rows().device] {
            selectTrack(ui, track);
            ui.editor().device = drums;
            ui.editor().notify();
            ui.run("ui_show", {{"panel", "devices"}});
        }));
    }
    if (ui.askAi) {
        items.push_back(MenuItem::line());
        items.push_back(item(ui.tr("Ask the AI...", "问 AI…"), "sparkle", [this, clip = model_.clip()->id, name = r.name] {
            ui.askAi({clip.str()}, ui.chinese ? "“" + name + "”这一行：" : "The \"" + name + "\" row: ");
        }));
    }
    return items;
}

// The sounds a pad can have: that of the kit, or any recording of the song.
std::vector<MenuItem> StepGrid::soundMenu(int pad) {
    std::vector<MenuItem> items;
    const DeviceId drums = model_.rows().device;
    const std::string now = drumPadSettings(*ui.project().findDevice(drums)->state)[static_cast<std::size_t>(pad)].sample;
    items.push_back(item(ui.tr("From the kit", "鼓组自带"), "drum", [this, pad, drums] {
        ui.edit(ui.tr("Remove sample", "移除采样"), {}, [&](Project& p) { setPad(p, drums, pad, "sample", ""); });
    }));
    items.back().checked = now.empty();
    items.push_back(MenuItem::line());
    for (const auto& m : ui.project().media) {
        items.push_back(item(m.name, {}, [this, pad, id = m.id.str(), name = m.name] { loadSample(pad, id, name); }));
        items.back().checked = now == m.id.str();
    }
    items.push_back(item(ui.tr("More in the browser: drag one onto the row", "更多在浏览器里：拖一个到这一行"), "folder-open", [this] { ui.run("ui_show", {{"panel", "browser"}}); }));
    return items;
}

std::vector<MenuItem> StepGrid::laneMenu() {
    std::vector<MenuItem> items;
    if (!model_.clip() || model_.rows().count() == 0) return items;
    const int row = model_.row, pitch = model_.rows()[row].pitch;
    const StepLayout layout = model_.layout();
    const auto kind = model_.lane;
    const auto shape = [this, layout, pitch, kind](std::string text, std::string icon, std::function<int(double along, int was)> value) {
        return item(text, std::move(icon), [this, layout, pitch, kind, text, value = std::move(value)] {
            std::vector<Step> list;
            if (const int at = model_.rows().find(pitch); at >= 0) list = model_.table().row(at);
            if (list.empty()) return;
            const double first = list.front().column, span = std::max(1.0, list.back().column - first);
            model_.editNow(text, [&](MidiContent& m) -> Result<void> {
                for (const auto& s : list)
                    if (auto r = steps::set(m, layout, pitch, s.column, kind, value((s.column - first) / span, steps::valueOf(s, kind))); !r) return r;
                return {};
            });
        });
    };
    items.push_back(shape(ui.tr("Reset all", "全部复位"), "arrow-counter-clockwise", [kind](double, int) { return steps::standard(kind); }));
    if (kind != steps::Value::repeats) {
        items.push_back(shape(ui.tr("Rising", "渐强"), "chart-line", [](double along, int) { return static_cast<int>(std::lround(45.0 + 75.0 * along)); }));
        items.push_back(shape(ui.tr("Falling", "渐弱"), "chart-line", [](double along, int) { return static_cast<int>(std::lround(120.0 - 75.0 * along)); }));
        items.push_back(shape(ui.tr("A little louder", "整体加强"), "plus", [](double, int was) { return was + 8; }));
        items.push_back(shape(ui.tr("A little softer", "整体减弱"), "minus", [](double, int was) { return std::max(1, was - 8); }));
    }
    return items;
}

// ---------------------------------------------------------------------------------------------- drops
int StepGrid::rowAt(float x, float y) const {
    if (!cells_.isVisible() || x < 0.0f || x > area().w) return -1;
    const float inside = y - static_cast<float>(cells_.getY());
    if (inside < 0.0f || inside >= static_cast<float>(cells_.getHeight())) return -1;
    const int row = static_cast<int>((static_cast<double>(inside) + scroll_.position()) / cells_.rowHeight);
    return row < model_.rows().count() ? row : model_.rows().count();
}

// The row whose pad gets a sample that is dropped here. Below all rows it is the last pad that nothing uses yet.
int StepGrid::rowForSample(float x, float y) const {
    const StepRows& rows = model_.rows();
    if (!model_.clip() || rows.kind != StepRows::Kind::drumMachine) return -1;
    const int row = rowAt(x, y);
    if (row < rows.count()) return row >= 0 && rows[row].pad >= 0 ? row : -1;
    const auto pads = drumPadSettings(*model_.song().findDevice(rows.device)->state);
    for (int i = rows.count() - 1; i >= 0; --i)
        if (rows[i].pad >= 0 && pads[static_cast<std::size_t>(rows[i].pad)].sample.empty() && model_.table().row(i).empty()) return i;
    return -1;
}

bool StepGrid::canDrop(const DragItem& item, float x, float y) {
    const int row = contentOf(item) == DragContent::audio ? rowForSample(x, y) : -1;
    heads_.showDrop(row);
    return row >= 0;
}

void StepGrid::drop(const DragItem& item, float x, float y) {
    const int row = rowForSample(x, y);
    heads_.showDrop(-1);
    if (row < 0) return;
    std::string sample = item.data.value("media", std::string()), name = item.label;
    if (sample.empty()) {
        sample = item.data.value("path", std::string());
        name = fromJuce(juce::File(toJuce(sample)).getFileNameWithoutExtension());
    }
    if (!sample.empty()) loadSample(model_.rows()[row].pad, sample, name);
}

// The pad plays this file from now on, and is called like it. sample: media id or path.
void StepGrid::loadSample(int pad, const std::string& sample, const std::string& name) {
    Json changes = Json::object();
    changes["pads"][drumPads()[static_cast<std::size_t>(pad)].id] = {{"sample", sample}, {"name", name}};
    if (!ui.run("device_set_state", {{"device", model_.rows().device.str()}, {"state", std::move(changes)}})) return;
    model_.refresh();
    for (int row = 0; row < model_.rows().count(); ++row)
        if (model_.rows()[row].pad == pad) {
            model_.row = row;
            model_.audition(row, 100);
        }
}

}  // namespace

}  // namespace bitlody::ui::stepgrid

namespace bitlody::ui {

std::unique_ptr<View> createStepGrid(UiContext& ui) { return std::make_unique<stepgrid::StepGrid>(ui); }

}  // namespace bitlody::ui
