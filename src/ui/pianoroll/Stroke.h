#pragma once
// One gesture on the notes of the clip, which becomes one undo step.
//
// Every step starts again from the notes as they were at the press, so a drag can go back and forth without leaving
// traces. Only this clip is written: what an AI or a recording changes elsewhere in the meantime stays.
//
//     stroke.apply([&](MidiContent& m) { edit::moveNotes(m, which, by); return which; });      // on every mouse move
//     stroke.commit();                                                                          // on release
//
// Without commit() everything is put back. The clip grows bar by bar with the notes that are put behind its end,
// unless it loops or another clip follows.
#include "core/Document.h"
#include "core/Edit.h"
#include "ui/pianoroll/ClipFrame.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::roll {

class Roll;

class Stroke {
public:
    // drag: the notes follow the hand. once: a single step, such as pasting; the picture shows it as a motion.
    enum class Kind { drag, once };
    Stroke(Roll& roll, std::string label, Kind kind = Kind::drag);
    ~Stroke() { cancel(); }
    Stroke(const Stroke&) = delete;
    Stroke& operator=(const Stroke&) = delete;

    // ---- As it was at the press
    const std::vector<Note>& notes() const noexcept { return clip_->midi->notes; }
    const Note* find(NoteId id) const noexcept;
    const ClipFrame& frame() const noexcept { return frame_; }

    // Changes the notes as they were at the press. Returns those that now lie where the user puts them: the clip grows
    // for them, and they push others of the same pitch aside when the gesture is over.
    using Change = std::function<std::vector<NoteId>(MidiContent&)>;
    bool apply(const Change& change);
    // Only inside of apply(): an id for the n-th new note, the same one in every step.
    NoteId newId(std::size_t n);
    void setLabel(std::string label) { label_ = std::move(label); }

    void commit();
    void cancel();
    void abandon();                     // the clip is gone, or another song was opened: leaves things as they are
    bool isOpen() const noexcept { return open_; }
    bool isApplying() const noexcept { return applying_; }      // the change of the song that is being told right now is its own
    void setKind(Kind kind) noexcept { kind_ = kind; }
    bool followsHand() const noexcept { return kind_ == Kind::drag; }
    void noteForeignChange() noexcept { foreign_ = open_; }     // somebody else changed the song during the gesture

private:
    void close() noexcept;
    Tick lengthFor(const Project& project, const MidiContent& content) const;

    Roll& roll_;
    std::string label_;
    Kind kind_;
    ProjectPtr song_;                   // keeps clip_
    const Clip* clip_;
    ClipId id_;
    ClipFrame frame_;
    std::vector<NoteId> placed_, ids_;
    Project* now_ = nullptr;            // while apply() runs
    bool open_ = false, foreign_ = false, applying_ = false;
};

// On one pitch notes must not overlap: the one behind cuts off the one before, and of two that start together the
// one that was placed stays. Only what the placed notes touch is changed.
void pushAside(MidiContent& content, const std::vector<NoteId>& placed);

}  // namespace bitlody::ui::roll
