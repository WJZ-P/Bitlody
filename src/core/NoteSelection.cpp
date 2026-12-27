#include "core/NoteSelection.h"

#include "core/Edit.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <unordered_set>
#include <utility>

namespace bitlody::edit {

SelectionChange SelectionPlan::constrained(SelectionChange change) const noexcept {
    change.ticks = std::clamp(change.ticks, left, right);
    change.semitones = std::clamp(change.semitones, down, up);
    return change;
}

namespace {

Error lockedVoice(const Track& track) {
    return makeError("locked", "Track " + track.id.str() + " " + track.name + " is locked. The selection or a linked copy belongs to it.",
                     "Unlock the track or unlink the copy first.");
}

// Each participating clip may show a different window onto the same content. Intersect the
// allowed movements, so pitch intervals and timing are preserved even at the first/last key.
void limitShift(SelectionPlan& plan, const Clip& clip, const Note& n) {
    Tick first = clip.offset, end = clip.offset + clip.length;
    if (clip.loop && clip.loopLength > 0) {
        first = 0;
        end = clip.loopLength;
        if (clip.length < clip.loopLength) {
            const Tick offset = floorMod(clip.offset, clip.loopLength);
            if (n.start >= offset) {
                first = offset;
                end = std::min(end, offset + clip.length);
            } else {
                end = std::max<Tick>(0, offset + clip.length - clip.loopLength);
            }
        }
    }
    plan.left = std::max(plan.left, std::min<Tick>(0, first - n.start));
    plan.right = std::min(plan.right, std::max<Tick>(0, end - 1 - n.start));
    plan.down = std::max(plan.down, -static_cast<int>(n.pitch));
    plan.up = std::min(plan.up, 127 - n.pitch);
}

}  // namespace

Result<SelectionPlan> planNoteSelection(const Project& song, const NotesByClip& selection) {
    if (selection.empty()) return makeError("missing_target", "No notes are selected.", "Select notes or give notes_by_clip.");
    SelectionPlan plan;
    plan.left = -kMaxPosition;
    plan.right = kMaxPosition;
    plan.down = -127;
    plan.up = 127;
    std::map<std::uint32_t, ClipId> groups;
    for (const auto& [id, notes] : selection) {
        if (notes.empty()) return makeError("missing_target", "No notes specified for " + id.str() + ".");
        const Track* owner = nullptr;
        const auto found = requireClip(song, id, &owner);
        if (!found) return found.error();
        const Clip& clip = **found;
        if (clip.type != ClipType::midi) return makeError("wrong_type", "Clip " + id.str() + " has no MIDI notes.");
        if (owner->locked) return lockedVoice(*owner);
        const ClipId target = clip.linkGroup ? groups.emplace(clip.linkGroup, id).first->second : id;
        auto& picked = plan.targets[target];
        std::unordered_set<NoteId> wanted(notes.begin(), notes.end());
        for (const auto& n : clip.midi->notes) {
            if (!wanted.erase(n.id)) continue;
            limitShift(plan, clip, n);
            picked.push_back(n.id);
        }
        if (!wanted.empty()) return makeError("not_found", "Note " + std::min_element(wanted.begin(), wanted.end())->str() + " is no longer in clip " + id.str() + ".", "Read the selection again.");
    }
    // A linked copy outside the current view would change too.
    if (!groups.empty())
        for (const auto& track : song.tracks)
            if (track->locked)
                for (const auto& clip : track->clips)
                    if (groups.contains(clip->linkGroup)) return lockedVoice(*track);

    for (auto& [id, notes] : plan.targets) {
        std::sort(notes.begin(), notes.end());
        notes.erase(std::unique(notes.begin(), notes.end()), notes.end());
    }
    return plan;
}

Result<SelectionChange> editNoteSelection(Project& song, const NotesByClip& selection, SelectionChange change) {
    const auto plan = planNoteSelection(song, selection);
    if (!plan) return plan.error();
    change = plan->constrained(change);
    // A failure in a later target must leave even direct callers with the original project.
    Project next = song;
    for (const auto& [id, notes] : plan->targets) {
        const auto changed = editNotes(next, id, [&](MidiContent& content) -> Result<void> {
            if (change.erase) return removeNotes(content, notes);
            if (change.ticks || change.semitones) {
                const auto shifted = moveNotes(content, notes, {change.ticks, change.semitones});
                if (!shifted) return shifted.error();
            }
            if (change.velocity) return setVelocity(content, notes, change.velocity);
            if (change.velocityDelta) return scaleVelocity(content, notes, 1.0, change.velocityDelta);
            return {};
        });
        if (!changed) return changed.error();
    }
    song = std::move(next);
    return change;
}

}  // namespace bitlody::edit
