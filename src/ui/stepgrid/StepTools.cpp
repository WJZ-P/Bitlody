#include "ui/stepgrid/StepTools.h"

#include "api/ErrorText.h"
#include "core/Diff.h"
#include "engine/Engine.h"
#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::stepgrid {

const std::vector<DrumStyle>& drumStyles() {
    static const std::vector<DrumStyle> styles = {
        {"house", "House", "浩室"},           {"techno", "Techno", "科技舞曲"},       {"trance", "Trance", "出神"},           {"disco", "Disco", "迪斯科"},
        {"synthwave", "Synthwave", "合成器浪潮"}, {"dnb", "Drum and bass", "鼓打贝斯"}, {"breakbeat", "Breakbeat", "碎拍"},     {"uk_garage", "UK garage", "英式车库"},
        {"jersey_club", "Jersey club", "泽西俱乐部"}, {"trap", "Trap", "陷阱"},       {"hiphop", "Hip hop", "嘻哈"},          {"lofi", "Lo-fi", "Lo-fi"},
        {"reggaeton", "Reggaeton", "雷鬼顿"},  {"pop", "Pop", "流行"},                 {"kpop", "K-pop", "韩流"},              {"ballad", "Ballad", "抒情慢歌"},
        {"rock", "Rock", "摇滚"},             {"metal", "Metal", "金属"},             {"funk", "Funk", "放克"},               {"chiptune", "Chiptune", "芯片音乐"},
        {"bossa", "Bossa nova", "波萨诺瓦"},   {"jazz", "Jazz swing", "爵士摇摆"},
    };
    return styles;
}

namespace {

std::string stepsText(const UiContext& ui, int count) { return std::to_string(count) + (ui.chinese ? " 步" : count == 1 ? " step" : " steps"); }

std::string barsText(const UiContext& ui, double bars) {
    std::string n = bars >= 1.0 ? std::to_string(static_cast<int>(std::lround(bars))) : bars > 0.4 ? "1/2" : "1/4";
    return n + (ui.chinese ? " 小节" : bars > 1.0 ? " bars" : " bar");
}

// The number of a bar of the song as people count them.
std::string placeText(UiContext& ui, const TempoMap& tempo, const Clip& c) {
    const int from = tempo.barIndexAt(c.start) + 1, to = tempo.barIndexAt(std::max(c.start, c.end() - 1)) + 1;
    return (ui.chinese ? "第 " : "bar ") + std::to_string(from) + (to > from ? (ui.chinese ? "–" : "-") + std::to_string(to) : "") + (ui.chinese ? " 小节" : "");
}

}  // namespace

// "~ Swing 18%": a caption and a number that can be dragged and typed.
class StepTools::Swing final : public View {
public:
    explicit Swing(UiContext& context) : View(context), field_(context, spec()) {
        id = "steps.swing";
        field_.id = "steps.swing.value";
        field_.bare = true;
        field_.font = gfx::fonts::small;
        field_.align = Align::left;
        field_.focusable = false;
        field_.onChange = [this](double v) { ui.edit(ui.tr("Swing", "摇摆"), "swing", [v](Project& p) { p.swing = std::clamp(v / 100.0, 0.0, 1.0); }); };
        field_.onEnd = [this] { ui.doc().endGesture(); };
        addAndMakeVisible(field_);
    }
    void set(double swing) { field_.setValue(std::round(swing * 100.0)); }
    int idealWidth() { return 26 + static_cast<int>(std::ceil(ui.gfx.text.measure(gfx::fonts::small, caption()) + ui.gfx.text.measure(gfx::fonts::small, "100%"))) + 12; }

    std::string hintText() override { return field_.hintText(); }
    void resized() override {
        const int x = 26 + static_cast<int>(std::ceil(ui.gfx.text.measure(gfx::fonts::small, caption()))) + 4;
        field_.setBounds(x, 0, std::max(10, getWidth() - x - 4), getHeight());
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const float over = hover_.value();
        paint::inset(c, t, area(), paint::radius(t, area().h), over);
        c.icon("wave-sine", 8.0f, area().cy() - 6.5f, 13.0f, t.textDim.mix(t.text, 0.5f * over));
        c.textIn(gfx::fonts::small, {26.0f, 0.0f, area().w - 26.0f, area().h}, caption(), t.textDim.mix(t.text, over));
    }
    void tick(double dt) override {
        hover_.set(isHoveredWithin() ? 1.0f : 0.0f);
        if (hover_.step(dt)) requestFrame();
        if (chinese_ != ui.chinese) {
            chinese_ = ui.chinese;
            resized();
        }
    }

private:
    static ParamSpec spec() {
        return ParamSpec::percent("swing", "Swing", "摇摆", 0).tip("Plays every second sixteenth late. The notes stay where they are written.");
    }
    std::string caption() const { return ui.tr("Swing", "摇摆"); }
    NumberField field_;
    Spring hover_{0.0f, 0.09f};
    bool chinese_ = true;
};

StepTools::StepTools(UiContext& context, StepModel& model)
    : View(context), model_(model), pattern_(context, {}, -1), length_(context, {}, -1), size_(context, {}, -1), swing_(std::make_unique<Swing>(context)),
      styles_(context, "magic-wand", {"Drum grooves", "鼓点预设"}, Button::Look::flat), used_(context, "funnel", {"Only rows with notes", "只显示用到的行"}, Button::Look::flat),
      lane_(context, "chart-line", {"Velocity, chance and repeats", "力度、概率和连击"}, Button::Look::flat) {
    id = "steps.tools";
    setInterceptsMouseClicks(false, true);                      // the empty part belongs to whatever is behind it
    pattern_.id = "steps.pattern";
    pattern_.icon = "drum.fill";
    pattern_.makeMenu = [this] { return patternMenu(); };
    pattern_.onMenu = [this](float x, float y) {
        if (model_.clip() && ui.overlay != nullptr) ui.overlay->showContextMenu(clipMenu(ui, model_.clip()->id), pattern_, x, y);
    };
    pattern_.setTip({"Pattern of this track", "这条轨道的图案"});
    length_.id = "steps.length";
    length_.makeMenu = [this] { return lengthMenu(); };
    length_.setTip({"Length of the pattern", "图案长度"});
    size_.id = "steps.size";
    size_.makeMenu = [this] { return sizeMenu(); };
    size_.setTip({"Length of a step", "一步有多长"});
    styles_.id = "steps.styles";
    styles_.onClick = [this] {
        if (ui.overlay != nullptr) ui.overlay->showMenu(styleMenu(), styles_, styles_.area());
    };
    used_.id = "steps.used";
    used_.toggles = true;
    used_.onToggle = [this](bool on) { model_.setUsedOnly(on); };
    lane_.id = "steps.showlane";
    lane_.toggles = true;
    lane_.setOn(true);
    lane_.onToggle = [this](bool on) {
        showsLane = on;
        if (onLane) onLane();
    };
    for (View* v : {static_cast<View*>(&pattern_), static_cast<View*>(&length_), static_cast<View*>(&size_), static_cast<View*>(swing_.get()), static_cast<View*>(&styles_), static_cast<View*>(&used_), static_cast<View*>(&lane_)})
        addAndMakeVisible(v);
}

StepTools::~StepTools() = default;

void StepTools::draw(Canvas&) {}

void StepTools::refresh() {
    const Clip* clip = model_.clip();
    if (clip) {
        const bool drums = model_.rows().kind != StepRows::Kind::melodic;
        pattern_.icon = drums ? "drum.fill" : "piano-roll";
        pattern_.iconTint = Tint::track(clip->color >= 0 ? clip->color : model_.track()->color);
        pattern_.setText(clip->name.empty() ? Caption("Pattern", "图案") : Caption(clip->name));
        length_.setText(stepsText(ui, model_.layout().columns()));
        size_.setText(model_.size().name);
    }
    used_.setOn(model_.usedOnly());
    lane_.setOn(showsLane);
    swing_->set(model_.swing());
    resized();
}

// From the right to the left; what has no room any more is left out, the least important first.
void StepTools::resized() {
    const bool pattern = model_.clip() != nullptr, drums = pattern && model_.rows().kind != StepRows::Kind::melodic && ui.session.commands().find("generate") != nullptr;
    struct Item { View* view; int width; int rank; bool wanted; };
    const int name = std::clamp(static_cast<int>(ui.gfx.text.measure(pattern_.font, pattern ? model_.clip()->name : std::string())) + 54, 96, 190);
    Item items[] = {{&pattern_, name, 0, pattern}, {&length_, ui.chinese ? 70 : 82, 1, pattern}, {&size_, 66, 3, pattern}, {swing_.get(), swing_->idealWidth(), 2, pattern},
                    {&styles_, 26, 4, drums}, {&used_, 26, 6, pattern}, {&lane_, 26, 5, pattern}};
    static constexpr int kGap = 6, kHeight = 24;
    const auto total = [&] {
        int sum = 8;
        for (const auto& i : items) sum += i.wanted ? i.width + kGap : 0;
        return sum;
    };
    while (total() > getWidth()) {
        Item* least = nullptr;
        for (auto& i : items)
            if (i.wanted && i.rank > 0 && (!least || i.rank > least->rank)) least = &i;
        if (!least) break;
        least->wanted = false;
    }
    int x = getWidth() - total();
    const int y = (getHeight() - kHeight) / 2;
    for (const auto& i : items) {
        i.view->setVisible(i.wanted);
        if (!i.wanted) continue;
        x += kGap;
        i.view->setBounds(std::max(0, x), y, i.width, kHeight);
        x += i.width;
    }
}

// ---------------------------------------------------------------------------------------------- menus
std::vector<MenuItem> StepTools::patternMenu() {
    std::vector<MenuItem> items;
    const Track* track = model_.track();
    const Clip* shown = model_.clip();
    if (!track) return items;
    UiContext* u = &ui;
    StepModel* m = &model_;
    const TempoMap tempo(ui.project());
    std::vector<std::uint32_t> groups;                          // linked clips are the same pattern: listed once
    for (const auto& c : track->clips) {
        if (c->type != ClipType::midi) continue;
        int uses = 1;
        const bool current = shown && (c->id == shown->id || (c->linkGroup != 0 && c->linkGroup == shown->linkGroup));
        if (c->linkGroup != 0) {
            if (std::find(groups.begin(), groups.end(), c->linkGroup) != groups.end()) continue;
            groups.push_back(c->linkGroup);
            uses = static_cast<int>(std::count_if(track->clips.begin(), track->clips.end(), [&](const auto& o) { return o->linkGroup == c->linkGroup; }));
        }
        MenuItem i = item(c->name.empty() ? std::string(ui.tr("Pattern", "图案")) : c->name, {}, [m, id = c->id] { m->openClip(id); });
        i.swatch = theme().track(c->color >= 0 ? c->color : track->color).base;
        i.shortcut = uses > 1 ? "\xC3\x97" + std::to_string(uses) : placeText(ui, tempo, *c);
        i.checked = current;
        items.push_back(std::move(i));
    }
    if (!items.empty()) items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("New pattern", "新建图案"), "plus", [u, id = track->id] { newPattern(*u, id); }));
    if (shown) {
        items.push_back(commandItem(ui, "clip_duplicate", {{"clip", shown->id.str()}}, "copy", ui.tr("Duplicate behind this one", "复制到后面")));
        items.push_back(item(ui.tr("Rename...", "改名…"), "pencil-simple", [u, id = shown->id] { renameClip(*u, id); }));
        items.back().shortcut = shortcuts(ui).text("edit.rename");
        if (edit::isLinked(ui.project(), *shown)) items.push_back(commandItem(ui, "clip_make_unique", {{"clip", shown->id.str()}}, "link-break", ui.tr("Change only this place", "只改这一处（断开链接）")));
    }
    return items;
}

std::vector<MenuItem> StepTools::lengthMenu() {
    std::vector<MenuItem> items;
    if (!model_.clip()) return items;
    StepModel* m = &model_;
    UiContext* u = &ui;
    const Tick step = model_.layout().step, now = model_.layout().span;
    const int bar = model_.columnsPerBar();
    for (const double bars : {0.5, 1.0, 2.0, 4.0, 8.0}) {
        const int columns = static_cast<int>(std::lround(bar * bars));
        if (columns < 1) continue;
        MenuItem i = item(stepsText(ui, columns), {}, [u, m, length = step * columns] { setLength(*u, *m, length, false); });
        i.shortcut = barsText(ui, bars);
        i.checked = now == step * columns;
        items.push_back(std::move(i));
    }
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("One bar longer", "加长一小节"), "plus", [u, m, length = now + step * bar] { setLength(*u, *m, length, false); }));
    items.push_back(item(ui.tr("One bar shorter", "缩短一小节"), "minus", [u, m, length = now - step * bar] { setLength(*u, *m, length, false); }));
    items.back().enabled = now > step * bar;
    items.push_back(item(ui.tr("Double, with the steps", "加倍，并重复内容"), "copy", [u, m] { setLength(*u, *m, 0, true); }));
    return items;
}

std::vector<MenuItem> StepTools::sizeMenu() {
    std::vector<MenuItem> items;
    if (!model_.clip()) return items;
    StepModel* m = &model_;
    MenuItem automatic = item(std::string(ui.tr("Automatic", "自动")) + " (" + bestStepSize(*model_.clip()).name + ")", {}, [m] { m->setSize({}); });
    automatic.checked = model_.isAutomaticSize();
    items.push_back(std::move(automatic));
    bool triplets = false;
    items.push_back(MenuItem::line());
    for (const auto& s : stepSizes()) {
        if (s.triplet && !std::exchange(triplets, true)) items.push_back(MenuItem::line());
        MenuItem i = item(s.name, {}, [m, id = std::string(s.id)] { m->setSize(id); });
        i.checked = !model_.isAutomaticSize() && &s == &model_.size();
        i.shortcut = shortcuts(ui).text(std::string("grid.") + s.id);
        items.push_back(std::move(i));
    }
    return items;
}

std::vector<MenuItem> StepTools::styleMenu() {
    std::vector<MenuItem> items;
    for (const auto& s : drumStyles()) {
        const bool last = lastStyle_ == s.id;
        MenuItem i = item(ui.chinese && std::string(s.name) != s.nameZh ? std::string(s.name) + " " + s.nameZh : s.name, last ? "shuffle" : std::string(), [this, style = &s] { applyStyle(*style); });
        i.checked = false;
        if (last) i.shortcut = ui.tr("another take", "换一个变化");
        items.push_back(std::move(i));
    }
    return items;
}

// ------------------------------------------------------------------------------------------- actions
void StepTools::setLength(UiContext& ui, const StepModel& model, Tick length, bool withContent) {
    if (!model.clip() || (!withContent && length <= 0)) return;
    const ClipId clip = model.clip()->id;
    const ProjectPtr before = ui.doc().snapshot();
    const auto done = ui.doc().edit(EditInfo(ui.tr("Pattern length", "图案长度")), [&](Project& p) { return withContent ? steps::doubleLength(p, clip) : steps::setLength(p, clip, length); });
    if (ui.overlay == nullptr) return;
    if (!done) {
        ui.overlay->toast(errorText(done.error(), ui.chinese), Overlay::Tone::error);
        return;
    }
    const auto diff = diffProjects(*before, ui.project());
    const bool covered = !diff.clipsRemoved.empty() || std::any_of(diff.clipsChanged.begin(), diff.clipsChanged.end(), [&](ClipId id) { return id != clip; });
    UiContext* u = &ui;
    if (covered) ui.overlay->toast(ui.tr("The longer pattern covers what came after it", "变长的图案盖住了后面的片段"), Overlay::Tone::info, ui.tr("Undo", "撤销"), [u] { u->run("edit_undo"); });
}

void StepTools::newPattern(UiContext& ui, TrackId id) {
    const Track* track = ui.project().findTrack(id);
    if (!track || track->type != TrackType::instrument) return;
    // At the playhead if there is room, otherwise behind the last clip.
    const TempoMap tempo(ui.project());
    const auto free = [&](Tick start, Tick length) { return std::none_of(track->clips.begin(), track->clips.end(), [&](const auto& c) { return c->start < start + length && c->end() > start; }); };
    Tick start = tempo.barStart(std::max(0, tempo.barIndexAt(static_cast<Tick>(std::llround(ui.engine().transport().tick)))));
    Tick length = 2 * tempo.barLengthAt(start);
    if (!free(start, length)) {
        for (const auto& c : track->clips) start = std::max(start, c->end());
        const int bar = tempo.barIndexAt(start);
        start = tempo.barStart(start > tempo.barStart(bar) ? bar + 1 : bar);
        length = 2 * tempo.barLengthAt(start);
    }
    ClipId made;
    const std::string name = std::string(ui.tr("Pattern", "图案")) + " " + std::to_string(std::count_if(track->clips.begin(), track->clips.end(), [](const auto& c) { return c->type == ClipType::midi; }) + 1);
    const auto done = ui.doc().edit(EditInfo(ui.tr("New pattern", "新建图案")), [&](Project& p) -> Result<void> {
        const auto r = edit::addMidiClip(p, id, start, length, name);
        if (!r) return r.error();
        made = *r;
        return {};
    });
    if (!done) return;
    auto& e = ui.editor();
    e.track = id;
    e.clip = made;
    e.clips = {made};
    e.notes.clear();
    e.notify();
}

void StepTools::applyStyle(const DrumStyle& style) {
    const Clip* clip = model_.clip();
    if (!clip) return;
    seed_ = lastStyle_ == style.id ? seed_ + 1 : 1;
    lastStyle_ = style.id;
    const Tick bar = std::max<Tick>(1, model_.layout().step * model_.columnsPerBar());
    const int bars = static_cast<int>(std::max<Tick>(1, (model_.layout().span + bar - 1) / bar));
    // Written into the clip itself, so that its loops and linked copies change with it.
    const auto made = ui.ask("generate", {{"kind", "drums"}, {"style", style.id}, {"bars", bars}, {"seed", seed_}, {"fill_every", bars >= 4 ? 4 : 0}});
    if (!made || !made->data.contains("takes") || made->data["takes"].empty()) return;
    ui.run("notes_write", {{"clip", clip->id.str()}, {"text", made->data["takes"][0].value("text", std::string())}, {"mode", "clear"}});
}

}  // namespace bitlody::ui::stepgrid
