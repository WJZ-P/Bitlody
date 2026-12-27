#include "api/commands/transcription/Preview.h"

#include "api/commands/support/Operations.h"
#include "core/Edit.h"
#include "engine/DryClip.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace bitlody::cmd::transcription {
namespace {

Tick position(const TempoMap& time, const Source& source, double seconds) {
    const double origin = time.ticksToSeconds(static_cast<double>(source.range.start));
    const auto tick = static_cast<Tick>(std::llround(time.secondsToTicks(origin + seconds)));
    return std::clamp(tick, source.range.start, source.range.end);
}

double db(double rms) { return 20.0 * std::log10(std::max(1e-6, rms)); }

Json frameJson(const dsp::PitchFrame& f, int i) {
    return {{"time_s", i * dsp::kProbeHop}, {"rms_db", db(f.rms)}, {"f0_hz", f.pitchHz},
            {"peaks_hz", f.peaksHz}, {"prominence", f.prominence}};
}

}  // namespace

bool Source::matches(CommandContext& context) const {
    const auto& song = context.project();
    const auto sameTempo = [](const TempoPoint& a, const TempoPoint& b) { return a.pos == b.pos && a.bpm == b.bpm && a.ramp == b.ramp; };
    const auto sameMeter = [](const Meter& a, const Meter& b) { return a.pos == b.pos && a.num == b.num && a.den == b.den; };
    if (!std::equal(song.tempo.begin(), song.tempo.end(), tempo.begin(), tempo.end(), sameTempo) ||
        !std::equal(song.meters.begin(), song.meters.end(), meters.begin(), meters.end(), sameMeter)) return false;
    if (clip.id) {
        const Clip* current = song.findClip(clip.id);
        const Media* media = song.findMedia(clip.audio.media);
        if (!current || !sameDryClip(*current, clip) || !media || media->sampleRate != sourceRate ||
            context.session.engine().media().fileOf(*media) != file) return false;
    }
    return file.existsAsFile() && file.getSize() == bytes && file.getLastModificationTime() == modified;
}

Error noPreview() { return makeError("result_missing", "That preview is unavailable in this session. Run transcribe again."); }
Error changedSource() { return makeError("source_changed", "The project, recording, clip or tempo map changed. Run transcribe again."); }

void Cache::watch(Session& session) {
    if (generation) return;
    ++generation;
    watch_ = session.document().changed.connect([this](const DocumentChange& c) {
        if (c.kind == DocumentChange::Kind::load) {
            previews_.clear();
            plans_.clear();
            ++generation;
        }
    });
}

std::string Cache::savePlan(const Source& source, const Args& args) {
    const std::string id = "plan-" + juce::Uuid().toString().toStdString();
    plans_.push_front({id, source, args.all(), std::chrono::steady_clock::now()});
    if (plans_.size() > 12) plans_.pop_back();
    return id;
}

const Cache::Plan* Cache::plan(const std::string& id) const {
    const auto cutoff = std::chrono::steady_clock::now() - std::chrono::minutes(30);
    for (const auto& p : plans_)
        if (p.id == id && p.time >= cutoff) return &p;
    return nullptr;
}

void Cache::trim() {
    using namespace std::chrono;
    const auto cutoff = steady_clock::now() - minutes(30);
    std::unordered_set<const dsp::PitchEvidence*> counted;
    std::size_t bytes = 0, keep = 0;
    for (const auto& preview : previews_) {
        const auto& evidence = *preview->evidence;
        if (counted.insert(&evidence).second)
            bytes += evidence.samples.size() * sizeof(float) + evidence.frames.size() * sizeof(dsp::PitchFrame);
        bytes += preview->notes.size() * sizeof(dsp::PitchEvent) + preview->pedal.size() * sizeof(Pedal);
        if (keep >= 12 || preview->created < cutoff || bytes > 48 * 1024 * 1024) break;
        ++keep;
    }
    previews_.resize(keep);
}

std::shared_ptr<Preview> Cache::find(const std::string& id) {
    trim();
    for (const auto& preview : previews_)
        if (preview->id == id) return preview;
    return {};
}

void Cache::put(std::shared_ptr<Preview> result) {
    result->created = std::chrono::steady_clock::now();
    result->id = "tr-" + juce::Uuid().toString().toStdString();
    previews_.push_front(std::move(result));
    trim();
}

CommandResult read(const Preview& preview, const Args& args) {
    const auto& source = preview.source;
    const auto& evidence = *preview.evidence;
    const TempoMap map(source.tempo, source.meters);
    const bool model = preview.model == kPiano;
    Json data = {{"schema", 1}, {"result_id", preview.id}, {"model", preview.model}, {"project_changed", false},
                 {"timebase", "seconds_from_render_start"}, {"duration_s", source.duration}, {"source_rate", source.sourceRate},
                 {"channel", source.channel}, {"from", ticksToBeats(source.range.start)}, {"to", ticksToBeats(source.range.end)},
                 {"note_off_mode", model ? "key_release" : "sounding_end"}, {"total", preview.notes.size()}, {"events", Json::array()},
                 {"bpm", evidence.bpm}, {"alternate_bpm", evidence.alternateBpm}, {"bpm_confidence", evidence.bpmConfidence},
                 {"sample_rate", dsp::kProbeRate}, {"sample_total", evidence.samples.size()}, {"frame_total", evidence.frames.size()},
                 {"hop_s", dsp::kProbeHop}, {"pedal_total", preview.pedal.size()}, {"onset_total", evidence.onsets.size()}};
    if (source.clip.id) data["clip"] = source.clip.id.str();
    else data["file_start_s"] = source.fileStart;
    if (!preview.parent.empty()) data["parent_id"] = preview.parent;
    if (!preview.modelInfo.is_null()) data["model_info"] = preview.modelInfo;
    const int limit = args.integer("limit", 64), first = args.integer("cursor");
    const int stop = std::min(first + limit, static_cast<int>(preview.notes.size()));
    for (int i = first; i < stop; ++i) {
        const auto& n = preview.notes[i];
        const Tick on = std::min(source.range.end - 1, position(map, source, n.start));
        const Tick off = std::max(on + 1, position(map, source, n.end));
        data["events"].push_back({{"id", n.id}, {"pitch", n.pitch}, {"velocity", n.velocity}, {"start_s", n.start}, {"end_s", n.end},
                                  {"from", ticksToBeats(on)}, {"to", ticksToBeats(off)}, {"revised", n.revised},
                                  {"score_kind", n.revised ? "edited" : model ? "onset_peak" : "spectral_prominence"},
                                  {"score", n.revised ? Json() : Json(n.score)}, {"confidence", nullptr}});
    }
    if (stop < static_cast<int>(preview.notes.size())) data["next_cursor"] = stop;
    const int firstFrame = args.integer("frame_cursor");
    const int maxFrames = args.has("frame_cursor") ? limit : 8;
    const int endFrame = std::min(firstFrame + maxFrames, static_cast<int>(evidence.frames.size()));
    data["frames"] = Json::array();
    for (int i = firstFrame; i < endFrame; ++i) data["frames"].push_back(frameJson(evidence.frames[i], i));
    if (endFrame < static_cast<int>(evidence.frames.size())) data["next_frame"] = endFrame;
    data["onsets_s"] = Json::array();
    for (int i = first; i < first + limit && i < static_cast<int>(evidence.onsets.size()); ++i)
        data["onsets_s"].push_back(evidence.onsets[i]);
    data["cc64"] = Json::array();
    for (int i = first; i < first + limit && i < static_cast<int>(preview.pedal.size()); ++i)
        data["cc64"].push_back({{"time_s", preview.pedal[i].time}, {"value", preview.pedal[i].value}});
    if (args.has("sample_start")) {
        const int start = args.integer("sample_start");
        const int end = std::min(start + args.integer("sample_count", 128), static_cast<int>(evidence.samples.size()));
        if (start >= end) return makeError("out_of_range", "sample_start must point inside the analysis window.");
        data["sample_start"] = start;
        data["samples"] = std::vector<float>(evidence.samples.begin() + start, evidence.samples.begin() + end);
    }
    return success(std::move(data));
}

CommandResult revise(Cache& cache, const Preview& preview, const Args& args) {
    if (!args.has("changes") || args["changes"].empty() || args["changes"].size() > kMaxNotes)
        return makeError("invalid_params", "Provide changes with up to 20000 edits.");
    auto copy = std::make_shared<Preview>(preview);
    copy->appliedTrack = {};
    copy->appliedClip = {};
    copy->parent = preview.id;
    std::unordered_map<int, std::size_t> indices;
    for (std::size_t i = 0; i < copy->notes.size(); ++i) indices.emplace(copy->notes[i].id, i);
    for (const auto& item : args["changes"]) {
        const Args edit(item);
        if (edit.has("id")) {
            const auto found = indices.find(edit.integer("id"));
            if (found == indices.end()) return makeError("invalid_params", "Unknown or repeated event id. Read the original preview.");
            auto& note = copy->notes[found->second];
            indices.erase(found);
            if (edit.boolean("remove")) {
                if (item.size() != 2) return makeError("invalid_params", "Only id and remove are allowed when deleting an event.");
                note.id = 0;
                continue;
            }
            if (!edit.has("pitch") && !edit.has("velocity") && !edit.has("start_s") && !edit.has("end_s"))
                return makeError("invalid_params", "Give a new pitch, velocity, start_s or end_s for the event.");
            note.pitch = edit.integer("pitch", note.pitch);
            note.velocity = edit.integer("velocity", note.velocity);
            note.start = edit.number("start_s", note.start);
            note.end = edit.number("end_s", note.end);
            note.revised = true;
        } else {
            if (!edit.has("pitch") || !edit.has("start_s") || !edit.has("end_s") || edit.boolean("remove"))
                return makeError("invalid_params", "To add a note give pitch, start_s and end_s. To remove one give id.");
            copy->notes.push_back({edit.number("start_s"), edit.number("end_s"), edit.integer("pitch"), edit.integer("velocity", 96), 0, copy->nextId++, true});
        }
    }
    auto& notes = copy->notes;
    std::erase_if(notes, [](const auto& n) { return n.id == 0; });
    if (notes.size() > kMaxNotes) return makeError("too_many_events", "Revise a smaller range.");
    for (const auto& n : notes)
        if (!(n.end > n.start && n.start >= 0.0 && n.end <= preview.source.duration))
            return makeError("out_of_range", "An event extends beyond the selected time range or ends before it starts.");
    std::stable_sort(notes.begin(), notes.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
    if (args.has("sample_start") && args.integer("sample_start") >= static_cast<int>(preview.evidence->samples.size()))
        return makeError("out_of_range", "sample_start must point inside the analysis window.");
    cache.put(copy);
    return read(*copy, args);
}

CommandResult apply(CommandContext& context, Cache& cache, const Args& args) {
    const auto preview = cache.find(args.text("result_id"));
    if (!preview) return noPreview();
    const auto& source = preview->source;
    if (!source.matches(context)) return changedSource();
    if (preview->notes.empty()) return makeError("empty", "The preview has no notes. Revise it or choose another range.");
    const Track* owner = nullptr;
    if (preview->appliedClip && context.project().findClip(preview->appliedClip, &owner) && owner->id == preview->appliedTrack)
        return success({{"changed", false}, {"track", owner->id.str()}, {"clip", preview->appliedClip.str()}});
    TrackId track;
    ClipId clip;
    const auto result = runEdit(context, "Apply transcription", [&](EditScope& s) -> Result<Outcome> {
        const TempoMap time(s.song);
        edit::NewTrack options;
        options.name = args.text("name", context.session.chinese() ? "扒谱" : "Transcription");
        const auto added = edit::addTrack(s.song, options);
        if (!added) return added.error();
        track = *added;
        const auto* spec = findDeviceSpec("fm");
        if (!spec) return makeError("device_missing", "The built-in FM instrument is unavailable.");
        if (auto d = edit::addDevice(s.song, track, makeDevice(*spec), roleOf(context.session)); !d) return d.error();
        const auto made = edit::addMidiClip(s.song, track, source.range.start, source.range.length(), options.name);
        if (!made) return made.error();
        clip = *made;
        const auto local = [&](double t) { return position(time, source, t) - source.range.start; };
        const auto written = edit::editNotes(s.song, clip, [&](MidiContent& content) -> Result<void> {
            std::vector<Note> notes;
            for (const auto& event : preview->notes) {
                Note n;
                n.pitch = static_cast<std::uint8_t>(event.pitch);
                n.velocity = static_cast<std::uint8_t>(event.velocity);
                n.start = std::min(source.range.length() - 1, local(event.start));
                n.length = std::max<Tick>(1, local(event.end) - n.start);
                notes.push_back(n);
            }
            if (auto r = edit::addNotes(content, notes); !r) return r;
            if (preview->pedal.empty() || !args.boolean("pedal", true)) return {};
            std::vector<ControlPoint> controls;
            for (const auto& point : preview->pedal)
                controls.push_back({std::min(source.range.length() - 1, local(point.time)), 64, point.value});
            return edit::replaceControls(content, 64, 0, source.range.length(), controls);
        });
        if (!written) return written.error();
        Outcome out;
        out.data = {{"track", track.str()}, {"clip", clip.str()}, {"notes", preview->notes.size()}, {"result_id", preview->id}};
        out.text = [track, clip](const Project&) { return "Created " + track.str() + " with MIDI clip " + clip.str(); };
        out.select = [track, clip](EditorState& e) {
            e.track = track;
            e.tracks.clear();
            e.clip = clip;
            e.clips = {clip};
            e.notes.clear();
            e.device = {};
            e.dock = DockTab::pianoRoll;
        };
        return out;
    });
    if (result) {
        preview->appliedTrack = track;
        preview->appliedClip = clip;
    }
    return result;
}

}  // namespace bitlody::cmd::transcription
