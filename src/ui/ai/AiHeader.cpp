#include "ui/ai/AiHeader.h"

#include "api/ApiServer.h"
#include "ui/Particles.h"
#include "ui/ai/Texts.h"
#include "ui/controls/Paint.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace bitlody::ui::ai {

namespace fonts = gfx::fonts;

namespace {

double nowSeconds() { return static_cast<double>(juce::Time::currentTimeMillis()) / 1000.0; }

}  // namespace

AiHeader::AiHeader(UiContext& context, assistant::Assistant& assistant)
    : View(context), assistant_(assistant), cat_(context, 24), stop_(context, "stop.fill", {"Stop\tEsc", "停止\tEsc"}, Button::Look::flat), new_(context, "note-pencil", {"New conversation", "新对话"}, Button::Look::flat),
      history_(context, "clock-counter-clockwise", {"Conversations about this song", "这首歌的对话"}, Button::Look::flat), setup_(context, "gear-six", {"Who answers, and other AI programs", "选择由谁回答，连接其他 AI 程序"}, Button::Look::flat), progress_(context, &Theme::ai) {
    id = "ai.header";
    stop_.id = "ai.stop";
    new_.id = "ai.new";
    history_.id = "ai.history";
    setup_.id = "ai.setup.open";
    for (IconButton* b : {&stop_, &new_, &history_, &setup_}) {
        b->iconSize = 15.0f;
        b->focusable = false;
        addAndMakeVisible(*b);
    }
    stop_.iconTint = &Theme::danger;
    stop_.onClick = [this] {
        if (assistant_.isBusy()) assistant_.stop();
        else
            for (const auto& a : ui.session.activity().items())
                if (a.running) {
                    ui.run("activity_cancel", {{"id", a.id}});
                    break;
                }
    };
    new_.onClick = [this] { assistant_.startNew(); };
    history_.onClick = [this] { showConversations(); };
    setup_.onClick = [this] { if (onSetup) onSetup(); };
    progress_.setInterceptsMouseClicks(false, false);
    addAndMakeVisible(progress_);
    addAndMakeVisible(cat_);
    refresh();
}

std::vector<AiHeader::Client> AiHeader::clients() const {
    std::vector<Client> out;
    if (const auto* server = ui.session.server())
        for (const auto& c : server->clients()) out.push_back({c.name, c.version, c.calls});
    return out;
}

void AiHeader::refresh() {
    if (auto* server = ui.session.server(); server != server_) {
        server_ = server;
        connections_.clear();
        if (server != nullptr) {
            connections_.push_back(server->clientsChanged.connect([this] { refresh(); }));
            connections_.push_back(server->stateChanged.connect([this] { refresh(); }));
        }
    }
    const auto& log = ui.session.activity().items();
    const auto running = std::find_if(log.rbegin(), log.rend(), [](const Activity& a) { return a.running && a.client != assistant::Assistant::kName; });
    const auto others = clients();
    const bool ready = assistant_.isReady();
    const std::string own = serviceName(ui, assistant_.setup());
    const bool wasBusy = busy_;
    busy_ = assistant_.isBusy() || running != log.rend();
    connected_ = ready || !others.empty();
    if (assistant_.isBusy()) {
        status_ = say(ui, assistant_.status());
    } else if (running != log.rend()) {
        const Command* c = ui.session.commands().find(running->command);
        status_ = running->client + " · " + (c != nullptr ? ui.tr(c->title, c->titleZh) : running->title);
    } else if (!connected_) {
        status_ = ui.tr("Nobody is connected yet", "还没有连接 AI");
    } else {
        std::string names = ready ? own : std::string();
        for (const auto& c : others) names += (names.empty() ? "" : ui.tr(", ", "、")) + c.name;
        status_ = names + (others.empty() ? ui.tr(" · ready", " · 已就绪") : ui.tr(" · connected", " · 已连接"));
    }
    if (wasBusy != busy_) quietSince_ = -1.0;
    stop_.setVisible(busy_);
    new_.setVisible(!busy_);
    new_.setEnabled(!assistant_.conversation().empty());
    history_.setEnabled(!assistant_.conversations().empty());

    // How far the longest running command is; nobody knows how far an answer is.
    std::optional<float> value;
    for (const auto& a : log)
        if (a.running)
            if (const double p = activityProgress(ui.session, a.id); p >= 0.0) value = static_cast<float>(p);
    progress_.setValue(value);
    working_.set(busy_ ? 1.0f : 0.0f);
    requestFrame();
}

void AiHeader::cheer() {
    happyUntil_ = ui.now + 2.6;
    requestFrame();
}

Mascot::Mood AiHeader::mood() const {
    using Mood = Mascot::Mood;
    static constexpr double kSleepy = 240.0;
    if (busy_) return Mood::working;
    if (ui.now < happyUntil_) return Mood::happy;
    if (isTyping && isTyping()) return Mood::listening;
    if (!connected_ || (quietSince_ >= 0.0 && ui.now - quietSince_ > kSleepy)) return Mood::sleeping;
    return Mood::idle;
}

void AiHeader::tick(double dt) {
    if (quietSince_ < 0.0) quietSince_ = ui.now;
    if (isHoveredWithin()) quietSince_ = ui.now;
    cat_.setMood(mood());
    if (ui.reducedMotion) working_.snap(working_.target());
    else if (working_.step(dt)) requestFrame();
    progress_.setVisible(working_ > 0.01f);
    progress_.opacity = working_;
}

void AiHeader::resized() {
    cat_.setBounds(18, 18, 24, 24);
    int x = getWidth() - 34;
    for (IconButton* b : {&setup_, &history_, &new_}) {
        b->setBounds(x, 9, 26, 26);
        x -= 27;
    }
    stop_.setBounds(new_.getBounds());
    progress_.setBounds(60, 51, std::max(0, getWidth() - 72), 10);
}

void AiHeader::draw(Canvas& c) {
    const Theme& t = theme();
    c.box({10.0f, 10.0f, 40.0f, 40.0f}, t.aiSoft, 12.0f);
    c.textIn(fonts::title, {60.0f, 11.0f, static_cast<float>(new_.getX()) - 64.0f, 22.0f}, ui.tr("AI Assistant", "AI 助手"), t.text);
    const bool working = busy_;
    const float pulse = working && !ui.reducedMotion ? 0.65f + 0.35f * static_cast<float>(std::sin(c.time * 5.0)) : 1.0f;
    paint::led(c, t, 64.0f, 41.5f, 3.4f, working ? t.ai : t.good, connected_ ? pulse : 0.0f);
    c.textIn(fonts::small, {74.0f, 33.0f, area().w - 86.0f, 17.0f}, status_, t.textDim);
    if (working) requestFrame();
}

void AiHeader::mouseMove(const juce::MouseEvent& e) {
    const Part part = partAt(mouseX(e), mouseY(e));
    if (part == over_) return;
    over_ = part;
    requestFrame();
}

void AiHeader::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    if (!area().contains(mouseX(e), mouseY(e)) || e.mods.isPopupMenu()) return;
    const Part part = partAt(mouseX(e), mouseY(e));
    if (part == Part::cat) {                        // everybody wants to stroke it
        cheer();
        if (const auto* root = getTopLevelComponent(); root != nullptr && ui.particles != nullptr && !ui.reducedMotion) {
            const RectF at = cat_.areaIn(*root);
            ui.particles->sparkle(at.cx(), at.y + 4.0f, theme().ai, 6);
        }
        return;
    }
    if (part == Part::status) showClients();
}

std::string AiHeader::hintText() { return over_ == Part::status ? status_ + ui.tr(" · click to see who is connected", " · 点击查看已连接的 AI") : std::string(); }

void AiHeader::showClients() {
    if (ui.overlay == nullptr) return;
    std::vector<MenuItem> items;
    if (assistant_.isReady()) items.push_back(item(serviceName(ui, assistant_.setup()) + ui.tr(" · in this panel", " · 在这个面板里"), "chat-circle-dots", [this] { if (onSetup) onSetup(); }));
    for (const auto& c : clients()) items.push_back(item(c.name + (c.version.empty() ? "" : " " + c.version) + " · " + std::to_string(c.calls) + ui.tr(c.calls == 1 ? " call" : " calls", " 次操作"), "robot", [this] { ui.window.showSettings("ai"); }));
    if (!items.empty()) items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Connect another AI...", "连接更多 AI…"), "plugs", [this] { if (onSetup) onSetup(); }));
    ui.overlay->showMenu(std::move(items), *this, {60.0f, 34.0f, 120.0f, 16.0f});
}

void AiHeader::showConversations() {
    if (ui.overlay == nullptr) return;
    std::vector<MenuItem> items;
    const auto all = assistant_.conversations();
    const auto& now = assistant_.conversation();
    items.push_back(item(ui.tr("New conversation", "新对话"), "note-pencil", [this] { assistant_.startNew(); }));
    items.back().enabled = !now.empty();
    items.push_back(MenuItem::line());
    for (const auto& c : all) {
        MenuItem i = item(ui.gfx.text.elide(fonts::body, c.title, 210.0f), {}, [this, id = c.id] { assistant_.open(id); });
        i.checked = c.id == now.id;
        i.shortcut = agoText(ui, c.time, nowSeconds());
        items.push_back(std::move(i));
    }
    if (!now.empty()) {
        items.push_back(MenuItem::line());
        items.push_back(item(ui.tr("Delete this conversation", "删除这个对话"), "trash", [this] {
            const auto gone = assistant_.conversation();
            assistant_.remove(gone.id);
            if (ui.overlay != nullptr)
                ui.overlay->toast(ui.tr("Conversation deleted", "已删除对话"), Overlay::Tone::info, ui.tr("Bring it back", "恢复"), [self = juce::Component::SafePointer<AiHeader>(this), gone] { if (self != nullptr) self->assistant_.restore(gone); });
        }));
        items.back().danger = true;
    }
    ui.overlay->showMenu(std::move(items), history_, history_.area());
}

}  // namespace bitlody::ui::ai
