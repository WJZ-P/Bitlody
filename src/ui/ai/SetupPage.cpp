#include "ui/ai/SetupPage.h"

#include "api/ApiServer.h"
#include "ui/ai/Texts.h"
#include "ui/controls/Paint.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

namespace bitlody::ui::ai {

namespace fonts = gfx::fonts;
using Who = assistant::Service;

namespace {

constexpr int kPadding = 12, kFieldHigh = 27;

// "claude-code" and "Claude Code" are the same program.
std::string plainName(const std::string& name) { return fromJuce(toJuce(name).toLowerCase().retainCharacters("abcdefghijklmnopqrstuvwxyz")); }

}  // namespace

// ------------------------------------------------------------------------------------------- title
class SetupPage::Head final : public Block {
public:
    explicit Head(UiContext& context) : Block(context), back_(context, "arrow-left", {"Back to the conversation", "返回对话"}, Button::Look::flat) {
        back_.id = "ai.setup.back";
        addChildComponent(back_);
        back_.setBounds(6, 0, 26, 26);
    }
    Button& back() { return back_; }
    int heightFor(int width) override {
        text_ = ui.gfx.text.wrap(fonts::small, ui.tr("It hears the song, sees the project and uses the same tools as you. Every step can be undone.", "它能听歌、看工程，每一步都能撤销。"), static_cast<float>(width) - 2.0f * kSide);
        return 30 + 16 * static_cast<int>(text_.size());
    }
    void draw(Canvas& c) override {
        const float x = back_.isVisible() ? 38.0f : kSide;
        c.textIn(fonts::title, {x, 0.0f, area().w - x - kSide, 26.0f}, ui.tr("Who should help you?", "让谁来帮你？"), theme().text);
        float y = 29.0f;
        for (const auto& line : text_) {
            c.textIn(fonts::small, {kSide, y, area().w - 2.0f * kSide + 4.0f, 16.0f}, line, theme().textDim);
            y += 16.0f;
        }
    }

private:
    IconButton back_;
    std::vector<std::string> text_;
};

// ---------------------------------------------------------------------------------------- services
// A card that opens when its title is clicked. One is open at a time.
class SetupPage::Service : public Block {
public:
    Service(UiContext& context, assistant::Assistant& assistant, Who service, const char* name, std::string icon, Caption title) : Block(context), who(service), assistant_(assistant), icon_(std::move(icon)), title_(std::move(title)) { id = name; }
    std::function<void()> onOpen, onDone;
    const Who who;

    virtual void refresh() = 0;
    void setOpen(bool open) {
        open_ = open;
        size_.set(open ? 1.0f : 0.0f);
        requestFrame();
    }
    bool isOpen() const noexcept { return open_; }

    int heightFor(int width) override {
        inner_ = layOutContent(kHead + 2, static_cast<int>(kSide) + kPadding, width - static_cast<int>(kSide) - kPadding);
        const float open = std::clamp(size_.value(), 0.0f, 1.0f);
        return kHead + static_cast<int>(std::lround(static_cast<float>(inner_ - kHead + 12) * open));
    }
    void tick(double dt) override {
        Block::tick(dt);
        hover_.set(over_ ? 1.0f : 0.0f);
        if (ui.reducedMotion) hover_.snap(hover_.target());
        else if (hover_.step(dt)) requestFrame();
        if (!size_.moving()) return;
        if (ui.reducedMotion) size_.snap(size_.target());
        else size_.step(dt);
        requestFrame();
        if (auto* parent = getParentComponent()) parent->resized();
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        const RectF r{kSide, 0.0f, area().w - 2.0f * kSide, area().h};
        c.box(r, t.panelHeader.mix(t.raised, 0.35f * hover_), 8.0f);
        const bool active = assistant_.setup().service == who;
        if (active) c.outline(r, t.ai.fade(0.6f), 8.0f);
        c.box({r.x + 10.0f, 9.0f, 30.0f, 30.0f}, active ? t.aiSoft : t.inset, 8.0f);
        c.iconIn(icon_, {r.x + 10.0f, 9.0f, 30.0f, 30.0f}, 16.0f, active ? t.ai : t.textDim);
        const float x = r.x + 50.0f, end = r.right() - 28.0f;
        c.textIn(fonts::strong, {x, 7.0f, end - x, 18.0f}, title_.in(ui), t.text);
        c.textIn(fonts::small, {x, 24.0f, end - x, 16.0f}, note_, noteWarns_ ? t.warn : t.textDim);
        if (active) c.icon("check-circle.fill", r.right() - 25.0f, 17.0f, 14.0f, t.ai);
        else c.icon(open_ ? "caret-up" : "caret-down", r.right() - 23.0f, 19.0f, 10.0f, t.textFaint);
        if (size_ > 0.01f) drawContent(c);
    }
    void mouseMove(const juce::MouseEvent& e) override { over_ = mouseY(e) < static_cast<float>(kHead) && mouseX(e) > kSide && mouseX(e) < area().w - kSide; requestFrame(); }
    void mouseExit(const juce::MouseEvent& e) override {
        over_ = false;
        Block::mouseExit(e);
    }
    void mouseUp(const juce::MouseEvent& e) override {
        Block::mouseUp(e);
        if (over_ && !e.mods.isPopupMenu() && onOpen) onOpen();
    }

protected:
    static constexpr int kHead = 48;
    virtual int layOutContent(int y, int left, int right) = 0;      // returns where it ends
    virtual void drawContent(Canvas&) {}
    void setNote(std::string text, bool warns = false) {
        note_ = std::move(text);
        noteWarns_ = warns;
        requestFrame();
    }
    void changedHeight() { if (auto* parent = getParentComponent()) parent->resized(); }

    // Text that belongs to the content: wrapped once per layout.
    struct Paragraph { std::vector<std::string> lines; int y = 0; };
    int put(Paragraph& p, const std::string& text, int y, int left, int right) {
        p.y = y;
        p.lines = text.empty() ? std::vector<std::string>() : ui.gfx.text.wrap(fonts::small, text, static_cast<float>(right - left));
        return y + 16 * static_cast<int>(p.lines.size()) + (p.lines.empty() ? 0 : 6);
    }
    void draw(Canvas& c, const Paragraph& p, Color ink) const {
        float y = static_cast<float>(p.y);
        const float x = kSide + static_cast<float>(kPadding);
        for (const auto& line : p.lines) {
            c.textIn(fonts::small, {x, y, area().w - 2.0f * x + 4.0f, 16.0f}, line, ink);
            y += 16.0f;
        }
    }
    // The visible ones in a row, or in several when the panel is narrow. Returns where the last one ends.
    juce::Point<int> placeRow(std::initializer_list<Button*> buttons, int y, int left, int right, int gap) {
        int x = left;
        for (Button* b : buttons) {
            if (!b->isVisible()) continue;
            const int w = std::min(right - left, b->idealWidth() + (b->look == Button::Look::primary ? 16 : 0));
            if (x > left && x + w > right) {
                x = left;
                y += 30;
            }
            b->setBounds(x, y, w, 26);
            x += w + gap;
        }
        return {x, y};
    }
    void prepare(Button& b, const char* name) {
        b.id = name;
        b.font = fonts::small;
        addAndMakeVisible(b);
    }

    assistant::Assistant& assistant_;

private:
    const std::string icon_;
    const Caption title_;
    std::string note_;
    bool noteWarns_ = false, open_ = false, over_ = false;
    int inner_ = kHead;
    Spring size_{0.0f, 0.2f}, hover_{0.0f, 0.09f};
};

// ---- The program that is installed on this computer
class SetupPage::ClaudeCode final : public Service {
public:
    ClaudeCode(UiContext& context, assistant::Assistant& assistant)
        : Service(context, assistant, Who::claudeCode, "ai.setup.service.code", "terminal-window", {"Claude Code on this computer", "这台电脑上的 Claude Code"}), use_(context, {"Use it", "使用"}, {}, Button::Look::primary), again_(context, {"Look again", "再找一次"}, "arrow-clockwise"),
          install_(context, {"How to install it", "如何安装"}, "arrow-square-out", Button::Look::flat), spinner_(context, &Theme::ai) {
        prepare(use_, "ai.setup.code.use");
        prepare(again_, "ai.setup.code.again");
        prepare(install_, "ai.setup.code.install");
        addAndMakeVisible(spinner_);
        use_.tint = &Theme::ai;
        use_.onClick = [this] {
            auto s = assistant_.setup();
            s.service = Who::claudeCode;
            assistant_.configure(std::move(s));
            if (const auto done = onDone) done();
        };
        again_.onClick = [this] { assistant_.lookForClaude(); };
        install_.onClick = [] { browser()("https://claude.com/claude-code"); };
    }
    void refresh() override {
        const auto& found = assistant_.claude();
        const bool looking = assistant_.isLooking();
        setNote(looking ? ui.tr("Looking for it...", "正在查找…") : found.found() ? ui.tr("Version ", "版本 ") + found.version + ui.tr(" · no key needed", " · 不需要密钥") : ui.tr("No key needed", "不需要密钥"));
        use_.setVisible(found.found());
        again_.setVisible(!found.found());
        again_.setEnabled(!looking);
        install_.setVisible(!found.found() && !looking);
        spinner_.setSpinning(looking);
        spinner_.setVisible(looking);
        changedHeight();
    }

protected:
    int layOutContent(int y, int left, int right) override {
        y = put(text_, assistant_.claude().found() ? ui.tr("It runs in the background with your sign-in and your plan. Here it only gets the tools of Bitlody: no files, no terminal.", "在后台运行，使用你已登录的账户和套餐。在这里它只能用 Bitlody 的工具，碰不到文件和终端。")
                                                   : ui.tr("If you have Claude Code, Bitlody can use it with your sign-in and your plan.", "如果你装了 Claude Code，Bitlody 可以直接用你的账户和套餐。"), y, left, right);
        const auto end = placeRow({&use_, &again_, &install_}, y, left, right, 6);
        spinner_.setBounds(end.x + 2, end.y + 5, 16, 16);
        return end.y + 26;
    }
    void drawContent(Canvas& c) override { draw(c, text_, theme().textDim); }

private:
    Button use_, again_, install_;
    Spinner spinner_;
    Paragraph text_;
};

// ---- Claude with a key
class SetupPage::ClaudeKey final : public Service {
public:
    ClaudeKey(UiContext& context, assistant::Assistant& assistant)
        : Service(context, assistant, Who::claudeKey, "ai.setup.service.key", "cloud", {"Claude with a key", "Claude（用密钥）"}), key_(context, {"sk-ant-...", "sk-ant-…"}, "lock-simple"), address_(context, {"https://api.anthropic.com", "https://api.anthropic.com"}, "globe"),
          use_(context, {"Use it", "使用"}, {}, Button::Look::primary), get_(context, {"Get a key", "获取密钥"}, "arrow-square-out", Button::Look::flat), forget_(context, {"Remove the key", "移除密钥"}, {}, Button::Look::flat),
          other_(context, {"Another address", "自定义地址"}, "caret-right", Button::Look::flat), spinner_(context, &Theme::ai) {
        key_.id = "ai.setup.key";
        key_.setPassword(true);
        key_.commitsOnLeave = false;
        key_.onChange = [this](const std::string&) {
            problem_.clear();
            key_.setInvalid(false);
            refresh();
        };
        key_.onCommit = [this](const std::string&) { use(); };
        address_.id = "ai.setup.key.address";
        address_.setText(assistant.setup().claudeAddress);
        hasAddress_ = !assistant.setup().claudeAddress.empty();
        addAndMakeVisible(key_);
        addChildComponent(address_);
        prepare(use_, "ai.setup.key.use");
        prepare(get_, "ai.setup.key.get");
        prepare(forget_, "ai.setup.key.forget");
        prepare(other_, "ai.setup.key.other");
        addAndMakeVisible(spinner_);
        spinner_.setSpinning(false);
        use_.tint = &Theme::ai;
        use_.onClick = [this] { use(); };
        get_.onClick = [] { browser()("https://platform.claude.com/settings/keys"); };
        forget_.onClick = [this] {
            assistant_.forgetKey(Who::claudeKey);
            refresh();
        };
        other_.iconSize = 10.0f;
        other_.onClick = [this] {
            hasAddress_ = !hasAddress_;
            other_.setIcon(hasAddress_ ? "caret-down" : "caret-right");
            refresh();
        };
    }
    void refresh() override {
        const bool has = assistant_.hasKey(Who::claudeKey);
        setNote(has ? ui.tr("The key is stored by the system", "密钥保存在系统里") : ui.tr("You pay for what you use", "按用量付费"));
        key_.placeholder = has ? Caption{"Another key", "换一个密钥"} : Caption{"sk-ant-...", "sk-ant-…"};
        use_.setText(key_.isEmpty() || !has ? Caption{"Use it", "使用"} : Caption{"Check and use", "检查并使用"});
        use_.setEnabled(!busy_ && (has || !key_.isEmpty()));
        forget_.setVisible(has);
        get_.setVisible(!has);
        address_.setVisible(hasAddress_);
        spinner_.setSpinning(busy_);
        changedHeight();
    }

protected:
    int layOutContent(int y, int left, int right) override {
        key_.setBounds(left, y, right - left, kFieldHigh);
        y += kFieldHigh + 7;
        if (hasAddress_) {
            address_.setBounds(left, y, right - left, kFieldHigh);
            y += kFieldHigh + 7;
        }
        y = put(text_, !problem_.empty() ? problem_
                       : juce::SystemStats::getOperatingSystemType() & juce::SystemStats::Windows ? std::string(ui.tr("The key is kept in the credential manager of Windows, never in the song.", "密钥只保存在 Windows 凭据管理器里，不会写进歌曲。"))
                                                                                                   : std::string(ui.tr("The key is kept in the keychain, never in the song.", "密钥只保存在系统钥匙串里，不会写进歌曲。")), y, left, right);
        const auto end = placeRow({&use_, &get_, &forget_}, y, left, right, 4);
        spinner_.setBounds(end.x + 4, end.y + 5, 16, 16);
        y = end.y + 26 + 4;
        other_.setBounds(left - 10, y, other_.idealWidth(), 22);
        return y + 20;
    }
    void drawContent(Canvas& c) override { draw(c, text_, problem_.empty() ? theme().textDim : theme().warn); }

private:
    void use() {
        if (busy_) return;
        auto s = assistant_.setup();
        const std::string address = hasAddress_ ? assistant::trimmed(address_.text()) : std::string();
        const bool moved = s.claudeAddress != address;
        s.claudeAddress = address;
        if (key_.isEmpty()) {
            s.service = Who::claudeKey;
            assistant_.configure(std::move(s));
            if (!assistant_.hasKey(Who::claudeKey)) {               // keys belong to their address
                problem_ = ui.tr("There is no key for this address yet.", "这个地址还没有密钥。");
                refresh();
            } else if (const auto done = onDone) done();
            return;
        }
        if (moved) assistant_.configure(std::move(s));
        busy_ = true;
        problem_.clear();
        refresh();
        assistant_.useKey(Who::claudeKey, key_.text(), [self = juce::Component::SafePointer<ClaudeKey>(this)](Result<void> r) {
            if (self == nullptr) return;
            self->busy_ = false;
            if (!r) {
                self->problem_ = setupProblem(self->ui, r.error());
                self->key_.setInvalid(r.error().code == "bad_key");
            }
            const bool works = r.ok() || r.error().code == "not_stored";
            if (works) self->key_.clear();
            self->refresh();
            if (r.ok())
                if (const auto done = self->onDone) done();
        });
    }

    TextField key_, address_;
    Button use_, get_, forget_, other_;
    Spinner spinner_;
    Paragraph text_;
    std::string problem_;
    bool busy_ = false, hasAddress_ = false;
};

// ---- Anything that speaks the OpenAI protocol, above all models on this computer
class SetupPage::Other final : public Service {
public:
    Other(UiContext& context, assistant::Assistant& assistant)
        : Service(context, assistant, Who::other, "ai.setup.service.other", "cpu", {"Another model", "其他模型"}), address_(context, {"http://localhost:11434/v1", "http://localhost:11434/v1"}, "globe"), key_(context, {"Key, if it needs one", "密钥（如果需要）"}, "lock-simple"),
          model_(context, {"Model", "模型"}, "cpu"), known_(context, "caret-down", {"Known services", "常见的服务"}), list_(context, "caret-down", {"Models of this server", "这个服务器上的模型"}), use_(context, {"Use it", "使用"}, {}, Button::Look::primary), spinner_(context, &Theme::ai) {
        const auto& s = assistant.setup();
        address_.id = "ai.setup.other.address";
        address_.setText(s.otherAddress);
        key_.id = "ai.setup.other.key";
        key_.setPassword(true);
        key_.commitsOnLeave = false;
        model_.id = "ai.setup.other.model";
        model_.setText(s.otherModel);
        for (TextField* f : {&address_, &key_, &model_}) {
            f->onChange = [this](const std::string&) {
                problem_.clear();
                refresh();
            };
            addAndMakeVisible(*f);
        }
        known_.id = "ai.setup.other.known";
        list_.id = "ai.setup.other.list";
        for (IconButton* b : {&known_, &list_}) {
            b->iconSize = 11.0f;
            addAndMakeVisible(*b);
        }
        prepare(use_, "ai.setup.other.use");
        use_.tint = &Theme::ai;
        addAndMakeVisible(spinner_);
        spinner_.setSpinning(false);
        known_.onClick = [this] { showKnown(); };
        list_.onClick = [this] { showModels(); };
        use_.onClick = [this] { use(); };
    }
    void refresh() override {
        const auto& s = assistant_.setup();
        setNote(!s.otherModel.empty() ? assistant::modelName(s.otherModel) : ui.tr("Ollama, LM Studio, OpenRouter...", "Ollama、LM Studio、OpenRouter…"));
        use_.setEnabled(!busy_ && !address_.isEmpty() && !model_.isEmpty());
        list_.setEnabled(!busy_ && !address_.isEmpty());
        spinner_.setSpinning(busy_);
        changedHeight();
    }

protected:
    int layOutContent(int y, int left, int right) override {
        const std::pair<TextField*, IconButton*> rows[] = {{&address_, &known_}, {&key_, nullptr}, {&model_, &list_}};
        for (const auto& [field, button] : rows) {
            field->setBounds(left, y, right - left - (button != nullptr ? 32 : 0), kFieldHigh);
            if (button != nullptr) button->setBounds(right - 28, y, 28, kFieldHigh);
            y += kFieldHigh + 7;
        }
        y = put(text_, !problem_.empty() ? problem_ : std::string(ui.tr("The model has to be able to use tools. Models on this computer keep everything here.", "模型需要支持工具调用。用本机模型时，所有内容都留在这台电脑上。")), y, left, right);
        use_.setBounds(left, y, use_.idealWidth() + 16, 26);
        spinner_.setBounds(use_.getRight() + 8, y + 5, 16, 16);
        return y + 26;
    }
    void drawContent(Canvas& c) override { draw(c, text_, problem_.empty() ? theme().textDim : theme().warn); }

private:
    void showKnown() {
        struct Known { const char *name, *address; };
        static constexpr Known kKnown[] = {{"Ollama", "http://localhost:11434/v1"}, {"LM Studio", "http://localhost:1234/v1"}, {"OpenAI", "https://api.openai.com/v1"}, {"OpenRouter", "https://openrouter.ai/api/v1"}, {"DeepSeek", "https://api.deepseek.com/v1"}};
        std::vector<MenuItem> items;
        for (const auto& k : kKnown)
            items.push_back(item(std::string(k.name) + " · " + k.address, {}, [self = juce::Component::SafePointer<Other>(this), address = std::string(k.address)] {
                if (self != nullptr) self->address_.replaceAll(address);
            }));
        if (ui.overlay != nullptr) ui.overlay->showMenu(std::move(items), known_, known_.area());
    }
    void showModels() {
        busy_ = true;
        problem_.clear();
        refresh();
        assistant_.listModels(assistant::trimmed(address_.text()), key_.text(), [self = juce::Component::SafePointer<Other>(this)](Result<std::vector<std::string>> models) {
            if (self == nullptr) return;
            self->busy_ = false;
            if (!models) self->problem_ = setupProblem(self->ui, models.error());
            else if (models->empty()) self->problem_ = self->ui.tr("The server has no models yet.", "服务器上还没有模型。");
            self->refresh();
            if (!models || models->empty() || self->ui.overlay == nullptr) return;
            std::vector<MenuItem> items;
            for (const auto& m : *models) {
                items.push_back(item(m, {}, [self, m] { if (self != nullptr) self->model_.replaceAll(m); }));
                items.back().checked = m == self->model_.text();
            }
            self->ui.overlay->showMenu(std::move(items), self->list_, self->list_.area());
        });
    }
    void use() {
        busy_ = true;
        problem_.clear();
        auto s = assistant_.setup();
        s.otherAddress = assistant::trimmed(address_.text());
        s.otherModel = assistant::trimmed(model_.text());
        assistant_.configure(s);
        refresh();
        const auto finished = [self = juce::Component::SafePointer<Other>(this)](const Result<void>& r) {
            if (self == nullptr) return;
            self->busy_ = false;
            if (!r) self->problem_ = setupProblem(self->ui, r.error());
            else self->key_.clear();
            self->refresh();
            if (r.ok())
                if (const auto done = self->onDone) done();
        };
        if (!key_.isEmpty()) {
            assistant_.useKey(Who::other, key_.text(), finished);
            return;
        }
        // Without a key there is still something that can be wrong.
        assistant_.listModels(s.otherAddress, {}, [self = juce::Component::SafePointer<Other>(this), finished](const Result<std::vector<std::string>>& models) {
            if (self == nullptr) return;
            if (!models && models.error().code != "no_model" && models.error().code != "bad_request") {
                finished(models.error());
                return;
            }
            auto now = self->assistant_.setup();
            now.service = Who::other;
            self->assistant_.configure(std::move(now));
            finished({});
        });
    }

    TextField address_, key_, model_;
    IconButton known_, list_;
    Button use_;
    Spinner spinner_;
    Paragraph text_;
    std::string problem_;
    bool busy_ = false;
};

// ---------------------------------------------------------------------- programs that work from outside
class SetupPage::Clients final : public Block {
public:
    explicit Clients(UiContext& context) : Block(context), more_(context, {"More about connections", "更多连接设置"}, "gear-six", Button::Look::flat) {
        gap = 20;
        more_.id = "ai.setup.more";
        more_.font = fonts::small;
        more_.onClick = [this] { ui.window.showSettings("ai"); };
        addAndMakeVisible(more_);
        const auto answer = ui.ask("client_setup");
        if (!answer.ok()) return;
        for (const auto& c : answer->data.value("clients", Json::array())) {
            Row r;
            r.title = c.value("title", std::string());
            r.text = c.value("command", std::string());
            r.command = !r.text.empty();
            if (!r.command) r.text = c.value("text", std::string());
            if (const auto files = c.find("files"); files != c.end() && !files->empty() && files->front().is_string()) r.file = files->front().get<std::string>();
            r.note = {c.value("note", std::string()), c.value("noteZh", std::string())};
            r.copy = std::make_unique<Button>(ui, r.command ? Caption{"Copy command", "复制命令"} : Caption{"Copy settings", "复制配置"}, "copy", Button::Look::flat);
            r.copy->id = "ai.setup.copy." + c.value("id", std::string());
            r.copy->font = fonts::small;
            r.copy->iconSize = 12.0f;
            r.copy->setTip(r.command ? Caption{"Run it once in a terminal", "在终端里运行一次即可"} : Caption{"Add it to " + r.file, "添加到 " + r.file});
            r.copy->onClick = [this, i = rows_.size()] { copy(rows_[i]); };
            addAndMakeVisible(*r.copy);
            rows_.push_back(std::move(r));
        }
    }
    void refresh() {
        const auto* server = ui.session.server();
        const auto clients = server != nullptr ? server->clients() : std::vector<ApiClient>();
        for (auto& r : rows_) {
            const std::string own = plainName(r.title);
            r.connected = std::any_of(clients.begin(), clients.end(), [&](const ApiClient& c) { return plainName(c.name) == own; });
        }
        closed_ = server == nullptr && ui.session.options().startServer;
        requestFrame();
    }
    int heightFor(int width) override {
        text_ = ui.gfx.text.wrap(fonts::small, closed_ ? ui.tr("The connection for other programs is switched off in the settings.", "“其他程序的连接”已在设置里关闭。") : ui.tr("They can listen to this song and change it, too. What they do appears here.", "接入后也能听歌、改歌，做了什么都显示在这里。"), static_cast<float>(width) - 2.0f * kSide);
        int y = 24 + 16 * static_cast<int>(text_.size()) + 6;
        rowsY_ = y;
        for (auto& r : rows_) {
            const int w = r.copy->idealWidth();
            r.copy->setBounds(width - static_cast<int>(kSide) - w, y + 2, w, 24);
            y += kRow;
        }
        more_.setBounds(static_cast<int>(kSide) - 10, y + 4, more_.idealWidth(), 24);
        return y + 30;
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        c.textIn(fonts::strong, {kSide, 0.0f, area().w - 2.0f * kSide, 20.0f}, ui.tr("Work from another AI program", "从别的 AI 程序里用"), t.text);
        float y = 23.0f;
        for (const auto& line : text_) {
            c.textIn(fonts::small, {kSide, y, area().w - 2.0f * kSide + 4.0f, 16.0f}, line, closed_ ? t.warn : t.textDim);
            y += 16.0f;
        }
        y = static_cast<float>(rowsY_);
        for (const auto& r : rows_) {
            c.icon(r.connected ? "check-circle.fill" : "robot", kSide + 2.0f, y + 7.0f, 14.0f, r.connected ? t.good : t.textDim);
            const float x = kSide + 24.0f;
            c.textIn(fonts::body, {x, y, static_cast<float>(r.copy->getX()) - x - 4.0f, static_cast<float>(kRow) - 2.0f}, r.title, t.text);
            y += static_cast<float>(kRow);
        }
    }

private:
    struct Row {
        std::string title, text, file;
        Caption note;
        bool command = true, connected = false;
        std::unique_ptr<Button> copy;
    };
    static constexpr int kRow = 28;
    void copy(const Row& r) {
        clipboard().write(r.text);
        if (ui.overlay == nullptr) return;
        const std::string what = r.command ? ui.tr("Copied. Run it in a terminal. ", "已复制，在终端里运行一次。") : ui.tr("Copied. Add it to ", "已复制，请添加到 ") + r.file + ui.tr(". ", "。");
        ui.overlay->toast(what + r.note.in(ui), Overlay::Tone::success);
    }
    std::vector<Row> rows_;
    std::vector<std::string> text_;
    Button more_;
    int rowsY_ = 0;
    bool closed_ = false;
};

// -------------------------------------------------------------------------------------------- page
SetupPage::SetupPage(UiContext& context, assistant::Assistant& assistant) : View(context), assistant_(assistant), scroll_(context) {
    id = "ai.setup";
    auto stack = std::make_unique<BlockStack>(ui);
    stack_ = stack.get();
    stack_->onLayout = [this] { scroll_.layOut(); };
    const auto add = [&](auto block) {
        auto* raw = block.get();
        stack_->addAndMakeVisible(*raw);
        stack_->blocks.push_back(std::move(block));
        return raw;
    };
    head_ = add(std::make_unique<Head>(ui));
    head_->back().onClick = [this] { if (onBack) onBack(); };
    services_.push_back(add(std::make_unique<ClaudeCode>(ui, assistant_)));
    services_.push_back(add(std::make_unique<ClaudeKey>(ui, assistant_)));
    services_.push_back(add(std::make_unique<Other>(ui, assistant_)));
    for (Service* s : services_) {
        s->onOpen = [this, s] { open(s->isOpen() ? nullptr : s); };
        s->onDone = [this] { if (onDone) onDone(); };
    }
    clients_ = add(std::make_unique<Clients>(ui));
    scroll_.contentHeight = [this](int width) { return stack_->heightFor(width); };
    scroll_.setContent(std::move(stack));
    scroll_.edge = &Theme::panel;
    addAndMakeVisible(scroll_);
    refresh();
}

SetupPage::~SetupPage() = default;

void SetupPage::setBack(bool possible) {
    head_->back().setVisible(possible);
    requestFrame();
}

void SetupPage::open(Service* service) {
    for (Service* s : services_) s->setOpen(s == service);
}

void SetupPage::opened(bool look) {
    if (look && !assistant_.claude().found() && !assistant_.isLooking()) assistant_.lookForClaude();
    const Who now = assistant_.setup().service == Who::none ? Who::claudeCode : assistant_.setup().service;
    for (Service* s : services_)
        if (s->who == now) open(s);
    refresh();
}

void SetupPage::refresh() {
    stale_ = true;
    requestFrame();
}

void SetupPage::tick(double) {
    if (!std::exchange(stale_, false)) return;
    for (Service* s : services_) s->refresh();
    clients_->refresh();
    scroll_.layOut();
}

void SetupPage::resized() { scroll_.setBounds(getLocalBounds()); }

}  // namespace bitlody::ui::ai
