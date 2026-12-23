#include "engine/live/Recorder.h"

#include "core/Edit.h"
#include "core/TempoMap.h"
#include "engine/graph/SongTime.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>

namespace bitlody::engine {

namespace {

constexpr double kEarly = 0.2;                      // seconds: a note played this long before the start is meant to be on it
constexpr Tick kUpbeat = kTicks16th / 2;            // the same for the start of a loop
constexpr Tick kControllerStep = 8;                 // wheels send hundreds of values per second
constexpr Tick kSameMovement = kTicksPerBeat / 2;   // a controller that rests longer than this has been let go
constexpr std::size_t kMostWaiting = 4000;          // controller values without a clip to put them in

std::string inQuotes(const std::string& name) { return "\"" + name + "\""; }

std::optional<ControlPoint> controlOf(const Event& e) {
    const auto seven = [](float v) { return static_cast<int>(std::lround(std::clamp(v, 0.0f, 1.0f) * 127.0f)); };
    ControlPoint c;
    switch (e.type) {
        case Event::Type::control:
            if (e.pitch >= 120) return std::nullopt;        // commands for the instrument, such as "all sound off"
            c.kind = e.pitch;
            c.value = seven(e.value);
            return c;
        case Event::Type::pitchBend:
            c.kind = ControlPoint::pitchBend;
            c.value = 8192 + static_cast<int>(std::lround(std::clamp(e.value, -1.0f, 1.0f) * (e.value > 0.0f ? 8191.0f : 8192.0f)));
            return c;
        case Event::Type::pressure:
            c.kind = ControlPoint::pressure;
            c.value = seven(e.value);
            return c;
        default: return std::nullopt;
    }
}

const Clip* midiClipAt(const Track& track, Tick at) {
    for (const auto& c : track.clips)
        if (c->type == ClipType::midi && c->start <= at && at < c->end()) return &*c;
    return nullptr;
}

// Where in the content of a clip something is that is heard at a position of the song.
Tick contentPosition(const Clip& clip, Tick at) {
    const Tick position = at - clip.start + clip.offset;
    return clip.loop && clip.loopLength > 0 ? floorMod(position, clip.loopLength) : position;
}

}  // namespace

// ----------------------------------------------------------------------------------- start and end
Take* Recorder::begin(double tick, double sampleRate, int inputs, TrackId focus) {
    abort();
    const Project& project = document_.project();
    std::vector<const Track*> chosen;
    for (const auto& t : project.tracks)
        if (t->armed && (t->type == TrackType::instrument || t->type == TrackType::audio)) chosen.push_back(&*t);
    if (chosen.empty())
        if (const Track* t = project.findTrack(focus); t != nullptr && t->type == TrackType::instrument) chosen.push_back(t);

    std::vector<Take::Track> tracks;
    std::string name;
    for (const Track* t : chosen) {
        Take::Track track;
        track.id = t->id;
        if (t->type == TrackType::audio) {
            if (t->audioInput < 0 || t->audioInput >= inputs) {
                problem(inQuotes(t->name) + " cannot be recorded: " + (inputs == 0 ? "there is no audio input." : "input " + std::to_string(t->audioInput + 1) + " does not exist, the audio device has " + std::to_string(inputs) + "."));
                continue;
            }
            track.input = t->audioInput;
            track.stereo = t->audioStereo && t->audioInput + 1 < inputs;
            track.file = media_.beginFile(t->name);
            if (!track.file.existsAsFile()) {
                problem(inQuotes(t->name) + " cannot be recorded: no file can be created in " + media_.folder().getFullPathName().toStdString() + ".");
                continue;
            }
        }
        name = t->name;
        tracks.push_back(std::move(track));
        parts_.emplace_back().track = t->id;
    }
    if (tracks.empty()) return nullptr;
    info_ = EditInfo("Record " + (tracks.size() == 1 ? inQuotes(name) : std::to_string(tracks.size()) + " tracks"), Actor::user(), "record:" + std::to_string(++count_));
    start_ = tick;
    take_ = std::make_unique<Take>(std::move(tracks), sampleRate);
    return take_.get();
}

void Recorder::poll() {
    if (!take_) return;
    Take::Message m;
    while (take_->next(m)) receive(m);
    commit();
}

void Recorder::finish() {
    if (!take_) return;
    poll();
    // Keys that are still down.
    for (Part& part : parts_)
        while (!part.held.empty()) release(part, part.held.begin()->first, take_->end());
    commit();

    const auto recordings = take_->close();
    for (std::size_t i = 0; i < recordings.size(); ++i) {
        const Take::Track& track = take_->tracks()[i];
        const Take::Recording& recording = recordings[i];
        if (track.input < 0) continue;
        const Track* target = document_.project().findTrack(track.id);
        const std::string name = target != nullptr ? target->name : std::string();
        if (target != nullptr && !recording.complete) problem("The recording of " + inQuotes(name) + " is not complete: the disk is full or too slow.");
        const bool empty = take_->passes().empty() || recording.frames <= take_->passes().front().offset;
        if (empty || target == nullptr) track.file.deleteFile();        // stopped while counting in, or the track is gone
        auto media = media_.endFile(track.file, recording.peaks);
        if (empty || target == nullptr) continue;
        if (!media) {
            problem("The recording of " + inQuotes(name) + " is lost. " + media.error().message);
            continue;
        }
        (void)document_.edit(info_, [&](Project& p) -> Result<void> {
            addAudio(p, track.id, *media, take_->passes());
            return {};
        });
    }
    close();
}

void Recorder::abort() {
    if (!take_) return;
    (void)take_->close();
    for (const Take::Track& track : take_->tracks()) {
        if (track.input < 0) continue;
        track.file.deleteFile();
        (void)media_.endFile(track.file, nullptr);
    }
    close();
}

void Recorder::close() {
    take_.reset();
    parts_.clear();
}

// -------------------------------------------------------------------------------- what was played
Tick Recorder::written(double tick) const { return std::max<Tick>(0, std::llround(unswungTick(tick, document_.project().swing))); }

void Recorder::receive(const Take::Message& m) {
    const auto found = std::find_if(parts_.begin(), parts_.end(), [&](const Part& p) { return p.track.value == m.track; });
    if (found == parts_.end()) return;
    Part& part = *found;
    const bool early = m.at.pass == 0 && m.at.tick < start_;
    const Tick at = written(early ? start_ : m.at.tick);

    if (m.event.type == Event::Type::noteOn) {
        const int pitch = m.event.pitch & 127;
        release(part, pitch, m.at);
        Held held{at, m.at.pass, std::clamp(static_cast<int>(std::lround(m.event.value * 127.0f)), 1, 127), 0};
        if (early) {
            const TempoMap map(document_.project());
            if (map.ticksToSeconds(start_) - map.ticksToSeconds(m.at.tick) > kEarly) return;
            held.shift = at - static_cast<Tick>(std::llround(unswungTick(m.at.tick, document_.project().swing)));
        }
        part.held[pitch] = held;
    } else if (m.event.type == Event::Type::noteOff) {
        release(part, m.event.pitch & 127, m.at);
    } else if (m.event.type == Event::Type::allNotesOff || m.event.type == Event::Type::allSoundOff) {
        while (!part.held.empty()) release(part, part.held.begin()->first, m.at);
    } else if (const auto c = controlOf(m.event)) {
        const auto last = std::find_if(part.controllers.rbegin(), part.controllers.rend(), [&](const Controller& other) { return other.kind == c->kind; });
        if (last != part.controllers.rend() && last->pass == m.at.pass && at - last->at < kControllerStep) last->value = c->value;
        else if (part.controllers.size() < kMostWaiting) part.controllers.push_back({at, m.at.pass, c->kind, c->value});
    }
}

void Recorder::release(Part& part, int pitch, const Take::Moment& at) {
    const auto found = part.held.find(pitch);
    if (found == part.held.end()) return;
    const Held held = found->second;
    part.held.erase(found);

    Note n;
    n.pitch = static_cast<std::uint8_t>(pitch);
    n.velocity = static_cast<std::uint8_t>(held.velocity);
    n.start = held.start;
    Tick end = static_cast<Tick>(std::llround(unswungTick(at.tick, document_.project().swing))) + held.shift;
    if (at.pass != held.pass) {                     // the key was still down when the loop began again
        const Tick loopStart = written(at.loopStart), loopEnd = written(at.loopEnd), before = loopEnd - held.start;
        // A note a touch before the end that lasts longer than that belongs to the first beat of the loop.
        if (at.pass == held.pass + 1 && before < kUpbeat && end - loopStart > before) n.start = loopStart;
        else end = loopEnd;
    }
    n.length = std::max(edit::kShortest, end - n.start);
    part.notes.push_back(n);
}

// ---------------------------------------------------------------------------------- into the song
void Recorder::commit() {
    const Project& project = document_.project();
    const bool news = std::any_of(parts_.begin(), parts_.end(), [&](const Part& part) {
        const Track* track = project.findTrack(part.track);
        if (track == nullptr) return false;
        return !part.notes.empty() || std::any_of(part.controllers.begin(), part.controllers.end(), [&](const Controller& c) { return midiClipAt(*track, c.at) != nullptr; });
    });
    if (!news) return;
    (void)document_.edit(info_, [&](Project& p) -> Result<void> {
        for (Part& part : parts_)
            if (p.findTrack(part.track) != nullptr) place(p, part);
        return {};
    });
}

void Recorder::place(Project& project, Part& part) const {
    struct Addition {
        std::vector<Note> notes;
        std::vector<Controller> controllers;
    };
    std::map<ClipId, Addition> additions;
    for (const Note& n : part.notes)
        if (const ClipId clip = clipFor(project, part, n)) additions[clip].notes.push_back(n);
    part.notes.clear();
    // Controllers alone do not make a clip. They wait until there is one.
    std::erase_if(part.controllers, [&](const Controller& c) {
        const Clip* clip = midiClipAt(*project.findTrack(part.track), c.at);
        if (clip != nullptr) additions[clip->id].controllers.push_back(c);
        return clip != nullptr;
    });

    for (const auto& [id, added] : additions) {
        const Clip clip = *project.findClip(id);
        project.editMidi(id, [&](MidiContent& content) {
            for (Note n : added.notes) {
                n.start = contentPosition(clip, n.start);
                content.notes.push_back(n);
            }
            for (const Controller& c : added.controllers) {
                const Tick position = contentPosition(clip, c.at);
                // What the curve was before is replaced for as long as the controller is moved.
                Trace& trace = part.traces[c.kind];
                const bool moving = trace.clip == id && trace.pass == c.pass && position > trace.position && c.at - trace.at <= kSameMovement;
                (void)edit::replaceControls(content, c.kind, moving ? trace.position + 1 : position, position + 1, {{position, c.kind, c.value}});
                trace = {id, c.pass, c.at, position};
            }
        });
    }
}

// The clip under the note, or else one of our own: made with the first note and extended bar by bar.
ClipId Recorder::clipFor(Project& project, Part& part, const Note& note) const {
    const Track& track = *project.findTrack(part.track);
    const TempoMap map(project);
    const auto barAt = [&](Tick t) { return map.barStart(map.barIndexAt(t)); };
    const auto barAfter = [&](Tick t) { return map.barStart(map.barIndexAt(t - 1) + 1); };

    const Clip* before = nullptr;                   // the last one that begins before the note
    Tick next = edit::kMaxPosition;
    for (const auto& c : track.clips) {
        if (c->start <= note.start) before = &*c;
        else next = std::min(next, c->start);
    }
    const bool under = before != nullptr && note.start < before->end();
    if (before != nullptr && before->type == ClipType::midi && before->id == part.clip && !before->loop) {
        const Tick end = std::min(next, std::max(before->end(), barAfter(note.end())));
        const ClipId id = before->id;
        if (end > before->end()) project.editClip(id)->length = end - before->start;
        return id;
    }
    if (under && before->type == ClipType::midi) return before->id;

    Tick from = barAt(note.start), to = barAfter(note.end());
    if (project.findClip(part.clip) == nullptr && start_ <= static_cast<double>(note.start)) from = std::min(from, barAt(static_cast<Tick>(start_)));
    if (project.loop.enabled && project.loop.start <= note.start && note.start < project.loop.end) {
        from = std::min(from, project.loop.start);
        to = std::max(to, project.loop.end);
    }
    if (before != nullptr && !under) from = std::max(from, before->end());
    const auto made = edit::addMidiClip(project, part.track, from, std::min(to, next) - from, track.name);
    if (!made) return {};
    part.clip = *made;
    return part.clip;
}

void Recorder::addAudio(Project& project, TrackId id, const Media& recorded, const std::vector<Take::Pass>& passes) const {
    const TempoMap map(project);
    Media media = recorded;
    media.id = project.makeId<MediaId>();
    const std::string name = project.findTrack(id)->name;
    const auto taken = [&](const std::string& n) { return std::any_of(project.media.begin(), project.media.end(), [&](const Media& m) { return m.name == n; }); };
    media.name = name;
    for (int i = 2; taken(media.name); ++i) media.name = name + " " + std::to_string(i);
    if (project.tempo.size() == 1) media.bpm = project.tempo.front().bpm;
    project.media.push_back(media);

    // While looping only the passes that were played to the end count. The file keeps the others: they can
    // be brought back by moving the start of the clip.
    struct Piece { std::int64_t offset = 0; Tick start = 0, end = 0; };
    std::vector<Piece> pieces;
    for (std::size_t i = 0; i < std::max<std::size_t>(1, passes.size() - 1); ++i) {
        const std::int64_t stop = std::min(media.frames, i + 1 < passes.size() ? passes[i + 1].offset : media.frames);
        const double seconds = map.ticksToSeconds(passes[i].tick) + static_cast<double>(stop - passes[i].offset) / media.sampleRate;
        const Piece piece{passes[i].offset, static_cast<Tick>(std::llround(passes[i].tick)), static_cast<Tick>(std::llround(map.secondsToTicks(seconds)))};
        if (piece.end <= piece.start) continue;
        while (!pieces.empty() && piece.start <= pieces.back().start && piece.end >= pieces.back().end) pieces.pop_back();
        pieces.push_back(piece);
    }
    for (const Piece& piece : pieces) {
        Clip clip;
        clip.type = ClipType::audio;
        clip.name = media.name;
        clip.start = piece.start;
        clip.length = piece.end - piece.start;
        clip.audio.media = media.id;
        clip.audio.offsetSeconds = static_cast<double>(piece.offset) / media.sampleRate;
        clip.audio.bpm = media.bpm;
        (void)edit::placeClip(project, id, std::move(clip));
    }
}

}  // namespace bitlody::engine
