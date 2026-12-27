#include "api/commands/transcription/Transcription.h"
#include "api/commands/transcription/Preview.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/Paths.h"
#include "engine/DryClip.h"
#include "engine/media/AudioFiles.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <exception>
#include <memory>
#include <string>
#include <utility>

namespace bitlody::cmd {
namespace transcription {
namespace {

std::string requestedModel(const Args& args) {
    const bool piano = args.text("target") == "piano" && args.text("op", "inspect") != "inspect";
    const auto models = args.text("models", args.text("model", piano ? kPiano : "none"));
    return models == "auto" && args.text("target") == "melody" ? "none" : models;
}

Error badRange() {
    return makeError("out_of_range", "Choose a nonempty range of at most 300 seconds entirely inside one source.");
}

Result<Source> chooseSource(CommandContext& context, const Args& args) {
    const auto& song = context.project();
    Source source;
    source.channel = args.text("channel", "mid");
    source.tempo = song.tempo;
    source.meters = song.meters;
    if (args.has("source") && (args.has("clip") || args.has("file")))
        return makeError("invalid_params", "Give source or a top-level clip or file, not both.");
    const Args input(args.has("source") ? args["source"] : args.all());
    if (input.has("clip") == input.has("file"))
        return makeError("invalid_params", "Give exactly one audio clip or local file.");
    if (input.has("clip")) {
        const auto id = findClip(song, input.text("clip"));
        if (!id) return id.error();
        const auto& clip = *song.findClip(*id);
        if (clip.type != ClipType::audio) return makeError("wrong_type", "Select an audio clip to transcribe.");
        const auto* media = song.findMedia(clip.audio.media);
        if (!media) return makeError("missing_media", "The clip has no recording. Relink it before analysis.");
        source.clip = clip;
        source.file = context.session.engine().media().fileOf(*media);
        source.sourceRate = media->sampleRate;
        const TempoMap map(song);
        if (args.has("at")) return makeError("invalid_params", "at is for external files only.");
        const bool beats = args.has("from") || args.has("to");
        const bool seconds = args.has("start_s") || args.has("end_s");
        if (static_cast<int>(beats) + static_cast<int>(seconds) + static_cast<int>(args.has("bars")) > 1)
            return makeError("invalid_params", "Use song beats, clip seconds or bars, not a mixture.");
        if (args.has("bars")) {
            const auto range = BarTime(song).range(args["bars"], "bars");
            if (!range) return range.error();
            source.range = *range;
        } else if (seconds) {
            const auto tick = [&](double t) {
                return static_cast<Tick>(std::llround(map.secondsToTicks(map.ticksToSeconds(static_cast<double>(clip.start)) + t)));
            };
            source.range = {tick(args.number("start_s")), args.has("end_s") ? tick(args.number("end_s")) : clip.end()};
        } else source.range = {args.beats("from", clip.start), args.beats("to", clip.end())};
        if (source.range.empty() || source.range.start < clip.start || source.range.end > clip.end()) return badRange();
        source.duration = map.ticksToSeconds(static_cast<double>(source.range.end)) - map.ticksToSeconds(static_cast<double>(source.range.start));
        if (source.duration > dsp::kProbeMaxSeconds) return badRange();
    } else {
        if (args.has("bars") || args.has("from") || args.has("to"))
            return makeError("invalid_params", "Use start_s and end_s for a file, with an optional output anchor at, in beats.");
        const auto file = readPath(input.text("file"), "file");
        if (!file) return file.error();
        source.file = *file;
        source.range.start = args.beats("at");
    }
    if (!source.file.existsAsFile()) return makeError("missing_media", "The recording is missing. Locate the audio before transcribing.");
    source.modified = source.file.getLastModificationTime();
    source.bytes = source.file.getSize();
    return source;
}

// Read just the requested part of an external file. The destination beat is independent of the trim.
Result<void> readFile(Source& source, const Args& args, AudioData& audio, const CallPtr& call) {
    auto reader = engine::openAudioFile(source.file);
    if (!reader || !(reader->sampleRate >= 8000 && reader->sampleRate <= 384000))
        return makeError("unsupported_format", "Choose an audio file with a sample rate between 8 and 384 kHz.");
    source.sourceRate = reader->sampleRate;
    const auto first = std::llround(args.number("start_s") * reader->sampleRate);
    const auto end = args.has("end_s") ? std::llround(args.number("end_s") * reader->sampleRate) : reader->lengthInSamples;
    if (first < 0 || end > reader->lengthInSamples || end <= first || end - first > dsp::kProbeMaxSeconds * reader->sampleRate) return badRange();
    source.fileStart = first / reader->sampleRate;
    source.duration = (end - first) / reader->sampleRate;
    const TempoMap time(source.tempo, source.meters);
    const double base = time.ticksToSeconds(static_cast<double>(source.range.start));
    source.range.end = static_cast<Tick>(std::llround(time.secondsToTicks(base + source.duration)));
    if (source.range.empty() || source.range.end > edit::kMaxPosition) return badRange();
    if (end - first > 300 * 48000) return makeError("too_large", "At this sample rate choose a shorter range, up to 14.4 million source frames.");
    if (args.text("op") == "plan") return {};
    audio = AudioData::silence(reader->numChannels > 1 ? 2 : 1, end - first, reader->sampleRate);
    for (int i = 0; i < end - first; i += 32768) {
        if (call->cancelled) return cancelledError();
        float* dest[] = {audio.channels.front().data() + i, audio.channels.back().data() + i};
        if (!reader->read(dest, audio.numChannels(), first + i, std::min(32768, static_cast<int>(end - first) - i)))
            return makeError("read_failed", "Could not decode the selected audio.");
    }
    return {};
}

Result<void> parseModel(Preview& p, Json& reply) {
    const auto bad = [] { return makeError("model_error", "The local model returned invalid events."); };
    if (!reply.at("events").is_array() || reply.at("events").size() > kMaxNotes || !reply.at("pedal").is_array()) return bad();
    for (const auto& row : reply.at("events")) {
        if (!row.is_array() || row.size() != 5) return bad();
        dsp::PitchEvent event{row.at(0).get<double>(), row.at(1).get<double>(), row.at(2).get<int>(), row.at(3).get<int>(), row.at(4).get<double>()};
        if (!(event.start >= 0 && event.end > event.start && event.end <= p.source.duration + 0.001 &&
              event.pitch >= 21 && event.pitch <= 108 && event.velocity > 0 && event.velocity <= 127 && std::isfinite(event.score))) return bad();
        event.end = std::min(event.end, p.source.duration);
        if (event.end <= event.start) continue;
        event.id = static_cast<int>(p.notes.size() + 1);
        p.notes.push_back(event);
    }
    for (const auto& row : reply.at("pedal")) {
        if (!row.is_array() || row.size() != 2) return bad();
        const double t = row.at(0).get<double>();
        const int value = row.at(1).get<int>();
        if (!(t >= 0 && t <= p.source.duration + 0.001 && (value == 0 || value == 127))) return bad();
        p.pedal.push_back({std::min(t, p.source.duration), value});
    }
    reply.erase("events");
    reply.erase("pedal");
    p.model = kPiano;
    return {};
}

Result<Json> process(Preview& p, AudioData& audio, const Args& args, const Model& model, const CallPtr& call) {
    if (call->cancelled) return cancelledError();
    if (!p.source.clip.id)
        if (auto r = readFile(p.source, args, audio, call); !r) return r.error();
    const auto op = args.text("op", "inspect");
    const auto requested = requestedModel(args);
    if (op == "plan") {
        Json plan = {{"status", "ready"}, {"project_changed", false}, {"duration_s", p.source.duration}, {"models", requested},
                     {"from", ticksToBeats(p.source.range.start)}, {"to", ticksToBeats(p.source.range.end)}, {"required_bytes", 0}};
        if (requested != "none") {
            auto info = pianoWorker(model, call);
            if (!info) return info.error();
            if (info->at("status") != "ready") plan["status"] = "needs_models";
            plan["required_bytes"] = info->at("required_bytes");
            plan["model_info"] = std::move(*info);
        }
        return plan;
    }
    call->report(0.4, "Inspecting pitch and timing");
    auto signal = dsp::inspectPitches(audio, p.source.channel, call->cancelled);
    if (!signal) return signal.error();
    if (call->cancelled) return cancelledError();
    p.evidence = std::make_shared<const dsp::PitchEvidence>(std::move(*signal));
    if (op == "run") {
        if (requested != "none") {
            call->report(0.72, "Checking local piano model");
            auto info = pianoWorker(model, call, p.evidence->samples);
            if (!info) return info.error();
            if (info->at("status") == "ready") {
                if (auto r = parseModel(p, *info); !r) return r.error();
            } else if (requested != "auto") return modelError(*info);
            p.modelInfo = std::move(*info);
        }
        if (p.model == "none") {
            p.notes = dsp::melodyCandidates(*p.evidence);
            for (auto& n : p.notes) n.end = std::min(n.end, p.source.duration);
        }
        p.nextId = static_cast<int>(p.notes.size() + 1);
    }
    call->report(1.0, "Preview ready");
    return Json::object();
}

void run(CommandContext& context, const Args& args, Memory& memory, const std::shared_ptr<Cache>& cache, CommandDone done) {
    cache->watch(context.session);
    const auto call = currentCall();
    if (call->cancelled) return done(cancelledError());
    const auto op = args.text("op", "inspect");
    if (args.has("sample_count") && !args.has("sample_start"))
        return done(makeError("invalid_params", "Give sample_start to request PCM samples."));
    if (args.has("plan_id")) {
        if (op != "run") return done(makeError("invalid_params", "Use a plan_id with op=run."));
        const auto* saved = cache->plan(args.text("plan_id"));
        if (!saved) return done(makeError("plan_missing", "The plan expired. Create a new one."));
        if (!saved->source.matches(context)) return done(changedSource());
        Json next = saved->params;
        for (const auto& [field, value] : args.all().items()) {
            if (field == "plan_id") continue;
            if (field != "op" && field != "limit" && field != "cursor" && field != "models")
                return done(makeError("invalid_params", "Create a new plan to change the audio range or source."));
            if (field == "models") next.erase("model");
            next[field] = value;
        }
        // Track names may become ambiguous between planning and execution.
        if (saved->source.clip.id) {
            next.erase("source");
            next["clip"] = saved->source.clip.id.str();
        }
        return run(context, Args(std::move(next)), memory, cache, std::move(done));
    }
    if (op == "read" || op == "revise") {
        if (op == "read" && args.has("changes")) return done(makeError("invalid_params", "Use op=revise to change notes."));
        const auto preview = cache->find(args.text("result_id"));
        if (!preview) return done(noPreview());
        if (op == "revise") return done(revise(*cache, *preview, args));
        return done(read(*preview, args));
    }
    if (args.text("device") == "gpu") return done(makeError("device_unavailable", "This adapter currently supports CPU only."));
    if (args.has("model") && args.has("models")) return done(makeError("invalid_params", "Choose either model or models."));
    if (args.text("target") == "melody" && requestedModel(args) == kPiano)
        return done(makeError("invalid_params", "The piano adapter is for target=piano. Use models=none for melody."));
    if (op == "inspect" && requestedModel(args) != "none")
        return done(makeError("invalid_params", "inspect does not run a model. Use op=run."));
    if (args.has("changes") || args.has("result_id")) return done(makeError("invalid_params", "Use op=read or op=revise with result_id."));
    auto source = chooseSource(context, args);
    if (!source) return done(source.error());
    auto preview = std::make_shared<Preview>();
    preview->source = std::move(*source);
    const auto model = requestedModel(args) != "none" ? localModel(context.session) : Model{};
    const auto generation = cache->generation;
    const auto finish = [preview, model, cache, generation, call, args, done, &worker = memory.worker()](Result<RenderResult> rendered) {
        if (!rendered) return done(rendered.error());
        if (call->cancelled) return done(cancelledError());
        if (cache->generation != generation) return done(changedSource());
        if (!rendered->warnings.empty()) return done(makeError("render_failed", rendered->warnings.front()));
        auto audio = std::make_shared<AudioData>(std::move(rendered->mix));
        auto result = std::make_shared<Result<Json>>(makeError("analysis_failed", "Analysis did not complete."));
        worker.run([preview, model, call, args, audio, result] {
            try { *result = process(*preview, *audio, args, model, call); }
            catch (const std::exception&) { *result = makeError("analysis_failed", "Could not analyse this range. Check the file and local resources."); }
        }, [preview, cache, generation, call, args, done, result] {
            if (call->cancelled) return done(cancelledError());
            if (cache->generation != generation) return done(changedSource());
            if (!*result) return done(result->error());
            if (args.text("op") == "plan") {
                (**result)["plan_id"] = cache->savePlan(preview->source, args);
                return done(success(std::move(**result)));
            }
            cache->put(preview);
            done(read(*preview, args));
        });
    };
    if (op == "plan" || !preview->source.clip.id) return finish(RenderResult{});
    auto request = rangeRequest(dryClipSong(context.project(), preview->source.clip), preview->source.range, false);
    renderSong(context.session, std::move(request), {call, 0.0, 0.35, "Rendering dry clip"}, finish);
}

}  // namespace
}  // namespace transcription

void addTranscriptionCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    using namespace transcription;
    using namespace schema;
    auto cache = std::make_shared<Cache>();
    Command c;
    c.name = "transcribe";
    c.title = "Preview audio transcription";
    c.titleZh = "预览音频扒谱";
    c.description = "Inspect dry audio or preview a melody without editing. Pass one clip or file, up to 300s. inspect returns DSP evidence. run returns MIDI candidates. read pages a result_id. revise creates a derived preview. Use transcription_apply separately.";
    c.kind = CommandKind::query;
    c.advanced = true;
    const auto event = object({optional("id", integer("Existing event id, omit to add", 1, 10000000)),
                               optional("pitch", integer("MIDI", 0, 127)), optional("velocity", integer("MIDI", 1, 127)),
                               optional("start_s", number("Seconds from render start", 0, 301)),
                               optional("end_s", number("Exclusive end in seconds", 0, 301)), optional("remove", boolean("Delete the event"))}, "Edit one event");
    const auto clip = optional("clip", text("One audio clip id or unique name"));
    const auto file = optional("file", text("Local audio file path"));
    c.params = {optional("op", oneOf({"plan", "inspect", "run", "read", "revise"}, "Default inspect")), clip, file,
                optional("source", object({clip, file, optional("render", oneOf({"dry_clip"}, "Dry clip only"))}, "Alternative to top-level clip/file")),
                optional("from", number("Absolute song beat, inclusive", 0, 1000000)), optional("to", number("Absolute song beat, exclusive", 0, 1000000)),
                optional("bars", text("Whole bars, e.g. 2-3, inside the clip")), optional("at", number("Output beat for a file, default 0", 0, 1000000)),
                optional("start_s", number("Seconds inside source", 0, 86400)), optional("end_s", number("Seconds inside source", 0, 86400)),
                optional("channel", oneOf({"mid", "side", "left", "right"}, "Default mid")),
                optional("target", oneOf({"piano", "melody"}, "Piano defaults to the pinned optional model. Melody uses DSP.")),
                optional("device", oneOf({"auto", "cpu", "gpu"}, "CPU adapter only. A GPU request fails explicitly.")),
                optional("plan_id", text("Reuse a plan with op=run, optionally overriding models")),
                optional("models", oneOf({"none", "auto", kPiano}, "Default none. auto may fall back to model-free melody analysis.")),
                optional("model", oneOf({kPiano}, "Explicit pinned piano model, no fallback")),
                optional("result_id", text("Preview to read or revise")), optional("changes", list(event, "One edit per id, omit id to insert")),
                optional("cursor", integer("Zero-based event offset", 0, 10000000)), optional("limit", integer("Page size, default 64", 1, 256)),
                optional("frame_cursor", integer("Evidence frame offset, 10ms per frame", 0, 10000000)),
                optional("sample_start", integer("Read mono samples at this 16 kHz offset", 0, 10000000)),
                optional("sample_count", integer("Number of consecutive samples, default 128", 1, 1024))};
    c.runAsync = [cache, memory](CommandContext& context, const Args& args, CommandDone done) { run(context, args, *memory, cache, std::move(done)); };
    registry.add(std::move(c));

    Command write;
    write.name = "transcription_apply";
    write.title = "Apply transcription";
    write.titleZh = "将扒谱写入新轨";
    write.description = "Write a reviewed preview to one new instrument track, preserving the source, tempo and timing. One undo step. Retry with the same result_id to reuse the existing track.";
    write.kind = CommandKind::edit;
    write.advanced = true;
    write.params = {required("result_id", text("Result from transcribe")), optional("name", text("New track name")), optional("pedal", boolean("Write separate CC64 if available, default true"))};
    write.run = [cache](CommandContext& context, const Args& args) { return apply(context, *cache, args); };
    registry.add(std::move(write));
    addModelCommands(registry, memory);
}

}  // namespace bitlody::cmd
