// bench: measures the engine and the interface with a song far larger than anybody writes, and prints
// one line per measurement. Runs without a window or a sound card.
//
//   bench [--tracks 100] [--seconds 10] [--ui 1720x968]
#include "core/Edit.h"
#include "core/ProjectJson.h"
#include "dsp/Oscillator.h"
#include "ui/Frame.h"
#include "ui/Panels.h"

#include <algorithm>
#include <chrono>
#include <iostream>

using namespace bitlody;

namespace {

double nowMs() { return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

struct Stats {
    std::vector<double> ms;
    void add(double v) { ms.push_back(v); }
    void print(const std::string& name, double budgetMs) {
        std::sort(ms.begin(), ms.end());
        double sum = 0;
        for (const double v : ms) sum += v;
        const auto at = [&](double q) { return ms[std::min(ms.size() - 1, static_cast<std::size_t>(q * static_cast<double>(ms.size())))]; };
        std::cout << name << ": mean " << roundTo(sum / static_cast<double>(ms.size()), 3) << " ms, median " << roundTo(at(0.5), 3) << ", 99% " << roundTo(at(0.99), 3) << ", worst " << roundTo(ms.back(), 3)
                  << " (budget " << budgetMs << " ms)" << (at(0.99) > budgetMs ? "  OVER BUDGET" : "") << "\n";
    }
};

// `count` tracks with built-in instruments and effects, 32 bars of dense notes each.
Project bigSong(int count) {
    Project p = Project::createEmpty();
    p.name = "Benchmark";
    dsp::Random random(1);
    const char* instruments[] = {"chip", "poly", "fm", "drums", "pluck"};
    for (int i = 0; i < count; ++i) {
        Track t;
        t.id = p.makeId<TrackId>();
        t.name = "Track " + std::to_string(i + 1);
        t.color = i % 15;
        t.volumeDb = -24;
        for (const char* type : {instruments[i % 5], "eq", "compressor"})
            if (const auto* spec = findDeviceSpec(type)) {
                Device d = makeDevice(*spec);
                d.id = p.makeId<DeviceId>();
                t.devices.emplace_back(std::move(d));
            }
        for (int c = 0; c < 20; ++c) {
            Clip clip;
            clip.id = p.makeId<ClipId>();
            clip.name = "Clip " + std::to_string(c + 1);
            clip.start = c * kTicksPerBeat * 8;
            clip.length = kTicksPerBeat * 8;
            auto& notes = clip.midi.edit().notes;
            for (int s = 0; s < 32; ++s) {
                Note n;
                n.id = p.makeId<NoteId>();
                n.start = s * kTicks16th;
                n.length = kTicks16th * (1 + static_cast<int>(random.next() % 3));
                n.pitch = static_cast<std::uint8_t>(40 + random.next() % 40);
                notes.push_back(n);
            }
            std::sort(notes.begin(), notes.end(), noteOrder);
            t.clips.emplace_back(std::move(clip));
        }
        p.tracks.emplace_back(std::move(t));
    }
    return p;
}

}  // namespace

int main(int argc, char** argv) {
    const juce::StringArray args(argv + 1, argc - 1);
    const auto option = [&](const char* name, const char* fallback) { const int i = args.indexOf(name); return i >= 0 ? args[i + 1] : juce::String(fallback); };
    const juce::ScopedJuceInitialiser_GUI init;
    SessionOptions options;
    options.openAudioDevice = false;
    options.startServer = false;
    const auto session = createSession(options);

    const int tracks = option("--tracks", "100").getIntValue();
    const double seconds = option("--seconds", "10").getDoubleValue();
    auto t0 = nowMs();
    session->document().load(bigSong(tracks));
    juce::MessageManager::getInstance()->runDispatchLoopUntil(200);
    const auto& p = session->document().project();
    std::size_t notes = 0;
    for (const auto& t : p.tracks)
        for (const auto& c : t->clips) notes += c->midi->notes.size();
    std::cout << tracks << " tracks, " << tracks * 20 << " clips, " << notes << " notes; loaded in " << roundTo(nowMs() - t0, 1) << " ms\n";

    // ---- Engine
    auto& engine = session->engine();
    engine.play();
    const int block = engine.blockSize();
    const double budget = 1000.0 * block / engine.sampleRate();
    std::vector<float> l(static_cast<std::size_t>(block)), r(l.size());
    Stats audio;
    float peak = 0;
    for (int i = 0, n = static_cast<int>(seconds * 1000.0 / budget); i < n; ++i) {
        t0 = nowMs();
        engine.pump(block, l.data(), r.data());
        audio.add(nowMs() - t0);
        for (const float v : l) peak = std::max(peak, std::abs(v));
    }
    audio.print("audio block of " + std::to_string(block) + " frames", budget);
    std::cout << "output peak " << roundTo(gainToDb(peak), 1) << " dB\n";

    // ---- Editing while playing
    Stats edits;
    const TrackId id = p.tracks[p.tracks.size() / 2]->id;
    for (int i = 0; i < 200; ++i) {
        t0 = nowMs();
        if (!session->document().edit({"Volume", Actor::user(), "bench"}, [&](Project& q) -> Result<void> { q.editTrack(id)->volumeDb = -20 - i % 10; return {}; })) return 1;
        edits.add(nowMs() - t0);
        engine.pump(block);
    }
    edits.print("one fader move", 2.0);

    // ---- Interface
    gfx::Resources resources;
    ui::UiContext context(*session, resources);
    const auto size = juce::StringArray::fromTokens(option("--ui", "1720x968"), "x", "");
    const auto view = ui::createPanel("main", context);
    view->setBounds(0, 0, size[0].getIntValue(), size[1].getIntValue());
    view->setVisible(true);
    ui::FrameMaker frames(context, *view);
    gfx::DrawList list;
    for (const DockTab tab : {DockTab::pianoRoll, DockTab::stepGrid, DockTab::mixer, DockTab::devices}) {
        session->editor().dock = tab;
        session->editor().track = id;
        session->editor().clip = p.findTrack(id)->clips[0]->id;
        session->editor().notify();
        Stats draw;
        for (int i = 0; i < 240; ++i) {
            engine.pump(block);
            frames.make(1.0 + i / 60.0, size[0].getIntValue() * 2, size[1].getIntValue() * 2, 2.0f, list, true);
            if (i >= 30) draw.add(frames.lastMs());
        }
        draw.print(std::string("frame with ") + toString(tab) + ", " + std::to_string(list.quads.size()) + " quads", 4.0);
    }
    return 0;
}
