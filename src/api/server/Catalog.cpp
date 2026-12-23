#include "api/server/Catalog.h"

#include "BitlodyAssets.h"
#include "api/server/Text.h"

#include <algorithm>
#include <cstring>

namespace bitlody::server {

namespace {

std::string valueText(const Json& v) {
    if (v.is_string()) return v.get<std::string>();
    if (!v.is_number_float()) return dump(v);
    std::string number = Json(roundTo(v.get<double>(), 6)).dump();
    if (endsWith(number, ".0")) number.resize(number.size() - 2);       // -96, not -96.0
    return number;
}

// "number, -96 to 12, default 0"
std::string typeText(const Json& schema) {
    std::string out;
    if (const auto any = schema.find("anyOf"); any != schema.end()) {
        for (const auto& alternative : *any) out += (out.empty() ? "" : " or ") + typeText(alternative);
    } else if (const auto values = schema.find("enum"); values != schema.end()) {
        for (const auto& v : *values) out += (out.empty() ? "" : " | ") + valueText(v);
    } else {
        const std::string type = textOf(schema, "type");
        if (type == "string") out = "text";
        else if (type == "boolean") out = "true or false";
        else if (type == "array") {
            const Json& items = memberOf(schema, "items");
            out = "list";
            if (textOf(items, "type") == "object") out += " of objects";
            else if (const std::string item = typeText(items); !item.empty()) out += " of " + item;
        } else out = type;      // number, integer, object; empty = anything
    }
    const Json &low = memberOf(schema, "minimum"), &high = memberOf(schema, "maximum");
    if (!low.is_null() && !high.is_null()) out += ", " + valueText(low) + " to " + valueText(high);
    else if (!low.is_null()) out += ", at least " + valueText(low);
    else if (!high.is_null()) out += ", at most " + valueText(high);
    if (const auto d = schema.find("default"); d != schema.end()) out += ", default " + valueText(*d);
    return out;
}

// The object whose fields should be listed below a parameter, if there is one.
const Json* fieldsOf(const Json& schema) {
    if (schema.contains("properties") && !schema["properties"].empty()) return &schema;
    if (const Json& items = memberOf(schema, "items"); items.is_object()) return fieldsOf(items);
    if (const Json& any = memberOf(schema, "anyOf"); any.is_array())
        for (const auto& alternative : any)
            if (const Json* found = fieldsOf(alternative)) return found;
    return nullptr;
}

}  // namespace

const char* toString(CommandKind kind) noexcept {
    switch (kind) {
        case CommandKind::query: return "query";
        case CommandKind::edit: return "edit";
        case CommandKind::control: return "control";
        case CommandKind::file: return "file";
    }
    return "query";
}

std::string describeParams(const Json& schema, int indent) {
    const Json& properties = memberOf(schema, "properties");
    const Json& required = memberOf(schema, "required");
    std::string out;
    if (!properties.is_object()) return out;
    for (auto it = properties.begin(); it != properties.end(); ++it) {
        const bool needed = required.is_array() && std::find(required.begin(), required.end(), Json(it.key())) != required.end();
        const std::string help = textOf(it.value(), "description"), type = typeText(it.value());
        out += std::string(static_cast<std::size_t>(indent), ' ') + it.key() + (needed ? " (required)" : "");
        if (!help.empty() || !type.empty()) out += ": ";
        out += help;
        if (!help.empty() && !type.empty()) out += (help.back() == '.' || help.back() == '"' || help.back() == ')' ? " " : ". ");
        out += type + "\n";
        if (const Json* inner = fieldsOf(it.value())) out += describeParams(*inner, indent + 2);
    }
    return out;
}

std::string describeCommand(const Command& c) {
    const std::string params = describeParams(c.inputSchema());
    return c.name + " [" + toString(c.kind) + "] " + c.description + "\n" + (params.empty() ? "  (no parameters)\n" : params);
}

Json toolDefinition(const Command& c) {
    const bool reads = c.kind == CommandKind::query;
    return {{"name", c.name},
            {"title", c.title},
            {"description", c.description},
            {"inputSchema", c.inputSchema()},
            // All four, because the defaults are pessimistic. Edits can be undone, so they are not destructive.
            {"annotations", {{"readOnlyHint", reads}, {"destructiveHint", c.destructive}, {"idempotentHint", reads}, {"openWorldHint", false}}}};
}

std::string textAsset(std::string_view fileName) {
    for (int i = 0; i < bitlody_assets::namedResourceListSize; ++i) {
        if (fileName != bitlody_assets::originalFilenames[i]) continue;
        int size = 0;
        const char* data = bitlody_assets::getNamedResource(bitlody_assets::namedResourceList[i], size);
        return data ? std::string(data, static_cast<std::size_t>(size)) : std::string();
    }
    return {};
}

Guide readGuide() {
    static constexpr std::string_view kEnd = "<!-- end of the instructions -->";
    Guide g;
    g.all = textAsset("ai-guide.md");
    g.all.erase(std::remove(g.all.begin(), g.all.end(), '\r'), g.all.end());         // a checkout on Windows has CRLF
    const auto end = g.all.find(kEnd);
    g.beginning = trimmed(g.all.substr(0, end));
    if (end != std::string::npos) g.all.erase(end, kEnd.size() + 1);
    return g;
}

Catalog::Catalog(const CommandRegistry& registry) {
    for (const auto& c : registry.all()) {
        const Json schema = c->inputSchema();
        commands.push_back({c->name, c->title, c->titleZh, c->description, toString(c->kind), !c->advanced, describeParams(schema), schema});
        if (!c->advanced) tools.push_back(toolDefinition(*c));
    }
    const Guide g = readGuide();
    guide = g.all;
    instructions = g.beginning;
}

const CommandInfo* Catalog::find(std::string_view name) const noexcept {
    const auto it = std::find_if(commands.begin(), commands.end(), [&](const CommandInfo& c) { return c.name == name; });
    return it == commands.end() ? nullptr : &*it;
}

std::string Catalog::text() const {
    std::string out;
    for (const auto& c : commands) out += c.name + " [" + c.kind + "] " + c.description + "\n" + c.params + "\n";
    return out;
}

}  // namespace bitlody::server
