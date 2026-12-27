// Audio joins can take seconds. Render a clean track without inserts, encode a new media file on a
// worker and only then publish one undoable edit. No document group is held open across callbacks.
#include "api/commands/Commands.h"
#include "api/commands/support/ClipEdits.h"
#include "api/commands/support/Rendering.h"

#include <algorithm>
#include <exception>
#include <memory>
#include <utility>

namespace bitlody::cmd {

namespace {

struct PendingWave {
    juce::File file;
    Result<void> written;
    bool settled = false;
    ~PendingWave() { if (!settled) file.deleteFile(); }
};

Error changedDuringJoin() {
    return nothingChanged(makeError("conflict", "The song changed while joining audio.", "Select the clips and try again."));
}

void joinAudio(CommandContext& context, const Args& args, const MemoryPtr& memory, const CommandDone& done) {
    if (context.isProposal()) return done(nothingChanged(makeError("not_allowed", "Join audio on the open song.")));
    if (context.doc.inGroup() || context.session.engine().transport().recording)
        return done(nothingChanged(makeError("busy", "Finish the current edit or recording before joining audio.")));
    const auto snapshot = context.doc.snapshot();
    Project copy = *snapshot;
    Warnings warnings;
    EditScope scope{context, copy, warnings, true};
    const auto ids = scope.clips(args);
    if (!ids) return done(nothingChanged(ids.error()));
    const auto plan = edit::planAudioJoin(*snapshot, *ids, args.number("crossfade_ms", 8.0), args.boolean("keep_cut"));
    if (!plan) return done(nothingChanged(plan.error()));
    const auto actor = context.actor;
    if (actor.isAi() && snapshot->findTrack(plan->track)->locked) return done(nothingChanged(makeError("locked", "The audio track is locked.")));
    Session& session = context.session;
    auto request = rangeRequest(plan->dry, {plan->start, plan->end}, false);
    for (const auto& part : plan->dry->tracks.front()->clips)
        request.sampleRate = std::clamp(snapshot->findMedia(part->audio.media)->sampleRate, request.sampleRate, 192000.0);
    const TempoMap tempo(*snapshot);
    const double seconds = tempo.ticksToSeconds(static_cast<double>(plan->end)) - tempo.ticksToSeconds(static_cast<double>(plan->start));
    const auto space = session.engine().media().folder().getBytesFreeOnVolume();
    if (space > 0 && seconds * request.sampleRate * 8.0 + 4096.0 > static_cast<double>(space))
        return done(nothingChanged(makeError("write_failed", "There is not enough disk space for the joined audio.")));

    const auto call = currentCall();
    const std::weak_ptr<Memory> weak = memory;
    renderSong(session, std::move(request), {call, 0.0, 0.9, "joining audio"}, [weak, call, &session, snapshot, actor, plan = *plan, done](Result<RenderResult> r) {
        const auto now = weak.lock();
        if (!now) return;
        if (!r) return done(nothingChanged(r.error()));
        if (!r->warnings.empty()) return done(nothingChanged(makeError("unreadable", r->warnings.front())));
        if (session.document().snapshot() != snapshot) return done(changedDuringJoin());
        call->report(0.9, "writing joined audio");
        const auto audio = std::make_shared<AudioData>(std::move(r->mix));
        const auto wave = std::make_shared<PendingWave>();
        wave->file = session.engine().media().beginFile("Joined");
        now->worker().run([wave, audio] {
            try {
                wave->written = writeAudioFile(*audio, wave->file, "wav32");
            } catch (const std::exception& e) {
                wave->written = makeError("write_failed", e.what());
            }
        }, [wave, call, &session, snapshot, actor, plan, done] {
            auto& pool = session.engine().media();
            if (!wave->written || call->cancelled || session.document().snapshot() != snapshot || session.document().inGroup() || session.engine().transport().recording) {
                wave->file.deleteFile();
                (void)pool.endFile(wave->file, {});       // releases the media pool's reservation
                if (!wave->written) return done(nothingChanged(wave->written.error()));
                return done(call->cancelled ? cancelledError() : changedDuringJoin());
            }
            auto media = pool.endFile(wave->file, {});
            if (!media) return done(nothingChanged(media.error()));
            wave->settled = true;
            CommandContext editContext{session, session.document(), actor};
            auto result = runEdit(editContext, session.chinese() ? "拼接音频" : "Join audio", [&](EditScope& s) -> Result<Outcome> {
                const auto made = edit::installAudioJoin(s.song, plan, *media);
                if (!made) return made.error();
                auto out = clipsOutcome(*made);
                out.data["media"] = s.song.findClip(made->front())->audio.media.str();
                out.data["seconds"] = media->seconds();
                return out;
            });
            if (!result) pool.fileOf(*media).deleteFile();
            done(std::move(result));
        });
    });
}

}  // namespace

void addAudioJoinCommand(CommandRegistry& registry, const MemoryPtr& memory) {
    Command c;
    c.name = "audio_join";
    c.title = "Join audio clips";
    c.titleZh = "拼接音频";
    c.kind = CommandKind::edit;
    c.palette = true;
    c.description = "Join selected audio clips from one track into a new WAV, including clip effects but before track processing. "
                    "Touching takes overlap by crossfade_ms (default 8 ms, 0 for no overlap), shortening the result. "
                    "keep_cut retains two editable clips with the cut in the middle of their crossfade. The original files stay in the project. Open song only.";
    c.params = {untyped("clip", "Audio clip ids or names. Default: selected clips"),
                optional("crossfade_ms", schema::number("Equal-power overlap, shortened to fit each boundary", 0, 5000)),
                optional("keep_cut", schema::boolean("Two touching takes only. Keep both clip ids."))};
    c.runAsync = [memory](CommandContext& context, const Args& args, CommandDone done) { joinAudio(context, args, memory, done); };
    registry.add(std::move(c));
}

}  // namespace bitlody::cmd
