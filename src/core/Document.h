#pragma once
// A Document holds the current state of a song and its history. All edits go through edit(), which
// gives the caller a private copy, keeps the old state for undo and tells the listeners.
// Editing and history are message-thread only; snapshot() may be called from any thread except the
// audio thread.
#include "core/Model.h"
#include "core/Result.h"
#include "core/Signal.h"

#include <mutex>

namespace bitlody {

// Who made a change. The UI marks AI edits, and the history can be filtered by actor.
struct Actor {
    enum class Kind { user, ai, system };
    Kind kind = Kind::user;
    std::string name;                 // "Claude", empty for the user

    static Actor user() { return {}; }
    static Actor ai(std::string name) { return {Kind::ai, std::move(name)}; }
    static Actor system() { return {Kind::system, "Bitlody"}; }
    bool isAi() const noexcept { return kind == Kind::ai; }
    friend bool operator==(const Actor& a, const Actor& b) { return a.kind == b.kind && a.name == b.name; }
};

struct EditInfo {
    std::string label;                // shown in the history, e.g. "Move clip"
    Actor actor;
    // Consecutive edits with the same non-empty key become one undo step until endGesture() is called.
    // Use it for drags and knob turns, e.g. "param:d12.cutoff".
    std::string mergeKey;
    // false: session changes (loop range, view state, folding, arming...) that undo must not touch.
    bool undoable = true;

    EditInfo(std::string l, Actor a = Actor::user(), std::string merge = {}, bool undo = true)
        : label(std::move(l)), actor(std::move(a)), mergeKey(std::move(merge)), undoable(undo) {}
};

struct HistoryEntry {
    std::uint64_t id = 0;
    std::string label;
    Actor actor;
    double time = 0.0;                // seconds since the epoch
    ProjectPtr before, after;
    std::string mergeKey;             // empty once sealed
};

struct DocumentChange {
    enum class Kind { edit, undo, redo, load };
    Kind kind = Kind::edit;
    ProjectPtr before, after;
    std::string label;
    Actor actor;
};

class Document {
public:
    Document();
    explicit Document(Project initial);

    ProjectPtr snapshot() const;                       // thread safe
    const Project& project() const { return *current_; }   // message thread
    std::uint64_t revision() const noexcept { return revision_; }   // increases with every change

    // Runs fn on a copy of the project. If fn returns an Error nothing changes and the error is
    // passed on. fn may return void or Result<void>; use editWith to get a value out.
    Result<void> edit(const EditInfo& info, const std::function<Result<void>(Project&)>& fn);

    // Same, for functions returning Result<T>.
    template <class T>
    Result<T> editWith(const EditInfo& info, const std::function<Result<T>(Project&)>& fn) {
        std::optional<T> out;
        auto r = edit(info, [&](Project& p) -> Result<void> {
            auto v = fn(p);
            if (!v) return v.error();
            out = std::move(*v);
            return {};
        });
        if (!r) return r.error();
        return std::move(*out);
    }

    // Between begin and end all edits become a single undo step; cancelGroup() restores the state at
    // the begin. Groups nest; only the outermost one counts.
    void beginGroup(EditInfo info);
    void endGroup();
    void cancelGroup();
    bool inGroup() const noexcept { return groupDepth_ > 0; }
    // The song without what an open group has changed so far: a drag that may still be cancelled, or a proposal
    // that is only being listened to. This is what belongs into files.
    ProjectPtr settled() const { return groupStart_ != nullptr ? groupStart_ : snapshot(); }        // message thread

    void endGesture();                                 // seals the last entry: the next edit starts a new undo step

    bool canUndo() const noexcept { return position_ > 0; }
    bool canRedo() const noexcept { return position_ < history_.size(); }
    bool undo();
    bool redo();
    // Jumps to the state right after history entry `id` (0 = before the first entry).
    bool jumpTo(std::uint64_t id);
    const std::vector<HistoryEntry>& history() const noexcept { return history_; }
    std::size_t historyPosition() const noexcept { return position_; }   // entries [0, position) are applied

    // Replaces everything and clears the history.
    void load(Project p, Actor actor = Actor::user());

    // Session changes (undoable = false) do not count as modifications.
    void markSaved() { endGesture(); savedEntry_ = appliedEntry(); }
    bool isModified() const noexcept { return savedEntry_ != appliedEntry(); }

    Signal<const DocumentChange&> changed;

private:
    void setCurrent(ProjectPtr next, DocumentChange::Kind kind, std::string label, Actor actor);
    void pushHistory(const EditInfo& info, ProjectPtr before, ProjectPtr after);

    mutable std::mutex mutex_;                         // guards current_ for snapshot()
    ProjectPtr current_;
    std::uint64_t savedEntry_ = 0;
    std::uint64_t baseEntry_ = 0;                      // id of the state before history_[0]
    std::uint64_t appliedEntry() const noexcept { return position_ > 0 ? history_[position_ - 1].id : baseEntry_; }
    std::uint64_t revision_ = 1;
    std::vector<HistoryEntry> history_;
    std::size_t position_ = 0;
    std::uint64_t nextEntry_ = 1;
    int groupDepth_ = 0;
    std::optional<EditInfo> groupInfo_;
    ProjectPtr groupStart_;
    static constexpr std::size_t kMaxHistory = 1000;
};

// Copies the fields that undo must leave alone (loop range, view state, arming, folding, heights)
// from one state to another.
void carrySessionState(const Project& from, Project& to);

}  // namespace bitlody
