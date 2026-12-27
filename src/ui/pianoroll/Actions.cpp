#include "ui/pianoroll/Actions.h"

#include "core/Edit.h"
#include "ui/Overlay.h"
#include "ui/pianoroll/Chords.h"
#include "ui/pianoroll/Gestures.h"
#include "ui/pianoroll/Stroke.h"
#include "ui/song/DragItems.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <cstdint>
#include <sstream>
#include <string>
#include <utility>

namespace bitlody::ui::roll {

namespace {

// Lets the first notes of the selection be heard for a moment, after a step with the keys.
void hearSelection(Roll& roll) {
    Audition::Notes notes;
    Tick start = -1;
    for (const auto& n : roll.notes()) {
        if (!roll.isSelected(n.id)) continue;
        if (start < 0) start = n.start;
        if (n.start != start || notes.size() >= 8) break;
        notes.emplace_back(n.pitch, n.velocity);
    }
    if (!notes.empty()) roll.hear(notes, 0.22);
}

void refuse(Roll& roll, const char* en, const char* zh) {
    if (roll.ui.overlay != nullptr) roll.ui.overlay->toast(roll.ui.tr(en, zh));
}

}  // namespace

Json onNotes(const Roll& roll, Json params) {
    if (roll.selection().empty()) params["clip"] = roll.clipId().str();
    return params;
}

SongRange selectedRange(const Roll& roll) {
    SongRange range;
    if (!roll.hasSelection()) return range;
    const Tick centre = static_cast<Tick>(roll.time.targetStart() + roll.time.length() / roll.time.targetScale() * 0.5);
    bool any = false;
    const auto include = [&](const Clip& clip, const ClipFrame& f) {
        for (const auto& n : clip.midi->notes) {
            if (!roll.isSelected(clip.id, n.id)) continue;
            int pass = f.passAt(centre);
            if (f.loops && f.toSong(n.start, pass) < f.start && pass + 1 < f.passes()) ++pass;
            if (f.loops && f.toSong(n.start, pass) >= f.end && pass > 0) --pass;
            const Tick base = f.base(pass);
            range.start = any ? std::min(range.start, base + n.start) : base + n.start;
            range.end = any ? std::max(range.end, base + n.end()) : base + n.end();
            range.low = std::min<int>(range.low, n.pitch);
            range.high = std::max<int>(range.high, n.pitch);
            any = true;
        }
    };
    if (roll.jointSelection()) {
        for (const auto& part : roll.participants()) include(*part.clip, part.frame);
    } else if (roll.clip()) include(*roll.clip(), roll.frame());
    return range;
}

// --------------------------------------------------------------------------------------- clipboard
void copyNotes(Roll& roll) {
    if (!roll.selection().empty()) roll.ui.run("edit_copy", {{"what", "notes"}});
}

void cutSelected(Roll& roll) {
    if (!roll.selection().empty()) roll.ui.run("edit_cut", {{"what", "notes"}});
}

void pasteNotes(Roll& roll, bool inPlace) {
    if (roll.clip() == nullptr) return;
    Json params = {{"what", "notes"}};
    const Tick playhead = static_cast<Tick>(roll.ui.engine().transport().tick);
    if (inPlace) {
        params["in_place"] = true;
    } else if (!roll.frame().heardAt(playhead)) {       // to where the user is looking
        const Tick seen = std::max(roll.frame().start, static_cast<Tick>(std::ceil(roll.time.targetStart())));
        params["at"] = barBeat(roll.song(), std::max(roll.frame().start, roll.grid.nearest(roll.tempo(), seen)));
    }
    if (roll.ui.run("edit_paste", std::move(params))) roll.revealNotes(roll.selection());
}

void duplicateNotes(Roll& roll) {
    if (roll.selection().empty()) return;
    if (roll.ui.run("edit_duplicate", {{"what", "notes"}})) roll.revealNotes(roll.selection());
}

void deleteNotes(Roll& roll) {
    if (roll.multiClip() && roll.hasSelection()) {
        roll.ui.run("notes_edit_selection", {{"delete", true}});
        return;
    }
    if (!roll.selection().empty()) roll.ui.run("edit_delete", {{"what", "notes"}});
}

// --------------------------------------------------------------------------------------- selection
void selectAll(Roll& roll) {
    if (roll.multiClip()) {
        NotesByClip selection;
        for (const auto& part : roll.participants()) {
            const auto& f = part.frame;
            for (const auto& n : part.clip->midi->notes) {
                // Test one candidate pass per source note, even for very long loops.
                if (f.loops && n.start >= f.span) continue;
                const int pass = f.loops && f.origin + n.start < f.start ? 1 : 0;
                if (f.heardAt(f.toSong(n.start, pass))) selection[part.clip->id].push_back(n.id);
            }
        }
        roll.selectOwned(std::move(selection));
        return;
    }
    std::vector<NoteId> ids;
    for (const auto& n : roll.notes())
        if (n.start >= roll.frame().firstContent() && n.start < roll.frame().lastContent()) ids.push_back(n.id);
    roll.select(std::move(ids));
}

void invertSelection(Roll& roll) {
    std::vector<NoteId> ids;
    for (const auto& n : roll.notes())
        if (n.start >= roll.frame().firstContent() && n.start < roll.frame().lastContent() && !roll.isSelected(n.id)) ids.push_back(n.id);
    roll.select(std::move(ids));
}

void selectSamePitch(Roll& roll) {
    std::bitset<128> pitches;
    for (const auto& n : roll.selectedNotes()) pitches.set(n.pitch);
    std::vector<NoteId> ids;
    for (const auto& n : roll.notes())
        if (pitches[n.pitch]) ids.push_back(n.id);
    roll.select(std::move(ids));
}

void selectMuted(Roll& roll) {
    std::vector<NoteId> ids;
    for (const auto& n : roll.notes())
        if (n.muted) ids.push_back(n.id);
    roll.select(std::move(ids));
}

void stepSelection(Roll& roll, int way, bool extend) {
    const auto& notes = roll.notes();
    if (notes.empty()) return;
    const Note* next = nullptr;
    if (roll.selection().empty()) {                     // the first one that can be seen
        const double from = roll.time.targetStart(), to = roll.time.targetEnd();
        for (const auto& n : notes) {
            const double at = static_cast<double>(roll.frame().toSong(n.start, roll.frame().passAt(static_cast<Tick>(from))));
            if (at < from || at >= to) continue;
            next = &n;
            if (way > 0) break;
        }
        if (next == nullptr) next = way > 0 ? &notes.front() : &notes.back();
    } else {
        for (std::size_t i = 0; i < notes.size(); ++i) {
            const std::size_t k = way > 0 ? notes.size() - 1 - i : i;       // the outermost selected one on that side
            if (!roll.isSelected(notes[k].id)) continue;
            if (way > 0 ? k + 1 < notes.size() : k > 0) next = &notes[way > 0 ? k + 1 : k - 1];
            else if (!extend) next = &notes[k];
            break;
        }
    }
    if (next == nullptr) return;
    const NoteId id = next->id;
    const Audition::Notes sound = {{next->pitch, next->velocity}};
    std::vector<NoteId> ids = extend ? roll.selection() : std::vector<NoteId>{};
    ids.push_back(id);
    roll.select(std::move(ids));
    roll.revealNotes({id});
    roll.hear(sound, 0.22);
}

// ----------------------------------------------------------------------------------------- changes
void transposeNotes(Roll& roll, int semitones) {
    if (roll.multiClip() && roll.hasSelection()) {
        if (roll.ui.run("notes_edit_selection", {{"semitones", semitones}})) hearSelection(roll);
        return;
    }
    if (roll.clip() == nullptr || roll.notes().empty()) return;
    const bool octave = semitones % 12 == 0;
    if (roll.ui.run("notes_transpose", onNotes(roll, {{roll.keepsScale() && !octave ? "steps" : "semitones", semitones}}))) {
        if (!roll.selection().empty()) roll.revealNotes(roll.selection());
        hearSelection(roll);
    }
}

void nudgeNotes(Roll& roll, double steps) {
    if (roll.multiClip() && roll.hasSelection()) {
        roll.ui.run("notes_edit_selection", {{"beats", ticksToBeats(roll.grid.step()) * steps}});
        return;
    }
    if (roll.selection().empty()) return;
    const ClipFrame& f = roll.frame();
    Tick by = std::llround(steps * static_cast<double>(roll.grid.step()));
    Tick first = edit::kMaxPosition, last = 0;
    for (const auto& n : roll.selectedNotes()) {
        first = std::min(first, n.start);
        last = std::max(last, n.start);
    }
    by = std::max(by, std::min<Tick>(0, f.firstContent() - first));
    if (f.loops) by = std::min(by, std::max<Tick>(0, f.span - 1 - last));
    if (by == 0) return;
    Stroke stroke(roll, roll.ui.tr("Move notes", "移动音符"), Stroke::Kind::once);
    stroke.apply([&](MidiContent& m) {
        (void)edit::moveNotes(m, roll.selection(), {by, 0});
        return roll.selection();
    });
    stroke.commit();
    roll.revealNotes(roll.selection());
}

void rotateNotes(Roll& roll, int way) {
    if (roll.clip() == nullptr || roll.notes().empty()) return;
    // The selected notes turn within the bars they are in, all notes within the clip.
    const ClipFrame& f = roll.frame();
    Tick from = f.firstContent(), to = f.lastContent();
    if (const SongRange r = selectedRange(roll); !r.empty()) {
        const TempoMap& tempo = roll.tempo();
        const Tick base = f.base(f.passAt(r.start));
        from = std::max(from, tempo.barStart(tempo.barIndexAt(r.start)) - base);
        to = std::min(to, tempo.barStart(tempo.barIndexAt(r.end - 1) + 1) - base);
    }
    const Tick span = to - from, by = way * roll.grid.step();
    if (span <= 0) return;
    Stroke stroke(roll, roll.ui.tr("Rotate notes", "循环移动音符"), Stroke::Kind::once);
    stroke.apply([&](MidiContent& m) {
        std::vector<NoteId> moved;
        for (auto& n : m.notes) {
            if (n.start < from || n.start >= to || (!roll.selection().empty() && !roll.isSelected(n.id))) continue;
            n.start = from + floorMod(n.start - from + by, span);
            moved.push_back(n.id);
        }
        return moved;
    });
    stroke.commit();
}

void changeVelocity(Roll& roll, int by) {
    if (roll.multiClip() && roll.hasSelection()) {
        if (roll.ui.run("notes_edit_selection", {{"velocity_delta", by}})) hearSelection(roll);
        return;
    }
    if (roll.clip() == nullptr || roll.notes().empty()) return;
    if (roll.ui.run("notes_velocity", onNotes(roll, {{"velocity", (by > 0 ? "+" : "") + std::to_string(by)}}))) hearSelection(roll);
}

void splitAtPlayhead(Roll& roll) {
    const Tick at = static_cast<Tick>(roll.ui.engine().transport().tick);
    if (roll.clip() == nullptr || !roll.frame().heardAt(at)) return refuse(roll, "The playhead is outside of the clip", "播放头不在这个片段里");
    std::vector<std::pair<NoteId, Tick>> cuts;
    const Tick content = roll.frame().toContent(at);
    for (const auto& n : roll.notes())
        if (n.start < content && n.end() > content && (roll.selection().empty() || roll.isSelected(n.id))) cuts.emplace_back(n.id, content);
    Stroke stroke(roll, roll.ui.tr("Split notes", "切开音符"));
    if (cutNotes(roll, stroke, cuts)) stroke.commit();
    else refuse(roll, "No note sounds at the playhead", "播放头处没有音符");
}

void joinNotes(Roll& roll) {
    // Whoever selects two notes and joins them wants one, also when there is a gap in between.
    if (roll.selection().size() > 1) roll.ui.run("notes_glue", {{"gap", 16}});
    else if (roll.clip() != nullptr) roll.ui.run("notes_glue", onNotes(roll));
}

void quantizeNotes(Roll& roll) {
    if (roll.clip() == nullptr || roll.notes().empty()) return;
    const auto& settings = roll.ui.session.settings();
    std::string grid = "1/16";
    for (const auto& v : Grid::kValues)
        if (v.ticks == roll.grid.straight()) grid = v.name;
    if (roll.grid.triplets()) grid += "t";
    roll.ui.run("notes_quantize", onNotes(roll, {{"grid", grid}, {"strength", std::to_string(settings.get<int>("roll.quantize.strength", 100)) + "%"}, {"swing", std::to_string(settings.get<int>("roll.quantize.swing", 0)) + "%"}, {"ends", settings.get<bool>("roll.quantize.ends", false)}}));
}

void removeOverlaps(Roll& roll) {
    if (roll.clip() == nullptr || roll.notes().empty()) return;
    Stroke stroke(roll, roll.ui.tr("Remove overlaps", "去除重叠"), Stroke::Kind::once);
    stroke.apply([&](MidiContent& m) {
        (void)edit::removeOverlaps(m, roll.selection());
        return std::vector<NoteId>{};
    });
    stroke.commit();
}

void insertChord(Roll& roll, const ChordShape& shape) {
    if (roll.clip() == nullptr) return;
    const Key& key = roll.song().key;
    std::vector<Note> roots = roll.selectedNotes();
    if (roots.empty()) {
        const Tick playhead = static_cast<Tick>(roll.ui.engine().transport().tick);
        Note n;
        n.pitch = static_cast<std::uint8_t>(roll.allowed(roll.pitchAt(roll.rows.targetStart() + roll.rows.length() / roll.rows.targetScale() * 0.5)));
        n.velocity = static_cast<std::uint8_t>(std::clamp(roll.ui.editor().lastVelocity, 1, 127));
        n.length = std::max<Tick>(roll.ui.editor().lastLength, kTicksPerBeat);
        n.start = roll.frame().toContent(roll.isFree(static_cast<double>(playhead)) ? roll.grid.nearest(roll.tempo(), playhead) : std::max(roll.frame().start, roll.grid.next(roll.tempo(), static_cast<Tick>(roll.time.targetStart()))));
        roots.push_back(n);
    }
    Stroke stroke(roll, roll.ui.tr("Add chord", "添加和弦"), Stroke::Kind::once);
    std::vector<NoteId> ids;
    stroke.apply([&](MidiContent& m) {
        ids.clear();
        std::size_t fresh = 0;
        for (const auto& root : roots)
            for (const int pitch : chordPitches(shape, root.pitch, key)) {
                Note n = root;
                n.pitch = static_cast<std::uint8_t>(pitch);
                if (root.id && pitch == root.pitch) {   // the selected note itself is part of the chord
                    ids.push_back(n.id);
                    continue;
                }
                n.id = stroke.newId(fresh++);
                ids.push_back(n.id);
                m.notes.push_back(n);
            }
        return ids;
    });
    stroke.commit();
    roll.select(ids);
    roll.revealNotes(ids);
    hearSelection(roll);
}

namespace {
// "I V vi IV" lasts a bar per chord. In a clip that is shorter the chords change faster: "I V | vi IV".
std::string fitted(const std::string& chords, int bars) {
    constexpr int kMostInBar = 4;
    std::vector<std::string> names;
    std::istringstream in(chords);
    for (std::string name; in >> name;) names.push_back(name);
    const int count = static_cast<int>(names.size());
    if (count <= bars || chords.find('|') != std::string::npos) return chords;
    const int each = std::min(kMostInBar, (count + bars - 1) / bars);
    std::string out;
    for (int i = 0; i < std::min(count, each * bars); ++i) {
        if (i > 0) out += i % each == 0 ? " | " : " ";
        out += names[static_cast<std::size_t>(i)];
    }
    return out;
}
}  // namespace

void generate(Roll& roll, Json params) {
    if (roll.clip() == nullptr) return;
    const TempoMap& tempo = roll.tempo();
    const int first = tempo.barIndexAt(roll.frame().start), last = tempo.barIndexAt(std::max(roll.frame().start, roll.frame().end - 1));
    params["track"] = roll.track()->id.str();
    params["bars"] = std::to_string(first + 1) + "-" + std::to_string(last + 1);
    Json now = params;
    if (now.contains("chords")) now["chords"] = fitted(now["chords"].get<std::string>(), last - first + 1);
    if (!roll.ui.run("generate", std::move(now))) return;
    roll.generated = std::move(params);
    if (roll.selection().empty()) roll.showAll(true);
}

bool canGenerateAgain(const Roll& roll) noexcept { return roll.clip() != nullptr && roll.generated.is_object(); }

void generateAgain(Roll& roll) {
    if (!canGenerateAgain(roll)) return;
    Json params = roll.generated;
    params["seed"] = params.value("seed", 1) + 1;
    generate(roll, std::move(params));
}

void loopSelection(Roll& roll) {
    SongRange r = selectedRange(roll);
    if (r.empty() && roll.clip() != nullptr) r = {roll.frame().start, roll.frame().end};
    if (r.empty()) return;
    // On whole grid steps around the notes, so that the loop keeps time.
    const Tick start = roll.grid.down(roll.tempo(), r.start), end = roll.grid.down(roll.tempo(), r.end) == r.end ? r.end : roll.grid.next(roll.tempo(), r.end);
    (void)roll.ui.doc().edit(EditInfo(roll.ui.tr("Set loop", "设置循环"), Actor::user(), {}, false), [&](Project& p) -> Result<void> {
        p.loop = {true, start, std::max(end, start + roll.grid.step())};
        return {};
    });
}

void seekToSelection(Roll& roll) {
    const SongRange r = selectedRange(roll);
    roll.ui.engine().setPosition(r.empty() ? roll.frame().start : r.start);
    roll.ui.requestFrame();
}

}  // namespace bitlody::ui::roll
