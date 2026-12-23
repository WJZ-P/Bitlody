#include "ui/statusbar/Connections.h"

#include "api/ApiServer.h"
#include "engine/Engine.h"
#include "ui/View.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <utility>

namespace bitlody::ui::statusbar {

namespace {

using Mood = StatusItem::Look::Mood;

// The names of the drivers as people know them.
std::string shortDriver(const std::string& name) {
    if (name == "Windows Audio") return "WASAPI";
    if (name == "Windows Audio (Exclusive Mode)") return "WASAPI Excl.";
    if (name == "Windows Audio (Low Latency Mode)") return "WASAPI Low";
    return name;
}

std::string number(double value, int decimals) {
    char text[32];
    std::snprintf(text, sizeof(text), "%.*f", decimals, value);
    return text;
}

// "48 kHz", "44.1 kHz"
std::string rateText(double rate) {
    const double k = rate / 1000.0;
    return number(k, std::abs(k - std::round(k)) < 0.005 ? 0 : k * 10.0 == std::round(k * 10.0) ? 1 : 2) + " kHz";
}

std::string joined(const std::vector<std::string>& names) {
    std::string out;
    for (const auto& n : names) out += (out.empty() ? "" : ", ") + n;
    return out;
}

}  // namespace

// -------------------------------------------------------------------------------------------- audio
AudioFacts readAudio(UiContext& ui) {
    Engine& engine = ui.engine();
    AudioFacts a;
    a.wanted = ui.session.options().openAudioDevice;
    a.error = engine.audioError();
    a.dropouts = engine.dropouts();
    if (auto* device = engine.audioDevices().getCurrentAudioDevice()) {
        a.driver = fromJuce(device->getTypeName());
        a.device = fromJuce(device->getName());
        a.sampleRate = engine.sampleRate();
        a.blockSize = engine.blockSize();
        a.latencyMs = std::round(engine.latencyMs() * 10.0) / 10.0;        // as precise as it is shown
    }
    return a;
}

StatusItem::Look audioLook(const UiContext& ui, const AudioFacts& a, int recentDropouts) {
    StatusItem::Look look;
    look.icon = "speaker-high";
    if (!a.wanted) {
        look.icon = "speaker-slash";
        look.text = ui.tr("Audio is off", "没有打开音频");
        look.brief = {};
        return look;
    }
    if (a.device.empty() || !a.error.empty()) {
        look.icon = "warning.fill";
        look.tint = look.ink = &Theme::warn;
        look.mood = Mood::worry;
        look.text = ui.tr("No audio output", "没有音频输出");
        look.brief = ui.tr("No audio", "无音频");
        return look;
    }
    look.brief = rateText(a.sampleRate);
    look.text = shortDriver(a.driver) + " " + look.brief + " · " + number(a.latencyMs, 1) + " ms";
    if (recentDropouts > 0) {
        const auto n = std::to_string(recentDropouts);
        look.icon = "warning.fill";
        look.tint = look.ink = &Theme::warn;
        look.mood = Mood::worry;
        look.text = ui.chinese ? "卡顿 " + n + " 次 · " + look.text : n + (recentDropouts == 1 ? " dropout · " : " dropouts · ") + look.text;
        look.brief = ui.chinese ? "卡顿 " + n + " 次" : n + (recentDropouts == 1 ? " dropout" : " dropouts");
    }
    return look;
}

Caption audioTip(const AudioFacts& a) {
    if (!a.wanted) return {"This program was started without a sound card", "程序是在不打开声卡的方式下启动的"};
    if (a.device.empty() || !a.error.empty()) return {"Nothing can be heard. " + a.error + " Click for the audio settings", "没有能用的音频输出：接上耳机、音箱或声卡，或者看看是不是被别的程序占用了 · 点击打开音频设置"};
    const std::string block = std::to_string(a.blockSize), drops = std::to_string(a.dropouts);
    return {a.device + ", " + block + " samples per block, " + drops + (a.dropouts == 1 ? " dropout" : " dropouts") + " so far · Click for the audio settings", a.device + "，每块 " + block + " 个采样，累计卡顿 " + drops + " 次 · 点击打开音频设置"};
}

// --------------------------------------------------------------------------------------------- MIDI
MidiFacts readMidi(UiContext& ui) {
    MidiFacts m;
    for (auto& input : ui.engine().midi().inputs()) {
        if (!input.connected) continue;
        if (input.enabled) m.devices.push_back(std::move(input.name));
        else ++m.off;
    }
    return m;
}

StatusItem::Look midiLook(const UiContext& ui, const MidiFacts& m) {
    StatusItem::Look look;
    look.tint = &Theme::good;
    if (m.devices.empty()) {
        look.text = m.off > 0 ? ui.tr("MIDI is off", "MIDI 已关闭") : ui.tr("No MIDI keyboard", "没有 MIDI 键盘");
        look.brief = "MIDI";
        return look;
    }
    look.light = 0.35f;
    const auto n = std::to_string(m.devices.size());
    look.text = m.devices.size() == 1 ? m.devices.front() : ui.chinese ? n + " 个 MIDI 设备" : n + " MIDI devices";
    look.brief = "MIDI";
    return look;
}

Caption midiTip(const MidiFacts& m) {
    if (m.devices.empty()) return {"A keyboard works as soon as it is plugged in · Click for the MIDI settings", "接上 MIDI 键盘就能弹 · 点击打开 MIDI 设置"};
    return {joined(m.devices) + " · Click for the MIDI settings", joined(m.devices) + " · 点击打开 MIDI 设置"};
}

// ---------------------------------------------------------------------------------------------- AIs
AiFacts readAi(UiContext& ui) {
    AiFacts a;
    const ApiServer* server = ui.session.server();
    if (server == nullptr) return a;
    a.problem = server->error();
    a.server = server->isRunning() ? AiFacts::Server::running : a.problem.empty() ? AiFacts::Server::starting : AiFacts::Server::failed;
    if (a.server != AiFacts::Server::running) return a;
    a.port = server->port();
    a.url = server->url();
    a.problem = server->notice();
    auto clients = server->clients();
    std::stable_sort(clients.begin(), clients.end(), [](const ApiClient& x, const ApiClient& y) { return x.lastSeen > y.lastSeen; });
    for (auto& c : clients) {
        if (c.name.empty()) c.name = "MCP";
        if (std::find(a.clients.begin(), a.clients.end(), c.name) == a.clients.end()) a.clients.push_back(std::move(c.name));
    }
    // Which of them was active last changes all the time. The first one is shown, the others would only flicker.
    if (a.clients.size() > 2) std::sort(a.clients.begin() + 1, a.clients.end());
    return a;
}

StatusItem::Look aiLook(const UiContext& ui, const AiFacts& a) {
    StatusItem::Look look;
    look.tint = &Theme::ai;
    look.brief = "MCP";
    switch (a.server) {
        case AiFacts::Server::off: look.text = ui.tr("MCP is off", "MCP 已关闭"); return look;
        case AiFacts::Server::starting: look.text = ui.tr("MCP is starting...", "MCP 正在启动…"); return look;
        case AiFacts::Server::failed:
            look.icon = "warning.fill";
            look.tint = look.ink = &Theme::warn;
            look.mood = Mood::worry;
            look.text = ui.tr("MCP does not run", "MCP 没有启动");
            return look;
        case AiFacts::Server::running: break;
    }
    if (a.clients.empty()) {
        look.text = "MCP 127.0.0.1:" + std::to_string(a.port);
        return look;
    }
    look.light = 0.8f;
    look.mood = Mood::active;
    look.ink = &Theme::textDim;
    look.brief = a.clients.front();
    look.text = a.clients.front() + (a.clients.size() > 1 ? " +" + std::to_string(a.clients.size() - 1) : std::string());
    return look;
}

Caption aiTip(const AiFacts& a) {
    switch (a.server) {
        case AiFacts::Server::off: return {"AI programs cannot connect · Click to switch it on", "AI 程序现在连不上 · 点击去打开"};
        case AiFacts::Server::starting: return {"The interface for AI programs is starting", "给 AI 程序用的接口正在启动"};
        case AiFacts::Server::failed: return {"AI programs cannot connect: " + a.problem + " Click for the settings", "AI 程序连不上，点击查看设置。" + a.problem};
        case AiFacts::Server::running: break;
    }
    const std::string more = a.problem.empty() ? std::string() : " · " + a.problem;
    if (a.clients.empty()) return {"AI programs can connect at " + a.url + more + " · Click to see how", "AI 程序可以连接到 " + a.url + more + " · 点击查看方法"};
    return {joined(a.clients) + (a.clients.size() == 1 ? " is" : " are") + " connected · Click for the AI settings", joined(a.clients) + " 已连接 · 点击打开 AI 设置"};
}

}  // namespace bitlody::ui::statusbar
