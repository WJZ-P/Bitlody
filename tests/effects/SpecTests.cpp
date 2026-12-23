#define BITLODY_NOALLOC_IMPLEMENTATION
#include "Harness.h"

#include <catch_amalgamated.hpp>

#include <set>

using namespace bitlody;
using namespace bitlody::testing;

TEST_CASE("every effect is completely described") {
    std::set<std::string> types;
    for (const auto& s : allEffects()) {
        INFO("device " << s.type);
        CHECK(types.insert(s.type).second);
        CHECK_FALSE(s.name.empty());
        CHECK_FALSE(s.nameZh.empty());
        CHECK_FALSE(s.category.empty());
        CHECK_FALSE(s.categoryZh.empty());
        CHECK_FALSE(s.icon.empty());
        CHECK(s.help.size() > 40);
        CHECK(s.kind != DeviceKind::instrument);
        REQUIRE(s.create);
        CHECK(s.create() != nullptr);

        std::set<std::string> ids;
        for (const auto& p : s.params) {
            INFO("parameter " << p.id);
            CHECK(ids.insert(p.id).second);
            CHECK_FALSE(p.id.empty());
            CHECK(p.id.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") == std::string::npos);
            CHECK_FALSE(p.name.empty());
            CHECK_FALSE(p.nameZh.empty());
            CHECK_FALSE(p.group.empty());
            CHECK_FALSE(p.groupZh.empty());
            CHECK(p.help.size() > 10);
            CHECK(p.max > p.min);
            CHECK(p.def >= p.min);
            CHECK(p.def <= p.max);
            if (p.curve == ParamSpec::Curve::log) CHECK(p.min > 0.0);
            if (p.isChoice() && !p.choicesZh.empty()) CHECK(p.choicesZh.size() == p.choices.size());
            for (const double v : {p.min, p.def, p.max}) CHECK(p.parse(p.format(v)).has_value());
        }

        REQUIRE(s.presets.size() >= 3);
        std::set<std::string> names;
        for (const auto& preset : s.presets) {
            INFO("preset " << preset.name);
            CHECK(names.insert(preset.name).second);
            CHECK_FALSE(preset.nameZh.empty());
            CHECK_FALSE(preset.category.empty());
            CHECK_FALSE(preset.categoryZh.empty());
            for (const auto& [id, value] : preset.params) {
                INFO("value of " << id);
                const int i = s.paramIndex(id);
                REQUIRE(i >= 0);
                CHECK(s.params[static_cast<std::size_t>(i)].clamp(value) == Catch::Approx(value));
            }
        }
        const Device d = makeDevice(s);
        CHECK(d.params.size() == s.params.size());
    }
}
