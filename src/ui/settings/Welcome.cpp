// The page that greets a new user: pick a look, check the sound, connect an AI, start a song, and try three things
// that are good to know. Everything here can be found again in the settings.
#include "ui/Panels.h"
#include "ui/settings/Hardware.h"
#include "ui/settings/Pages.h"
#include "ui/settings/Settings.h"

#include "BitlodyAssets.h"
#include "api/ErrorText.h"
#include "core/ProjectJson.h"
#include "engine/Engine.h"
#include "ui/Particles.h"
#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string_view>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

// ------------------------------------------------------------------------------------- demo songs
struct Demo { std::string resource, name, note; };

std::optional<Json> readDemo(const std::string& resource) {
    int size = 0;
    const char* data = bitlody_assets::getNamedResource(resource.c_str(), size);
    if (data == nullptr) return std::nullopt;
    Json j = Json::parse(std::string_view(data, static_cast<std::size_t>(size)), nullptr, false);
    return j.is_object() ? std::optional<Json>(std::move(j)) : std::nullopt;
}

std::vector<Demo> demos() {
    std::vector<Demo> out;
    for (int i = 0; i < bitlody_assets::namedResourceListSize; ++i) {
        const juce::String file = juce::String::fromUTF8(bitlody_assets::originalFilenames[i]);
        if (!file.endsWithIgnoreCase(".bitlody")) continue;
        const std::string resource = bitlody_assets::namedResourceList[i];
        const auto song = readDemo(resource);
        if (!song) continue;
        const std::string name = song->value("name", std::string());
        out.push_back({resource, name.empty() ? fromJuce(file.upToLastOccurrenceOf(".", false, false)) : name, song->value("author", std::string())});
    }
    std::sort(out.begin(), out.end(), [](const Demo& a, const Demo& b) { return a.name < b.name; });
    return out;
}

// Loaded as a song that has no file yet: saving asks for a name, and the demo stays as it is.
void openDemo(UiContext& ui, const Demo& demo) {
    auto song = readDemo(demo.resource);
    auto project = song ? projectFromJson(*song) : Result<Project>(makeError("not_found", "The demo song is missing."));
    if (!project) {
        ui.overlay->toast(errorText(project.error(), ui.chinese), Overlay::Tone::error);
        return;
    }
    ui.session.newSong();
    ui.doc().load(std::move(*project));
    ui.session.songFileChanged();
    ui.engine().setPosition(0);
    ui.engine().play();
}

// With an instrument and an empty clip in its editor: the first click already makes a note.
void openEmpty(UiContext& ui) {
    if (!ui.run("song_new", {{"discard", true}})) return;
    if (!ui.run("track_add", {{"name", ui.tr("Lead", "主音")}})) return;
    const auto& track = *ui.project().tracks.front();
    ui.run("clip_add", {{"track", track.id.str()}, {"at", "1"}, {"length", "4 bars"}});
    // Nobody has done anything yet that could be undone or would have to be saved.
    ui.doc().load(ui.project());
}

// ----------------------------------------------------------------------------------------- pieces
// The cat, a greeting, and the language in reach of somebody who cannot read the rest.
class Greeting final : public View {
public:
    explicit Greeting(UiContext& context) : View(context), language_(context, {{"zh", {}, Caption("中文")}, {"en", {}, Caption("English")}}) {
        language_.id = "welcome.language";
        language_.setIndex(ui.chinese ? 0 : 1);
        language_.onChange = [this](int i) { applyLanguage(ui, i == 0); };
        addAndMakeVisible(language_);
    }
    static constexpr int kHeight = 74;
    void resized() override { language_.setBounds(82, 40, 150, 28); }
    void draw(Canvas& c) override {
        c.box({0.0f, 2.0f, 68.0f, 68.0f}, theme().accent.withAlpha(0.14f), 15.0f);
        c.sprite("cat", 10.0f, 12.0f, 3.0f);
        c.textIn(fonts::title, {82.0f, 8.0f, area().w - 82.0f, 22.0f}, ui.tr("Good to see you!", "你好，欢迎来写歌"), theme().text);
    }

private:
    Segmented language_;
};

// Something to start with. As large as a clip launcher, because it is what most people came for.
class Tile final : public Control {
public:
    Tile(UiContext& context, std::string icon, Caption title, Caption note, Tint tint) : Control(context), icon_(std::move(icon)), title_(std::move(title)), note_(std::move(note)), tint_(tint) {}
    std::function<void()> onClick;
    static constexpr int kHeight = 54;

    void draw(Canvas& c) override {
        const Theme& t = theme();
        const Overdraw room(c, area());
        const RectF face = paint::raised(c, t, area(), t.raised.mix(t.raisedHover, hover()), 7.0f, hover(), press());
        drawRipple(c, face, 7.0f, t.text);
        drawFocus(c, face, 7.0f);
        const Color tint = tint_.in(t);
        c.circle(face.x + 27.0f, face.cy(), 16.0f, tint.withAlpha(0.18f + 0.12f * hover()));
        c.icon(icon_, face.x + 18.0f, face.cy() - 9.0f, 18.0f, tint);
        const auto& note = note_.in(ui);
        const float w = face.w - 60.0f;
        c.textIn(fonts::strong, {face.x + 52.0f, note.empty() ? face.y : face.cy() - 17.0f, w, note.empty() ? face.h : 18.0f}, title_.in(ui), t.text);
        if (!note.empty()) c.textIn(fonts::small, {face.x + 52.0f, face.cy() + 1.0f, w, 15.0f}, note, t.textDim);
    }
    void mouseDown(const juce::MouseEvent& e) override {
        if (acceptPress(e)) sink(mouseX(e), mouseY(e));
    }
    void mouseUp(const juce::MouseEvent& e) override {
        const bool held = press() > 0.5f;
        rise();
        if (held && area().contains(mouseX(e), mouseY(e))) fire(onClick);
    }
    bool keyPressed(const juce::KeyPress& key) override {
        if (!isActivation(key)) return Control::keyPressed(key);
        fire(onClick);
        return true;
    }

protected:
    std::string describe() const override { return title_.in(ui); }

private:
    std::string icon_;
    Caption title_, note_;
    Tint tint_;
};

class Tiles final : public View {
public:
    using View::View;
    Tile& add(std::string icon, Caption title, Caption note, Tint tint, std::function<void()> action) {
        tiles_.push_back(std::make_unique<Tile>(ui, std::move(icon), std::move(title), std::move(note), tint));
        tiles_.back()->id = "welcome.start" + std::to_string(tiles_.size());
        tiles_.back()->onClick = std::move(action);
        addAndMakeVisible(*tiles_.back());
        return *tiles_.back();
    }
    int heightFor(int width) const {
        const int rows = (static_cast<int>(tiles_.size()) + columns(width) - 1) / columns(width);
        return rows * (Tile::kHeight + kGap) - kGap + 4;
    }
    void resized() override {
        const int n = columns(getWidth()), w = (getWidth() - (n - 1) * kGap) / n;
        for (int i = 0; i < static_cast<int>(tiles_.size()); ++i) tiles_[static_cast<std::size_t>(i)]->setBounds((i % n) * (w + kGap), (i / n) * (Tile::kHeight + kGap), w, Tile::kHeight);
    }

private:
    static constexpr int kGap = 10;
    static int columns(int width) { return width >= 330 ? 2 : 1; }
    std::vector<std::unique_ptr<Tile>> tiles_;
};

// Eight steps to try the gesture that all grids share: the left button draws, the right one clears.
class StepRow final : public View {
public:
    explicit StepRow(UiContext& context) : View(context) { id = "welcome.steps"; }
    std::function<void()> onDone;
    void draw(Canvas& c) override {
        const Theme& t = theme();
        for (int i = 0; i < kSteps; ++i) {
            const float on = lit_[static_cast<std::size_t>(i)];
            const RectF r = cell(i).inset(1.5f);
            c.box(r, {.fill = (i < 4 ? t.raised : t.inset).mix(t.accent, on), .radius = 4.0f, .border = t.line.mix(t.accent, on), .highlight = t.highlight.fade(0.4f + 0.6f * on)});
            if (flash_[static_cast<std::size_t>(i)] > 0.0f) c.glow(r, 4.0f, 6.0f, t.accent.fade(t.glow * flash_[static_cast<std::size_t>(i)]));
        }
    }
    void tick(double dt) override {
        bool busy = false;
        for (auto& s : lit_) busy = s.step(dt) || busy;
        for (auto& f : flash_) busy = f.step(dt) || busy;
        if (busy) requestFrame();
    }
    void mouseDown(const juce::MouseEvent& e) override { sweep(e); }
    void mouseDrag(const juce::MouseEvent& e) override { sweep(e); }

private:
    static constexpr int kSteps = 8;
    RectF cell(int i) const {
        const float w = area().w / static_cast<float>(kSteps);
        return {w * static_cast<float>(i), 0.0f, w, area().h};
    }
    void sweep(const juce::MouseEvent& e) {
        const int i = std::clamp(static_cast<int>(mouseX(e) / area().w * static_cast<float>(kSteps)), 0, kSteps - 1);
        const bool on = !e.mods.isPopupMenu();
        auto& s = lit_[static_cast<std::size_t>(i)];
        if ((s.target() > 0.5f) == on) return;
        s.set(on ? 1.0f : 0.0f);
        if (on) flash_[static_cast<std::size_t>(i)].trigger();
        (on ? drew_ : cleared_) = true;
        if (drew_ && cleared_ && onDone) onDone();
        requestFrame();
    }
    std::array<Spring, kSteps> lit_ = [] {
        std::array<Spring, kSteps> a;
        a.fill(Spring(0.0f, 0.1f));
        for (const std::size_t i : {std::size_t{0}, std::size_t{4}}) a[i].snap(1.0f);
        return a;
    }();
    std::array<Flash, kSteps> flash_;
    bool drew_ = false, cleared_ = false;
};

// One thing worth knowing, with something to try it on. Gets a check mark when it has been done.
class Tip final : public View {
public:
    Tip(UiContext& context, Caption text, std::unique_ptr<View> toy, int toyWidth, int toyHeight) : View(context), text_(std::move(text)), toy_(std::move(toy)), toyWidth_(toyWidth), toyHeight_(toyHeight) {
        if (toy_ != nullptr) addAndMakeVisible(*toy_);
    }
    static constexpr int kHeight = 50;
    void done() {
        if (std::exchange(done_, true)) return;
        mark_.set(1.0f);
        if (ui.particles != nullptr && ui.overlay != nullptr) {
            const RectF r = areaIn(*ui.overlay);    // which is as large as the window
            ui.particles->sparkle(r.x + 12.0f, r.cy(), theme().good, 10);
        }
        requestFrame();
    }
    void setText(Caption text) { text_ = std::move(text); }
    void resized() override {
        if (toy_ != nullptr) toy_->setBounds(getWidth() - toyWidth_, (getHeight() - toyHeight_) / 2, toyWidth_, toyHeight_);
    }
    void tick(double dt) override {
        if (ui.reducedMotion) mark_.snap(mark_.target());
        else if (mark_.step(dt)) requestFrame();
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        c.ring(12.0f, area().cy(), 8.5f, 1.5f, 0.0f, 360.0f, t.textFaint.mix(t.good, mark_));
        if (mark_ > 0.01f) c.icon("check-circle.fill", 12.0f - 11.0f * mark_, area().cy() - 11.0f * mark_, 22.0f * mark_, t.good);
        const float w = area().w - 34.0f - static_cast<float>(toyWidth_) - 12.0f, h = c.textBlock(fonts::body, {0.0f, 0.0f, w, 200.0f}, text_.in(ui), t.text, true);
        c.textBlock(fonts::body, {32.0f, (area().h - h) / 2.0f, w, h + 2.0f}, text_.in(ui), t.text.mix(t.textDim, 0.5f * mark_));
    }

private:
    Caption text_;
    std::unique_ptr<View> toy_;
    int toyWidth_, toyHeight_;
    bool done_ = false;
    Spring mark_{0.0f, 0.22f, 0.55f};
};

// The key caps of the command palette. The key works here too, but only to practise.
class PaletteKeys final : public View {
public:
    explicit PaletteKeys(UiContext& context) : View(context) {}
    void press() {
        down_.snap(1.0f);
        down_.set(0.0f);
        requestFrame();
    }
    void tick(double dt) override {             // the only answer to the key, so it also comes when there is to be less motion
        if (down_.step(dt)) requestFrame();
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const std::string keys = shortcuts(ui).text("palette.open");
        const float w = c.measure(fonts::title, keys) + 28.0f;
        const RectF face = paint::raised(c, t, {area().w - w, 3.0f, w, area().h - 8.0f}, t.raised, 6.0f, 0.0f, down_);
        c.textIn(fonts::title, face, keys, t.text, Align::center);
    }

private:
    Spring down_{0.0f, 0.24f, 0.5f};
};

// ------------------------------------------------------------------------------------------- page
class Welcome final : public ScrollView {
public:
    explicit Welcome(UiContext& context) : ScrollView(context) {
        id = "welcome";
        auto columns = std::make_unique<Columns>(ui);
        columns_ = columns.get();
        setContent(std::move(columns));
        contentHeight = [this](int width) { return columns_->layOut(width); };
        columns_->left.onDirty = columns_->right.onDirty = [this] { layOut(); };
        edge = Tint(dialogFace);
        buildLeft(columns_->left);
        buildRight(columns_->right);
        changed_ = shortcuts(ui).changed.connect([this] { requestFrame(); });
        refreshSound();
    }

    bool keyPressed(const juce::KeyPress& key) override {
        const Shortcut* s = shortcuts(ui).find(key, scope::everywhere);
        if (s == nullptr || s->id != "palette.open") return ScrollView::keyPressed(key);
        paletteKeys_->press();
        paletteTip_->done();
        return true;
    }

private:
    // Side by side when there is room, otherwise one below the other.
    struct Columns final : View {
        explicit Columns(UiContext& context) : View(context), left(context), right(context) {
            addAndMakeVisible(left);
            addAndMakeVisible(right);
        }
        int layOut(int width) {
            constexpr int kGap = 12;
            const bool wide = width >= 700;
            const int lw = wide ? (width - kGap) * 47 / 100 : width, rw = wide ? width - kGap - lw : width;
            const int lh = left.layOut(lw), rh = right.layOut(rw);
            left.setBounds(0, 0, lw, lh);
            right.setBounds(wide ? lw + kGap : 0, wide ? 0 : lh + 14, rw, rh);
            return wide ? std::max(lh, rh) : lh + 14 + rh;
        }
        Form left, right;
    };

    void buildLeft(Form& form) {
        form.block(std::make_unique<Greeting>(ui), [](int) { return Greeting::kHeight; }, true);
        form.group({"Pick a look", "挑一个样子"});
        themes_ = &form.block(std::make_unique<ThemeChooser>(ui), [this](int w) { return themes_->heightFor(w); }, true);

        form.group({"Sound", "声音"});
        sound_ = &form.row({}, {});
        output_ = &sound_->put(std::make_unique<Dropdown>(ui, std::vector<Dropdown::Option>()), 150, 28);
        output_->id = "welcome.output";
        output_->onChange = [this](int i) {
            const auto now = hardware().audio(ui);
            if (i >= static_cast<int>(now.outputs.size())) return;
            const auto result = hardware().setAudio(ui, {{"output", now.outputs[static_cast<std::size_t>(i)]}});
            if (!result.ok()) ui.overlay->toast(errorText(result.error(), ui.chinese), Overlay::Tone::warning);
            refreshSound();
        };
        test_ = &sound_->put(std::make_unique<Button>(ui, Caption{"Test", "试听"}, "music-note"), 78, 28);
        test_->id = "welcome.test";
        test_->onClick = [this] { hardware().playTest(ui); };
    }

    void buildRight(Form& form) {
        form.group({"Start with", "从这里开始"});
        tiles_ = &form.block(std::make_unique<Tiles>(ui), [this](int w) { return tiles_->heightFor(w); }, true);
        tiles_->add("file-plus", {"Empty song", "空白歌曲"}, {"With one instrument", "带一件乐器"}, &Theme::accent, [this] { leave([u = &ui] { openEmpty(*u); }); });
        for (const auto& demo : demos()) tiles_->add("play.fill", Caption(demo.name), Caption{"Demo song", "示例歌曲"}, &Theme::play, [this, demo] { leave([u = &ui, demo] { openDemo(*u, demo); }); });
        tiles_->add("folder-open", {"Open a song", "打开歌曲"}, {"From this computer", "从这台电脑"}, &Theme::textDim, [this] {
            const auto open = ui.window.onOpenSong; // asks about changes on its own
            ui.overlay->close();
            if (open) open();
        });

        form.group({"Good to know", "三个小窍门"}, {"Try them here.", "可以直接在这里试。"});
        auto knob = std::make_unique<Knob>(ui, ParamSpec::percent("try", "Try me", "试试我", 50.0));
        Knob* const k = knob.get();
        k->id = "welcome.knob";
        k->setValue(72.0);
        auto* knobTip = &form.block(std::make_unique<Tip>(ui, Caption{"Drag a knob up or down. Shift is finer, a double click brings the standard value back.", "上下拖动旋钮；按住 Shift 更精细，双击恢复默认值。"}, std::move(knob), 44, 44), [](int) { return Tip::kHeight; });
        k->onChange = [this, knobTip](double value) {
            if (std::abs(value - 50.0) > 0.001) turned_ = true;
            else if (turned_) knobTip->done();
        };
        auto steps = std::make_unique<StepRow>(ui);
        StepRow* const s = steps.get();
        auto* stepTip = &form.block(std::make_unique<Tip>(ui, Caption{"The left button draws notes and steps, the right one clears them. Drag to do many.", "左键画，右键擦；按住拖动可以连续画、连续擦。"}, std::move(steps), 168, 26), [](int) { return Tip::kHeight; });
        s->onDone = [stepTip] { stepTip->done(); };
        auto keys = std::make_unique<PaletteKeys>(ui);
        paletteKeys_ = keys.get();
        paletteTip_ = &form.block(std::make_unique<Tip>(ui, Caption{"This key finds everything: commands, instruments, sounds, settings. Press it!", "这个快捷键能找到一切：命令、乐器、音色、设置。按一下试试！"}, std::move(keys), 96, 36), [](int) { return Tip::kHeight; });

        form.group({"Your AI", "你的 AI"});
        auto& ai = form.row({"Make music together", "一起写歌"}, {"It listens, suggests and plays along. You can undo all of it", "Claude、Codex 等可以听歌、提建议、一起写，每一步都能撤销"});
        ai.setIcon("robot", &Theme::ai);
        help_ = clientHelp(ui);
        std::vector<Dropdown::Option> programs;
        for (const auto& h : help_) programs.push_back({Caption(h.title)});
        program_ = &ai.put(std::make_unique<Dropdown>(ui, std::move(programs)), 128, 28);
        program_->id = "welcome.program";
        connect_ = &ai.put(std::make_unique<Button>(ui, Caption{"Connect", "接入"}, "plugs"), 100, 28);
        connect_->id = "welcome.connect";
        connect_->onClick = [this] { connect(); };
    }

    void refreshSound() {
        const auto s = hardware().audio(ui);
        std::vector<Dropdown::Option> options;
        int index = -1;
        for (std::size_t i = 0; i < s.outputs.size(); ++i) {
            options.push_back({Caption(s.outputs[i])});
            if (s.outputs[i] == s.output) index = static_cast<int>(i);
        }
        output_->setOptions(std::move(options));
        output_->setIndex(index);
        output_->setText(s.outputs.empty() ? Caption{"None found", "没有找到"} : index < 0 ? Caption{"Choose...", "请选择…"} : Caption());
        test_->setEnabled(s.open);
        sound_->setIcon(s.open ? "speaker-high" : "speaker-slash", s.open ? Tint(&Theme::good) : Tint(&Theme::warn));
        sound_->setLabel(s.open ? Caption{"Ready", "就绪"} : Caption{"No sound yet", "还没有声音"});
        const auto latency = std::to_string(std::lround(s.latencyMs)) + " ms";
        sound_->setNote(s.open ? Caption{latency + " delay", "延迟 " + latency} : s.outputs.empty() ? Caption{"Connect headphones or speakers", "请接上耳机或音箱"} : Caption{"Choose where you want to hear it", "选择从哪里发声"});
    }

    void connect() {
        const int i = program_->index();
        if (i < 0 || i >= static_cast<int>(help_.size())) return;
        connect_->setEnabled(false);
        const auto answer = ui.ask("client_setup");
        const std::string cli = answer.ok() ? answer.value().data.value("program", std::string()) : std::string();
        const auto& client = help_[static_cast<std::size_t>(i)];
        hardware().connectClient(ui, cli, client.id, [self = juce::Component::SafePointer<Welcome>(this), title = client.title, note = client.note](bool ok, std::string) {
            if (self == nullptr) return;
            self->connect_->setEnabled(true);
            if (ok) self->ui.overlay->toast(title + self->ui.tr(" knows Bitlody now. ", " 已接入 Bitlody。") + note, Overlay::Tone::success);
            else self->ui.overlay->toast(self->ui.tr("That did not work. Settings > AI shows how to do it by hand.", "没有成功，可以在“设置 › AI”里手动接入。"), Overlay::Tone::warning);
        });
    }

    // Closes the page and does something to the song, after asking when there is something to lose.
    void leave(std::function<void()> then) {
        const auto go = [self = juce::Component::SafePointer<Welcome>(this), then = std::move(then)] {
            if (self == nullptr) return;
            const auto next = then;                 // this page goes with the dialog
            self->ui.overlay->close();
            next();
        };
        if (!ui.doc().isModified()) {
            go();
            return;
        }
        ui.overlay->showDialog(ui.tr("Leave the open song?", "放弃当前的歌曲？"), ui.tr("It has changes that are not saved yet.", "它还有没保存的修改。"),
                               {{ui.tr("Cancel", "取消"), DialogButton::Role::cancel, {}}, {ui.tr("Don't save", "不保存"), DialogButton::Role::danger, go}});
    }

    Columns* columns_ = nullptr;
    ThemeChooser* themes_ = nullptr;
    Form::Row* sound_ = nullptr;
    Dropdown *output_ = nullptr, *program_ = nullptr;
    Button *test_ = nullptr, *connect_ = nullptr;
    Tiles* tiles_ = nullptr;
    PaletteKeys* paletteKeys_ = nullptr;
    Tip* paletteTip_ = nullptr;
    std::vector<ClientHelp> help_;
    bool turned_ = false;
    Connection changed_;
};

}  // namespace

std::unique_ptr<View> createWelcome(UiContext& ui) { return std::make_unique<Welcome>(ui); }

}  // namespace bitlody::ui
