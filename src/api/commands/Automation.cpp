// automation_write and the single commands for automation lanes: values that change over time.
#include "api/commands/Commands.h"
#include "api/commands/support/Describe.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/Targets.h"
#include "core/Automation.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace bitlody::cmd {

namespace {

using Points = std::vector<AutomationPoint>;

Outcome laneOutcome(EditScope& s, LaneId id, const Span& shown) {
    Outcome out;
    const Track* owner = nullptr;
    const AutomationLane* lane = s.song.findLane(id, &owner);
    out.data = {{"lane", id.str()}, {"track", owner->id.str()}, {"points", lane->points.size()}};
    Session& session = s.session();
    out.text = [&session, id, shown](const Project& p) { return laneText(session, p, id, shown); };
    out.select = [track = owner->id](EditorState& e) { e.track = track; };
    return out;
}

// Puts new points into a range. The song outside of the range keeps its sound: where the lane says nothing
// yet, the value from before is written down at the edge. `comeBack` does so behind the range too; without it
// the last value stays, which is what one expects from a fade.
Result<Outcome> place(EditScope& s, const Target& t, const Span& range, Points points, bool comeBack) {
    const auto id = edit::ensureLane(s.song, t.track, t.ref);
    if (!id) return id.error();
    const Points old = s.song.findLane(*id)->points;
    if (range.start > 0 && (old.empty() || old.front().pos >= range.start)) {
        const double before = old.empty() ? t.fixed : old.front().value;
        if (points.front().pos > range.start) points.insert(points.begin(), AutomationPoint{range.start, points.front().value});
        if (std::abs(before - points.front().value) > 1.0e-9) points.insert(points.begin(), AutomationPoint{range.start, before});
    }
    if (comeBack && (old.empty() || old.back().pos <= range.end)) {
        const double after = old.empty() ? t.fixed : old.back().value;
        if (points.back().pos < range.end) points.push_back({range.end, points.back().value});
        if (std::abs(after - points.back().value) > 1.0e-9) points.push_back({range.end, after});
    }
    const Device* device = t.ref.device ? s.song.findDevice(t.ref.device) : nullptr;
    if (auto r = edit::replacePoints(s.song, *id, range.start, range.end, std::move(points), scaleOf()(device, t.ref.param)); !r) return r.error();
    AutomationLane& lane = *s.song.editLane(*id);
    lane.enabled = lane.visible = true;
    static constexpr double kInaudible = -60.0;
    if (!t.ref.device && t.ref.param == "volume" && std::all_of(lane.points.begin(), lane.points.end(), [](const auto& p) { return p.value <= kInaudible; }))
        return makeError("silent", "This would silence " + trackName(s.song, t.track) + " for the whole song.", "Levels are in dB: \"0dB\" is the full level, \"-6dB\" half of it. To silence a track use \"mute\".");
    return laneOutcome(s, *id, range);
}

// ------------------------------------------------------------------------------------- operations
Result<Outcome> writePoints(EditScope& s, const Args& a) {
    const auto target = readTarget(s, a);
    if (!target) return target.error();
    const BarTime time = s.time();
    Points points;
    std::vector<Problem> problems;
    const Json& given = a["points"];
    if (given.empty()) return makeError("invalid_params", "\"points\" is empty.", "To remove automation use the operation \"clear\".");
    for (std::size_t i = 0; i < given.size(); ++i) {
        const Args p(given[i]);
        const std::string where = "points[" + std::to_string(i) + "]";
        const auto at = time.position(p["at"], where + ".at");
        if (!at) problems.push_back({{}, at.error()});
        const auto value = readTargetValue(s, *target, p["value"], where + ".value");
        if (!value) problems.push_back({{}, value.error()});
        if (at && value) points.push_back({*at, *value, p.number("curve"), p.boolean("hold")});
    }
    if (!problems.empty()) return combined(problems);
    std::stable_sort(points.begin(), points.end(), [](const auto& x, const auto& y) { return x.pos < y.pos; });
    Span range{points.front().pos, points.back().pos};
    if (a.has("bars")) {
        const auto r = time.range(a["bars"], "bars");
        if (!r) return r.error();
        range = {std::min(range.start, r->start), std::max(range.end, r->end)};
    }
    return place(s, *target, range, std::move(points), false);
}

// How much a quarter of a sine is bent, for bendCurve() in core/Automation.h. The curve then stays within
// 2.5 % of a true sine with only four points per cycle.
constexpr double kSineBend = 0.1763;

Points shapePoints(const std::string& shape, const Span& range, Tick cycle, double low, double high, const ParamSpec& spec, double curve) {
    const double from = spec.toNormal(low), to = spec.toNormal(high);
    const auto at = [&](double share) { return spec.fromNormal(from + (to - from) * share); };
    if (shape == "ramp") return {{range.start, low, curve}, {range.end, high}};
    Points out;
    std::uint32_t random = static_cast<std::uint32_t>(range.start / kTicks16th) * 2654435761u + 0x9e3779b9u;
    for (Tick t = range.start; t < range.end; t += cycle) {
        if (shape == "sine") {
            const double middle = at(0.5);
            out.push_back({t, low, kSineBend});
            out.push_back({t + cycle / 4, middle, -kSineBend});
            out.push_back({t + cycle / 2, high, kSineBend});
            out.push_back({t + cycle * 3 / 4, middle, -kSineBend});
        } else if (shape == "triangle") {
            out.push_back({t, low});
            out.push_back({t + cycle / 2, high});
        } else if (shape == "saw") {
            out.push_back({t, low, curve});
            out.push_back({t + cycle, high});
        } else if (shape == "square") {
            out.push_back({t, low, 0.0, true});
            out.push_back({t + cycle / 2, high, 0.0, true});
        } else {                                                    // random: a new value every cycle
            random ^= random << 13;
            random ^= random >> 17;
            random ^= random << 5;
            out.push_back({t, at(static_cast<double>(random % 1000u) / 999.0), 0.0, true});
        }
    }
    if (shape == "sine" || shape == "triangle") out.push_back({out.front().pos + ((range.end - range.start + cycle - 1) / cycle) * cycle, low});
    return out;
}

Result<Outcome> writeShape(EditScope& s, const Args& a) {
    const auto target = readTarget(s, a);
    if (!target) return target.error();
    const BarTime time = s.time();
    const auto range = time.range(a["bars"], "bars");
    if (!range) return range.error();
    const std::string shape = a.text("shape");
    const auto from = a.has("from") ? readTargetValue(s, *target, a["from"], "from") : Result<double>(target->fixed);
    if (!from) return from.error();
    const auto to = readTargetValue(s, *target, a["to"], "to");
    if (!to) return to.error();
    Tick cycle = range->length();
    if (shape != "ramp") {
        const auto rate = a.has("rate") ? time.length(a["rate"], range->start, "rate") : Result<Tick>(time.plusBars(range->start, 1.0) - range->start);
        if (!rate) return rate.error();
        cycle = *rate;
        static constexpr Tick kFastest = kTicksPerBeat / 8, kMostCycles = 2000;
        if (cycle < kFastest) return makeError("out_of_range", "rate: a cycle must last at least 1/32.", "For faster movement use an LFO of the instrument.");
        if (range->length() / cycle > kMostCycles) return makeError("out_of_range", "rate: " + withCommas(range->length() / cycle) + " cycles are too many.", "Choose a shorter range or a longer \"rate\".");
    } else if (a.has("rate")) {
        return makeError("invalid_params", "rate: a ramp goes once from \"from\" to \"to\".", "Repeating shapes are sine, triangle, saw, square and random.");
    }
    Points points = shapePoints(shape, *range, cycle, *from, *to, target->spec, a.number("curve"));
    if (points.back().pos > range->end || (shape == "saw" && points.back().pos == range->end)) {
        const Device* device = target->ref.device ? s.song.findDevice(target->ref.device) : nullptr;
        points = edit::curvePart(points, range->start, range->end, scaleOf()(device, target->ref.param));
    }
    return place(s, *target, *range, std::move(points), shape != "ramp");
}

const AutomationLane* laneFor(const Project& p, const Target& t) {
    for (const auto& l : p.findTrack(t.track)->automation)
        if (l->target == t.ref) return &*l;
    return nullptr;
}

Error noLane(const Project& p, const Target& t) { return makeError("not_found", targetName(p, *p.findTrack(t.track), t.ref) + " is not automated."); }

Result<Outcome> clearSome(EditScope& s, const Args& a) {
    const auto target = readTarget(s, a);
    if (!target) return target.error();
    const AutomationLane* lane = laneFor(s.song, *target);
    if (!lane) return noLane(s.song, *target);
    const LaneId id = lane->id;
    const std::string name = targetName(s.song, *s.song.findTrack(target->track), target->ref);
    if (!a.has("bars")) {
        if (auto r = edit::removeLane(s.song, id); !r) return r.error();
        Outcome out;
        out.data = {{"removed", id.str()}};
        Session& session = s.session();
        out.text = [&session, name, target = *target](const Project& p) { return "removed the automation of " + name + ", which is " + targetValueText(session, p, target.ref, target.fixed) + " again"; };
        return out;
    }
    const auto range = s.time().range(a["bars"], "bars");
    if (!range) return range.error();
    const Device* device = target->ref.device ? s.song.findDevice(target->ref.device) : nullptr;
    if (auto r = edit::replacePoints(s.song, id, range->start, range->end, {}, scaleOf()(device, target->ref.param)); !r) return r.error();
    return laneOutcome(s, id, *range);
}

Result<Outcome> addLane(EditScope& s, const Args& a) {
    const auto target = readTarget(s, a);
    if (!target) return target.error();
    const auto id = edit::ensureLane(s.song, target->track, target->ref);
    if (!id) return id.error();
    AutomationLane& lane = *s.song.editLane(*id);
    lane.visible = true;
    if (lane.points.empty()) lane.points.push_back({0, target->fixed});        // something to grab
    return laneOutcome(s, *id, {});
}

Result<Outcome> setLane(EditScope& s, const Args& a) {
    const auto target = readTarget(s, a);
    if (!target) return target.error();
    const AutomationLane* found = laneFor(s.song, *target);
    if (!found) return noLane(s.song, *target);
    const LaneId id = found->id;
    AutomationLane& lane = *s.song.editLane(id);
    if (a.has("on")) lane.enabled = a.boolean("on");
    if (a.has("visible")) lane.visible = a.boolean("visible");
    return laneOutcome(s, id, {});
}

Result<Outcome> simplifyOne(EditScope& s, const Args& a) {
    const auto target = readTarget(s, a);
    if (!target) return target.error();
    const AutomationLane* lane = laneFor(s.song, *target);
    if (!lane) return noLane(s.song, *target);
    const LaneId id = lane->id;
    const auto tolerance = a.has("tolerance") ? readShare(a["tolerance"], "tolerance", 0.5) : Result<double>(0.01);
    if (!tolerance) return tolerance.error();
    const Device* device = target->ref.device ? s.song.findDevice(target->ref.device) : nullptr;
    const auto removed = edit::simplifyPoints(s.song, id, *tolerance, scaleOf()(device, target->ref.param));
    if (!removed) return removed.error();
    Outcome out = laneOutcome(s, id, {});
    out.data["removed"] = *removed;
    return out;
}

}  // namespace

void addAutomationCommands(CommandRegistry& registry, const MemoryPtr&) {
    const auto track = untyped("track", "Track id or name");
    const auto device = optional("device", schema::text("For parameters of a device: its id or name"));
    const auto param = required("param", schema::text("\"volume\", \"pan\", \"mute\", \"send:Reverb\", a device parameter (\"cutoff\"), or a lane id"));
    const auto bars = [](const char* text, bool isRequired) { return untyped("bars", text, isRequired); };

    Tool tool;
    tool.name = "automation_write";
    tool.title = "Write automation";
    tool.titleZh = "写入自动化";
    tool.usualOp = "points";
    tool.shared = {untyped("track", "For all ops that name none")};
    tool.description = "Makes a value move over time: fades, filter sweeps, wobbles, build-ups. \"points\" writes exact values, \"shape\" draws a ramp or a repeating movement. "
                       "Examples: {\"op\":\"shape\",\"track\":\"Lead\",\"param\":\"cutoff\",\"shape\":\"ramp\",\"bars\":\"5-8\",\"from\":\"300Hz\",\"to\":\"6kHz\"}, {\"op\":\"shape\",\"track\":\"master\",\"param\":\"volume\",\"shape\":\"ramp\",\"bars\":\"61-64\",\"to\":\"-inf\"}, "
                       "{\"op\":\"points\",\"track\":\"Pad\",\"param\":\"pan\",\"points\":[{\"at\":\"1\",\"value\":\"30L\"},{\"at\":\"9\",\"value\":\"30R\"}]}. "
                       "Only the given range changes, but the last value of a ramp or of points stays until the next point. An automated value ignores its fader or knob; \"clear\" gives it back. song_read with include automation shows what is there.";
    tool.operations = {
        {"points", "automation_points", "Write automation points", "写入自动化点", "Writes values at positions; between them the value glides. Points that were in the range are replaced.",
         {track, device, param,
          required("points", schema::list(schema::object({untyped("at", "bar:beat", true), untyped("value", "\"-6dB\", \"800Hz\"", true), optional("curve", schema::number("Way to the next point: 1 = slow start, -1 = fast start", -1, 1)), optional("hold", schema::boolean("Jump at the next point instead of gliding"))}, {}), {})),
          bars("Replace all points in this range", false)},
         false, writePoints},
        {"shape", "automation_shape", "Draw automation shape", "绘制自动化形状", "Draws a ramp once over the range, or repeats a sine, triangle, saw, square or random movement.",
         {track, device, param, required("shape", schema::oneOf({"ramp", "sine", "triangle", "saw", "square", "random"}, {})), bars("\"5-8\"", true), untyped("from", "Default: the value now"), untyped("to", {}, true), untyped("rate", "Length of a cycle: \"1/4\", \"2 bars\"; default 1 bar"),
          optional("curve", schema::number("Way to the next point: 1 = slow start, -1 = fast start", -1, 1))},
         false, writeShape},
        {"clear", "automation_lane_clear", "Clear automation", "清除自动化", "Removes the points in \"bars\", or the whole automation of a parameter.", {track, device, param, bars("Only this range", false)}, false, clearSome},
        {"", "automation_lane_add", "Add automation lane", "添加自动化轨", "Shows a lane for a parameter with one point at its value, ready for editing by hand.", {track, device, param}, false, addLane},
        {"", "automation_lane_remove", "Remove automation lane", "移除自动化轨", "Removes the automation of a parameter; the value of its knob or fader counts again.", {track, device, param}, false, clearSome},
        {"", "automation_lane_set", "Change automation lane", "修改自动化轨", "Switches automation off without deleting it, or hides its lane.", {track, device, param, optional("on", schema::boolean("false = the knob counts")), optional("visible", schema::boolean({}))}, false, setLane},
        {"", "automation_simplify", "Simplify automation", "简化自动化", "Removes points that make no audible difference, e.g. after recording the movement of a knob.", {track, device, param, untyped("tolerance", "How far the curve may move, \"1%\"")}, false, simplifyOne},
    };
    addTool(registry, std::move(tool));
}

}  // namespace bitlody::cmd
