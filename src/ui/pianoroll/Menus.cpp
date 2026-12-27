#include "ui/pianoroll/Menus.h"

#include "core/Edit.h"
#include "core/Music.h"
#include "music/Generate.h"
#include "ui/pianoroll/Actions.h"
#include "ui/pianoroll/Chords.h"
#include "ui/pianoroll/Lanes.h"
#include "ui/pianoroll/Transform.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <utility>

namespace bitlody::ui::roll {

namespace {

// Progressions that carry a song, as degrees: they fit to every key.
struct Progression { const char* degrees; const char *name, *nameZh; };
constexpr Progression kMajor[] = {{"I V vi IV", "Anthem", "经典流行"}, {"vi IV I V", "Emotional pop", "抒情流行"}, {"IV V iii vi", "Royal road", "王道进行"}, {"I vi IV V", "Fifties", "怀旧五十年代"}, {"ii V I vi", "Jazz turnaround", "爵士回转"}, {"I V vi iii IV I IV V", "Canon", "卡农"}, {"I bVII IV I", "Rock", "摇滚"}};
constexpr Progression kMinor[] = {{"i VI III VII", "Epic", "史诗流行"}, {"i VII VI V", "Andalusian", "安达卢西亚"}, {"i iv VII III", "Circle of fifths", "五度圈"}, {"i VI iv V", "Dark pop", "暗色流行"}, {"VI VII i i", "Anime climb", "动漫副歌"}, {"i iv v i", "Plain minor", "朴素小调"}, {"i III VII IV", "Dorian lift", "多利亚上扬"}};

MenuItem checked(MenuItem item, bool on) {
    item.checked = on;
    return item;
}

MenuItem enabled(MenuItem item, bool on) {
    item.enabled = item.enabled && on;
    return item;
}

}  // namespace

std::string keyName(const UiContext& ui, const Key& key) {
    const ScaleDef* scale = findScale(key.scale);
    const std::string root = pitchClassName(key.root);
    if (scale == nullptr) return root;
    const std::string id = scale->id;
    if (id == "major") return root + ui.tr(" major", " 大调");
    if (id == "minor") return root + ui.tr(" minor", " 小调");
    return root + " " + ui.tr(scale->name, scale->nameZh);
}

MenuItem RollMenus::mine(const std::string& id, std::string icon) const {
    MenuItem m;
    m.icon = std::move(icon);
    m.action = panel_.actionFor(id);
    m.enabled = m.action != nullptr;
    if (const Shortcut* s = shortcuts(roll_.ui).byId(id)) m.text = roll_.ui.tr(s->title, s->titleZh);
    m.shortcut = shortcuts(roll_.ui).text(id);
    return m;
}

RollMenus::Items RollMenus::tools() {
    const EditorState& e = roll_.ui.editor();
    Items items;
    items.push_back(checked(mine("tool.draw", "pencil-simple"), e.rollTool == Tool::draw && !roll_.brush));
    items.push_back(checked(item(roll_.ui.tr("Brush", "刷子"), "paint-brush", [this] {
        roll_.brush = true;
        roll_.ui.editor().rollTool = Tool::draw;
        roll_.ui.editor().notify();
    }), e.rollTool == Tool::draw && roll_.brush));
    items.back().shortcut = "0";
    items.push_back(checked(mine("tool.select", "cursor"), e.rollTool == Tool::select));
    items.push_back(checked(mine("tool.erase", "eraser"), e.rollTool == Tool::erase));
    items.push_back(checked(mine("tool.split", "scissors"), e.rollTool == Tool::split));
    items.push_back(checked(mine("tool.mute", "speaker-x"), e.rollTool == Tool::mute));
    return items;
}

RollMenus::Items RollMenus::grid() {
    const EditorState& e = roll_.ui.editor();
    Items items;
    items.push_back(checked(mine("grid.snap", "magnet-straight"), e.snap));
    items.push_back(MenuItem::line());
    items.push_back(checked(mine("grid.adaptive", "magnifying-glass"), e.grid == 0));
    for (const auto& v : Grid::kValues) {
        MenuItem m = mine(v.shortcut);
        m.text = v.name;
        items.push_back(checked(std::move(m), e.grid == v.ticks));
    }
    items.push_back(MenuItem::line());
    items.push_back(checked(mine("grid.triplets"), e.triplets));
    return items;
}

RollMenus::Items RollMenus::scale() {
    UiContext& ui = roll_.ui;
    const Key key = roll_.song().key;
    Items items;
    items.push_back(enabled(checked(mine("roll.scale_snap", "magnet-straight"), ui.editor().scaleSnap), !roll_.isDrums()));
    items.push_back(enabled(checked(item(ui.tr("Show the scale", "显示音阶"), "rows", [this] { roll_.setHighlight(!roll_.wantsScale()); }), roll_.wantsScale()), !roll_.isDrums()));
    items.push_back(enabled(commandItem(ui, "notes_scale_snap", onNotes(roll_), "music-notes"), !roll_.isDrums() && !roll_.notes().empty()));
    items.push_back(MenuItem::line());
    const auto choose = [&ui](int root, const std::string& scale) { ui.run("key_set", {{"key", pitchClassName(root) + " " + scale}}); };
    Items roots;
    for (int root = 0; root < 12; ++root) roots.push_back(checked(item(pitchClassName(root), {}, [choose, root, scale = key.scale] { choose(root, scale); }), root == key.root));
    items.push_back(submenu(ui.tr("Root: ", "主音：") + pitchClassName(key.root), "music-note", std::move(roots)));
    const ScaleDef* now = findScale(key.scale);
    for (const auto& s : allScales()) items.push_back(checked(item(ui.tr(s.name, s.nameZh), {}, [choose, root = key.root, id = std::string(s.id)] { choose(root, id); }), &s == now));
    return items;
}

RollMenus::Items RollMenus::ruler(Tick at) {
    UiContext& ui = roll_.ui;
    const auto edge = [&](const char* en, const char* zh, const char* which) { return item(ui.tr(en, zh), {}, [this, at, which] { roll_.ui.run("loop_set", {{which, barBeat(roll_.song(), at)}}); }); };
    Items items;
    items.push_back(item(ui.tr("Play from here", "从这里播放"), "play", [this, at] { roll_.ui.engine().playFrom(at); }));
    items.push_back(MenuItem::line());
    items.push_back(mine("loop.selection", "repeat"));          // without a selection the clip
    items.push_back(checked(shortcutItem(ui, "transport.loop"), roll_.song().loop.enabled));
    items.push_back(edge("Loop starts here", "循环从这里开始", "start"));
    items.push_back(edge("Loop ends here", "循环到这里结束", "end"));
    items.push_back(MenuItem::line());
    items.push_back(mine("view.zoom_selection", "magnifying-glass-plus"));
    items.push_back(mine("view.zoom_all", "arrows-out-simple"));
    return items;
}

RollMenus::Items RollMenus::chords() {
    UiContext& ui = roll_.ui;
    Items items;
    items.push_back(checked(item(ui.tr("Single notes", "单个音符"), "music-note", [this] {
        roll_.stamp = nullptr;
        roll_.ui.requestFrame();
    }), roll_.stamp == nullptr));
    items.push_back(checked(item(ui.tr("Keep the chord after placing it", "放下后保持和弦"), "push-pin", [this] { roll_.stampStays = !roll_.stampStays; }), roll_.stampStays));
    items.push_back(MenuItem::line());
    for (const auto& shape : chordShapes()) {
        if (std::string(shape.id) == "major") items.push_back(MenuItem::line());
        items.push_back(checked(item(ui.tr(shape.name, shape.nameZh), {}, [this, &shape] {
            roll_.stamp = &shape;
            roll_.ui.editor().rollTool = Tool::draw;
            roll_.ui.editor().notify();
        }), roll_.stamp == &shape));
    }
    return items;
}

RollMenus::Items RollMenus::jointActions() {
    UiContext& ui = roll_.ui;
    Items velocity;
    for (const int v : {120, 100, 80, 60, 40})
        velocity.push_back(commandItem(ui, "notes_edit_selection", {{"velocity", v}}, {}, std::to_string(v)));
    velocity.push_back(MenuItem::line());
    velocity.push_back(mine("note.louder"));
    velocity.push_back(mine("note.softer"));
    auto remove = mine("edit.delete", "trash");
    remove.danger = true;
    return {mine("note.up"), mine("note.down"), mine("note.octave_up"), mine("note.octave_down"),
            submenu(ui.tr("Velocity", "力度"), "chart-line", std::move(velocity)), MenuItem::line(),
            mine("edit.nudge_left"), mine("edit.nudge_right"), MenuItem::line(),
            mine("edit.select_all"), mine("edit.select_none"), std::move(remove)};
}

RollMenus::Items RollMenus::transform(View& owner, RectF anchor) {
    if (roll_.jointSelection()) return jointActions();
    UiContext& ui = roll_.ui;
    const juce::Component::SafePointer<View> safe(&owner);
    const auto panel = [this, safe, anchor](const Transform& t, const char* en, const char* zh) {
        return item(roll_.ui.tr(en, zh), t.icon, [this, safe, anchor, &t] {
            if (safe != nullptr) openTransform(roll_, t, *safe, anchor);
        });
    };
    const auto command = [&](const char* name, const char* icon, Json params = Json::object(), std::string text = {}) { return commandItem(ui, name, onNotes(roll_, std::move(params)), icon, std::move(text)); };
    Items items;
    items.push_back(mine("edit.quantize", "magnet-straight"));
    MenuItem options = panel(quantizeTransform(), "Quantize options...", "量化选项…");
    options.shortcut = shortcuts(ui).text("edit.quantize_options");
    items.push_back(std::move(options));
    items.push_back(panel(humanizeTransform(), "Humanize...", "人性化…"));
    MenuItem strum = panel(strumTransform(), "Strum...", "扫弦…");
    strum.shortcut = shortcuts(ui).text("note.strum");
    items.push_back(std::move(strum));
    items.push_back(panel(chopTransform(), "Chop...", "切碎…"));
    items.push_back(MenuItem::line());
    items.push_back(mine("note.legato", "arrows-out-line-horizontal"));
    items.push_back(mine("edit.join", "arrows-merge"));
    items.push_back(item(ui.tr("Remove overlaps", "去除重叠"), "stack-simple", [this] { removeOverlaps(roll_); }));
    items.push_back(MenuItem::line());
    items.push_back(command("notes_stretch", "caret-double-left", {{"factor", 2}}, ui.tr("Half speed", "放慢一半")));
    items.push_back(command("notes_stretch", "caret-double-right", {{"factor", 0.5}}, ui.tr("Double speed", "加快一倍")));
    items.push_back(command("notes_reverse", "arrows-left-right"));
    items.push_back(command("notes_invert", "arrows-down-up"));
    items.push_back(MenuItem::line());
    items.push_back(panel(velocityTransform(), "Velocity...", "力度…"));
    items.push_back(panel(rampTransform(), "Velocity ramp...", "力度渐变…"));
    if (!roll_.isDrums()) {
        Items orders;
        struct Order { const char *id, *en, *zh; };
        for (const auto& o : {Order{"up", "Up", "上行"}, Order{"down", "Down", "下行"}, Order{"up_down", "Up and down", "上下"}, Order{"random", "Random", "随机"}, Order{"played", "As written", "按原顺序"}}) orders.push_back(command("notes_arpeggiate", "", {{"order", o.id}}, ui.tr(o.en, o.zh)));
        items.push_back(submenu(ui.tr("Arpeggiate chords", "把和弦变成琶音"), "steps", std::move(orders)));
        items.push_back(command("notes_vary", "shuffle"));
        items.push_back(command("notes_scale_snap", "music-notes"));
    }
    items.push_back(command("notes_thin", "funnel"));
    const bool any = !roll_.notes().empty();
    for (auto& i : items) i.enabled = i.enabled && any;
    return items;
}

RollMenus::Items RollMenus::generators() {
    UiContext& ui = roll_.ui;
    const bool any = roll_.clip() != nullptr;
    const auto make = [this](const std::string& text, const char* icon, Json params) { return item(text, icon, [this, params = std::move(params)] { generate(roll_, params); }); };
    Items items;
    if (roll_.isDrums()) {
        for (const auto& g : music::drumGenres()) items.push_back(make(ui.tr(g.name, g.nameZh), "", {{"kind", "drums"}, {"style", g.id}}));
        items.push_back(MenuItem::line());
        struct Rhythm { const char* text; };
        Items rhythms;
        for (const auto& r : {Rhythm{"kick 4/16, hat 8/16"}, Rhythm{"kick 3/8, hat 7/16"}, Rhythm{"kick 5/16, rim 3/8+2"}, Rhythm{"kick 4/16, clap 2/16+4, hat 11/16"}}) rhythms.push_back(make(r.text, "", {{"kind", "euclid"}, {"rhythm", r.text}}));
        items.push_back(submenu(ui.tr("Euclidean rhythms", "欧几里得节奏"), "circle-notch", std::move(rhythms)));
    } else {
        const ScaleDef* scale = findScale(roll_.song().key.scale);
        const bool minor = scale != nullptr && scale->steps.size() > 2 && scale->steps[2] == 3;
        Items progressions;
        for (int i = 0; i < 7; ++i) {
            const Progression& p = minor ? kMinor[i] : kMajor[i];
            Items styles;
            for (const auto& s : music::chordStyles()) styles.push_back(make(ui.tr(s.name, s.nameZh), "", {{"kind", "chords"}, {"chords", p.degrees}, {"style", s.id}}));
            progressions.push_back(submenu(std::string(ui.tr(p.name, p.nameZh)) + "   " + p.degrees, {}, std::move(styles)));
        }
        items.push_back(submenu(ui.tr("Chords", "和弦"), "piano-keys", std::move(progressions)));
        Items basses;
        for (const auto& s : music::bassStyles()) basses.push_back(make(ui.tr(s.name, s.nameZh), "", {{"kind", "bass"}, {"style", s.id}}));
        items.push_back(submenu(ui.tr("Bass for these bars", "给这几小节配贝斯"), "guitar", std::move(basses)));
        items.push_back(MenuItem::line());
        const Json self = {{"from", roll_.clipId().str()}};
        const auto derived = [&](const char* kind, Json more) {
            Json params = self;
            params["kind"] = kind;
            params.update(more);
            return params;
        };
        const bool notes = !roll_.notes().empty();
        items.push_back(enabled(make(ui.tr("Vary this melody", "把旋律变奏"), "shuffle", derived("variation", Json::object())), notes));
        items.push_back(enabled(make(ui.tr("Call and answer", "问答句"), "chat-circle", derived("answer", Json::object())), notes));
        Items voices;
        struct Voice { int steps; const char *en, *zh; };
        for (const auto& v : {Voice{2, "A third above", "高三度"}, Voice{-2, "A third below", "低三度"}, Voice{5, "A sixth above", "高六度"}, Voice{7, "An octave above", "高八度"}, Voice{-7, "An octave below", "低八度"}}) voices.push_back(make(ui.tr(v.en, v.zh), "", derived("harmony", {{"steps", v.steps}, {"mode", "merge"}})));
        items.push_back(enabled(submenu(ui.tr("Second voice", "加第二声部"), "users", std::move(voices)), notes));
    }
    items.push_back(MenuItem::line());
    items.push_back(enabled(item(ui.tr("Another take", "再来一版"), "dice-five", [this] { generateAgain(roll_); }), canGenerateAgain(roll_)));
    for (auto& i : items) i.enabled = i.enabled && any;
    return items;
}

RollMenus::Items RollMenus::ask() {
    UiContext& ui = roll_.ui;
    Items items;
    if (!ui.askAi || roll_.clip() == nullptr) return items;
    const auto question = [&](const char* en, const char* zh, const char* text, const char* textZh) {
        return item(ui.tr(en, zh), {}, [this, text = std::string(roll_.ui.tr(text, textZh))] {
            if (roll_.ui.askAi) roll_.ui.askAi({roll_.clipId().str()}, text);
        });
    };
    items.push_back(question("Go on with this", "续写", "Go on with this clip: write the bars that follow.", "把这个片段续写下去，接着写后面几小节。"));
    items.push_back(question("Harmonise", "配和声", "Write a harmony for this clip.", "给这个片段配上和声。"));
    items.push_back(question("Write a variation", "写变奏", "Write a variation of this clip.", "写一个这个片段的变奏。"));
    items.push_back(question("What could be better?", "哪里可以更好？", "What could be better in this clip?", "这个片段哪里可以更好？"));
    items.push_back(MenuItem::line());
    items.push_back(question("Ask something else...", "问点别的…", "", ""));
    return items;
}

RollMenus::Items RollMenus::context(View& owner, float x, float y, std::optional<NotePainter::Other> other) {
    UiContext& ui = roll_.ui;
    if (other && roll_.participates(other->clip) && !roll_.isSelected(other->clip, other->note) && !roll_.noteAt(roll_.time.toContent(x), roll_.pitchAt(roll_.rows.toContent(y)))) {
        // Commands such as Delete would operate on a different voice.
        return {item(ui.tr("Write notes here", "切换到这个片段写入"), "pencil-simple", [this, id = other->clip] { roll_.switchClip(id); })};
    }
    if (roll_.jointSelection()) return jointActions();
    const bool selected = !roll_.selection().empty(), any = !roll_.notes().empty();
    const auto command = [&](const char* name, Json params, std::string text) { return commandItem(ui, name, onNotes(roll_, std::move(params)), {}, std::move(text)); };
    Items items;
    items.push_back(mine("edit.cut", "scissors"));
    items.push_back(mine("edit.copy", "copy"));
    items.push_back(mine("edit.paste", "clipboard"));
    items.push_back(mine("edit.duplicate", "stack-simple"));
    MenuItem remove = mine("edit.delete", "trash");
    remove.danger = true;
    items.push_back(std::move(remove));
    items.push_back(MenuItem::line());

    Items selecting;
    selecting.push_back(mine("edit.select_all"));
    selecting.push_back(mine("edit.select_none"));
    selecting.push_back(enabled(item(ui.tr("Invert", "反选"), {}, [this] { invertSelection(roll_); }), any));
    selecting.push_back(enabled(item(ui.tr("Notes of the same pitch", "同音高的音符"), {}, [this] { selectSamePitch(roll_); }), selected));
    selecting.push_back(enabled(item(ui.tr("Muted notes", "已静音的音符"), {}, [this] { selectMuted(roll_); }), any));
    items.push_back(submenu(ui.tr("Select", "选择"), "selection-plus", std::move(selecting)));
    items.push_back(submenu(ui.tr("Tools", "工具"), "pencil-simple", tools()));
    items.push_back(MenuItem::line());

    items.push_back(mine("edit.quantize", "magnet-straight"));
    Items pitch;
    pitch.push_back(mine("note.octave_up"));
    pitch.push_back(mine("note.octave_down"));
    pitch.push_back(mine("note.up"));
    pitch.push_back(mine("note.down"));
    pitch.push_back(MenuItem::line());
    pitch.push_back(command("notes_transpose", {{"steps", 2}}, ui.tr("A third up in the scale", "按音阶上移三度")));
    pitch.push_back(command("notes_transpose", {{"steps", -2}}, ui.tr("A third down in the scale", "按音阶下移三度")));
    pitch.push_back(commandItem(ui, "notes_scale_snap", onNotes(roll_)));
    items.push_back(enabled(submenu(ui.tr("Pitch", "音高"), "arrows-down-up", std::move(pitch)), any));
    Items velocity;
    for (const int v : {120, 100, 80, 60, 40}) velocity.push_back(command("notes_velocity", {{"velocity", v}}, std::to_string(v)));
    velocity.push_back(MenuItem::line());
    velocity.push_back(mine("note.louder"));
    velocity.push_back(mine("note.softer"));
    items.push_back(enabled(submenu(ui.tr("Velocity", "力度"), "chart-line", std::move(velocity)), any));
    Items chance;
    for (const int v : {100, 75, 50, 25, 10}) chance.push_back(command("notes_chance", {{"chance", v}}, std::to_string(v) + "%"));
    chance.push_back(MenuItem::line());
    chance.push_back(item(ui.tr("Show the lane", "显示概率栏"), {}, [this] { lanes_.show({LaneKind::chance}); }));
    items.push_back(enabled(submenu(ui.tr("Chance", "触发概率"), "dice-five", std::move(chance)), any));
    Items length;
    length.push_back(mine("note.longer"));
    length.push_back(mine("note.shorter"));
    length.push_back(mine("note.legato"));
    length.push_back(MenuItem::line());
    for (const auto& v : Grid::kValues)
        if (v.ticks <= 1920) length.push_back(command("notes_length", {{"length", v.name}}, v.name));
    items.push_back(enabled(submenu(ui.tr("Length", "长度"), "arrows-out-line-horizontal", std::move(length)), any));
    items.push_back(submenu(ui.tr("Transform", "变换"), "magic-wand", transform(owner, {x, y, 1.0f, 1.0f})));
    items.push_back(mine("edit.mute", "speaker-x"));
    items.push_back(mine("edit.split", "arrows-split"));
    items.push_back(mine("edit.join", "arrows-merge"));
    items.push_back(MenuItem::line());

    if (!roll_.isDrums()) {
        Items shapes;
        for (const auto& shape : chordShapes()) shapes.push_back(item(ui.tr(shape.name, shape.nameZh), {}, [this, &shape] { insertChord(roll_, shape); }));
        items.push_back(submenu(selected ? ui.tr("Turn notes into chords", "把音符变成和弦") : ui.tr("Insert chord", "放入和弦"), "piano-keys", std::move(shapes)));
    }
    items.push_back(submenu(ui.tr("Generate", "生成"), "music-notes-plus", generators()));
    if (other) items.push_back(item(ui.tr("Open the clip behind", "打开后面的片段"), "arrow-square-out", [this, clip = other->clip] { roll_.ui.run("ui_select", {{"clip", clip.str()}}); }));
    if (Items questions = ask(); !questions.empty()) items.push_back(submenu(ui.tr("Ask the AI", "问 AI"), "bitlody-note", std::move(questions)));
    return items;
}

}  // namespace bitlody::ui::roll
