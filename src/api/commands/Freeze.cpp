// Freeze renders just the source chain. The mixer, returns, groups and master remain live.
#include "api/commands/Commands.h"
#include "api/commands/support/Operations.h"
#include "api/commands/support/Rendering.h"
#include "engine/Freeze.h"

#include <algorithm>
#include <cmath>
#include <exception>
#include <memory>
#include <utility>

namespace bitlody::cmd {

namespace {

void freeze(CommandContext& context, const Args& args, const MemoryPtr& memory, CommandDone done) {
    if (context.isProposal() || context.doc.inGroup() || context.session.engine().transport().recording)
        return done(makeError("busy", "Freeze on the open song after recording or editing ends."));
    auto& engine = context.session.engine();
    engine.capturePluginStates();
    const auto snapshot = context.doc.snapshot();
    const auto id = findTrack(*snapshot, args.text("track", context.session.editor().track.str()));
    if (!id) return done(id.error());
    const Track& track = *snapshot->findTrack(*id);
    if (track.type != TrackType::instrument || track.clips.empty() || track.devices.empty())
        return done(makeError("wrong_type", "Choose an instrument track containing MIDI and an instrument."));
    if (track.frozenMedia) return done(makeError("already_frozen", "This track is already frozen."));
    if (track.armed) return done(makeError("busy", "Disarm the track before freezing it."));
    if (track.locked && context.actor.isAi()) return done(makeError("locked", "This track is locked."));
    for (const auto& device : track.devices) {
        if (!device->enabled) continue;
        if (device->state->is_object() && device->state->contains("sidechain") && device->state->at("sidechain").is_string() && !device->state->at("sidechain").empty())
            return done(makeError("sidechain", "Freezing a track with an external sidechain would change its sound."));
        if (device->isPlugin() && engine.deviceStatus(device->id).state != DeviceState::ready)
            return done(makeError("plugin_unavailable", "A plug-in is unavailable. Resolve it before freezing."));
    }
    RenderRequest request;
    request.project = engine::isolatedInstrument(*snapshot, track);
    request.sampleRate = engine.sampleRate();
    request.tailSeconds = 8.0;
    auto& mediaPool = engine.media();
    // Older, unpacked projects share their Media directory with other songs.
    // Never put a disposable render beside the user's originals.
    if (!mediaPool.isWorkingFolder()) {
        mediaPool.setFolder(juce::File(), true);
        if (!mediaPool.folderError().empty()) return done(makeError("write_failed", mediaPool.folderError()));
    }
    const auto space = mediaPool.folder().getBytesFreeOnVolume();
    const double seconds = TempoMap(*snapshot).ticksToSeconds(static_cast<double>(request.project->contentEnd())) + request.tailSeconds;
    if (space > 0 && seconds * request.sampleRate * 8.0 + 4096.0 > static_cast<double>(space))
        return done(makeError("write_failed", "There is not enough disk space for this render."));
    const auto call = currentCall();
    const std::weak_ptr<Memory> weak = memory;
    renderSong(context.session, std::move(request), {call, 0.0, 0.9, "freezing"},
        [context, snapshot, weak, done, call, id = *id](Result<RenderResult> render) mutable {
            const auto owner = weak.lock();
            if (!owner) return;
            if (!render) return done(render.error());
            if (!render->warnings.empty()) return done(makeError("incomplete_render", render->warnings.front()));
            if (context.doc.snapshot() != snapshot) return done(makeError("source_changed", "The song changed while freezing. Try again."));
            auto audio = std::make_shared<AudioData>(std::move(render->mix));
            auto result = std::make_shared<Result<Media>>(makeError("silent", "The render contains no audible samples. Check the instrument."));
            auto& pool = context.session.engine().media();
            call->report(0.92, "writing frozen audio");
            owner->worker().run([audio, result, &pool, call, id] {
                bool audible = false;
                for (const auto& channel : audio->channels)
                    for (const float value : channel) {
                        if (!std::isfinite(value)) return;
                        if (std::abs(value) > 1.0e-7f) audible = true;
                    }
                if (audible && !call->cancelled) {
                    try { *result = pool.store(*audio, "Freeze-" + id.str()); }
                    catch (const std::exception& e) { *result = makeError("write_failed", e.what()); }
                }
            }, [context, snapshot, done, result, id, call]() mutable {
                if (call->cancelled) return done(cancelledError());
                if (!*result) return done(result->error());
                if (context.doc.snapshot() != snapshot || context.doc.inGroup()) return done(makeError("source_changed", "The song changed while freezing. Try again."));
                done(runEdit(context, context.session.chinese() ? "冻结轨道" : "Freeze track", [&](EditScope& scope) -> Result<Outcome> {
                    Media media = **result;
                    const auto existing = std::find_if(scope.song.media.begin(), scope.song.media.end(), [&](const auto& m) { return m.file == media.file; });
                    if (existing != scope.song.media.end()) media.id = existing->id;
                    else {
                        media.id = scope.song.makeId<MediaId>();
                        scope.song.media.push_back(media);
                    }
                    scope.song.editTrack(id)->frozenMedia = media.id;
                    Outcome out;
                    out.data = {{"track", id.str()}, {"frozen", true}, {"media", media.id.str()}, {"seconds", media.seconds()}};
                    out.text = [id](const Project&) { return "froze " + id.str(); };
                    return out;
                }));
            });
        });
}

}  // namespace

void addFreezeCommands(CommandRegistry& registry, const MemoryPtr& memory) {
    Command c;
    c.name = "track_freeze";
    c.title = "Freeze track";
    c.titleZh = "冻结轨道";
    c.kind = CommandKind::edit;
    c.advanced = c.palette = true;
    c.description = "Render a single instrument and its effects in the background and play the cached audio. Source edits automatically unfreeze it. The mixer stays live.";
    c.params = {optional("track", schema::text("Instrument track id or name, default selected track"))};
    c.runAsync = [memory](CommandContext& context, const Args& args, CommandDone done) { freeze(context, args, memory, std::move(done)); };
    registry.add(std::move(c));

    Command thaw;
    thaw.name = "track_unfreeze";
    thaw.title = "Unfreeze track";
    thaw.titleZh = "解冻轨道";
    thaw.kind = CommandKind::edit;
    thaw.advanced = thaw.palette = true;
    thaw.description = "Return to the original live MIDI, devices, plug-in state and automation.";
    thaw.params = {optional("track", schema::text("Frozen track id or name, default selected track"))};
    thaw.run = [](CommandContext& context, const Args& args) {
        return runEdit(context, "Unfreeze track", [&](EditScope& scope) -> Result<Outcome> {
            const auto id = scope.track(args);
            if (!id) return id.error();
            Track* t = scope.song.editTrack(*id);
            if (!t->frozenMedia) return makeError("not_frozen", "This track is not frozen.");
            t->frozenMedia = {};
            Outcome out;
            out.data = {{"track", id->str()}, {"frozen", false}};
            out.text = [track = *id](const Project&) { return "unfroze " + track.str(); };
            return out;
        });
    };
    registry.add(std::move(thaw));
}

}  // namespace bitlody::cmd
