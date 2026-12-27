#include "ui/pianoroll/RollToolbar.h"

#include "ui/overlay/Shortcuts.h"
#include "ui/pianoroll/Chords.h"
#include "ui/pianoroll/Gestures.h"
#include "ui/pianoroll/Lanes.h"
#include "ui/pianoroll/RollRuler.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace bitlody::ui::roll {

namespace {
constexpr int kTall = 26, kButton = kTall + 2;                  // controls in the row; buttons with just an icon
enum ToolIndex { kPencil, kBrush, kSelect, kErase, kSplit, kMute };
}  // namespace

// The magnet turns snapping on and off, the rest opens the menu, and Alt with the wheel makes the grid finer or coarser.
class RollToolbar::GridChip final : public Dropdown {
public:
    explicit GridChip(UiContext& context) : Dropdown(context, {}, -1) {}
    std::function<void()> onMagnet;
    std::function<void(int steps)> onStep;

    void mouseDown(const juce::MouseEvent& e) override {
        constexpr float kMagnet = 26.0f;
        if (e.mods.isPopupMenu() || mouseX(e) >= kMagnet) return Dropdown::mouseDown(e);
        if (!acceptPress(e)) return;
        sink(mouseX(e), mouseY(e));
        fire(onMagnet);
        rise();
    }
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override {
        if (!e.mods.isAltDown()) return Dropdown::mouseWheelMove(e, wheel);
        if (wheel.isInertial) return;
        if (const float n = wheelNotches(wheel); n != 0.0f) fire(onStep, n > 0.0f ? 1 : -1);
    }
};

RollToolbar::RollToolbar(UiContext& context, Roll& roll, RollMenus& menus, LaneStack& lanes, RollRuler& ruler) : View(context), roll_(roll), menus_(menus), lanes_(lanes), ruler_(ruler) {
    id = "roll.toolbar";
    const auto chip = [&](const char* name, std::function<std::vector<MenuItem>()> items) {
        auto d = std::make_unique<Dropdown>(ui, std::vector<Dropdown::Option>{}, -1);
        d->id = name;
        d->makeMenu = std::move(items);
        return d;
    };
    clip_ = chip("roll.clip", [this] { return clipMenuItems(); });
    clip_->flat = true;
    clip_->verbatim = true;
    scale_ = chip("roll.scale", [this] { return menus_.scale(); });
    scale_->icon = "music-notes";
    grid_ = std::make_unique<GridChip>(ui);
    grid_->id = "roll.grid";
    grid_->makeMenu = [this] { return menus_.grid(); };
    grid_->onMagnet = [this] { runShortcut(ui, "grid.snap"); };
    grid_->onStep = [this](int steps) { stepGrid(steps); };

    tools_ = std::make_unique<Segmented>(ui, std::vector<Segmented::Item>{{"draw", "pencil-simple", {}, {}}, {"paint", "paint-brush", {}, {}}, {"select", "cursor", {}, {}}, {"erase", "eraser", {}, {}}, {"split", "scissors", {}, {}}, {"mute", "speaker-x", {}, {}}});
    tools_->id = "roll.tools";
    tools_->onChange = [this](int index) {
        static constexpr Tool kTools[] = {Tool::draw, Tool::draw, Tool::select, Tool::erase, Tool::split, Tool::mute};
        roll_.brush = index == kBrush;
        ui.editor().rollTool = kTools[index];
        ui.editor().notify();
    };

    const auto menuButton = [&](const char* name, const char* icon, std::function<std::vector<MenuItem>(View&, RectF)> items) {
        auto b = std::make_unique<IconButton>(ui, icon, Caption(), Button::Look::flat);
        IconButton* const raw = b.get();
        b->id = name;
        b->fireOnPress = true;
        b->onClick = [this, raw, items = std::move(items)] {
            if (ui.overlay != nullptr) ui.overlay->showMenu(items(*raw, raw->area()), *raw, raw->area());
        };
        return b;
    };
    toolMenu_ = menuButton("roll.tool_menu", "pencil-simple", [this](View&, RectF) { return menus_.tools(); });
    toolMenu_->iconTint = &Theme::accent;
    transform_ = menuButton("roll.transform", "magic-wand", [this](View& owner, RectF anchor) { return menus_.transform(owner, anchor); });
    chords_ = menuButton("roll.chords", "piano-keys", [this](View&, RectF) { return menus_.chords(); });
    generate_ = menuButton("roll.generate", "music-notes-plus", [this](View&, RectF) { return menus_.generators(); });
    more_ = menuButton("roll.more", "dots-three", [this](View&, RectF) { return moreItems(); });

    audition_ = &toggle("roll.audition", "speaker-high", [this](bool on) { ui.editor().auditionNotes = on; });
    others_ = &toggle("roll.others", "eye", [this](bool on) { ui.editor().ghostNotes = on; });
    follow_ = &toggle("roll.follow", "arrow-line-down", [this](bool on) { ui.editor().followPlayhead = on; });
    bottom_ = &toggle("roll.lanes_toggle", "chart-line", [this](bool on) { lanes_.setOpen(on); });
    // Lit ones speak quietly, so that the tool stays what one sees first; the playhead has its own colour.
    audition_->tint = bottom_->tint = &Theme::text;
    follow_->tint = &Theme::play;

    proposal_ = std::make_unique<ProposalBar>(ui);
    addChildComponent(*proposal_);
    all_ = {toolMenu_.get(), clip_.get(), tools_.get(), grid_.get(), scale_.get(), transform_.get(), chords_.get(), generate_.get(), others_, audition_, bottom_, follow_, more_.get()};
    for (Control* c : all_) addChildComponent(*c);
    keysChanged_ = shortcuts(ui).changed.connect([this] {
        addTips();
        refresh();
    });
    addTips();
    refresh();
}

RollToolbar::~RollToolbar() = default;

IconButton& RollToolbar::toggle(const char* name, const char* icon, std::function<void(bool)> act) {
    auto b = std::make_unique<IconButton>(ui, icon, Caption(), Button::Look::flat);
    b->id = name;
    b->toggles = true;
    b->fireOnPress = true;
    b->onToggle = [this, act = std::move(act)](bool on) {
        act(on);
        ui.editor().notify();
    };
    toggles_.push_back(std::move(b));
    return *toggles_.back();
}

void RollToolbar::addTips() {
    const auto& keys = shortcuts(ui);
    const auto tip = [&](const char* en, const char* zh, const char* shortcut) { return Caption{keys.tip(en, shortcut), keys.tip(zh, shortcut)}; };
    tools_->setItems({
        {"draw", "pencil-simple", {}, tip("Pencil: click adds, right-click deletes", "画笔：点击添加，右键删除", "tool.draw")},
        {"paint", "paint-brush", {}, tip("Brush: a note in every grid cell", "刷子：经过的每一格都放音符", "tool.paint")},
        {"select", "cursor", {}, tip("Select", "选择", "tool.select")},
        {"erase", "eraser", {}, tip("Eraser", "橡皮", "tool.erase")},
        {"split", "scissors", {}, tip("Scissors: click or draw a line", "剪刀：点击或划一条线", "tool.split")},
        {"mute", "speaker-x", {}, tip("Mute", "静音", "tool.mute")},
    });
    toolMenu_->setTip({"Tool", "工具"});
    const std::string wheel = modNames().alt;
    grid_->setTip({"Grid and snapping\nThe magnet turns snapping on and off, " + wheel + "+wheel changes the step", "网格与吸附\n点磁铁开关吸附，" + wheel + "+滚轮改变粗细"});
    scale_->setTip({"Key and scale of the song", "歌曲的调与音阶"});
    transform_->setTip({"Transform notes: quantize, strum...", "变换音符：量化、扫弦…"});
    chords_->setTip({"Chords for the pencil", "用画笔放和弦"});
    generate_->setTip({"Generate chords, bass, drums...", "生成和弦、贝斯、鼓点…"});
    more_->setTip({"More", "更多"});
    audition_->setTip({"Hear notes while drawing", "画音符时试听"});
    others_->setTip(tip("Show ghost notes from unselected clips", "显示未选片段的幽灵音符", "roll.ghost_notes"));
    follow_->setTip(tip("Follow the playhead", "画面跟随播放头", "transport.follow"));
    bottom_->setTip({"Velocity and controllers", "力度与控制器"});
}

void RollToolbar::stepGrid(int steps) {
    // From the adaptive grid it goes on from the step that is seen right now.
    int at = 0;
    for (int i = 0; i < static_cast<int>(Grid::kValues.size()); ++i)
        if (Grid::kValues[static_cast<std::size_t>(i)].ticks == roll_.grid.straight()) at = i;
    ui.editor().grid = Grid::kValues[static_cast<std::size_t>(std::clamp(at + steps, 0, static_cast<int>(Grid::kValues.size()) - 1))].ticks;
    ui.editor().notify();
}

// ------------------------------------------------------------------------------------------ menus
std::vector<MenuItem> RollToolbar::clipMenuItems() {
    std::vector<MenuItem> items;
    if (roll_.track() == nullptr) return items;
    if (roll_.multiClip()) {
        const juce::Component::SafePointer<RollToolbar> self(this);
        // Keep the number before the names and the position on the right. Both stay visible
        // when clips share a name or a long track name has to be cut short.
        for (const auto& part : roll_.participants()) {
            const auto& track = *part.track;
            const auto& clip = *part.clip;
            std::string name = std::to_string(items.size() + 1) + "   " + track.name;
            if (!clip.name.empty() && clip.name != track.name) name += " · " + clip.name;
            MenuItem m = item(std::move(name), {}, [self, id = clip.id] {
                if (self != nullptr) self->roll_.switchClip(id);
            });
            m.verbatim = true;
            m.checked = clip.id == roll_.clipId();
            m.swatch = theme().track(track.color).base;
            if (m.checked) m.shortcut = ui.label("roll.write") + "  ";
            m.shortcut += roll_.tempo().format(clip.start, clip.start % kTicks16th != 0);
            items.push_back(std::move(m));
        }
        items.push_back(MenuItem::line());
        items.push_back(commandItem(ui, "ui_select", {{"clips", Json::array({roll_.clipId().str()})}}, "piano-roll", ui.label("roll.exit")));
        items.push_back(submenu(ui.label("roll.clips"), "stack", clipMenu(ui, roll_.clipId())));
        return items;
    }
    if (roll_.clip() != nullptr) items = clipMenu(ui, roll_.clipId());
    std::vector<MenuItem> others;
    for (const auto& c : roll_.track()->clips) {
        if (c->type != ClipType::midi) continue;
        MenuItem m = item((c->name.empty() ? roll_.track()->name : c->name) + "   " + std::to_string(roll_.tempo().barIndexAt(c->start) + 1), {}, [this, clip = c->id] { ui.run("ui_select", {{"clip", clip.str()}}); });
        m.verbatim = true;
        m.checked = c->id == roll_.clipId();
        m.swatch = theme().track(c->color >= 0 ? c->color : roll_.track()->color).base;
        others.push_back(std::move(m));
        if (others.size() >= 40) break;
    }
    items.insert(items.begin(), MenuItem::line());
    items.insert(items.begin(), submenu(ui.tr("Other clips of this track", "这条轨道的其他片段"), "stack", std::move(others)));
    return items;
}

MenuItem RollToolbar::chordNames() {
    MenuItem m = item(ui.tr("Chord names above the notes", "在音符上方显示和弦名"), "text-t", [this] {
        ruler_.setChords(!ruler_.wantsChords());
        if (onLayout) onLayout();
    });
    m.checked = ruler_.wantsChords();
    m.enabled = !roll_.isDrums() || roll_.multiClip();
    return m;
}

std::vector<MenuItem> RollToolbar::moreItems() {
    std::vector<MenuItem> items;
    const auto isHidden = [&](const Control* c) { return std::find(hidden_.begin(), hidden_.end(), c) != hidden_.end(); };
    const auto lit = [](MenuItem m, bool on) {
        m.checked = on;
        return m;
    };
    if (isHidden(clip_.get())) items.push_back(submenu(roll_.multiClip() ? ui.label("roll.choose") : ui.tr("Clip", "片段"), "stack", clipMenuItems()));
    if (isHidden(grid_.get())) items.push_back(submenu(ui.tr("Grid", "网格"), "magnet-straight", menus_.grid()));
    if (isHidden(scale_.get())) items.push_back(submenu(ui.tr("Key and scale", "调与音阶"), "music-notes", menus_.scale()));
    if (isHidden(transform_.get())) items.push_back(submenu(ui.tr("Transform", "变换"), "magic-wand", menus_.transform(*more_, more_->area())));
    if (isHidden(chords_.get())) items.push_back(submenu(ui.tr("Chords for the pencil", "用画笔放和弦"), "piano-keys", menus_.chords()));
    if (isHidden(generate_.get())) items.push_back(submenu(ui.tr("Generate", "生成"), "music-notes-plus", menus_.generators()));
    if (!items.empty()) items.push_back(MenuItem::line());

    const EditorState& e = ui.editor();
    items.push_back(lit(menus_.mine("roll.ghost_notes", "eye"), e.ghostNotes));
    if (roll_.multiClip()) items.back().text = ui.label("roll.ghost");
    items.push_back(lit(item(ui.tr("Hear notes while drawing", "画音符时试听"), "speaker-high", [this] {
        ui.editor().auditionNotes = !ui.editor().auditionNotes;
        ui.editor().notify();
    }), e.auditionNotes));
    items.push_back(lit(shortcutItem(ui, "transport.follow", "arrow-line-down"), e.followPlayhead));
    items.push_back(lit(item(ui.tr("Velocity and controllers", "力度与控制器"), "chart-line", [this] { lanes_.setOpen(!lanes_.isOpen()); }), lanes_.isOpen()));
    items.push_back(chordNames());
    items.push_back(MenuItem::line());
    items.push_back(submenu(ui.tr("Lanes below", "下方的数据栏"), "sliders-horizontal", lanes_.menu(nullptr)));
    items.push_back(menus_.mine("view.zoom_selection", "magnifying-glass-plus"));
    items.push_back(menus_.mine("view.zoom_all", "arrows-out-simple"));
    return items;
}

// ----------------------------------------------------------------------------------------- layout
int RollToolbar::chipWidth(const std::string& text, int least, int most) const {
    constexpr int kAround = 48;                                 // icon, caret and the edges of a Dropdown
    return std::clamp(static_cast<int>(std::ceil(ui.gfx.text.measure(gfx::fonts::small, text))) + kAround, least, most);
}

std::string RollToolbar::gridText() const { return (ui.editor().grid == 0 ? ui.tr("Auto ", "自动 ") : std::string()) + roll_.grid.name(ui.chinese); }

void RollToolbar::refresh() {
    const EditorState& e = ui.editor();
    if (const Clip* clip = roll_.clip()) {
        clip_->flat = !roll_.multiClip();
        clip_->iconTint = Tint::track(roll_.colorIndex());
        if (roll_.multiClip()) {
            const auto& parts = roll_.participants();
            const auto current = std::find_if(parts.begin(), parts.end(), [clip](const auto& part) { return part.clip == clip; });
            clip_->icon = "pencil-simple";
            clip_->setText(std::to_string(current - parts.begin() + 1) + "/" + std::to_string(parts.size()) + "   " + roll_.track()->name);
            clip_->setTip({"Choose which clip receives new notes", "切换新音符写入的片段"});
        } else {
            clip_->icon = trackIcon(*roll_.track());
            clip_->setText(Caption(clip->name.empty() ? roll_.track()->name : clip->name));
            clip_->setTip({"The clip on show", "正在编辑的片段"});
        }
    }
    const int tool = e.rollTool == Tool::draw ? (roll_.brush ? kBrush : kPencil) : e.rollTool == Tool::select ? kSelect : e.rollTool == Tool::erase ? kErase : e.rollTool == Tool::split ? kSplit : kMute;
    tools_->setIndex(tool);
    toolMenu_->setIcon(tools_->items()[static_cast<std::size_t>(tool)].icon);
    grid_->icon = e.snap ? "magnet-straight.fill" : "magnet-straight";
    grid_->iconTint = e.snap ? Tint(&Theme::accent) : Tint(&Theme::textFaint);
    scale_->setText(roll_.isDrums() ? Caption{"Drums", "鼓"} : Caption(keyName(ui, roll_.song().key)));
    scale_->iconTint = roll_.keepsScale() ? Tint(&Theme::accent) : Tint(&Theme::textDim);
    chords_->setOn(roll_.stamp != nullptr);
    audition_->setOn(e.auditionNotes);
    audition_->setIcon(e.auditionNotes ? "speaker-high" : "speaker-slash");
    others_->setOn(e.ghostNotes);
    others_->setIcon(e.ghostNotes ? "eye" : "eye-slash");
    follow_->setOn(e.followPlayhead);
    bottom_->setOn(lanes_.isOpen());
    layOut();
    requestFrame();
}

void RollToolbar::tick(double) {
    if (ui.chinese != std::exchange(chinese_, ui.chinese)) refresh();
    // In an adaptive grid the step follows the zoom.
    if (std::string text = gridText(); text != gridText_) {
        gridText_ = std::move(text);
        grid_->setText(Caption(gridText_));
        layOut();
    }
    // The page is not turned for as long as the user looks elsewhere.
    follow_->opacity = ui.editor().followPlayhead && roll_.followPaused ? 0.5f : 1.0f;
}

void RollToolbar::layOut() {
    const bool there = roll_.clip() != nullptr;
    const int height = getHeight(), top = (height - kTall) / 2;
    int right = getWidth() - 6;
    if (proposal_->isVisible()) {
        // The question comes first: its text gives way only when the tools could not be used any more.
        const int wide = proposal_->idealWidth(), narrow = proposal_->leastWidth(), w = right - wide > 330 ? wide : narrow;
        proposal_->setBounds(right - w, top, w, kTall);
        right -= w + 8;
    }
    const EditorState& e = ui.editor();
    // While the grid follows the zoom its text changes all the time; the width must not.
    const std::string step = e.grid == 0 ? ui.tr("Auto ", "自动 ") + std::string("1/16") + (e.triplets ? ui.tr(" T", " 三连") : "") : roll_.grid.name(ui.chinese);
    const std::string key = roll_.isDrums() ? ui.tr("Drums", "鼓") : keyName(ui, roll_.song().key), name = !there ? std::string() : roll_.clip()->name.empty() ? roll_.track()->name : roll_.clip()->name;
    const int room = right - 8 - (kButton + 4);                 // the button for the rest is always there
    // Switching tracks should not move the tools, even when one name is much longer.
    const int clipWidth = roll_.multiClip() ? std::clamp(room - kButton - 4, 106, 168) : chipWidth(name, 84, 168);
    parts_ = {{clip_.get(), clipWidth, 0, roll_.multiClip() ? 1 : 6}, {tools_.get(), tools_->idealWidth(), 4, 7}, {grid_.get(), chipWidth(step, 74, 124), 8, 2}, {scale_.get(), chipWidth(key, 80, 132), 4, 4},
              {transform_.get(), kButton, 6, 3}, {chords_.get(), kButton, 0, 8}, {generate_.get(), kButton, 0, 9}, {others_, kButton, 6, 5}, {audition_, kButton, 0, 10}, {bottom_, kButton, 0, 11}, {follow_, kButton, 0, 12}};
    if (roll_.isDrums()) parts_.erase(std::find_if(parts_.begin(), parts_.end(), [&](const Part& p) { return p.view == chords_.get(); }));
    hidden_.clear();
    int used = 0;
    for (const auto& p : parts_) used += p.width + p.gap;
    bool compact = false;
    while (used > room && !parts_.empty()) {
        const auto last = std::max_element(parts_.begin(), parts_.end(), [](const Part& a, const Part& b) { return a.rank < b.rank; });
        used -= last->width + last->gap;
        if (last->view == tools_.get()) {
            compact = true;
            used += kButton + 4;
        } else {
            hidden_.push_back(last->view);
        }
        parts_.erase(last);
    }
    if (compact) parts_.insert(parts_.begin(), {toolMenu_.get(), kButton, 0, 0});
    parts_.push_back({more_.get(), kButton, 4, 0});
    for (Control* c : all_) c->setVisible(there && std::any_of(parts_.begin(), parts_.end(), [&](const Part& p) { return p.view == c; }));
    int x = 8;
    for (const auto& p : parts_) {
        x += p.gap;
        p.view->setBounds(x, top, p.width, kTall);
        x += p.width;
    }
}

void RollToolbar::draw(Canvas&) {}

}  // namespace bitlody::ui::roll
