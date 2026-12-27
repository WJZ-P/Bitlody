#include "Support.h"
#include "host/InstrumentFile.h"

using namespace bitlody;

TEST_CASE("Kontakt rack links require the vendor and an actual Kontakt instrument name") {
    PluginRef ref;
    ref.format = "VST3";
    ref.vendor = "Native Instruments";
    for (auto name : {"Kontakt", "Kontakt 7", "Kontakt 8"}) {
        ref.name = name;
        CHECK(host::isKontakt(ref));
    }
    ref.name = "Kontakt Effects";
    CHECK_FALSE(host::isKontakt(ref));
    ref.name = "Kontakt 8";
    ref.vendor = "Other";
    CHECK_FALSE(host::isKontakt(ref));
}

TEST_CASE("preset import does not launch a helper for raw instrument files or missing settings") {
    PluginRef synth;
    synth.format = "VST3";
    const juce::TemporaryFile raw(".nki"), vst(".vstpreset");
    REQUIRE(raw.getFile().replaceWithText("instrument"));
    REQUIRE(vst.getFile().replaceWithText("preset"));
    const auto bad = host::loadVst3Preset(synth, raw.getFile(), {}, {});
    REQUIRE_FALSE(bad);
    CHECK(bad.error().code == "invalid_params");
    const auto noApp = host::loadVst3Preset(synth, vst.getFile(), {}, {});
    REQUIRE_FALSE(noApp);
    CHECK(noApp.error().code == "unavailable");
}
