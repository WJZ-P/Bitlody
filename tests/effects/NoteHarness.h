#pragma once
// Plays notes through a note effect the way the engine does and collects what comes out.
#include "Harness.h"

#include <catch_amalgamated.hpp>

#include <map>
#include <set>
#include <tuple>

namespace bitlody::testing {

struct SourceNote { double start, length; int pitch; float velocity = 0.8f; std::uint32_t id = 1; };       // in beats
// State of an arpeggiator. Written out, because compilers do not agree on nested braces in JSON values.
inline Json arpSteps(Json list) {
    Json state = Json::object();
    state["steps"] = std::move(list);
    return state;
}

struct Played { std::int64_t start, end; int pitch; float velocity; };                                       // in frames; end -1 = still sounding

class NoteRig {
public:
    explicit NoteRig(const std::string& type, const ParamValues& values = {}, const Json& state = nullptr) : rig(type, values, 48000.0, state) { rig.info.playing = true; }

    // Runs the song from its current position. Notes that sound at the end of the call stay on.
    void play(const std::vector<SourceNote>& song, double beats, int block = 128) {
        const double perBeat = framesPerBeat();
        const auto total = static_cast<std::int64_t>(std::llround(beats * perBeat));
        for (std::int64_t done = 0; done < total;) {
            const int frames = static_cast<int>(std::min<std::int64_t>(block, total - done));
            const auto from = static_cast<std::int64_t>(std::llround(rig.info.beat * perBeat));
            std::vector<Event> in;
            for (const auto& n : song) {
                const auto off = static_cast<std::int64_t>(std::llround((n.start + n.length) * perBeat));
                if (off < from || off >= from + frames || down.erase(keyOf(n)) == 0) continue;
                in.push_back(event(Event::Type::noteOff, n.pitch, static_cast<int>(off - from), 0.0f, n.id));
            }
            for (const auto& n : song) {
                const auto on = static_cast<std::int64_t>(std::llround(n.start * perBeat)), off = static_cast<std::int64_t>(std::llround((n.start + n.length) * perBeat));
                if (on < from || on >= from + frames) continue;
                in.push_back(event(Event::Type::noteOn, n.pitch, static_cast<int>(on - from), n.velocity, n.id));
                if (off < from + frames) in.push_back(event(Event::Type::noteOff, n.pitch, static_cast<int>(off - from), 0.0f, n.id));
                else down.insert(keyOf(n));
            }
            process(in, frames);
            rig.info.beat = static_cast<double>(from + frames) / perBeat;
            done += frames;
        }
    }
    // Jumps like the engine at the end of a loop: releases everything that sounds.
    void jump(double beat) {
        rig.info.beat = beat;
        releaseSong();
    }
    void stop() {
        rig.info.playing = false;
        releaseSong();
    }
    void wait(int frames, int block = 128) {
        for (int done = 0; done < frames; done += block) process({}, std::min(block, frames - done));
    }
    void process(std::vector<Event> in, int frames) {
        rig.info.frames = frames;
        rig.events.clear();
        for (const auto& e : pending) rig.events.add(e);
        pending.clear();
        for (const auto& e : in) rig.events.add(e);
        rig.device->process(rig.info, rig.events, nullptr, nullptr);
        int last = 0;
        for (const Event& e : rig.events) {
            CHECK(e.frame >= last);
            CHECK(e.frame < frames);
            last = e.frame;
            const auto key = std::make_tuple(static_cast<int>(e.pitch), static_cast<int>(e.channel));
            if (e.type == Event::Type::noteOn) {
                CHECK(sounding.count(key) == 0);        // a pitch never sounds twice
                CHECK(e.value > 0.0f);
                CHECK(e.value <= 1.0f);
                sounding[key] = {notes.size(), e.noteId};
                notes.push_back({time + e.frame, -1, e.pitch, e.value});
            } else if (e.type == Event::Type::noteOff) {
                const auto it = sounding.find(key);
                if (it == sounding.end()) { ++strayOffs; continue; }
                CHECK(it->second.second == e.noteId);
                notes[it->second.first].end = time + e.frame;
                sounding.erase(it);
            } else {
                others.push_back(e);
            }
        }
        time += frames;
    }

    static Event event(Event::Type type, int pitch, int frame, float value = 0.0f, std::uint32_t id = 0) {
        Event e;
        e.type = type;
        e.pitch = static_cast<std::uint8_t>(pitch);
        e.frame = frame;
        e.value = value;
        e.noteId = id;
        return e;
    }
    double framesPerBeat() const { return rig.info.sampleRate * 60.0 / rig.info.bpm; }
    std::vector<int> pitches() const { std::vector<int> p; for (const auto& n : notes) p.push_back(n.pitch); return p; }

    Rig rig;
    std::vector<Played> notes;                          // in the order of their starts
    std::vector<Event> others;                          // everything that is not a note
    std::map<std::tuple<int, int>, std::pair<std::size_t, std::uint32_t>> sounding;
    std::set<std::pair<std::uint32_t, int>> down;       // notes of the song that sound at the input
    std::vector<Event> pending;                         // for frame 0 of the next block
    std::int64_t time = 0;
    int strayOffs = 0;

private:
    static std::pair<std::uint32_t, int> keyOf(const SourceNote& n) { return {n.id, n.pitch}; }
    void releaseSong() {
        for (const auto& [id, pitch] : down) pending.push_back(event(Event::Type::noteOff, pitch, 0, 0.0f, id));
        down.clear();
    }
};

}  // namespace bitlody::testing
