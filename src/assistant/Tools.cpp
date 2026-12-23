#include "assistant/Tools.h"

#include <juce_core/juce_core.h>

#include <algorithm>
#include <functional>
#include <utility>

namespace bitlody::assistant {

namespace {

const Track* trackBy(const Project& song, const std::string& text) {
    if (const auto id = TrackId::parse(text))
        if (const Track* t = song.findTrack(*id)) return t;
    const Track* found = nullptr;
    for (const auto& t : song.tracks) {
        if (lowerCase(t->name) != lowerCase(text)) continue;
        if (found) return nullptr;          // two of them: nobody knows which one is meant
        found = &*t;
    }
    return found;
}

// A name, an id, or a list of them.
std::vector<const Track*> tracksIn(const Project& song, const Json& value) {
    std::vector<const Track*> out;
    const auto add = [&](const Json& v) {
        if (v.is_string())
            if (const Track* t = trackBy(song, v.get<std::string>())) out.push_back(t);
    };
    if (value.is_array()) std::for_each(value.begin(), value.end(), add);
    else add(value);
    return out;
}

std::vector<const Track*> membersOf(const Project& song, TrackId group) {
    std::vector<const Track*> out;
    for (const auto& t : song.tracks)
        if (t->parent == group) {
            const auto below = membersOf(song, t->id);
            out.insert(out.end(), below.begin(), below.end());
            out.push_back(&*t);
        }
    return out;
}

// Operations of an edit tool, or the command itself when it does only one thing.
void eachOperation(const Step& step, const char* tool, const std::function<void(const std::string& op, const Json& params)>& fn) {
    if (step.name == tool) {
        for (const auto& op : memberOf(step.params, "ops")) fn(textOf(op, "op"), op);
        return;
    }
    static constexpr struct { const char *command, *tool, *op; } singles[] = {
        {"track_remove", "track_edit", "remove"}, {"tempo_set", "song_edit", "tempo"}, {"meter_set", "song_edit", "meter"}, {"key_set", "song_edit", "key"},
    };
    for (const auto& s : singles)
        if (step.name == s.command && std::string(tool) == s.tool) fn(s.op, step.params);
}

std::string valueText(const Json& v) {
    if (v.is_string()) return v.get<std::string>();
    if (v.is_number()) return Json(roundTo(v.get<double>(), 2)).dump();
    return {};
}

Words namesOf(const std::vector<const Track*>& tracks) {
    Words w;
    static constexpr std::size_t kMost = 3;
    for (std::size_t i = 0; i < std::min(tracks.size(), kMost); ++i) {
        const std::string name = shortened(tracks[i]->name.empty() ? tracks[i]->id.str() : tracks[i]->name, 36);
        w.en += (i == 0 ? "" : ", ") + ("\"" + name + "\"");
        w.zh += "“" + name + "”";
    }
    if (tracks.size() > kMost) {
        w.en += " and " + std::to_string(tracks.size() - kMost) + " more";
        w.zh += "等 " + std::to_string(tracks.size()) + " 条轨道";
    }
    return w;
}

bool isYes(const Json& params, const char* key) { return memberOf(params, key) == Json(true); }

Danger removalOf(const std::vector<const Track*>& named, const Project& song, bool keepMembers) {
    std::vector<const Track*> all;
    const auto add = [&](const Track* t) {
        if (std::find(all.begin(), all.end(), t) == all.end()) all.push_back(t);
    };
    for (const Track* t : named) {
        add(t);
        if (t->type == TrackType::group && !keepMembers)
            for (const Track* member : membersOf(song, t->id)) add(member);
    }
    std::size_t clips = 0, devices = 0;
    for (const Track* t : all) {
        clips += t->clips.size();
        devices += t->devices.size();
    }
    if (clips == 0) return {};              // an empty track is no loss
    const Words names = namesOf(all);
    const auto count = [](std::size_t n, const char* noun) { return std::to_string(n) + " " + noun + (n == 1 ? "" : "s"); };
    Danger d;
    d.key = "remove";
    d.title = {(all.size() == 1 ? "Delete the track " : "Delete the tracks ") + names.en + "?", "删除轨道" + names.zh + "？"};
    d.detail = {count(clips, "clip") + " and " + count(devices, "device") + (clips + devices == 2 ? " goes" : " go") + " with " + (all.size() == 1 ? "it" : "them") + ". You can undo this.",
                "连同 " + std::to_string(clips) + " 个片段和 " + std::to_string(devices) + " 个设备，之后可以撤销。"};
    return d;
}

bool hasMusic(const Project& song) { return song.contentEnd() > 0; }

}  // namespace

Json toolDefinitions(const CommandRegistry& registry) {
    Json tools = Json::array();
    for (const auto& c : registry.all())
        if (!c->advanced) tools.push_back({{"name", c->name}, {"description", c->description}, {"input_schema", c->inputSchema()}});
    return tools;
}

std::string base64(const std::vector<std::uint8_t>& bytes) { return fromJuce(juce::Base64::toBase64(bytes.data(), bytes.size())); }

ToolAnswer toolAnswer(const CommandResult& result, bool edits) {
    static constexpr std::size_t kMostText = 40000, kMostPicture = 3u << 20u;
    if (!result) {
        const Error& e = result.error();
        std::string text = e.message;
        if (edits && text.find("othing was changed") == std::string::npos) text += (endsWith(text, ".") ? "" : ".") + std::string(" Nothing was changed.");
        if (!e.hint.empty()) text += "\n" + e.hint;
        return ToolAnswer::of(shortened(text, kMostText), true);
    }
    std::string text = !result->text.empty() ? result->text : result->data.empty() ? "ok" : dump(result->data);
    if (text.size() > kMostText) {
        const std::string size = std::to_string(text.size());
        text = "! This answer had " + size + " bytes and was cut after " + std::to_string(kMostText) + ". Ask for less: a range, a limit or a single track.\n" + shortened(text, kMostText);
    }
    for (const auto& w : result->warnings) text += "\n! " + w;
    ToolAnswer answer = ToolAnswer::of(text);
    std::size_t bytes = 0;
    for (const auto& image : result->images) {
        bytes += image.bytes.size();
        if (bytes > kMostPicture) {
            answer.content.push_back({{"type", "text"}, {"text", "! A picture was left out, because the answer would be too large. Ask for a smaller one."}});
            break;
        }
        if (!image.caption.empty()) answer.content.push_back({{"type", "text"}, {"text", image.caption}});
        answer.content.push_back({{"type", "image"}, {"source", {{"type", "base64"}, {"media_type", image.mimeType}, {"data", base64(image.bytes)}}}});
    }
    return answer;
}

std::vector<Step> stepsOf(const CommandRegistry& registry, const ToolCall& call) {
    std::vector<Step> steps;
    const auto add = [&](const std::string& name, const Json& params) { steps.push_back({registry.find(name), name, params.is_object() ? params : Json::object()}); };
    if (call.name != "command_run") add(call.name, call.input);
    else if (const std::string inner = textOf(call.input, "command"); !inner.empty()) add(inner, memberOf(call.input, "params"));
    else
        for (const auto& c : memberOf(call.input, "commands")) add(textOf(c, "command"), memberOf(c, "params"));
    return steps;
}

Danger dangerOf(const Step& step, const Project& song, bool unsaved) {
    Danger found;
    eachOperation(step, "track_edit", [&](const std::string& op, const Json& params) {
        if (op != "remove" || found.any()) return;
        found = removalOf(tracksIn(song, memberOf(params, "track")), song, isYes(params, "keep_members"));
    });
    eachOperation(step, "song_edit", [&](const std::string& op, const Json& params) {
        if (found.any() || !hasMusic(song)) return;
        // A change somewhere in the middle is part of composing; one at the start is the tempo of the whole song.
        const Json& at = memberOf(params, "at");
        const std::string where = valueText(at);
        if (!at.is_null() && where != "1" && where != "1:1" && where != "1:1.0" && where != "0") return;
        if (op == "tempo") {
            const std::string now = Json(roundTo(song.tempo.front().bpm, 2)).dump(), next = valueText(memberOf(params, "bpm"));
            if (numberOf(params, "bpm", -1.0) == song.tempo.front().bpm) return;
            found = {"tempo", {"Change the tempo of the song to " + next + " BPM?", "把全曲速度改成 " + next + " BPM？"},
                     {"It is " + now + " BPM now. Recorded audio may no longer fit.", "现在是 " + now + " BPM，已录制的音频可能会对不上。"}};
        } else if (op == "meter") {
            const std::string next = textOf(params, "meter");
            found = {"meter", {"Change the time signature of the song to " + next + "?", "把全曲拍号改成 " + next + "？"},
                     {"Notes stay where they are, but the bar lines move.", "音符位置不变，但小节线会移动。"}};
        } else if (op == "key") {
            const std::string next = textOf(params, "key");
            found = {"key", {"Change the key of the song to " + next + "?", "把全曲调性改成 " + next + "？"},
                     {"The scale that the piano roll and the AI go by.", "钢琴卷帘和 AI 都会以它为准。"}};
        }
    });
    if (found.any() || !step.command) return found;
    if (step.name == "proposal_accept") return {"accept", {"Put the proposal into the song?", "把提案应用到歌曲？"}, {"The AI asks for it. You can undo this.", "这是 AI 的请求，可以撤销。"}};

    const auto fileName = [&](const char* key) { return fromJuce(toJuce(textOf(step.params, key)).replaceCharacter('\\', '/').fromLastOccurrenceOf("/", false, false)); };
    if ((step.name == "song_new" || step.name == "song_open") && unsaved)
        return {"discard", {step.name == "song_new" ? "Start a new song?" : "Open another song?", step.name == "song_new" ? "新建歌曲？" : "打开另一首歌？"},
                {"The open song has changes that are not saved.", "当前歌曲有未保存的修改。"}};
    if (isYes(step.params, "overwrite")) {
        const std::string name = fileName(step.name == "export_audio" ? "file" : "path");
        return {"overwrite", {"Replace the file " + (name.empty() ? std::string("that exists already") : "\"" + name + "\"") + "?", "覆盖已有的文件" + (name.empty() ? std::string() : "“" + name + "”") + "？"},
                {"This cannot be undone.", "此操作无法撤销。"}};
    }
    if (step.command->destructive && step.name != "command_run" && step.name != "song_save_as" && step.name != "song_new" && step.name != "song_open")
        return {step.name, {step.command->title + "?", step.command->titleZh + "？"}, {"This cannot be undone.", "此操作无法撤销。"}};
    return found;
}

Words describe(const Step& step, const Project& song) {
    Words w = step.command ? Words{step.command->title, step.command->titleZh} : Words{step.name, step.name};
    // The first track, clip or device it names; more would not fit into one line.
    std::string target;
    const auto look = [&](const Json& params) {
        if (!target.empty()) return;
        const Json& track = memberOf(params, "track");
        if (const auto tracks = tracksIn(song, track); !tracks.empty()) {
            target = tracks.front()->name + (tracks.size() > 1 ? " +" + std::to_string(tracks.size() - 1) : "");
        } else if (const auto clip = ClipId::parse(textOf(params, "clip"))) {
            const Track* owner = nullptr;
            if (const Clip* c = song.findClip(*clip, &owner)) target = c->name.empty() ? owner->name : c->name;
        } else if (const auto device = DeviceId::parse(textOf(params, "device"))) {
            if (const Device* d = song.findDevice(*device)) target = d->name;
        } else if (target = textOf(params, "name"); target.empty() && track.is_string()) {
            target = track.get<std::string>();
        }
    };
    look(step.params);
    for (const auto& op : memberOf(step.params, "ops")) look(op);
    if (!target.empty()) {
        target = " · " + shortened(target, 40);
        w.en += target;
        w.zh += target;
    }
    return w;
}

// ------------------------------------------------------------------------------------ confirmations
void separateRemovals(ToolCall& call, const Project& song) {
    const auto separated = [&](const Json& op) {
        std::vector<const Track*> tracks;
        for (const Track* t : tracksIn(song, memberOf(op, "track"))) {
            if (t->type == TrackType::group && !isYes(op, "keep_members")) {
                const auto members = membersOf(song, t->id);
                tracks.insert(tracks.end(), members.begin(), members.end());
            }
            tracks.push_back(t);
        }
        Json out = Json::array();
        std::vector<const Track*> seen;
        for (const Track* t : tracks) {
            if (std::find(seen.begin(), seen.end(), t) != seen.end()) continue;
            seen.push_back(t);
            Json one = {{"op", "remove"}, {"track", t->id.str()}};
            if (op.contains("keep_members")) one["keep_members"] = op["keep_members"];
            out.push_back(std::move(one));
        }
        if (out.empty()) out.push_back(op);
        return out;
    };
    const auto separate = [&](std::string& name, Json& params) {
        if (name == "track_remove") {
            name = "track_edit";
            params = Json{{"ops", separated(params)}};
        } else if (name == "track_edit" && memberOf(params, "ops").is_array()) {
            Json ops = Json::array();
            for (const auto& op : params["ops"]) {
                if (textOf(op, "op") != "remove") ops.push_back(op);
                else
                    for (auto& one : separated(op)) ops.push_back(std::move(one));
            }
            params["ops"] = std::move(ops);
        }
    };
    if (call.name != "command_run") {
        separate(call.name, call.input);
        return;
    }
    if (call.input.contains("command") && call.input.contains("params")) {
        std::string name = textOf(call.input, "command");
        separate(name, call.input["params"]);
        call.input["command"] = name;
    }
}

bool addConfirmation(ToolCall& call, const Error& refusal) {
    Json* params = &call.input;
    if (call.name == "command_run") {
        if (!call.input.contains("params") || !call.input["params"].is_object()) return false;
        params = &call.input["params"];
    }
    const std::string text = refusal.message + "\n" + refusal.hint;
    static const std::string kCode = "\"confirm\": \"", kOperation = "ops[";
    bool added = false;
    for (std::size_t at = text.find(kCode); at != std::string::npos; at = text.find(kCode, at + 1)) {
        const std::size_t begin = at + kCode.size(), end = text.find('"', begin);
        if (end == std::string::npos) break;
        const std::string code = text.substr(begin, end - begin);
        Json* target = params;
        if (params->contains("ops") && (*params)["ops"].is_array()) {
            // "- ops[2] remove: This deletes..." The number is the last one in front of the code.
            const std::size_t operation = text.rfind(kOperation, at);
            if (operation == std::string::npos) continue;
            const auto index = static_cast<std::size_t>(std::max(0, toJuce(text.substr(operation + kOperation.size(), 6)).getIntValue()));
            if (index >= (*params)["ops"].size()) continue;
            target = &(*params)["ops"][index];
        }
        if (textOf(*target, "confirm") == code) continue;
        (*target)["confirm"] = code;
        added = true;
    }
    return added;
}

}  // namespace bitlody::assistant
