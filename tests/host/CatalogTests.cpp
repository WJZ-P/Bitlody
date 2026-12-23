#include "host/PluginCatalog.h"

#include "Support.h"

using namespace bitlody;
using namespace bitlody::host;
using namespace bitlody::testing;

namespace {

ScannedFile plugin(const std::string& format, const std::string& file, const std::string& name, const std::string& vendor, const std::string& version, int uid) {
    ScannedFile f{format, file, 7, {}, {}};
    ScannedPlugin p;
    p.description.pluginFormatName = toJuce(format);
    p.description.fileOrIdentifier = toJuce(file);
    p.description.name = toJuce(name);
    p.description.manufacturerName = toJuce(vendor);
    p.description.version = toJuce(version);
    p.description.uniqueId = uid;
    f.plugins.push_back(p);
    return f;
}

PluginRef reference(const std::string& format, const std::string& identifier, const std::string& name, const std::string& vendor = {}) {
    PluginRef r;
    r.format = format;
    r.identifier = identifier;
    r.name = name;
    r.vendor = vendor;
    return r;
}

}  // namespace

TEST_CASE("plug-in identifiers do not depend on the folder") {
    const auto here = plugin("VST3", "/Library/Audio/Plug-Ins/VST3/Serum.vst3", "Serum", "Xfer", "1.3", 0x5e1f2a3b);
    const auto there = plugin("VST3", "C:\\Program Files\\Common Files\\VST3\\Serum.vst3", "Serum", "Xfer", "1.3", 0x5e1f2a3b);
    CHECK(pluginIdentifier(here.plugins[0].description) == "VST3-5e1f2a3b-Serum");
    CHECK(pluginIdentifier(here.plugins[0].description) == pluginIdentifier(there.plugins[0].description));
    CHECK(pluginIdentifier(plugin("VST3", "x", "Tiny", "", "", 0xa).plugins[0].description) == "VST3-0000000a-Tiny");
    CHECK(pluginIdentifier(plugin("VST3", "x", "Minus", "", "", -2).plugins[0].description) == "VST3-fffffffe-Minus");
}

TEST_CASE("versions are compared by number") {
    CHECK(compareVersions("1.10", "1.9") > 0);
    CHECK(compareVersions("1.9.0", "1.9") == 0);
    CHECK(compareVersions("v2.0b3", "2.0.4") < 0);
    CHECK(compareVersions("", "0.1") < 0);
    CHECK(compareVersions("99999999999999999999999", "1") > 0);     // no overflow
}

TEST_CASE("resolve finds the best installed plug-in for a song from elsewhere") {
    PluginCatalog c;
    c.put({plugin("VST3", "/a/Lead.vst3", "Lead", "Acme Audio", "2.0", 0x11111111), plugin("AudioUnit", "AudioUnit:Synths/a", "Lead", "Acme", "2.1", 0x22222222),
           plugin("VST3", "/a/Bass.vst3", "Bass II", "Acme Audio", "1.0", 0x33333333), plugin("AudioUnit", "AudioUnit:Synths/b", "Pro-Q 3", "FabFilter", "3.1", 0x44444444),
           plugin("VST", "/a/ProQ.dll", "Pro-Q3 (x64)", "FabFilter Software Instruments", "3.2", 0x55555555), plugin("VST3", "/a/Other.vst3", "Lead", "Somebody Else", "9.0", 0x66666666)});
    const auto resolved = [&](const PluginRef& r) { const auto* e = c.resolve(r); return e ? e->info.ref.identifier : std::string("none"); };

    SECTION("the same identifier wins") { CHECK(resolved(reference("AudioUnit", "AudioUnit-22222222-Lead", "Lead", "Acme")) == "AudioUnit-22222222-Lead"); }
    SECTION("the same class under a new name") { CHECK(resolved(reference("VST3", "VST3-33333333-Bass", "Bass", "Acme Audio")) == "VST3-33333333-Bass II"); }
    SECTION("the class id of another format means nothing") { CHECK(resolved(reference("LV2", "LV2-33333333-Unknown", "Unknown", "Acme Audio")) == "none"); }
    SECTION("name and vendor in the same format before any other") { CHECK(resolved(reference("AudioUnit", "AudioUnit-99999999-Lead", "Lead", "Acme Audio")) == "AudioUnit-22222222-Lead"); }
    SECTION("VST3 is preferred when the format is not available") { CHECK(resolved(reference("LV2", "LV2-1-Lead", "lead", "ACME")) == "VST3-11111111-Lead"); }
    SECTION("spelling differs between formats") { CHECK(resolved(reference("VST3", "", "Pro-Q 3", "FabFilter")) == "AudioUnit-44444444-Pro-Q 3"); }
    SECTION("another vendor's plug-in of the same name is not a match") { CHECK(resolved(reference("VST3", "", "Bass II", "Somebody Else")) == "none"); }
    SECTION("a name alone is enough") { CHECK(resolved(reference("", "", "bass ii")) == "VST3-33333333-Bass II"); }
    SECTION("nothing to go by") {
        CHECK(resolved({}) == "none");
        CHECK(resolved(reference("VST3", "VST3-zzzzzzzz-", "")) == "none");
    }
}

TEST_CASE("a plug-in that is installed twice counts once, in its newer version") {
    PluginCatalog c;
    c.put({plugin("VST3", "/a/X.vst3", "X", "V", "1.10", 5), plugin("VST3", "/b/X.vst3", "X", "V", "1.9", 5)});
    REQUIRE(c.entries().size() == 1);
    const auto* entry = c.find("VST3-00000005-X");
    REQUIRE(entry);
    CHECK(entry->info.ref.path == "/a/X.vst3");

    // Without the newer one the older one is back, at the same address, because callers may hold it.
    CHECK(c.forgetMissing({"VST3"}, {{"VST3", "/b/X.vst3"}}));
    CHECK(c.find("VST3-00000005-X") == entry);
    CHECK(entry->info.ref.version == "1.9");
    CHECK_FALSE(c.forgetMissing({"AudioUnit"}, {}));        // only the formats that were looked at
    CHECK(c.entries().size() == 1);
    CHECK(c.forgetMissing({"VST3"}, {}));
    CHECK(c.entries().empty());
}

TEST_CASE("the catalog survives a round trip and damaged files") {
    PluginCatalog c;
    auto file = plugin("VST3", "/插件/合成器.vst3", "合成器 \"Ünïcode\"", "厂商", "1.0", -123456);
    file.plugins[0].description.isInstrument = true;
    file.plugins[0].description.numOutputChannels = 4;
    file.plugins[0].description.category = "Instrument|Synth";
    file.plugins[0].isNoteEffect = true;
    c.put({file, {"VST3", "/bad.vst3", 42, "crashed while it was loaded", {}}});
    c.folders = {"/插件"};
    const auto id = pluginIdentifier(file.plugins[0].description);
    c.setFavourite(id, true);
    c.setFavourite("VST3-0000beef-Not installed", true);

    PluginCatalog copy;
    copy.fromJson(Json::parse(prettyJson(c.toJson())));
    CHECK(copy.toJson() == c.toJson());
    const auto* entry = copy.find(id);
    REQUIRE(entry);
    CHECK(entry->info.favourite);
    CHECK(entry->info.isInstrument);
    CHECK(entry->info.isNoteEffect);
    CHECK(entry->info.numOutputs == 4);
    CHECK(entry->info.category == "Instrument|Synth");
    CHECK(entry->info.ref.name == "合成器 \"Ünïcode\"");
    CHECK(entry->description.uniqueId == -123456);
    CHECK(copy.files().at({"VST3", "/bad.vst3"}).error == "crashed while it was loaded");
    CHECK(copy.files().at({"VST3", "/bad.vst3"}).stamp == 42);

    // A plug-in that comes back is still a favourite.
    copy.put({plugin("VST3", "/n.vst3", "Not installed", "", "", 0xbeef)});
    CHECK(copy.find("VST3-0000beef-Not installed")->info.favourite);

    for (const char* broken : {"", "null", "[]", "{\"files\": 3}", "{\"version\": 1, \"files\": [1, {}, {\"format\": \"VST3\"}, {\"format\": \"VST3\", \"file\": \"a\", \"plugins\": [{\"name\": 5}]}]}", "{\"version\": 1"}) {
        copy.fromJson(Json::parse(broken, nullptr, false));
        CHECK(copy.entries().empty());
    }
}
