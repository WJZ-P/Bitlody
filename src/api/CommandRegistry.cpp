#include "api/Command.h"

#include "api/Session.h"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <optional>

namespace bitlody {

// ------------------------------------------------------------------------------------------ schema
namespace schema {

namespace {
Json typed(const char* type, std::string description) {
    Json j = {{"type", type}};
    if (!description.empty()) j["description"] = std::move(description);
    return j;
}
Json idSchema(const char* prefix, std::string description) {
    Json j = typed("string", std::move(description));
    j["pattern"] = std::string("^") + prefix + "[0-9]+$";
    return j;
}
}  // namespace

Json text(std::string d) { return typed("string", std::move(d)); }
Json number(std::string d) { return typed("number", std::move(d)); }
Json number(std::string d, double min, double max) {
    Json j = typed("number", std::move(d));
    j["minimum"] = min;
    j["maximum"] = max;
    return j;
}
Json integer(std::string d) { return typed("integer", std::move(d)); }
Json integer(std::string d, int min, int max) {
    Json j = typed("integer", std::move(d));
    j["minimum"] = min;
    j["maximum"] = max;
    return j;
}
Json boolean(std::string d) { return typed("boolean", std::move(d)); }
Json oneOf(std::vector<std::string> values, std::string d) {
    Json j = typed("string", std::move(d));
    j["enum"] = std::move(values);
    return j;
}
Json list(Json item, std::string d) {
    Json j = typed("array", std::move(d));
    j["items"] = std::move(item);
    return j;
}
Json object(std::vector<CommandParam> fields, std::string d) {
    Json j = typed("object", std::move(d));
    j["properties"] = Json::object();
    Json req = Json::array();
    for (auto& f : fields) {
        if (f.required) req.push_back(f.name);
        j["properties"][f.name] = std::move(f.schema);
    }
    if (!req.empty()) j["required"] = std::move(req);
    j["additionalProperties"] = false;
    return j;
}
Json map(Json value, std::string d) {
    Json j = typed("object", std::move(d));
    j["additionalProperties"] = std::move(value);
    return j;
}
Json any(std::vector<Json> alternatives, std::string d) {
    Json j = Json::object();
    if (!d.empty()) j["description"] = std::move(d);
    j["anyOf"] = std::move(alternatives);
    return j;
}
Json raw(std::string d) {
    Json j = Json::object();
    j["description"] = std::move(d);
    return j;
}
Json track(std::string d) { return idSchema("t", std::move(d)); }
Json clip(std::string d) { return idSchema("c", std::move(d)); }
Json device(std::string d) { return idSchema("d", std::move(d)); }
Json beats(std::string d) {
    Json j = typed("number", std::move(d));
    j["minimum"] = 0;
    return j;
}
Json withDefault(Json s, Json value) {
    s["default"] = std::move(value);
    return s;
}

}  // namespace schema

// -------------------------------------------------------------------------------------- validation
namespace {

std::string preview(const Json& v) {
    std::string s = v.dump(-1, ' ', false, Json::error_handler_t::replace);
    if (s.size() > 60) s = s.substr(0, 57) + "...";
    return s;
}

std::string typeName(const Json& v) {
    if (v.is_null()) return "null";
    if (v.is_boolean()) return "a boolean";
    if (v.is_number()) return "a number";
    if (v.is_string()) return "a string";
    if (v.is_array()) return "a list";
    return "an object";
}

Error invalid(const std::string& path, const std::string& expected, const Json& got) {
    return makeError("invalid_params", path + ": expected " + expected + ", got " + typeName(got) + " " + preview(got));
}

std::string joined(const Json& list) {
    std::string s;
    for (const auto& e : list) s += (s.empty() ? "" : ", ") + (e.is_string() ? "\"" + e.get<std::string>() + "\"" : e.dump());
    return s;
}

int editDistance(std::string_view a, std::string_view b) {
    std::vector<int> row(b.size() + 1);
    for (std::size_t j = 0; j <= b.size(); ++j) row[j] = static_cast<int>(j);
    for (std::size_t i = 1; i <= a.size(); ++i) {
        int diagonal = row[0];
        row[0] = static_cast<int>(i);
        for (std::size_t j = 1; j <= b.size(); ++j) {
            const int up = row[j];
            row[j] = std::min({row[j] + 1, row[j - 1] + 1, diagonal + (a[i - 1] == b[j - 1] ? 0 : 1)});
            diagonal = up;
        }
    }
    return row[b.size()];
}

const char* idKind(char prefix) {
    switch (prefix) {
        case 't': return "a track id such as \"t3\"";
        case 'c': return "a clip id such as \"c12\"";
        case 'd': return "a device id such as \"d7\"";
        case 'n': return "a note id such as \"n41\"";
        case 'a': return "an automation lane id such as \"a5\"";
        case 'm': return "a marker id such as \"m2\"";
        case 'f': return "a media id such as \"f4\"";
        default: return "an id";
    }
}

}  // namespace

Result<void> validateJson(Json& v, const Json& s, const std::string& path) {
    if (const auto any = s.find("anyOf"); any != s.end()) {
        std::optional<Error> closest;
        for (const auto& alternative : *any) {
            const bool wrongShape = alternative.value("type", std::string()) == "array" && !v.is_array();     // no guessing between alternatives
            Json copy = v;
            const auto r = wrongShape ? Result<void>(invalid(path, "a list", v)) : validateJson(copy, alternative, path);
            if (r) {
                v = std::move(copy);
                return {};
            }
            // Report the alternative of the right basic type: its message is the useful one.
            const auto type = alternative.value("type", std::string());
            const bool sameType = (type == "array" && v.is_array()) || (type == "object" && v.is_object()) || (type == "string" && v.is_string());
            if (!closest || sameType) closest = r.error();
        }
        return closest ? *closest : makeError("invalid_params", path + ": no alternative matches");
    }

    const auto type = s.value("type", std::string());
    if (type.empty()) return {};

    if (type == "number" || type == "integer") {
        if (v.is_string()) {
            const auto t = v.get<std::string>();
            char* end = nullptr;
            const double d = std::strtod(t.c_str(), &end);
            if (!t.empty() && end == t.c_str() + t.size()) v = d;
        }
        if (!v.is_number()) return invalid(path, type == "integer" ? "an integer" : "a number", v);
        const double d = v.get<double>();
        if (!std::isfinite(d)) return invalid(path, "a finite number", v);
        if (type == "integer") {
            if (d != std::floor(d)) return invalid(path, "an integer", v);
            v = static_cast<std::int64_t>(d);
        }
        const auto minimum = s.find("minimum"), maximum = s.find("maximum");
        if ((minimum != s.end() && d < minimum->get<double>()) || (maximum != s.end() && d > maximum->get<double>())) {
            const auto lim = [](const Json& x) {
                const double limit = x.get<double>();
                return limit == std::floor(limit) && std::abs(limit) < 1e15 ? std::to_string(static_cast<std::int64_t>(limit)) : Json(roundTo(limit, 6)).dump();
            };
            const std::string range = maximum == s.end() ? "at least " + lim(*minimum) : minimum == s.end() ? "at most " + lim(*maximum) : "between " + lim(*minimum) + " and " + lim(*maximum);
            return makeError("out_of_range", path + ": must be " + range + ", got " + v.dump());
        }
        return {};
    }
    if (type == "boolean") {
        if (v == "true") v = true;
        else if (v == "false") v = false;
        return v.is_boolean() ? Result<void>() : invalid(path, "true or false", v);
    }
    if (type == "string") {
        if (!v.is_string()) return invalid(path, "a string", v);
        if (const auto en = s.find("enum"); en != s.end() && std::find(en->begin(), en->end(), v) == en->end())
            return makeError("invalid_params", path + ": \"" + v.get<std::string>() + "\" is not one of " + joined(*en));
        if (const auto p = s.find("pattern"); p != s.end()) {   // only id patterns are used: ^x[0-9]+$
            const auto& pattern = p->get_ref<const std::string&>();
            const auto& t = v.get_ref<const std::string&>();
            const char prefix = pattern.size() > 1 ? pattern[1] : 0;
            const bool good = t.size() > 1 && t[0] == prefix && std::all_of(t.begin() + 1, t.end(), [](char c) { return c >= '0' && c <= '9'; });
            if (!good) return makeError("invalid_params", path + ": expected " + idKind(prefix) + ", got " + preview(v), "Ids come from song_overview and the other read commands.");
        }
        return {};
    }
    if (type == "array") {
        if (!v.is_array()) {
            // One thing where several are possible: everybody writes {"effects": "eq"} sooner or later.
            const auto items = s.find("items");
            const auto single = items != s.end() ? items->value("type", std::string()) : std::string();
            if (!((v.is_string() && single == "string") || (v.is_object() && single == "object"))) return invalid(path, "a list", v);
            v = Json::array({v});
        }
        if (const auto items = s.find("items"); items != s.end())
            for (std::size_t i = 0; i < v.size(); ++i)
                if (auto r = validateJson(v[i], *items, path + "[" + std::to_string(i) + "]"); !r) return r;
        return {};
    }
    if (type == "object") {
        if (!v.is_object()) return invalid(path, "an object", v);
        const auto props = s.find("properties");
        const auto extra = s.find("additionalProperties");
        for (auto it = v.begin(); it != v.end(); ++it) {
            const std::string at = path.empty() ? it.key() : path + "." + it.key();
            if (props != s.end() && props->contains(it.key())) {
                if (it.value().is_null()) continue;   // null means "not given"
                if (auto r = validateJson(it.value(), props->at(it.key()), at); !r) return r;
            } else if (extra != s.end() && extra->is_object()) {
                if (auto r = validateJson(it.value(), *extra, at); !r) return r;
            } else if (extra != s.end() && extra->is_boolean() && !extra->get<bool>()) {
                std::string best;
                int bestDistance = 2 + static_cast<int>(it.key().size() / 4);       // "nmae" means "name", but "path" is not "bars"
                if (props != s.end())
                    for (auto p = props->begin(); p != props->end(); ++p)
                        if (const int d = editDistance(it.key(), p.key()); d < bestDistance) { bestDistance = d; best = p.key(); }
                std::string names;
                if (props != s.end())
                    for (auto p = props->begin(); p != props->end(); ++p) names += (names.empty() ? "" : ", ") + p.key();
                return makeError("invalid_params", "unknown parameter \"" + at + "\"", best.empty() ? "Known parameters: " + (names.empty() ? "none" : names) : "Did you mean \"" + best + "\"?");
            }
        }
        if (const auto req = s.find("required"); req != s.end())
            for (const auto& name : *req) {
                const auto it = v.find(name.get<std::string>());
                if (it == v.end() || it->is_null()) {
                    std::string help;
                    if (props != s.end() && props->contains(name.get<std::string>())) help = props->at(name.get<std::string>()).value("description", std::string());
                    return makeError("invalid_params", "missing parameter \"" + (path.empty() ? "" : path + ".") + name.get<std::string>() + "\"", help);
                }
            }
        if (props != s.end())
            for (auto p = props->begin(); p != props->end(); ++p)
                if (const auto d = p.value().find("default"); d != p.value().end())
                    if (const auto it = v.find(p.key()); it == v.end() || it->is_null()) v[p.key()] = *d;
        return {};
    }
    return {};
}

// ---------------------------------------------------------------------------------------- commands
const Json& Args::operator[](const char* name) const {
    static const Json none;
    const auto it = v_.find(name);
    return it == v_.end() ? none : *it;
}

Json Command::inputSchema() const { return schema::object(params, {}); }

void CommandRegistry::add(Command c) {
    assert(!c.name.empty() && c.name.size() <= 48 && std::all_of(c.name.begin(), c.name.end(), [](char ch) { return (ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '_'; }));
    assert(static_cast<bool>(c.run) != static_cast<bool>(c.runAsync));
    assert(byName_.count(c.name) == 0);
    commands_.push_back(std::make_unique<Command>(std::move(c)));
    byName_[commands_.back()->name] = commands_.back().get();
}

const Command* CommandRegistry::find(std::string_view name) const {
    const auto it = byName_.find(std::string(name));
    return it == byName_.end() ? nullptr : it->second;
}

std::vector<std::string> CommandRegistry::similar(std::string_view name, int count) const {
    // Shared words count more than spelling, so "add_track" finds "track_add".
    const auto words = [](std::string_view s) {
        std::vector<std::string> out(1);
        for (const char c : s) {
            if (c == '_' || c == '.' || c == '-' || c == ' ') out.emplace_back();
            else out.back() += c;
        }
        return out;
    };
    const auto wanted = words(name);
    std::vector<std::pair<int, std::string>> ranked;
    for (const auto& c : commands_) {
        int score = editDistance(name, c->name);
        for (const auto& w : words(c->name))
            if (std::find(wanted.begin(), wanted.end(), w) != wanted.end()) score -= 6;
        ranked.emplace_back(score, c->name);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::string> out;
    for (std::size_t i = 0; i < ranked.size() && static_cast<int>(i) < count; ++i) out.push_back(ranked[i].second);
    return out;
}

Result<Args> CommandRegistry::prepare(const Command& command, Json params) const {
    if (params.is_null()) params = Json::object();
    if (auto r = validateJson(params, command.inputSchema(), {}); !r) {
        Error e = r.error();
        e.message = command.name + ": " + e.message;
        return e;
    }
    return Args(std::move(params));
}

namespace {

// Runs one synchronous command, as an undo step when it edits.
CommandResult runGuarded(const Command& command, CommandContext& context, const Args& args) {
    const bool edits = command.kind == CommandKind::edit;
    if (edits) context.doc.beginGroup({context.session.chinese() && !command.titleZh.empty() ? command.titleZh : command.title, context.actor});
    CommandResult result = makeError("internal", "not run");
    try {
        result = command.run(context, args);
    } catch (const std::exception& e) {
        result = makeError("internal", command.name + " failed: " + e.what());
    }
    if (edits) {
        if (result) context.doc.endGroup();
        else context.doc.cancelGroup();
    }
    return result;
}

}  // namespace

void CommandRegistry::execute(CommandContext& context, const std::string& name, Json params, CommandDone done) const {
    const Command* command = find(name);
    if (!command) {
        std::string hint = "Did you mean";
        for (const auto& s : similar(name)) hint += (hint.back() == 'n' ? " " : ", ") + s;
        done(makeError("unknown_command", "There is no command \"" + name + "\".", hint + "? command_list shows everything."));
        return;
    }
    auto args = prepare(*command, std::move(params));
    if (!args) {
        done(args.error());
        return;
    }
    if (command->run) {
        done(runGuarded(*command, context, *args));
        return;
    }
    try {
        command->runAsync(context, *args, done);
    } catch (const std::exception& e) {
        done(makeError("internal", command->name + " failed: " + e.what()));
    }
}

CommandResult CommandRegistry::executeNow(CommandContext& context, const std::string& name, Json params) const {
    const Command* command = find(name);
    if (command && !command->run) return makeError("async_only", name + " runs in the background; use execute().");
    CommandResult out = makeError("internal", "no result");
    execute(context, name, std::move(params), [&](CommandResult r) { out = std::move(r); });
    return out;
}

}  // namespace bitlody
