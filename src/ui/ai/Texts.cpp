#include "ui/ai/Texts.h"

#include "core/TempoMap.h"
#include "devices/Device.h"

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

const Track* ownerOf(const Project& song, ClipId id) {
    const Track* t = nullptr;
    song.findClip(id, &t);
    return t;
}
const Track* ownerOf(const Project& song, DeviceId id) {
    const Track* t = nullptr;
    song.findDevice(id, &t);
    return t;
}
const Track* ownerOf(const Project& song, LaneId id) {
    const Track* t = nullptr;
    song.findLane(id, &t);
    return t;
}

bool isIn(const std::vector<TrackId>& tracks, TrackId id) { return std::find(tracks.begin(), tracks.end(), id) != tracks.end(); }

// Without those that come or go together with their track: its instrument, its clips.
template <class Id>
std::vector<Id> alone(std::vector<Id> ids, const Project& song, const std::vector<TrackId>& tracks) {
    const auto goesAlong = [&](Id id) {
        const Track* t = ownerOf(song, id);
        return t != nullptr && isIn(tracks, t->id);
    };
    ids.erase(std::remove_if(ids.begin(), ids.end(), goesAlong), ids.end());
    return ids;
}

// How one kind of change is told: about one thing with its name, about one thing without it, about several.
struct Phrase { const char *named, *alone, *many, *namedZh, *aloneZh, *manyZh; };
constexpr Phrase kNewTrack{"new track", "new track", "new tracks", "新轨道", "新轨道", "条新轨道"};
constexpr Phrase kTrackGone{"deleted track", "track deleted", "tracks deleted", "删除轨道", "删除轨道", "条轨道被删除"};
constexpr Phrase kNewClip{"new clip", "new clip", "new clips", "新片段", "新片段", "个新片段"};
constexpr Phrase kClipGone{"deleted clip", "clip deleted", "clips deleted", "删除片段", "删除片段", "个片段被删除"};
constexpr Phrase kClipChanged{"changed clip", "clip changed", "clips changed", "调整片段", "调整片段", "个片段调整"};
constexpr Phrase kNewDevice{"added", "device added", "devices added", "加入", "加入设备", "个设备加入"};
constexpr Phrase kDeviceGone{"removed", "device removed", "devices removed", "移除", "移除设备", "个设备移除"};
constexpr Phrase kDeviceChanged{"settings of", "settings", "devices adjusted", "调整", "调整参数", "个设备调整"};
constexpr Phrase kNewLane{"new automation on", "new automation", "new automation lanes", "新自动化", "新自动化", "条新自动化"};
constexpr Phrase kLaneGone{"automation removed from", "automation removed", "automation lanes removed", "移除自动化", "移除自动化", "条自动化移除"};
constexpr Phrase kLaneChanged{"automation of", "automation", "automation lanes changed", "自动化", "自动化", "条自动化调整"};
constexpr Phrase kMix{"mix of", "mix", "tracks mixed", "混音", "混音", "条轨道的混音"};
constexpr Phrase kRenamed{"renamed", "renamed", "tracks renamed", "改名为", "改名", "条轨道改名"};
constexpr Phrase kTrackSettings{"settings of", "settings", "tracks adjusted", "设置", "设置", "条轨道的设置"};

// `said`: a name that occurs in it is not repeated.
template <class Ids, class NameOf>
void tell(const UiContext& ui, std::vector<std::string>& parts, const Ids& ids, NameOf nameOf, const Phrase& p, const std::string& said) {
    if (ids.empty()) return;
    if (ids.size() > 1) {
        parts.push_back(number(ids.size()) + " " + (ui.chinese ? p.manyZh : p.many));
        return;
    }
    const std::string name = nameOf(ids.front());
    if (name.empty() || said.find(name) != std::string::npos) parts.push_back(ui.tr(p.alone, p.aloneZh));
    else parts.push_back(ui.tr(std::string(p.named) + " ", std::string(p.namedZh)) + named(ui, name));
}

bool sameSends(const Track& a, const Track& b) {
    return std::equal(a.sends.begin(), a.sends.end(), b.sends.begin(), b.sends.end(), [](const Send& x, const Send& y) { return x.target == y.target && x.levelDb == y.levelDb && x.preFader == y.preFader && x.enabled == y.enabled; });
}

// What was done to a track itself, not to what is on it.
const Phrase& phraseFor(const Track& was, const Track& is) {
    if (was.volumeDb != is.volumeDb || was.pan != is.pan || was.mute != is.mute || was.solo != is.solo || was.parent != is.parent || !sameSends(was, is)) return kMix;
    return was.name != is.name ? kRenamed : kTrackSettings;
}

// Where only one or two values were set, they say more than that something was: "volume -9.0 dB, pan 20L". Otherwise empty.
std::string joined(const UiContext& ui, const std::vector<std::string>& values) {
    if (values.empty() || values.size() > 2) return {};
    return values.size() == 1 ? values.front() : values.front() + ui.tr(", ", "、") + values.back();
}

std::string valuesOf(const UiContext& ui, const Track& was, const Track& is) {
    if (was.name != is.name || was.color != is.color || was.parent != is.parent || !sameSends(was, is)) return {};
    std::vector<std::string> values;
    if (was.volumeDb != is.volumeDb) values.push_back(ui.tr("volume ", "音量 ") + mixerParam("volume")->format(is.volumeDb));
    if (was.pan != is.pan) {
        const long side = std::lround(std::abs(is.pan) * 100.0);
        values.push_back(ui.tr("pan ", "声像 ") + (side == 0 ? std::string("C") : std::to_string(side) + (is.pan < 0.0 ? "L" : "R")));
    }
    if (was.mute != is.mute) values.push_back(is.mute ? ui.tr("muted", "静音") : ui.tr("unmuted", "取消静音"));
    if (was.solo != is.solo) values.push_back(is.solo ? ui.tr("solo", "独奏") : ui.tr("solo off", "取消独奏"));
    return joined(ui, values);
}

std::string valuesOf(const UiContext& ui, const Device& was, const Device& is) {
    std::vector<std::string> values;
    if (was.enabled != is.enabled) values.push_back(is.enabled ? ui.tr("switched on", "启用") : ui.tr("bypassed", "旁通"));
    const DeviceSpec* const spec = findDeviceSpec(is.type);
    if (spec == nullptr) return joined(ui, values);
    const auto valueOf = [](const Device& d, const ParamSpec& p) {
        const auto it = d.params.find(p.id);
        return it != d.params.end() ? it->second : p.def;
    };
    std::string group;
    for (const auto& p : spec->params) {
        if (valueOf(was, p) == valueOf(is, p)) continue;
        // Eight bands have a gain; without its number nobody knows which one this is.
        const bool ambiguous = std::count_if(spec->params.begin(), spec->params.end(), [&](const ParamSpec& other) { return other.name == p.name; }) > 1;
        const std::string which = ambiguous && p.group != group ? ui.tr(p.group, p.groupZh) + " " : std::string();
        group = ambiguous ? p.group : std::string();
        values.push_back(which + ui.tr(p.name, p.nameZh) + " " + p.format(valueOf(is, p), ui.chinese));
        if (values.size() > 2) break;
    }
    return joined(ui, values);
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

std::string changeText(const UiContext& ui, const ProjectDiff& d, const Project& before, const Project& after, std::size_t most, const std::string& said) {
    std::vector<std::string> parts;
    const auto track = [&](TrackId id) {
        const Track* t = after.findTrack(id);
        if (t == nullptr) t = before.findTrack(id);
        return t != nullptr ? t->name : std::string();
    };
    const auto clip = [&](ClipId id) {
        const Project& song = after.findClip(id) != nullptr ? after : before;
        const Clip* c = song.findClip(id);
        return c == nullptr ? std::string() : c->name.empty() ? ownerOf(song, id)->name : c->name;
    };
    const auto device = [&](DeviceId id) {
        const Device* v = after.findDevice(id);
        if (v == nullptr) v = before.findDevice(id);
        return v != nullptr ? v->name : std::string();
    };
    const auto lane = [&](LaneId id) {
        const Track* owner = ownerOf(after.findLane(id) != nullptr ? after : before, id);
        return owner != nullptr ? owner->name : std::string();
    };
    // "volume -9.0 dB · Bass". False when there is nothing to tell.
    const auto add = [&](const std::string& what, const std::string& name) {
        if (what.empty()) return false;
        parts.push_back(name.empty() || said.find(name) != std::string::npos ? what : what + " · " + name);
        return true;
    };

    tell(ui, parts, d.tracksAdded, track, kNewTrack, said);
    tell(ui, parts, d.tracksRemoved, track, kTrackGone, said);
    tell(ui, parts, alone(d.clipsAdded, after, d.tracksAdded), clip, kNewClip, said);
    tell(ui, parts, alone(d.clipsRemoved, before, d.tracksRemoved), clip, kClipGone, said);
    std::size_t added = 0, removed = 0, changed = 0;
    for (const auto& n : d.notes) {
        added += n.added.size();
        removed += n.removed.size();
        changed += n.changed.size();
    }
    for (const auto id : d.clipsAdded)
        if (const Clip* c = after.findClip(id)) added += c->midi->notes.size();
    if (added + removed + changed > 0) {
        std::string text = added > 0 ? "+" + number(added) : std::string();
        if (removed > 0) text += (text.empty() ? "" : " ") + std::string("−") + number(removed);
        if (text.empty()) text = number(changed) + ui.tr(changed == 1 ? " note changed" : " notes changed", " 个音符改了");
        else text += ui.tr(added + removed == 1 ? " note" : " notes", " 音符");
        add(text, d.notes.size() == 1 && d.clipsAdded.empty() ? clip(d.notes.front().clip) : std::string());
    }
    tell(ui, parts, alone(d.devicesAdded, after, d.tracksAdded), device, kNewDevice, said);
    tell(ui, parts, alone(d.devicesRemoved, before, d.tracksRemoved), device, kDeviceGone, said);
    const auto deviceValues = [&](DeviceId id) {
        const Device *was = before.findDevice(id), *is = after.findDevice(id);
        return was != nullptr && is != nullptr && add(valuesOf(ui, *was, *is), is->name);
    };
    if (d.devicesChanged.size() != 1 || !deviceValues(d.devicesChanged.front())) tell(ui, parts, d.devicesChanged, device, kDeviceChanged, said);
    tell(ui, parts, alone(d.lanesAdded, after, d.tracksAdded), lane, kNewLane, said);
    tell(ui, parts, alone(d.lanesRemoved, before, d.tracksRemoved), lane, kLaneGone, said);
    tell(ui, parts, d.lanesChanged, lane, kLaneChanged, said);
    const auto trackValues = [&](TrackId id) {
        const Track *was = before.findTrack(id), *is = after.findTrack(id);
        return was != nullptr && is != nullptr && add(valuesOf(ui, *was, *is), is->name);
    };
    if (!d.tracksChanged.empty() && (d.tracksChanged.size() > 1 || !trackValues(d.tracksChanged.front()))) {
        const auto phrase = [&](TrackId id) {
            const Track *was = before.findTrack(id), *is = after.findTrack(id);
            return was != nullptr && is != nullptr ? &phraseFor(*was, *is) : &kTrackSettings;
        };
        const Phrase* first = phrase(d.tracksChanged.front());
        const bool alike = std::all_of(d.tracksChanged.begin(), d.tracksChanged.end(), [&](TrackId id) { return phrase(id) == first; });
        tell(ui, parts, d.tracksChanged, track, alike ? *first : kTrackSettings, said);
    }
    if (d.notes.empty()) tell(ui, parts, d.clipsChanged, clip, kClipChanged, said);
    if (d.tempoChanged) parts.push_back(ui.tr("tempo", "速度"));
    if (d.metersChanged) parts.push_back(ui.tr("time signature", "拍号"));
    if (d.keyChanged) parts.push_back(ui.tr("key", "调性"));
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

Spot spotOf(const ProjectDiff& d, const Project& song) {
    for (const auto& n : d.notes)
        if (song.findClip(n.clip) != nullptr) return {{}, n.clip, {}};
    for (const auto* list : {&d.clipsAdded, &d.clipsChanged})
        for (const auto id : *list)
            if (song.findClip(id) != nullptr) return {{}, id, {}};
    for (const auto* list : {&d.devicesAdded, &d.devicesChanged})
        for (const auto id : *list)
            if (const Track* t = ownerOf(song, id); t != nullptr && !isIn(d.tracksAdded, t->id)) return {{}, {}, id};
    for (const auto* list : {&d.lanesAdded, &d.lanesChanged})
        for (const auto id : *list)
            if (const Track* t = ownerOf(song, id)) return {t->id, {}, {}};
    for (const auto* list : {&d.tracksAdded, &d.tracksChanged})
        for (const auto id : *list)
            if (song.findTrack(id) != nullptr) return {id, {}, {}};
    return {};
}

void goTo(const UiContext& ui, const Spot& spot) {
    if (spot.any() && ui.session.ui.reveal) ui.session.ui.reveal(spot.track, spot.clip, spot.device);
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
    } else if (c == "old_program") {
        set("This Claude Code is too old for Bitlody.", "这个 Claude Code 版本太旧了。", "Run \"claude update\" in a terminal, and try again.", "在终端里运行 claude update，然后重试。");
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
