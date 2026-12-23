#include "ui/ai/Texts.h"

#include "core/TempoMap.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace bitlody::ui::ai {

using assistant::Service;

namespace {

std::string number(std::size_t n) { return std::to_string(n); }

std::string named(const UiContext& ui, const std::string& name) { return ui.tr("\"", "“") + name + ui.tr("\"", "”"); }

// "new track "Strings"" for one, "3 new tracks" for several.
template <class Ids, class NameOf>
void tell(const UiContext& ui, std::vector<std::string>& parts, const Ids& ids, NameOf nameOf, const char* one, const char* many, const char* oneZh, const char* manyZh) {
    if (ids.empty()) return;
    const std::string name = ids.size() == 1 ? nameOf(ids.front()) : std::string();
    if (!name.empty()) parts.push_back(ui.tr(std::string(one) + " ", std::string(oneZh)) + named(ui, name));
    else parts.push_back(ui.chinese ? number(ids.size()) + " " + manyZh : ids.size() == 1 ? std::string(one) : number(ids.size()) + " " + many);
}

}  // namespace

std::string agoText(const UiContext& ui, double time, double now) {
    const double seconds = now - time;
    if (seconds < 60.0) return ui.tr("just now", "刚刚");
    const int minutes = static_cast<int>(seconds / 60.0);
    if (minutes < 60) return ui.chinese ? std::to_string(minutes) + " 分钟前" : std::to_string(minutes) + " min ago";
    const juce::Time then(static_cast<juce::int64>(time * 1000.0)), today(static_cast<juce::int64>(now * 1000.0));
    const std::string clock = then.formatted("%H:%M").toStdString();
    const int days = (juce::Time(today.getYear(), today.getMonth(), today.getDayOfMonth(), 0, 0) - juce::Time(then.getYear(), then.getMonth(), then.getDayOfMonth(), 0, 0)).inHours() / 24;
    if (days <= 0) return clock;
    if (days == 1) return ui.tr("yesterday ", "昨天 ") + clock;
    if (ui.chinese) return std::to_string(then.getMonth() + 1) + " 月 " + std::to_string(then.getDayOfMonth()) + " 日";
    return std::to_string(then.getDayOfMonth()) + " " + juce::Time::getMonthName(then.getMonth(), true).toStdString();
}

std::string barsText(const UiContext& ui, int first, int last) {
    const std::string range = first == last ? std::to_string(first) : std::to_string(first) + "–" + std::to_string(last);
    return ui.chinese ? "第 " + range + " 小节" : (first == last ? "bar " : "bars ") + range;
}

std::string changeText(const UiContext& ui, const ProjectDiff& d, const Project& before, const Project& after, std::size_t most) {
    std::vector<std::string> parts;
    const auto track = [&](TrackId id) {
        const Track* t = after.findTrack(id);
        if (t == nullptr) t = before.findTrack(id);
        return t != nullptr ? t->name : std::string();
    };
    const auto clip = [&](ClipId id) {
        const Track* owner = nullptr;
        const Clip* c = after.findClip(id, &owner);
        if (c == nullptr) c = before.findClip(id, &owner);
        return c == nullptr ? std::string() : c->name.empty() ? owner->name : c->name;
    };
    const auto device = [&](DeviceId id) {
        const Device* v = after.findDevice(id);
        if (v == nullptr) v = before.findDevice(id);
        return v != nullptr ? v->name : std::string();
    };
    const auto lane = [&](LaneId id) {
        const Track* owner = nullptr;
        if (after.findLane(id, &owner) == nullptr) before.findLane(id, &owner);
        return owner != nullptr ? owner->name : std::string();
    };

    tell(ui, parts, d.tracksAdded, track, "new track", "new tracks", "新轨道", "条新轨道");
    tell(ui, parts, d.tracksRemoved, track, "deleted track", "tracks deleted", "删除轨道", "条轨道被删除");
    tell(ui, parts, d.clipsAdded, clip, "new clip", "new clips", "新片段", "个新片段");
    tell(ui, parts, d.clipsRemoved, clip, "deleted clip", "clips deleted", "删除片段", "个片段被删除");
    std::size_t added = 0, removed = 0, changed = 0;
    for (const auto& n : d.notes) {
        added += n.added.size();
        removed += n.removed.size();
        changed += n.changed.size();
    }
    if (added + removed + changed > 0) {
        std::string text = added > 0 ? "+" + number(added) : std::string();
        if (removed > 0) text += (text.empty() ? "" : " ") + std::string("−") + number(removed);
        if (text.empty()) text = number(changed);
        parts.push_back(text + (added + removed == 0 ? ui.tr(changed == 1 ? " note changed" : " notes changed", " 个音符改了") : ui.tr(added + removed == 1 ? " note" : " notes", " 音符")) + (d.notes.size() == 1 ? " · " + clip(d.notes.front().clip) : std::string()));
    }
    tell(ui, parts, d.devicesAdded, device, "added", "devices added", "加入", "个设备加入");
    tell(ui, parts, d.devicesRemoved, device, "removed", "devices removed", "移除", "个设备移除");
    tell(ui, parts, d.devicesChanged, device, "settings of", "devices adjusted", "调整", "个设备调整");
    tell(ui, parts, d.lanesAdded, lane, "new automation on", "new automation lanes", "新自动化", "条新自动化");
    tell(ui, parts, d.lanesRemoved, lane, "automation removed from", "automation lanes removed", "移除自动化", "条自动化移除");
    tell(ui, parts, d.lanesChanged, lane, "automation of", "automation lanes changed", "自动化", "条自动化改了");
    tell(ui, parts, d.tracksChanged, track, "mix of", "tracks mixed", "混音", "条轨道的混音");
    if (d.notes.empty()) tell(ui, parts, d.clipsChanged, clip, "changed clip", "clips changed", "片段", "个片段改了");
    if (d.tempoChanged) parts.push_back(ui.tr("tempo", "速度"));
    if (d.metersChanged) parts.push_back(ui.tr("time signature", "拍号"));
    if (d.keyChanged) parts.push_back(ui.tr("key", "调号"));
    if (d.markersChanged) parts.push_back(ui.tr("markers", "标记"));
    if (d.orderChanged && d.tracksAdded.empty() && d.tracksRemoved.empty()) parts.push_back(ui.tr("track order", "轨道顺序"));
    if (d.songInfoChanged) parts.push_back(ui.tr("song details", "歌曲信息"));

    std::string text;
    for (std::size_t i = 0; i < std::min(parts.size(), most); ++i) text += (i == 0 ? "" : ui.tr(", ", "、")) + parts[i];
    if (parts.size() > most && most > 1) text += ui.tr(" and more", " 等");
    return text;
}

TickRange placeOf(const ProjectDiff& d, const Project& before, const Project& after) {
    Tick start = std::numeric_limits<Tick>::max(), end = 0;
    const auto add = [&](Tick from, Tick to) {
        start = std::min(start, std::max<Tick>(0, from));
        end = std::max(end, to);
    };
    const auto addClip = [&](const Clip* c) { if (c != nullptr) add(c->start, c->end()); };
    for (const auto* list : {&d.clipsAdded, &d.clipsChanged})
        for (const auto id : *list) addClip(after.findClip(id));
    for (const auto id : d.clipsRemoved) addClip(before.findClip(id));
    for (const auto& n : d.notes) {
        const Clip* c = after.findClip(n.clip);
        if (c == nullptr) continue;
        if (c->loop) {                              // one note sounds in many places
            addClip(c);
            continue;
        }
        const auto addNote = [&](const Note& note) {
            const Tick at = c->start + note.start - c->offset;
            if (at < c->end() && at + note.length > c->start) add(std::max(at, c->start), std::min(at + note.length, c->end()));
        };
        for (const auto& note : n.added) addNote(note);
        for (const auto& note : n.removed) addNote(note);
        for (const auto& [was, is] : n.changed) {
            addNote(was);
            addNote(is);
        }
    }
    if (end > start) return {start, end};
    // Tracks that are new or were mixed: where they have something to play.
    for (const auto* list : {&d.tracksAdded, &d.tracksChanged})
        for (const auto id : *list)
            if (const Track* t = after.findTrack(id))
                for (const auto& c : t->clips) addClip(&*c);
    return end > start ? TickRange{start, end} : TickRange{};
}

BarRange barsOf(const Project& song, TickRange r) {
    if (r.end <= r.start) return {};
    const TempoMap time(song);
    return {time.barIndexAt(r.start) + 1, time.barIndexAt(r.end - 1) + 1};
}

std::string serviceName(const UiContext& ui, const assistant::Setup& setup) {
    switch (setup.service) {
        case Service::claudeCode: return "Claude Code";
        case Service::claudeKey: return "Claude " + assistant::modelName(setup.claudeModel);
        case Service::other: return assistant::modelName(setup.otherModel);
        case Service::none: break;
    }
    return ui.tr("Assistant", "助手");
}

NoticeText noticeText(const UiContext& ui, const assistant::Entry& e, const assistant::Setup& setup) {
    using Help = NoticeText::Help;
    NoticeText t;
    t.retry = ui.tr("Try again", "重试");
    const std::string who = serviceName(ui, setup);
    const auto set = [&](const char* en, const char* zh, const char* adviceEn, const char* adviceZh, Help help = Help::none) {
        t.title = ui.tr(en, zh);
        t.advice = ui.tr(adviceEn, adviceZh);
        t.help = help;
    };
    const std::string& c = e.code;
    if (c == "stopped") {
        set("Stopped", "已停止", "", "");
        t.problem = false;
    } else if (c == "cut_off" || c == "many_steps") {
        if (c == "cut_off") set("The answer became too long and was cut off.", "回答太长，被截断了。", "", "");
        else set("That was a lot of work already. Go on?", "已经做了很多步，要继续吗？", "", "");
        t.retry = ui.tr("Go on", "继续");
        t.problem = false;
    } else if (c == "full") {
        set("This conversation is full.", "这个对话已经满了。", "Start a new one. The song stays as it is.", "开一个新对话继续，歌曲不受影响。", Help::newConversation);
    } else if (c == "too_long") {
        set("This is too much text for one request.", "一次发送的内容太多了。", "Start a new conversation, or ask about a smaller part of the song.", "开一个新对话，或只问歌曲的一小部分。", Help::newConversation);
    } else if (c == "refused") {
        set("The model does not want to answer this.", "模型不愿回答这个请求。", "Nothing was changed by it. Try to say it in another way.", "这次没有继续。换个说法再试试。");
    } else if (c == "no_key" || c == "bad_key") {
        if (c == "no_key") set("There is no key for this service.", "这项服务还没有密钥。", "", "", Help::setup);
        else set("The key is not valid (any more).", "密钥无效或已被撤销。", "", "", Help::setup);
    } else if (c == "no_credit") {
        set("There is no credit left on this account.", "账户余额不足。", "Top it up on the website of the provider, or choose another service.", "请到服务商网站充值，或换一项服务。", Help::setup);
    } else if (c == "not_allowed") {
        set("This key may not use this model.", "这个密钥不能使用这个模型。", "Choose another model below, or use another key.", "请在下方换一个模型，或换一个密钥。", Help::setup);
    } else if (c == "no_model") {
        set("The server does not know this model.", "服务器上没有这个模型。", "Choose another model below.", "请在下方换一个模型。", Help::setup);
    } else if (c == "limit") {
        set("The limit of your plan or key is used up for now.", "用量暂时达到上限。", "Wait a little, or choose another model.", "请稍等一会儿，或换一个模型。");
    } else if (c == "busy") {
        t.title = who + ui.tr(" is overloaded right now.", " 现在太忙了。");
    } else if (c == "offline") {
        t.title = setup.service == Service::other ? ui.tr("The server cannot be reached. Is it running?", "连不上服务器，它在运行吗？") : ui.tr("There is no connection to the internet.", "没有网络连接。");
    } else if (c == "timeout") {
        set("There was no answer for a long time.", "等了很久没有回应。", "", "");
    } else if (c == "not_signed_in") {
        set("Claude Code is not signed in.", "Claude Code 还没有登录。", "Run \"claude\" in a terminal, sign in there, and try again.", "在终端里运行 claude 并登录，然后重试。");
    } else if (c == "no_program") {
        set("Claude Code was not found on this computer.", "没有在这台电脑上找到 Claude Code。", "", "", Help::setup);
    } else {
        t.title = who + ui.tr(" could not finish this.", " 没能完成这次请求。");
    }
    // What the server says is worth reading where our own words do not explain it.
    if (t.advice.empty() && t.problem && c != "offline" && c != "no_key" && c != "bad_key" && c != "no_program") t.advice = e.text;
    if (c == "bad_request" || c == "not_allowed" || c == "refused") t.advice = e.text.empty() ? t.advice : e.text;
    return t;
}

std::string setupProblem(const UiContext& ui, const Error& error) {
    const std::string& c = error.code;
    if (c == "bad_key") return ui.tr("This key is not valid.", "这个密钥无效。");
    if (c == "offline") return ui.tr("The server cannot be reached.", "连不上服务器。");
    if (c == "no_credit") return ui.tr("There is no credit left on this account.", "账户余额不足。");
    if (c == "not_stored") return ui.tr("The system did not store the key. It works until Bitlody is closed.", "系统没有保存密钥，关闭 Bitlody 前可以使用。");
    if (c == "timeout") return ui.tr("There was no answer.", "服务器没有回应。");
    if (c == "no_model") return ui.tr("There is no such service at this address.", "这个地址上没有这项服务。");
    return error.message;
}

}  // namespace bitlody::ui::ai
