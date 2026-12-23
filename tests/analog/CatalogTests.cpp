// What the interface, the automation and the AIs read about the instruments: parameters and presets.
#include "Rig.h"

#include <catch_amalgamated.hpp>

#include <map>
#include <set>

using namespace bitlody;
using namespace bitlody::testing;

namespace {

bool isSnakeCase(const std::string& s) {
    return !s.empty() && s.front() != '_' && s.back() != '_' && std::all_of(s.begin(), s.end(), [](char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_'; });
}
bool isPlainAscii(const std::string& s) {
    return std::all_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 128; });
}

}  // namespace

TEST_CASE("analog: the four instruments are in the catalog") {
    std::vector<std::string> types;
    for (const DeviceSpec& d : analogDevices()) types.push_back(d.type);
    CHECK(types == std::vector<std::string>{"poly", "sampler", "soundfont", "pluck"});
    for (const DeviceSpec& d : analogDevices()) {
        INFO(d.type);
        CHECK(d.kind == DeviceKind::instrument);
        for (const std::string* text : {&d.name, &d.nameZh, &d.category, &d.categoryZh, &d.icon, &d.help}) CHECK_FALSE(text->empty());
        CHECK_FALSE(isPlainAscii(d.nameZh));
        CHECK(d.create != nullptr);
    }
    CHECK_FALSE(analogDevice("sampler").stateHelp.empty());
    CHECK_FALSE(analogDevice("soundfont").stateHelp.empty());
}

TEST_CASE("analog: every parameter is described completely") {
    for (const DeviceSpec& d : analogDevices()) {
        std::set<std::string> ids;
        for (const ParamSpec& p : d.params) {
            INFO(d.type << "." << p.id);
            CHECK(isSnakeCase(p.id));
            CHECK(ids.insert(p.id).second);
            for (const std::string* text : {&p.name, &p.nameZh, &p.group, &p.groupZh, &p.help}) CHECK_FALSE(text->empty());
            CHECK(p.help.back() == '.');
            CHECK(p.min < p.max);
            CHECK(p.def == p.clamp(p.def));
            CHECK((p.curve != ParamSpec::Curve::log || p.min > 0.0));
            CHECK((p.choicesZh.empty() || p.choicesZh.size() == p.choices.size()));
        }
        for (const char* id : {"mode", "voices", "glide", "bend_range", "wheel_vibrato", "velocity", "gain"}) {
            INFO(d.type << " needs " << id);
            CHECK(ids.count(id) == 1);
        }
        CHECK(d.params[static_cast<std::size_t>(d.paramIndex("bend_range"))].def == 2.0);
    }
}

TEST_CASE("analog: every preset is valid") {
    for (const DeviceSpec& d : analogDevices()) {
        REQUIRE_FALSE(d.presets.empty());
        CHECK(d.presets.front().params.empty());            // a new device sounds like the documented defaults
        std::set<std::string> names, namesZh;
        std::map<std::string, std::string> categories;
        for (const DevicePreset& preset : d.presets) {
            INFO(d.type << " \"" << preset.name << "\"");
            CHECK(names.insert(preset.name).second);
            CHECK(namesZh.insert(preset.nameZh).second);
            CHECK_FALSE(isPlainAscii(preset.nameZh));
            CHECK_FALSE(preset.category.empty());
            CHECK(categories.emplace(preset.category, preset.categoryZh).first->second == preset.categoryZh);
            for (const auto& [id, value] : preset.params) {
                INFO(id << " = " << value);
                const int i = d.paramIndex(id);
                REQUIRE(i >= 0);
                const ParamSpec& p = d.params[static_cast<std::size_t>(i)];
                CHECK(value == p.clamp(value));
                CHECK(((!p.integer && !p.isChoice()) || value == std::round(value)));
                CHECK(value != p.def);
            }
        }
    }
}

TEST_CASE("poly: has the sounds that electronic and pop music needs") {
    std::map<std::string, int> count;
    std::set<std::string> names;
    for (const DevicePreset& p : analogDevice("poly").presets) {
        ++count[p.category];
        names.insert(p.name);
    }
    CHECK(names.size() >= 32);
    for (const char* category : {"Bass", "Lead", "Pad", "Pluck", "Keys", "Brass", "Strings", "Arp", "FX"}) {
        INFO(category);
        CHECK(count[category] >= 3);
    }
    for (const char* name : {"Supersaw Lead", "Reese", "808 Sub", "Future Chords", "Warm Pad", "Synthwave Bass", "Hoover", "Acid Line"}) {
        INFO(name);
        CHECK(names.count(name) == 1);
    }
}
