// Local instrument files: exercise the public command with generated fixtures and no plug-ins.
#include "Rig.h"
#include "analog/SoundFontFile.h"
#include "api/commands/support/Paths.h"
#include "api/commands/support/Sounds.h"
#include "dsp/AudioData.h"
#include "engine/MediaPool.h"

#include <string>

using namespace bitlody;
using namespace bitlody::testing;

TEST_CASE("instrument_load selects an existing SoundFont program in a single undo step") {
    const TempFont font(FontWriter::write({fontTone(100, 10, 60)}, {{"Keys", 0, 0, {{0}}}, {"Bell", 2, 7, {{0}}}}));
    Rig rig;
    const auto* command = rig.session.commands().find("instrument_load");
    REQUIRE(command != nullptr);
    CHECK_FALSE(command->advanced);
    CHECK(command->kind == CommandKind::edit);
    rig.ok("track_add", {{"name", "Keys"}, {"sound", "soundfont"}, {"effects", Json::array({"eq"})}});
    const auto id = rig.track("Keys").devices.front()->id;
    rig.ok("device_set", {{"device", id.str()}, {"name", "My instrument"}, {"on", false}});
    const auto before = rig.session.document().snapshot();
    const auto steps = rig.steps();
    const auto loaded = rig.ok("instrument_load", {{"track", "Keys"}, {"file", font.path()}, {"bank", 2}, {"program", 7}});
    CHECK(loaded.at("device") == id.str());
    CHECK(loaded.at("track") == rig.track("Keys").id.str());
    const auto& instrument = *rig.song().findDevice(id);
    CHECK(instrument.state->at("file") == cmd::pathText(juce::File(cmd::toJuce(font.path()))));
    CHECK(instrument.state->at("bank") == 2);
    CHECK(instrument.state->at("program") == 7);
    CHECK(instrument.name == "My instrument");
    CHECK_FALSE(instrument.enabled);
    CHECK(rig.track("Keys").devices.size() == 2);
    CHECK(rig.steps() == steps + 1);
    rig.fails("instrument_load", {{"device", id.str()}, {"file", font.path()}, {"bank", 2}, {"program", 8}});
    rig.fails("instrument_load", {{"device", id.str()}, {"file", font.path()}, {"bank", -1}});
    rig.fails("instrument_load", {{"device", id.str()}, {"file", font.path()}, {"program", 128}});
    REQUIRE(rig.session.document().undo());
    CHECK(diffProjects(*before, rig.song()).empty());
    rig.ok("instrument_load", {{"device", id.str()}, {"file", font.path()}});
    CHECK(rig.song().findDevice(id)->state->at("program") == 0);
}

TEST_CASE("instrument_load imports a recording once without losing sampler settings") {
    const juce::TemporaryFile sample(".wav");
    REQUIRE(writeAudioFile(AudioData::silence(1, 2048, 48000), sample.getFile(), "wav16"));
    Rig rig;
    rig.ok("track_add", {{"name", "Sampler"}, {"sound", "sampler"}});
    const auto id = rig.track("Sampler").devices.front()->id;
    rig.ok("device_set_state", {{"device", id.str()}, {"state", {{"root", 57}, {"reverse", true}, {"start", 0.2}, {"slices", Json::array({0.2, 0.8})}}}});
    const auto before = rig.session.document().snapshot();
    const Json request = {{"device", id.str()}, {"file", cmd::pathText(sample.getFile())}};
    const auto steps = rig.steps();
    const auto loaded = rig.ok("instrument_load", request);
    REQUIRE(rig.song().media.size() == 1);
    const auto media = rig.song().media.front();
    CHECK(loaded.at("sample") == media.id.str());
    const auto& state = *rig.song().findDevice(id)->state;
    CHECK(state.at("sample") == media.id.str());
    CHECK(state.at("root") == 57);
    CHECK(state.at("reverse") == true);
    CHECK_FALSE(state.contains("start"));
    CHECK_FALSE(state.contains("slices"));
    const auto copy = rig.session.engine().media().fileOf(media);
    CHECK(copy != sample.getFile());
    CHECK(copy.existsAsFile());
    rig.ok("instrument_load", request);
    CHECK(rig.song().media.size() == 1);
    CHECK(rig.steps() == steps + 1);
    REQUIRE(rig.session.document().undo());
    CHECK(diffProjects(*before, rig.song()).empty());
}

TEST_CASE("instrument_load rejects bad files, mismatched instruments and locked targets atomically") {
    const TempFont broken("not a SoundFont");
    const juce::TemporaryFile nki(".nki"), unsupported(".txt"), invalid(".wav");
    REQUIRE(nki.getFile().replaceWithText("no instrument"));
    REQUIRE(unsupported.getFile().replaceWithText("no instrument"));
    REQUIRE(invalid.getFile().replaceWithText("no recording"));
    Rig rig;
    rig.ok("track_add", {{"name", "Keys"}, {"sound", "soundfont"}});
    rig.ok("track_add", {{"name", "FX"}, {"sound", "sampler"}});
    const auto keys = rig.track("Keys").devices.front()->id.str();
    rig.fails("instrument_load", {{"file", broken.path()}});
    rig.fails("instrument_load", {{"track", "Keys"}, {"file", "relative.sf2"}});
    rig.fails("instrument_load", {{"track", "Keys"}, {"file", "file:///path/to/file.sf2"}});
    rig.fails("instrument_load", {{"track", "Keys"}, {"file", broken.path()}});
    rig.fails("instrument_load", {{"track", "FX"}, {"device", keys}, {"file", broken.path()}});
    rig.fails("instrument_load", {{"track", "FX"}, {"file", broken.path()}});
    rig.fails("instrument_load", {{"track", "FX"}, {"file", cmd::pathText(invalid.getFile())}});
    rig.fails("instrument_load", {{"track", "FX"}, {"file", cmd::pathText(unsupported.getFile())}});
    const auto path = cmd::pathText(nki.getFile());
    rig.fails("preset_save", {{"track", "Keys"}, {"name", "Not Kontakt"}, {"instrument_file", path}});
    rig.fails("preset_save", {{"device", keys}, {"name", "Relative"}, {"instrument_file", "local.nki"}});
    rig.fails("preset_save", {{"device", keys}, {"name", "Wrong type"}, {"instrument_file", broken.path()}});
    CHECK(rig.fails("instrument_load", {{"device", keys}, {"file", path}}).code == "wrong_type");
    CHECK(rig.fails("instrument_load", {{"device", keys}, {"file", path}, {"bank", 0}}).code == "invalid_params");
    rig.click("track_lock", {{"track", "FX"}});
    CHECK(rig.fails("instrument_load", {{"track", "FX"}, {"file", path}}).code == "locked");

    Document branch(rig.song());
    rig.branch = &branch;
    CHECK(rig.fails("instrument_load", {{"device", keys}, {"file", path}}).code == "not_allowed");
}

TEST_CASE("instrument_load matches a linked Kontakt preset by full path and scanned plug-in id only") {
    const juce::TemporaryFile temp;
    const auto folder = temp.getFile().getChildFile("Presets");
    const auto a = temp.getFile().getChildFile("First").getChildFile("Grand.nki");
    const auto b = temp.getFile().getChildFile("Second").getChildFile("Grand.nki");
    REQUIRE(a.getParentDirectory().createDirectory().wasOk());
    REQUIRE(b.getParentDirectory().createDirectory().wasOk());
    REQUIRE(a.replaceWithText("first"));
    REQUIRE(b.replaceWithText("second"));
    Device rack;
    rack.type = "plugin";
    rack.plugin = {"VST3", "test-kontakt", "Kontakt 8", "Native Instruments", "8", ""};
    cmd::PresetStore store(folder);
    CHECK_FALSE(store.save({"Empty", "", rack, a}, false));
    rack.pluginState.edit() = "YWJj";
    rack.params["test"] = 0.25;
    REQUIRE(store.save({"Grand", "", rack, {}}, false));
    REQUIRE(store.save({"First", "Keys", rack, a}, false));
    CHECK_FALSE(store.save({"Duplicate", "", rack, a}, true));

    cmd::PresetStore reopened(folder);
    const auto linked = reopened.linkedInstrument(rack.plugin, a);
    REQUIRE(linked);
    REQUIRE(*linked != nullptr);
    CHECK((*linked)->name == "First");
    CHECK(*(*linked)->device.pluginState == "YWJj");
    CHECK((*linked)->device.params.at("test") == 0.25);
    CHECK((*linked)->device.state->is_null());
    auto other = rack.plugin;
    other.identifier = "different-id";
    const auto different = reopened.linkedInstrument(other, a);
    REQUIRE(different);
    CHECK(*different == nullptr);
    const auto unlinked = reopened.linkedInstrument(rack.plugin, b);
    REQUIRE(unlinked);
    CHECK(*unlinked == nullptr);
    REQUIRE(reopened.save({"First", "", rack, b}, true));
    cmd::PresetStore moved(folder);
    const auto old = moved.linkedInstrument(rack.plugin, a);
    REQUIRE(old);
    CHECK(*old == nullptr);
    const auto updated = moved.linkedInstrument(rack.plugin, b);
    REQUIRE(updated);
    REQUIRE(*updated != nullptr);
    CHECK((*updated)->name == "First");
}

TEST_CASE("library_search separates instrument_file from decodable samples in the same folder") {
    const juce::TemporaryFile temp;
    const auto root = temp.getFile();
    const auto folder = root.getChildFile(cmd::toJuce("钢琴"));
    REQUIRE(folder.createDirectory().wasOk());
    const auto nki = folder.getChildFile("TestGrand.NKI");
    const auto sf2 = folder.getChildFile("TestGrand.sf2");
    const auto vst = folder.getChildFile("TestGrand.vstpreset");
    const auto sample = folder.getChildFile("TestGrand.wav");
    REQUIRE(writeAudioFile(AudioData::silence(1, 4800, 48000), sample, "wav16"));
    // Even a decodable recording under an instrument extension must not get audio metadata.
    REQUIRE(sample.copyFileTo(nki));
    REQUIRE(sf2.replaceWithText("index by name, without parsing or loading the instrument"));
    REQUIRE(vst.replaceWithText("not a sampler recording"));
    REQUIRE(folder.getChildFile("TestGrand.nksn").replaceWithText("snapshot"));
    Rig rig;
    rig.ok("library_search", {{"kind", "instrument_file"}});
    CHECK(rig.says("library_folder_add"));
    rig.ok("library_folder_add", {{"folder", cmd::pathText(root)}});
    const auto list = rig.ok("library_search", {{"kind", "instrument_file"}});
    REQUIRE(list.at("total") == 3);
    REQUIRE(list.at("results").size() == 3);
    for (const auto& hit : list.at("results")) {
        CHECK(hit.at("kind") == "instrument_file");
        const auto path = hit.at("use").get<std::string>();
        const auto detail = hit.at("detail").get<std::string>();
        CHECK(contains(detail, "instrument_load"));
        if (path == cmd::pathText(nki)) CHECK(contains(detail, "Kontakt VST3"));
        else if (path == cmd::pathText(vst)) CHECK(contains(detail, "matching VST3"));
        else {
            CHECK(path == cmd::pathText(sf2));
            CHECK(contains(detail, "soundfont"));
        }
    }
    const auto keys = rig.ok("library_search", {{"kind", "instrument_file"}, {"query", "Kontakt"}});
    REQUIRE(keys.at("total") == 1);
    CHECK(keys.at("results").front().at("use") == cmd::pathText(nki));
    CHECK(keys.at("results").front().at("availability") == "needs_link");
    const auto audio = rig.ok("library_search", {{"kind", "sample"}, {"query", "TestGrand"}});
    REQUIRE(audio.at("total") == 1);
    CHECK(audio.at("results").front().at("use") == cmd::pathText(sample));
    CHECK(audio.at("results").front().at("kind") == "sample");
    const auto mixed = rig.ok("library_search", {{"query", "TestGrand"}, {"limit", 1}});
    CHECK(mixed.at("total") == 4);
    CHECK(mixed.at("results").size() == 1);
    REQUIRE(nki.deleteFile());
    const auto missing = rig.ok("library_search", {{"kind", "instrument_file"}, {"query", "Kontakt"}});
    REQUIRE(missing.at("results").size() == 1);
    CHECK(missing.at("results").front().at("availability") == "missing");
    CHECK(rig.ok("library_search", {{"kind", "instrument_file"}, {"refresh", true}}).at("total") == 2);
    rig.ok("library_folder_remove", {{"folder", cmd::pathText(root)}});
    CHECK(rig.ok("library_search", {{"kind", "instrument_file"}}).at("total") == 0);
}
