// The panels of the devices: every parameter can be reached, everything fits, and the pictures can be taken hold of.
#include "Rig.h"

#include "engine/MediaPool.h"
#include "ui/song/DragItems.h"

#include <cmath>
#include <cstddef>
#include <set>
#include <string>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;

TEST_CASE("every parameter of every built-in device has a control in its panel") {
    Rig r(4000);
    for (const auto& spec : builtinDevices()) {
        const TrackId owner = r.add(spec.type, spec.kind == DeviceKind::audioEffect ? "audio" : "instrument");
        const DeviceId id = r.device(owner, spec.type);
        r.select(owner);
        r.frames(4);
        std::set<std::string> ids;
        // The equaliser makes the controls of a band when it is selected.
        if (spec.type == "eq") {
            const RectF bands = r.find("device." + id.str() + ".bands")->areaIn(r.root);
            for (int i = 0; i < 8; ++i) {
                r.input.click(bands.x + bands.w * (static_cast<float>(i) + 0.7f) / 8.0f, bands.cy());
                r.frames(2);
            }
        }
        collect(r.root, ids);
        std::string missing;
        for (const auto& p : spec.params)
            if (ids.count("device." + id.str() + "." + p.id) == 0 && !(spec.type == "eq" && p.id.size() > 3 && p.id.substr(3) == "on")) missing += " " + p.id;       // the lights of the bands
        INFO(spec.type << ":" << missing);
        CHECK(missing.empty());
    }
}

TEST_CASE("every panel fits into low and high docks, in both languages") {
    for (const int height : {90, 150, 220, 364, 700}) {
        Rig r(2400, height);
        for (const bool chinese : {false, true}) {
            r.ui.chinese = chinese;
            for (const auto& spec : builtinDevices()) {
                const TrackId owner = r.add(spec.type, spec.kind == DeviceKind::audioEffect ? "audio" : "instrument");
                const DeviceId id = r.device(owner, spec.type);
                r.select(owner);
                r.frames(3);
                View* card = r.find("device." + id.str());
                REQUIRE(card != nullptr);
                INFO(spec.type << " at " << height);
                CHECK(card->getWidth() >= 60);
                CHECK(card->getWidth() < (height > 300 ? 2400 : 5000));     // a low dock makes them wide
                CHECK(card->getBottom() <= height);
            }
        }
    }
}

TEST_CASE("a knob turned in the panel is one undo step") {
    Rig r;
    const DeviceId comp = r.device(r.audio, "compressor");
    r.frames();
    const auto before = r.steps();
    const double old = r.model(comp).params.count("threshold") ? r.model(comp).params.at("threshold") : -18.0;
    const auto p = r.centre("device." + comp.str() + ".threshold");
    r.input.press(p.x, p.y - 6.0f);
    for (int i = 1; i <= 10; ++i) r.input.drag(p.x, p.y - 6.0f - 4.0f * static_cast<float>(i));
    r.input.release(p.x, p.y - 46.0f);
    CHECK(r.model(comp).params.at("threshold") > old + 3.0);
    CHECK(r.steps() == before + 1);
    REQUIRE(r.doc().undo());
    CHECK((r.model(comp).params.count("threshold") ? r.model(comp).params.at("threshold") : -18.0) == Approx(old));
}

TEST_CASE("the wheel moves the chain and leaves the knobs alone, with Alt it turns them") {
    Rig r(700);
    const DeviceId comp = r.device(r.audio, "compressor");
    r.device(r.audio, "delay");
    r.device(r.audio, "reverb");
    r.ui.editor().device = comp;                                // adding has scrolled to the last one
    r.ui.editor().notify();
    r.frames(60);
    const auto start = r.model(comp).params;
    const auto p = r.centre("device." + comp.str() + ".ratio");
    const int x = r.find("device." + comp.str())->getX();
    r.input.wheel(p.x, p.y, 0.0f, -1.0f);
    r.frames(60);
    CHECK(r.find("device." + comp.str())->getX() < x);
    CHECK(r.model(comp).params == start);
    r.input.wheel(p.x, p.y, 0.0f, 4.0f);
    r.frames(60);
    const auto again = r.centre("device." + comp.str() + ".ratio");
    r.input.wheel(again.x, again.y, 0.0f, 1.0f, kAlt);
    r.frames(60);
    CHECK(r.model(comp).params != start);
}

// ------------------------------------------------------------------------------- hand-made panels
TEST_CASE("bands of the equaliser are added, dragged and switched off on the curve") {
    Rig r;
    const DeviceId eq = r.device(r.audio, "eq");
    REQUIRE(r.session->run("device_set", {{"device", eq.str()}, {"params", {{"b1_on", 0}, {"b2_on", 0}, {"b3_on", 0}, {"b4_on", 0}, {"b5_on", 0}, {"b6_on", 0}, {"b7_on", 0}, {"b8_on", 0}}}}));
    r.frames();
    const RectF curve = r.find("device." + eq.str() + ".curve")->areaIn(r.root);
    const auto before = r.steps();
    r.input.click(curve.x + curve.w * 0.5f, curve.y + curve.h * 0.3f, {}, 2);
    r.frames(20);
    CHECK(r.model(eq).params.at("b1_on") == 1.0);
    const double hz = r.model(eq).params.at("b1_freq"), gain = r.model(eq).params.at("b1_gain");
    CHECK(gain > 3.0);
    CHECK(r.steps() == before + 1);
    r.ui.now += 1.0;
    r.input.press(curve.x + curve.w * 0.5f, curve.y + curve.h * 0.3f);
    for (int i = 1; i <= 6; ++i) r.input.drag(curve.x + curve.w * (0.5f + 0.03f * static_cast<float>(i)), curve.y + curve.h * 0.5f);
    r.input.release(curve.x + curve.w * 0.68f, curve.y + curve.h * 0.5f);
    CHECK(r.model(eq).params.at("b1_freq") > hz * 1.5);
    CHECK(std::abs(r.model(eq).params.at("b1_gain")) < 0.01);
    CHECK(r.steps() == before + 2);
    r.frames(20);
    r.ui.now += 1.0;
    r.input.click(curve.x + curve.w * 0.68f, curve.y + curve.h * 0.5f, {}, 2);
    CHECK(r.model(eq).params.at("b1_on") == 0.0);
}

TEST_CASE("a pad of the drum machine is selected with a click and edited on its own") {
    Rig r;
    const DeviceId drums = r.device(r.synth, "drums");
    r.select(r.synth);
    r.frames();
    const RectF pads = r.find("device." + drums.str() + ".pads")->areaIn(r.root);
    const auto before = r.steps();
    r.input.click(pads.x + pads.w * 0.375f, pads.bottom() - 10.0f);       // the second one
    r.frames(3);
    CHECK(r.steps() == before);
    const auto tune = r.centre("device." + drums.str() + ".pad.tune");
    r.input.press(tune.x, tune.y - 6.0f);
    for (int i = 1; i <= 8; ++i) r.input.drag(tune.x, tune.y - 6.0f - 5.0f * static_cast<float>(i));
    r.input.release(tune.x, tune.y - 46.0f);
    CHECK(r.steps() == before + 1);
    const Json& state = *r.model(drums).state;
    REQUIRE(state.contains("pads"));
    CHECK(state["pads"].size() == 1);
    CHECK(state["pads"].begin()->at("tune").get<double>() > 1.0);
}

TEST_CASE("the marks of a sample stay in order") {
    Rig r;
    const DeviceId sampler = r.device(r.synth, "sampler");
    const juce::File file = juce::File::getSpecialLocation(juce::File::tempDirectory).getNonexistentChildFile("bitlody_devices", ".wav");
    AudioData tone = AudioData::silence(1, 24000, 48000.0);
    for (std::size_t i = 0; i < tone.channels[0].size(); ++i) tone.channels[0][i] = std::sin(static_cast<float>(i) * 0.05f) * 0.5f;
    REQUIRE(writeAudioFile(tone, file, "wav16"));
    r.select(r.synth);
    r.frames();
    auto* view = dynamic_cast<DropTarget*>(r.find("device." + sampler.str() + ".sample"));
    REQUIRE(view != nullptr);
    const DragItem item = fileDrag(r.ui, {file});
    REQUIRE(view->canDrop(item, 20.0f, 20.0f));
    view->drop(item, 20.0f, 20.0f);
    REQUIRE(r.model(sampler).state->contains("sample"));
    r.frames(10);
    REQUIRE(r.waitUntil([&] { return r.find("device." + sampler.str() + ".marks") != nullptr && r.find("device." + sampler.str() + ".marks")->isVisible(); }));
    const RectF marks = r.find("device." + sampler.str() + ".marks")->areaIn(r.root);
    r.input.press(marks.x + 1.0f, marks.cy());
    for (int i = 1; i <= 5; ++i) r.input.drag(marks.x + marks.w * 0.05f * static_cast<float>(i), marks.cy());
    r.input.release(marks.x + marks.w * 0.25f, marks.cy());
    CHECK(r.model(sampler).state->at("start").get<double>() == Approx(0.25).margin(0.02));
    // The end cannot be dragged in front of it.
    r.ui.now += 1.0;
    r.frames(3);
    r.input.press(marks.right() - 1.0f, marks.cy());
    for (int i = 1; i <= 5; ++i) r.input.drag(marks.right() - marks.w * 0.19f * static_cast<float>(i), marks.cy());
    r.input.release(marks.x + marks.w * 0.05f, marks.cy());
    CHECK(r.model(sampler).state->at("end").get<double>() > r.model(sampler).state->at("start").get<double>());
    file.deleteFile();
}
