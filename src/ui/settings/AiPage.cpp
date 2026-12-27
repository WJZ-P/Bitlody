#include "ui/settings/Hardware.h"
#include "ui/settings/Pages.h"

#include "api/ApiServer.h"
#include "ui/controls/Paint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace fonts = gfx::fonts;

// -------------------------------------------------------------------------------------- copy box
CopyBox::CopyBox(UiContext& context, std::string text) : View(context), text_(std::move(text)), copy_(context, {"Copy", "复制"}, "copy") {
    copy_.font = fonts::small;
    copy_.onClick = [this] {
        clipboard().write(text_);
        copy_.setIcon("check");
        copy_.setText({"Copied", "已复制"});
        juce::Timer::callAfterDelay(1600, [self = juce::Component::SafePointer<CopyBox>(this)] {
            if (self == nullptr) return;
            self->copy_.setIcon("copy");
            self->copy_.setText({"Copy", "复制"});
        });
    };
    addAndMakeVisible(copy_);
}

void CopyBox::setText(std::string text) {
    text_ = std::move(text);
    requestFrame();
}

namespace {
constexpr float kCodeLine = 16.0f;
constexpr int kCopyWidth = 78;
}  // namespace

std::vector<std::string> CopyBox::lines(int width) const { return ui.gfx.text.wrap(fonts::small, text_, static_cast<float>(width - kCopyWidth - 28)); }

int CopyBox::heightFor(int width) const { return std::max(36, static_cast<int>(kCodeLine) * static_cast<int>(lines(width).size()) + 16); }

void CopyBox::resized() { copy_.setBounds(getWidth() - kCopyWidth - 6, (std::min(getHeight(), 36) - 24) / 2, kCopyWidth, 24); }

void CopyBox::draw(Canvas& c) {
    paint::inset(c, theme(), area(), paint::radius(theme(), 28.0f));
    const auto all = lines(getWidth());
    float y = std::max(8.0f, (area().h - kCodeLine * static_cast<float>(all.size())) / 2.0f);
    for (const auto& line : all) {
        c.textIn(fonts::small, {12.0f, y, area().w - static_cast<float>(kCopyWidth) - 20.0f, kCodeLine}, line, theme().text);
        y += kCodeLine;
    }
}

// -------------------------------------------------------------------------------------- the texts
std::vector<ClientHelp> clientHelp(UiContext& ui) {
    std::vector<ClientHelp> out;
    const auto answer = ui.ask("client_setup");
    if (!answer.ok()) return out;
    const Json& data = answer.value().data;
    const std::string program = data.value("program", std::string());
    const std::string quoted = program.find(' ') == std::string::npos ? program : "\"" + program + "\"";
    static const std::pair<const char*, const char*> icons[] = {{"claude", "terminal-window"}, {"claude-desktop", "chat-circle-dots"}, {"codex", "terminal-window"}, {"gemini", "terminal-window"}, {"cursor", "cursor"}, {"vscode", "code"}};
    for (const auto& [id, icon] : icons)
        for (const auto& c : data.value("clients", Json::array())) {
            if (c.value("id", std::string()) != id) continue;
            ClientHelp h;
            h.id = id;
            h.icon = icon;
            h.title = c.value("title", std::string());
            h.command = c.value("command", std::string());
            // Programs without a command of their own are configured in a file, which bitlody-cli can write.
            if (h.command.empty()) h.command = quoted + " setup " + id + " --write";
            if (const auto files = c.find("files"); files != c.end() && !files->empty()) h.file = files->front().get<std::string>();
            h.text = c.value("text", std::string());
            h.note = c.value(ui.chinese ? "noteZh" : "note", std::string());
            out.push_back(std::move(h));
        }
    return out;
}

// ------------------------------------------------------------------------------------------ page
namespace {

std::string agoText(const UiContext& ui, double time) {
    const double seconds = static_cast<double>(juce::Time::currentTimeMillis()) / 1000.0 - time;
    if (seconds < 10.0) return ui.tr("just now", "刚刚");
    if (seconds < 90.0) return ui.chinese ? std::to_string(static_cast<int>(seconds)) + " 秒前" : std::to_string(static_cast<int>(seconds)) + " s ago";
    const int minutes = static_cast<int>(std::lround(seconds / 60.0));
    return ui.chinese ? std::to_string(minutes) + " 分钟前" : std::to_string(minutes) + " min ago";
}

// "claude-code" and "Claude Code" are the same program.
std::string plainName(const std::string& name) { return fromJuce(toJuce(name).toLowerCase().retainCharacters("abcdefghijklmnopqrstuvwxyz")); }

class AiPage final : public Page, private juce::Timer {
public:
    explicit AiPage(UiContext& context) : Page(context) {
        form.group({"Connection", "连接"}, {"AI programs on this computer can listen to the song and change it, and you can undo everything they do. Nothing is sent anywhere by this.",
                                          "这台电脑上的 AI 程序可以听歌、改歌，它们做的每一步都能撤销。打开连接本身不会把任何内容发到网上。"});
        auto& state = form.row({}, {});
        state_ = &state;
        on_ = &state.put(std::make_unique<Switch>(ui), 40, 22);
        on_->id = "settings.ai.server";
        on_->onToggle = [this](bool on) { setServer(on); };
        auto& port = form.row({"Port", "端口"}, {"Only of interest when another program needs the same one", "只有和其他程序冲突时才需要改"});
        port_ = &port.put(std::make_unique<TextField>(ui), 76, 28);
        port_->id = "settings.ai.port";
        port_->maxLength = 5;
        port_->setReadOnly(true);                   // until the first frame: a dialog that opens starts typing in the first field it finds
        port_->accepts = [](char32_t ch) { return ch >= U'0' && ch <= U'9'; };
        port_->onChange = [this](const std::string& text) { port_->setInvalid(!validPort(text)); };
        port_->onCommit = [this](const std::string& text) {
            if (validPort(text) && toJuce(text).getIntValue() != wantedPort()) {
                ui.session.settings().set("server.port", toJuce(text).getIntValue());
                if (ui.session.server() != nullptr) setServer(true);
            }
            refresh();
        };
        auto& token = form.row({"Token", "令牌"}, {"The password for programs that connect without bitlody-cli", "不通过 bitlody-cli 连接的程序需要它"});
        token_ = &token.put(std::make_unique<TextField>(ui), 190, 28);
        token_->id = "settings.ai.token";
        token_->setReadOnly(true);
        token_->setPassword(true);
        eye_ = &token.put(std::make_unique<IconButton>(ui, "eye", Caption{"Show it", "显示"}), 28, 28);
        eye_->onClick = [this] {
            tokenShown_ = !tokenShown_;
            token_->setPassword(!tokenShown_);
            eye_->setIcon(tokenShown_ ? "eye-slash" : "eye");
        };
        auto& copy = token.put(std::make_unique<IconButton>(ui, "copy", Caption{"Copy it", "复制"}), 28, 28);
        copy.id = "settings.ai.copy_token";
        copy.onClick = [this] {
            if (const auto* s = ui.session.server()) clipboard().write(s->token());
            if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("Token copied", "已复制令牌"), Overlay::Tone::success);
        };

        // The assistant of the AI panel brings its own setup: which model answers, and how to reach it.
        auto& inside = form.row({"Assistant in the AI panel", "AI 面板里的助手"}, {"Works with your Claude Code, an API key or a model on this computer. Choose it there", "可以用你的 Claude Code、API 密钥或本机的模型，在面板里选择"});
        inside.setIcon("sparkle", &Theme::ai);
        auto& open = inside.put(std::make_unique<Button>(ui, Caption{"Open", "打开"}), 76, 28);
        open.id = "settings.ai.assistant";
        open.onClick = [this] {
            auto& e = ui.editor();
            e.aiPanelOpen = true;
            if (ui.overlay != nullptr) ui.overlay->close();
            e.notify();
        };

        form.group({"What AIs may do", "AI 可以做什么"});
        auto& access = form.row({"Permission", "权限"}, {});
        accessRow_ = &access;
        access_ = &access.put(std::make_unique<Segmented>(ui, std::vector<Segmented::Item>{{"full", {}, {"Everything", "直接修改"}}, {"propose", {}, {"Suggest", "只提建议"}}, {"read", {}, {"Look only", "只能查看"}}}), 250, 28);
        access_->id = "settings.ai.access";
        access_->onChange = [this](int i) {
            ui.session.settings().set("ai.access", access_->items()[static_cast<std::size_t>(i)].id);
            showAccess();
        };

        form.group({"Connected now", "已连接"});
        nobody_ = &form.row({"No AI is connected", "还没有 AI 连接"}, {"Set one up below, then ask it to do something in Bitlody", "在下面设置一个，然后让它在 Bitlody 里做点什么"});
        nobody_->setIcon("bitlody-note", &Theme::ai);
        for (int i = 0; i < kMostClients; ++i) clients_.push_back(&form.row({}, {}));

        form.group({"Connect a program", "接入 AI 程序"}, {"\"Connect\" adds Bitlody to the settings of the program and keeps a copy of the old ones. Or run the command yourself.", "点“接入”会把 Bitlody 加进该程序的设置，并保留原设置的备份。也可以自己运行下面的命令。"});
        help_ = clientHelp(ui);
        for (std::size_t i = 0; i < help_.size(); ++i) {
            const auto& h = help_[i];
            auto& row = form.row(Caption(h.title), Caption(h.note));
            row.setIcon(h.icon, &Theme::accent);
            if (!h.file.empty() && h.command.find("--write") != std::string::npos) {
                auto& manual = row.put(std::make_unique<Button>(ui, Caption{"Copy settings", "复制配置"}, std::string(), Button::Look::flat), 108, 28);
                manual.id = "settings.ai.config." + h.id;
                manual.setTip({"What to add to " + h.file, "要加进 " + h.file + " 的内容"});
                manual.onClick = [this, i] {
                    clipboard().write(help_[i].text);
                    if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("Copied. Add it to ", "已复制，请粘贴到 ") + help_[i].file, Overlay::Tone::success);
                };
            }
            auto& connect = row.put(std::make_unique<Button>(ui, Caption{"Connect", "接入"}, "plugs"), 104, 28);
            connect.id = "settings.ai.connect." + h.id;
            connect.onClick = [this, i, button = &connect] { connectClient(help_[i], *button); };
            helpRows_.push_back(&row);
            auto* box = &form.block(std::make_unique<CopyBox>(ui, h.command), {});
            box->id = "settings.ai.command." + h.id;
            form.last().setHeight([box](int w) { return box->heightFor(w); });
            form.last().join();
        }
    }

    void refresh() override {
        auto* const server = ui.session.server();
        if (server != watched_) {
            watched_ = server;
            connections_.clear();
            if (server != nullptr) {
                connections_.push_back(server->stateChanged.connect([this] { refresh(); }));
                connections_.push_back(server->clientsChanged.connect([this] { refresh(); }));
            }
        }
        const bool running = server != nullptr && server->isRunning();
        on_->setOn(server != nullptr);
        state_->setIcon("robot", server == nullptr ? Tint(&Theme::textFaint) : running ? Tint(&Theme::good) : Tint(&Theme::warn));
        state_->setLabel(server == nullptr ? Caption{"AIs cannot connect", "AI 无法连接"} : running ? Caption{"Ready for AIs", "可以连接"} : Caption{"Not running", "没有运行"});
        state_->setNote(server == nullptr ? Caption{"Switch it on to let AI programs work in Bitlody", "打开后，AI 程序才能在 Bitlody 里工作"}
                        : !running      ? (server->error().empty() ? Caption{"Starting...", "正在启动…"} : Caption(server->error()))
                        : !server->notice().empty() ? Caption(server->notice()) : Caption(server->url()));
        if (!port_->hasFocus()) port_->setText(std::to_string(running ? server->port() : wantedPort()));
        form.rowOf(*token_)->setVisible(server != nullptr);
        token_->setText(server != nullptr ? server->token() : std::string());
        showAccess();
        showClients();
    }
    void tick(double dt) override {
        Page::tick(dt);
        if (std::exchange(fresh_, false)) port_->setReadOnly(false);
    }
    void shown(bool visible) override {
        if (visible) startTimer(5000);              // "2 min ago" grows old
        else stopTimer();
    }

private:
    static constexpr int kMostClients = 8;
    static bool validPort(const std::string& text) {
        const int n = toJuce(text).getIntValue();
        return n >= 1024 && n <= 65535;
    }
    int wantedPort() const { return ui.session.settings().get("server.port", 8737); }

    void setServer(bool on) {
        ui.session.setServer(nullptr);              // first, so that the port is free again
        watched_ = nullptr;
        connections_.clear();
        if (on) ui.session.setServer(std::make_shared<ApiServer>(ui.session, wantedPort()));
        ui.session.settings().set("server.enabled", on);
        refresh();
    }

    void showAccess() {
        const auto now = ui.session.settings().get<std::string>("ai.access", "full");
        const int index = now == "read" ? 2 : now == "propose" ? 1 : 0;
        access_->setIndex(index);
        accessRow_->setNote(index == 2   ? Caption{"They can look at the song, play and measure it, but change nothing", "可以查看、播放和分析歌曲，但什么都不能改"}
                            : index == 1 ? Caption{"Every change is a proposal that you accept or reject", "每次改动都先作为建议，由你接受或放弃"} : Caption{"Changes apply at once. You can undo each of them on its own", "改动马上生效，每一步都可以单独撤销"});
    }

    void showClients() {
        std::vector<ApiClient> now;
        if (const auto* s = ui.session.server()) now = s->clients();
        nobody_->setVisible(now.empty());
        for (std::size_t i = 0; i < clients_.size(); ++i) {
            clients_[i]->setVisible(i < now.size());
            if (i >= now.size()) continue;
            const auto& c = now[i];
            clients_[i]->setIcon("robot.fill", &Theme::ai);
            clients_[i]->setLabel(Caption(c.name + (c.version.empty() ? "" : " " + c.version)));
            const std::string ago = agoText(ui, c.lastSeen);
            clients_[i]->setNote({std::to_string(c.calls) + (c.calls == 1 ? " call, " : " calls, ") + ago, std::to_string(c.calls) + " 次调用，" + ago});
        }
        for (std::size_t i = 0; i < helpRows_.size(); ++i) {
            const std::string own = plainName(help_[i].title);
            const bool there = std::any_of(now.begin(), now.end(), [&](const ApiClient& c) { return plainName(c.name) == own; });
            helpRows_[i]->setIcon(there ? "check-circle.fill" : help_[i].icon, there ? Tint(&Theme::good) : Tint(&Theme::accent));
        }
    }

    void connectClient(const ClientHelp& client, Button& button) {
        button.setEnabled(false);
        const auto answer = ui.ask("client_setup");
        const std::string cli = answer.ok() ? answer.value().data.value("program", std::string()) : std::string();
        hardware().connectClient(ui, cli, client.id, [self = juce::Component::SafePointer<AiPage>(this), press = juce::Component::SafePointer<Button>(&button), title = client.title, note = client.note](bool ok, std::string text) {
            if (self == nullptr) return;
            if (press != nullptr) press->setEnabled(true);
            auto& ui = self->ui;
            if (ui.overlay == nullptr) return;
            if (ok) ui.overlay->toast(title + ui.tr(" knows Bitlody now. ", " 已接入 Bitlody。") + note, Overlay::Tone::success);
            else ui.overlay->toast(ui.tr("That did not work. Run the command below in a terminal instead. ", "没有成功，请在终端里运行下面的命令。") + text, Overlay::Tone::error);
        });
    }

    void timerCallback() override { showClients(); }

    std::vector<ClientHelp> help_;
    std::vector<Form::Row*> helpRows_, clients_;
    Form::Row *state_ = nullptr, *accessRow_ = nullptr, *nobody_ = nullptr;
    Switch* on_ = nullptr;
    TextField *port_ = nullptr, *token_ = nullptr;
    IconButton* eye_ = nullptr;
    Segmented* access_ = nullptr;
    bool tokenShown_ = false, fresh_ = true;
    const ApiServer* watched_ = nullptr;            // only compared
    std::vector<Connection> connections_;
};

}  // namespace

std::unique_ptr<Page> createAiPage(UiContext& ui) { return std::make_unique<AiPage>(ui); }

}  // namespace bitlody::ui
