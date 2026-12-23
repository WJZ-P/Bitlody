// Contact sheets for people: whole animations as rows of pictures. Not part of the normal run:
//
//     BITLODY_SHEETS=/tmp/sheets test_ui_overlay "[.sheet]"
#include "Rig.h"

#include "ui/controls/Button.h"
#include "ui/overlay/CommandPalette.h"
#include "ui/overlay/Mascot.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <cstdlib>

using namespace bitlody;
using namespace bitlody::testing;
namespace fonts = bitlody::gfx::fonts;

namespace {

// Something to lie on: panels, clips and a few controls in the colours of the theme.
class Backdrop final : public View {
public:
    explicit Backdrop(UiContext& context) : View(context) { id = "backdrop"; }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        c.rect(area(), t.window);
        c.box({4, 4, area().w - 8, 40}, t.panel, t.panelRadius);
        c.box({4, 48, area().w - 8, area().h - 52}, t.laneA, t.panelRadius);
        for (int row = 0; row < static_cast<int>(area().h / 44); ++row) {
            const float y = 60 + static_cast<float>(row) * 44;
            c.rect({4, y + 42, area().w - 8, 1}, t.gridBar);
            for (int k = 0; k < 4; ++k) {
                const auto& col = t.track(row * 3 + k);
                const float x = 20 + static_cast<float>(k * 210 + (row % 3) * 40);
                c.box({x, y, 180, 38}, col.clipTop, t.clipRadius);
                c.box({x, y, 180, 13}, col.clipHeader, t.clipRadius);
                for (int n = 0; n < 8; ++n) c.box({x + 6 + static_cast<float>(n) * 21, y + 18 + static_cast<float>((n * 7) % 14), 16, 3}, col.note, 1.5f);
            }
        }
    }
};

class Sheet {
public:
    explicit Sheet(std::string name) : name_(std::move(name)) {}
    void add(gfx::Image image) { images_.push_back(std::move(image)); }
    void save(int columns) const {
        const char* const folder = std::getenv("BITLODY_SHEETS");
        if (folder == nullptr || images_.empty()) return;
        const int w = images_.front().width, h = images_.front().height, gap = 6;
        const int rows = (static_cast<int>(images_.size()) + columns - 1) / columns;
        gfx::Image all(columns * (w + gap) - gap, rows * (h + gap) - gap, 0xFF101010u);
        for (std::size_t i = 0; i < images_.size(); ++i) {
            const int x0 = static_cast<int>(i) % columns * (w + gap), y0 = static_cast<int>(i) / columns * (h + gap);
            for (int y = 0; y < std::min(h, images_[i].height); ++y)
                for (int x = 0; x < std::min(w, images_[i].width); ++x) all.at(x0 + x, y0 + y) = images_[i].at(x, y);
        }
        REQUIRE(gfx::savePng(all, std::string(folder) + "/" + name_ + ".png"));
    }

private:
    std::string name_;
    std::vector<gfx::Image> images_;
};

struct Stage : Rig {
    Stage(int w = 900, int h = 600, const char* themeId = "slate") : Rig(w, h) {
        ui.theme = &findTheme(themeId);
        ui.chinese = true;
        backdrop = &add<Backdrop>(0, 0, w, h);
        settle();
    }
    // `count` pictures of the part (x, y, w, h), `step` frames apart.
    void film(Sheet& sheet, int count, int step, int x, int y, int w, int h, float scale = 2.0f) {
        for (int i = 0; i < count; ++i) {
            for (int k = 0; k < step; ++k) {
                ui.requestFrame();
                frame();
            }
            sheet.add(cut(x, y, w, h, scale));
        }
    }
    gfx::Image cut(int x, int y, int w, int h, float scale = 2.0f) {
        const auto at = [scale](int v) { return static_cast<int>(std::lround(static_cast<float>(v) * scale)); };
        return picture(scale).cropped(at(x), at(y), at(w), at(h));
    }
    Backdrop* backdrop = nullptr;
};

std::vector<MenuItem> clipMenu() {
    const auto with = [](MenuItem m, const char* icon, const char* keys = "") {
        m.icon = icon;
        if (*keys != 0) m.shortcut = shortcutText(keys);
        return m;
    };
    std::vector<MenuItem> colours;
    for (const char* name : {"珊瑚", "杏", "奶黄", "抹茶", "青草", "薄荷", "湖水", "天蓝"}) colours.push_back(item(name));
    for (std::size_t i = 0; i < colours.size(); ++i) colours[i].swatch = findTheme("slate").track(static_cast<int>(i)).base;
    colours[3].checked = true;
    std::vector<MenuItem> m = {with(item("剪切"), "scissors", "ctrl+x"), with(item("复制"), "copy", "ctrl+c"), with(item("重复"), "stack", "ctrl+d"), MenuItem::line(), with(item("颜色", {}, colours), "palette"),
                               with(item("量化"), "magnet-straight", "q"), with(item("静音"), "speaker-slash", "alt+m"), with(item("让 AI 改编这一段…"), "sparkle"), MenuItem::line(), with(item("删除"), "trash", "del")};
    m[5].enabled = false;
    m[6].checked = true;
    m.back().danger = true;
    return m;
}

// Content for a popup: the 16 track colours and a button.
class ColourPicker final : public View {
public:
    explicit ColourPicker(UiContext& context) : View(context), done_(context, {"More…", "更多…"}, "palette") {
        id = "picker";
        setSize(196, 140);
        addAndMakeVisible(done_);
        done_.setBounds(12, 102, 172, 26);
    }
    void draw(Canvas& c) override {
        c.text(fonts::small, 12, 20, ui.tr("Track colour", "轨道颜色"), theme().textDim);
        for (int i = 0; i < 16; ++i) c.circle(22 + static_cast<float>(i % 8) * 21.7f, 42 + static_cast<float>(i / 8) * 26, 8.5f, theme().track(i).base);
    }

private:
    Button done_;
};

constexpr const char* kThemes[] = {"slate", "night", "milk", "matcha"};

// The colours of a theme in use: texts on every surface, clips and pads in the 16 track colours, a display.
class ThemeCard final : public View {
public:
    explicit ThemeCard(UiContext& context) : View(context) { id = "card"; }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        c.rect(area(), t.window);
        const RectF header{8, 8, area().w - 16, 34}, side{8, 48, 214, area().h - 56}, lanes{228, 48, area().w - 236, 250}, rack{228, 304, area().w - 236, area().h - 312};
        c.box(header, t.panelHeader, t.panelRadius);
        for (const RectF& r : {side, rack}) c.box(r, t.panel, t.panelRadius);
        c.text(fonts::title, 22, 30, ui.chinese ? t.nameZh : t.name, t.text);
        c.text(fonts::body, 110, 29.5f, ui.tr("Normal text", "普通文字"), t.text);
        c.text(fonts::body, 190, 29.5f, ui.tr("Dim text", "次要文字"), t.textDim);
        c.text(fonts::body, 270, 29.5f, ui.tr("Faint text", "淡色标签"), t.textFaint);
        const Color marks[] = {t.accent, t.play, t.record, t.mute, t.solo, t.ai, t.good, t.warn, t.danger};
        for (int i = 0; i < 9; ++i) {
            const RectF pill{370 + static_cast<float>(i) * 40, 15, 34, 20};
            c.box(pill, marks[i], 10);
            c.textIn(fonts::small, pill, "Aa", t.textOnAccent, Align::center);
        }
        c.box({side.x + 10, side.y + 10, side.w - 20, 46}, t.lcd, t.controlRadius);
        c.text(fonts::title, side.x + 22, side.y + 40, "012:03:480", t.lcdText);
        c.text(fonts::small, side.x + 134, side.y + 40, "128 BPM", t.lcdDim);
        c.box({side.x + 10, side.y + 66, side.w - 20, 26}, t.inset, t.controlRadius);
        c.text(fonts::body, side.x + 20, side.y + 84, ui.tr("Search…", "搜索…"), t.textFaint);
        for (int i = 0; i < 6; ++i) {
            const RectF row{side.x + 10, side.y + 100 + static_cast<float>(i) * 24, side.w - 20, 22};
            if (i == 2) c.box(row, t.accentSoft, t.controlRadius);
            if (i == 4) c.box(row, t.aiSoft, t.controlRadius);
            c.icon(i == 4 ? "sparkle" : "music-note", row.x + 8, row.y + 4, 14, i == 4 ? t.ai : i == 2 ? t.accent : t.textDim);
            c.text(fonts::body, row.x + 30, row.y + 15.5f, i == 4 ? ui.tr("Proposed by Claude", "Claude 的提议") : ui.tr("Soft Keys ", "柔和电钢 ") + std::to_string(i + 1), t.text);
            c.textIn(fonts::small, row.inset(8, 0), "C4", t.textDim, Align::right);
        }
        for (int i = 0; i < 24; ++i) {                      // a level meter
            const float v = static_cast<float>(i) / 23.0f;
            const Color lit = v < 0.62f ? t.meterLow : v < 0.85f ? t.meterMid : t.meterHigh;
            c.rect({side.x + 12 + static_cast<float>(i) * 8, side.y + 256, 6, 7}, i < 19 ? lit : t.meterOff);
            c.rect({side.x + 12 + static_cast<float>(i) * 8, side.y + 265, 6, 7}, i < 14 ? lit : t.meterOff);
        }
        {
            const gfx::ScopedClip clip(c, lanes);
            for (int bar = 0; bar < 8; ++bar) c.rect({lanes.x + static_cast<float>(bar) * lanes.w / 8, lanes.y, lanes.w / 8, lanes.h}, bar % 2 ? t.laneB : t.laneA);
            for (int beat = 0; beat < 32; ++beat) c.rect({lanes.x + static_cast<float>(beat) * lanes.w / 32, lanes.y, 1, lanes.h}, beat % 4 ? t.gridBeat : t.gridBar);
            for (int i = 0; i < 16; ++i) {
                const TrackColors& k = t.track(i);
                const RectF r{lanes.x + 6 + static_cast<float>(i % 4) * (lanes.w - 8) / 4, lanes.y + 8 + static_cast<float>(i / 4) * 60, (lanes.w - 8) / 4 - 6, 52};
                gfx::BoxStyle body;
                body.fill = k.clipTop; body.fillBottom = k.clipBottom; body.border = k.clipBorder; body.radius = t.clipRadius;
                c.box(r, body);
                body.fill = body.fillBottom = k.clipHeader; body.corners = gfx::topCorners; body.border = {0, 0, 0, 0};
                c.box({r.x + 1, r.y + 1, r.w - 2, 13}, body);
                c.text(fonts::tiny, r.x + 6, r.y + 11, ui.tr("Clip ", "片段 ") + std::to_string(i + 1), k.clipTitle);
                for (int n = 0; n < 9; ++n) c.box({r.x + 5 + static_cast<float>(n) * (r.w - 10) / 9, r.y + 20 + static_cast<float>((n * 11 + i * 5) % 26), (r.w - 10) / 9 - 2, 4}, k.note, 1.5f);
            }
            c.rect({lanes.x + lanes.w * 0.61f, lanes.y, 1.5f, lanes.h}, t.playhead);
        }
        for (int row = 0; row < 3; ++row) {
            const TrackColors& k = t.track(row * 5 + 1);
            const float y = rack.y + 12 + static_cast<float>(row) * 32;
            c.circle(rack.x + 18, y + 11, 4.5f, k.base);
            c.text(fonts::body, rack.x + 32, y + 15.5f, row == 0 ? ui.tr("Kick", "底鼓") : row == 1 ? ui.tr("Snare", "军鼓") : ui.tr("Hats", "踩镲"), t.text);
            for (int i = 0; i < 16; ++i) {
                const RectF step{rack.x + 90 + static_cast<float>(i) * 29, y, 25, 22};
                gfx::BoxStyle b;
                b.fill = (i + row) % (row + 3) == 0 ? k.base : i / 4 % 2 ? t.raised : t.raised.mix(t.panel, 0.35f);
                b.fillBottom = b.fill.darker(0.06f); b.radius = t.controlRadius; b.highlight = t.highlight;
                c.box(step, b);
            }
        }
    }
};

}  // namespace

TEST_CASE("Sheet: themes", "[.sheet][themes]") {
    for (const char* theme : kThemes) {
        Rig s(800, 420);
        s.ui.theme = &findTheme(theme);
        s.ui.chinese = true;
        auto& card = s.add<ThemeCard>(0, 0, 800, 420);
        const auto place = [&](auto& control, int x, int y, int w, int h) {
            card.addAndMakeVisible(control);
            control.setBounds(x, y, w, h);
        };
        Button normal(s.ui, {"Export", "导出"}, "export"), primary(s.ui, {"Apply", "应用"}, {}, Button::Look::primary), danger(s.ui, {"Delete", "删除"}, {}, Button::Look::danger), lit(s.ui, {"Loop", "循环"}, "repeat");
        Switch onSwitch(s.ui, {"Snap", "吸附"}), offSwitch(s.ui);
        onSwitch.setOn(true);
        lit.toggles = true;
        lit.setOn(true);
        place(normal, 16, 334, 74, 26);
        place(primary, 96, 334, 56, 26);
        place(danger, 158, 334, 56, 26);
        place(lit, 16, 368, 74, 26);
        place(onSwitch, 98, 370, 74, 22);
        place(offSwitch, 174, 370, 36, 22);
        s.settle();
        s.overlay().showContextMenu(clipMenu(), card, 520, 60);
        s.settle();
        s.hover("menu.4");
        s.run(0.5);
        s.hover("menu.4.2");
        s.ui.overlay->toast("已导出到「音乐」文件夹", Overlay::Tone::success, "显示");
        s.run(0.8);
        Sheet sheet(std::string("theme_") + theme);
        sheet.add(s.picture(2.0f));
        sheet.save(1);
    }
}

TEST_CASE("Sheet: menus", "[.sheet][menus]") {
    for (const char* theme : kThemes) {
        Stage s(640, 420, theme);
        Sheet sheet(std::string("menu_") + theme);
        s.overlay().showContextMenu(clipMenu(), *s.backdrop, 60, 60);
        s.film(sheet, 6, 1, 30, 40, 420, 340);
        s.film(sheet, 1, 6, 30, 40, 420, 340);
        s.hover("menu.4");
        s.run(0.14);
        s.film(sheet, 5, 1, 30, 40, 420, 340);
        s.run(0.2);
        s.hover("menu.4.5");
        s.film(sheet, 1, 8, 30, 40, 420, 340);
        s.click("menu.4.5");
        s.film(sheet, 5, 1, 30, 40, 420, 340);
        sheet.save(4);
    }
}

TEST_CASE("Sheet: popups and dialogs", "[.sheet][floaters]") {
    for (const char* theme : {"slate", "milk"}) {
        Stage s(640, 420, theme);
        Sheet sheet(std::string("floaters_") + theme);
        const auto film = [&](int count, int step) { s.film(sheet, count, step, 100, 40, 440, 300, 1.5f); };
        s.overlay().showPopup(std::make_unique<ColourPicker>(s.ui), *s.backdrop, {250, 90, 60, 24});
        film(5, 1);
        s.settle();
        film(1, 1);
        s.overlay().close();
        film(4, 1);
        s.settle();
        s.ui.overlay->showDialog("保存对「夏夜」的修改吗？", "不保存的话，上次保存之后的 12 处修改会丢失。", {{"不保存", DialogButton::Role::danger, {}}, {"取消", DialogButton::Role::cancel, {}}, {"保存", DialogButton::Role::primary, {}}});
        film(6, 1);
        s.settle();
        film(1, 1);
        s.overlay().close();
        film(3, 2);
        s.settle();
        s.overlay().askText("给这段起个名字", "副歌 2", {});
        s.settle();
        film(1, 1);
        sheet.save(4);
    }
}

TEST_CASE("Sheet: toasts, tooltip and value", "[.sheet][toasts]") {
    Stage s(640, 420, "slate");
    Sheet sheet("toasts");
    const auto film = [&](int count, int step) { s.film(sheet, count, step, 120, 260, 400, 150, 2.0f); };
    s.ui.overlay->toast("已导出到「音乐」文件夹", Overlay::Tone::success, "显示");
    film(8, 2);
    s.settle();
    s.ui.overlay->toast("读不出这个文件：不是音频", Overlay::Tone::error);
    film(3, 3);
    s.settle();
    s.ui.overlay->toast("读不出这个文件：不是音频", Overlay::Tone::error);
    film(2, 2);
    s.settle();
    s.ui.overlay->toast("CPU 有点忙，播放可能断续", Overlay::Tone::warning);
    s.settle();
    film(1, 1);
    s.now += 6.0;
    film(6, 2);
    sheet.save(4);

    Stage t(640, 420, "slate");
    Sheet small("bubbles");
    auto& knob = t.add<Probe>(200, 160, 40, 40, "knob");
    knob.tooltip = "撤销：移动 3 个音符\tCtrl+Z\n按住可以看到更早的步骤";
    t.input->move(220, 180);
    t.frame();
    t.sleepUntilDue();
    t.film(small, 5, 1, 120, 120, 240, 130, 2.0f);
    t.settle();
    t.film(small, 1, 1, 120, 120, 240, 130, 2.0f);
    t.input->move(10, 10);
    t.film(small, 3, 1, 120, 120, 240, 130, 2.0f);
    t.settle();
    t.overlay().showValue(knob, {0, 0, 40, 40}, "-6.3 dB");
    t.film(small, 3, 1, 120, 120, 240, 130, 2.0f);
    t.settle();
    t.overlay().showValue(knob, {0, 0, 40, 40}, "1.20 kHz");
    t.settle();
    t.film(small, 1, 1, 120, 120, 240, 130, 2.0f);
    small.save(4);
}

TEST_CASE("Sheet: dragging", "[.sheet][drag]") {
    Stage s(640, 420, "slate");
    Sheet sheet("drag");
    auto& source = s.add<Probe>(30, 80, 120, 40, "source");
    auto& shelf = s.add<Shelf>(360, 80, 220, 120, "shelf", "device");
    const auto film = [&](int count, int step) { s.film(sheet, count, step, 10, 50, 600, 230, 1.0f); };
    const auto make = [&] { return DragItem{"device", {}, "柔和电钢", "piano-keys", s.ui.theme->track(5).base}; };
    source.onDrag = [&](const juce::MouseEvent& e) { s.overlay().dragFrom(source, e, make); };
    const auto go = [&](float x, float y, int frames) {
        s.input->drag(x, y);
        for (int i = 0; i < frames; ++i) {
            s.ui.requestFrame();
            s.frame();
        }
    };
    s.input->press(90, 100);
    go(96, 104, 1);
    film(1, 1);
    for (int i = 1; i <= 6; ++i) {
        go(96 + static_cast<float>(i) * 40, 104 + static_cast<float>(i) * 8, 1);
        film(1, 1);
    }
    go(460, 140, 2);
    film(1, 1);
    film(1, 8);
    s.input->release(460, 140);
    film(4, 2);
    s.settle();
    s.input->press(90, 100);
    go(300, 200, 12);
    film(1, 1);
    s.input->release(300, 200);
    film(5, 2);
    CHECK(shelf.dropped.size() == 1);
    sheet.save(3);
}

TEST_CASE("Sheet: command palette", "[.sheet][palette]") {
    for (const char* theme : {"slate", "milk"}) {
        Stage s(760, 480, theme);
        s.command("edit_undo", "Undo", "撤销");
        s.command("track_mute", "Mute track", "静音轨道");
        s.command("tempo_set", "Set tempo", "设置速度", {required("bpm", schema::number("Beats per minute", 20, 400))}, false);
        s.command("track_add", "Add track", "添加轨道");
        s.command("export_song", "Export song", "导出歌曲");
        s.command("clip_split", "Split clips", "切开片段");
        Sheet sheet(std::string("palette_") + theme);
        const auto film = [&](int count, int step) { s.film(sheet, count, step, 60, 20, 640, 440, 1.5f); };
        openCommandPalette(s.ui);
        film(5, 1);
        s.settle();
        film(1, 1);
        openCommandPalette(s.ui);
        s.settle();
        openCommandPalette(s.ui, "sd");
        s.settle();
        film(1, 1);
        openCommandPalette(s.ui);
        s.settle();
        openCommandPalette(s.ui, "速度 128");
        s.settle();
        film(1, 1);
        openCommandPalette(s.ui);
        film(3, 1);
        sheet.save(3);
    }
}

TEST_CASE("Sheet: the moods of the cat", "[.sheet][cat]") {
    constexpr Mascot::Mood kMoods[] = {Mascot::Mood::idle, Mascot::Mood::listening, Mascot::Mood::working, Mascot::Mood::happy, Mascot::Mood::sleeping};
    Sheet sheet("cat");
    for (const char* theme : kThemes) {
        Rig s(400, 90);
        s.ui.theme = &findTheme(theme);
        for (int i = 0; i < 5; ++i) {
            auto& large = s.add<Mascot>(10 + i * 78, 10, 48, 48);
            large.zoom = 2.0f;
            large.setMood(kMoods[i]);
            s.add<Mascot>(60 + i * 78, 42, 16, 16, 16).setMood(kMoods[i]);
        }
        for (int step = 0; step < 6; ++step) {
            s.run(0.25);
            sheet.add(s.picture(2.0f));
        }
    }
    sheet.save(3);
}

TEST_CASE("Sheet: particles and the cursor of the AI", "[.sheet][particles]") {
    Stage s(640, 420, "slate");
    Sheet sheet("particles");
    const auto film = [&](int count, int step) { s.film(sheet, count, step, 150, 60, 300, 170, 2.0f); };
    s.ui.particles->sparkle(300, 140, s.ui.theme->accent, 8);
    film(4, 3);
    s.settle();
    s.ui.particles->crumble({230, 104, 180, 38}, s.ui.theme->track(3).base);
    film(10, 3);
    s.settle();
    s.ui.particles->assemble({230, 104, 180, 38}, s.ui.theme->ai);
    film(6, 2);
    s.settle();
    sheet.save(4);

    Sheet cursor("cursor");
    auto* cat = s.ui.overlay->aiCursor();
    REQUIRE(cat != nullptr);
    const auto shoot = [&](int count, int step) { s.film(cursor, count, step, 40, 40, 420, 240, 1.5f); };
    cat->moveTo({80, 104, 120, 38}, "Claude · 写和弦");
    shoot(4, 3);
    s.run(0.8);
    cat->moveTo({300, 192, 120, 38}, "Claude · 调贝斯");
    shoot(8, 3);
    s.run(0.5);
    shoot(1, 1);
    cat->idle();
    s.run(2.05);
    shoot(3, 3);
    cursor.save(4);
}
