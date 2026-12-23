#include "ui/stepgrid/StepModel.h"

#include "engine/Engine.h"
#include "engine/graph/SongTime.h"
#include "ui/SongWatch.h"

namespace bitlody::ui::stepgrid {

namespace {
constexpr float kNarrowest = 17.0f, kWidest = 54.0f;            // cells; below the page is cut, above the rest stays empty
constexpr double kShortHit = 0.14;                              // seconds

bool isSame(const Note& a, const Note& b) noexcept {
    return a.id == b.id && a.pitch == b.pitch && a.velocity == b.velocity && a.chance == b.chance && a.muted == b.muted && a.start == b.start && a.length == b.length;
}

// Changes of the grid touch nothing but notes.
bool isSame(const MidiContent& a, const MidiContent& b) noexcept {
    return a.notes.size() == b.notes.size() && std::equal(a.notes.begin(), a.notes.end(), b.notes.begin(), [](const Note& x, const Note& y) { return isSame(x, y); });
}

}  // namespace

// --------------------------------------------------------------------------------------------- pager
void StepPager::lay(int columns, int columnsPerBar, float width, int zoom) noexcept {
    columns_ = std::max(0, columns);
    const int bar = std::max(1, columnsPerBar), room = std::max(1, static_cast<int>(width / kNarrowest));
    // The next smaller page: 8, 4, 2 or 1 bars, then halves of a bar.
    const auto smaller = [bar](int n) {
        if (n <= bar) return n > 4 && n % 2 == 0 ? n / 2 : n;
        int p = bar;
        while (p * 2 < n) p *= 2;
        return p;
    };
    perPage_ = std::max(1, columns_);
    while (perPage_ > room && smaller(perPage_) < perPage_) perPage_ = smaller(perPage_);
    for (int i = 0; i < zoom; ++i) perPage_ = smaller(perPage_);
    cell_ = pages() > 1 ? width / static_cast<float>(perPage_) : std::min(kWidest, width / static_cast<float>(perPage_));
    const int page = std::clamp(page_, 0, pages() - 1);
    if (page != page_ || !shift_.moving()) go(page, false);
    else shift_.set(static_cast<float>(page * perPage_));
}

void StepPager::go(int page, bool smooth) noexcept {
    page_ = std::clamp(page, 0, pages() - 1);
    const auto to = static_cast<float>(page_ * perPage_);
    if (smooth) shift_.set(to);
    else shift_.snap(to);
}

int StepPager::columnAt(float x) const noexcept { return static_cast<int>(std::floor(static_cast<double>(x / cell_) + shift_.value())); }

int StepPager::last() const noexcept { return std::min(columns_ - 1, static_cast<int>(std::ceil(shift_.value())) + perPage_ - 1); }

// --------------------------------------------------------------------------------------------- model
StepModel::StepModel(UiContext& context) : ui(context) {
    proposal_ = ui.watch->proposalChanged.connect([this] {
        rows_.rows.clear();                                     // rows that were only there for the last one go
        stale_ = true;
        ui.requestFrame();
    });
    editorChanged_ = ui.editor().changed.connect([this] { ui.requestFrame(); });
}

StepModel::~StepModel() {
    release();
    for (const auto& s : sounding_) stop(s);
}

// The clip that the user works on. As long as none was opened: what the selected track plays at the playhead.
void StepModel::choose() {
    const Project& p = ui.project();
    const auto& e = ui.editor();
    const Track* owner = nullptr;
    if (const Clip* c = p.findClip(e.clip, &owner)) {
        wanted_ = c->id;
        automatic_ = false;
        return;
    }
    const Track* t = p.findTrack(e.track);
    if (automatic_ && p.findClip(wanted_, &owner) && owner == t) return;        // stays with its first choice
    wanted_ = {};
    automatic_ = false;
    if (!t || t->type != TrackType::instrument) return;
    const double now = ui.engine().transport().tick;
    for (const auto& c : t->clips) {
        if (wanted_ && static_cast<double>(c->start) > now) break;
        wanted_ = c->id;
        automatic_ = true;
    }
}

void StepModel::refresh() {
    if (read()) ++changes_;
}

// True when something is different from before.
bool StepModel::read() {
    const auto& e = ui.editor();
    const bool other = !song_ || ui.doc().revision() != revision_;
    if (other || e.clip != editorClip_ || e.track != editorTrack_) choose();
    const bool selection = e.notes != selection_;
    if (selection) readSelection();
    if (!other && !stale_ && wanted_ == shown_ && e.track == editorTrack_ && e.clip == editorClip_ && chinese_ == ui.chinese) return selection;

    editorClip_ = e.clip;
    editorTrack_ = e.track;
    revision_ = ui.doc().revision();
    chinese_ = ui.chinese;
    stale_ = false;
    song_ = ui.doc().snapshot();
    const bool otherClip = wanted_ != shown_;
    shown_ = wanted_;
    track_ = nullptr;
    clip_ = song_->findClip(shown_, &track_);
    if (clip_ && clip_->type == ClipType::midi) {
        content_ = Content::pattern;
        readClip(otherClip);
        return true;
    }
    content_ = clip_ ? Content::audio : Content::nothing;
    clip_ = nullptr;
    if (!track_) {
        track_ = song_->findTrack(e.track);
        if (track_ && track_->type == TrackType::instrument) content_ = Content::emptyTrack;
    }
    table_.clear();
    rows_ = {};
    ++rowsRevision_;
    return true;
}

void StepModel::readClip(bool otherClip) {
    if (otherClip) {
        const auto chosen = sizes_.find(shown_);
        size_ = chosen != sizes_.end() ? &stepSize(chosen->second) : &bestStepSize(*clip_);
        mutedRows_.reset();
        solo_.reset();
    }
    RowOptions options;
    options.usedOnly = usedOnly_;
    options.chinese = ui.chinese;
    options.before = otherClip || rows_.rows.empty() ? nullptr : &rows_;
    if (const NoteChanges* proposed = ui.watch->proposedNotes(shown_)) {
        for (const auto& n : proposed->added) options.also.push_back(n.pitch);
        for (const auto& [was, will] : proposed->changed) options.also.push_back(will.pitch);
    }
    StepRows rows = readRows(*song_, *track_, *clip_, options);
    const int pitch = row >= 0 && row < rows_.count() ? rows_[row].pitch : -1;
    if (rows.rows != rows_.rows || rows.device != rows_.device || rows.kind != rows_.kind) ++rowsRevision_;
    rows_ = std::move(rows);
    // The same pitch stays selected when rows come and go; a new clip begins with its first row in use.
    if (const int same = rows_.find(pitch); same >= 0 && !otherClip) row = same;
    layout_ = layoutOf(*clip_, size_->ticks);
    table_.build(*clip_, layout_, rows_.rowOfPitch, rows_.count());
    if (otherClip) {
        row = 0;
        while (row < rows_.count() - 1 && table_.row(row).empty()) ++row;
        if (rows_.count() > 0 && table_.row(row).empty()) row = 0;
    }
    row = std::clamp(row, 0, std::max(0, rows_.count() - 1));

    const TempoMap tempo(*song_);
    const bool loops = clip_->loop && clip_->loopLength > 0;
    const Tick begin = loops ? clip_->start - clip_->offset : clip_->start;
    const Meter meter = tempo.meterAt(std::max<Tick>(0, begin));
    bar_ = std::max<Tick>(1, tempo.barLengthAt(std::max<Tick>(0, begin)));
    beat_ = kTicksPerBeat * 4 / std::max(1, meter.den);
    if (meter.den >= 8 && meter.num % 3 == 0) beat_ *= 3;       // 6/8 is counted in two
    start_ = begin - tempo.barStart(tempo.barIndexAt(std::max<Tick>(0, begin)));
    perBar_ = static_cast<int>(std::max<Tick>(1, bar_ / layout_.step));

    // Undo may have taken a solo back, or somebody else changed the notes.
    soloRow_ = -1;
    if (solo_) {
        const int only = rows_.find(*solo_);
        bool holds = only >= 0;
        for (int i = 0; i < rows_.count() && holds; ++i) holds = i == only ? !table_.isMuted(i) : table_.row(i).empty() || table_.isMuted(i);
        if (holds) soloRow_ = only;
        else solo_.reset();
    }
}

void StepModel::readSelection() {
    selection_ = ui.editor().notes;
    selected_.clear();
    for (const auto id : selection_) selected_.push_back(id.value);
    std::sort(selected_.begin(), selected_.end());
}

Tick StepModel::fromBar(int column) const noexcept { return start_ + layout_.step * column; }
bool StepModel::isOffBeat(int column) const noexcept { return (floorMod(fromBar(column), bar_) / beat_) % 2 == 1; }
bool StepModel::startsBar(int column) const noexcept { return floorMod(fromBar(column), bar_) < layout_.step; }
bool StepModel::startsBeat(int column) const noexcept { return floorMod(floorMod(fromBar(column), bar_), beat_) < layout_.step; }

void StepModel::setUsedOnly(bool on) {
    if (on == usedOnly_) return;
    usedOnly_ = on;
    rows_.rows.clear();                                         // begin again, without the rows that were kept
    stale_ = true;
    ui.requestFrame();
}

bool StepModel::isAutomaticSize() const { return sizes_.find(shown_) == sizes_.end(); }

void StepModel::setSize(std::string_view id) {
    if (!clip_) return;
    if (id.empty()) sizes_.erase(shown_);
    else sizes_[shown_] = std::string(id);
    size_ = id.empty() ? &bestStepSize(*clip_) : &stepSize(id);
    stale_ = true;
    ui.requestFrame();
}

// ----------------------------------------------------------------------------------------- selection
bool StepModel::isSelected(const Step& step) const noexcept {
    return !selected_.empty() && clip_ && std::binary_search(selected_.begin(), selected_.end(), clip_->midi->notes[step.note].id.value);
}

void StepModel::select(std::vector<NoteId> notes) {
    auto& e = ui.editor();
    if (e.notes == notes) return;
    e.notes = std::move(notes);
    if (clip_ && !e.notes.empty()) e.clip = clip_->id;
    e.notify();
}

void StepModel::addNotesOf(const Step& step, std::vector<NoteId>& to) const {
    table_.visitNotes(step, layout_, [&](const Note& n) { to.push_back(n.id); });
}

void StepModel::openClip(ClipId id) {
    auto& e = ui.editor();
    const Track* owner = nullptr;
    if (!ui.project().findClip(id, &owner)) return;
    e.clip = id;
    e.track = owner->id;
    e.tracks.clear();
    e.notes.clear();
    e.notify();
}

// ---------------------------------------------------------------------------------------------- mute
bool StepModel::isRowMuted(int index) const {
    if (index < 0 || index >= rows_.count()) return false;
    return table_.row(index).empty() ? mutedRows_.test(static_cast<std::size_t>(rows_[index].pitch)) : table_.isMuted(index);
}

void StepModel::setRowMuted(int index, bool muted) {
    if (index < 0 || index >= rows_.count()) return;
    const int pitch = rows_[index].pitch;
    mutedRows_.set(static_cast<std::size_t>(pitch), muted);
    if (!table_.row(index).empty()) editNow(muted ? ui.tr("Mute row", "静音一行") : ui.tr("Unmute row", "取消静音一行"), [&](MidiContent& m) { return steps::setRowMuted(m, pitch, muted); });
    ui.requestFrame();
}

void StepModel::toggleSolo(int index) {
    if (index < 0 || index >= rows_.count() || !clip_) return;
    const int pitch = rows_[index].pitch;
    if (isSolo(index)) {
        solo_.reset();
        mutedRows_ = mutedRowsBefore_;
        editNow(ui.tr("End solo", "取消独奏"), [&](MidiContent& m) -> Result<void> {
            for (auto& n : m.notes) n.muted = std::binary_search(mutedBefore_.begin(), mutedBefore_.end(), n.id.value);
            return {};
        });
        return;
    }
    if (!solo_) {
        mutedRowsBefore_ = mutedRows_;
        mutedBefore_.clear();
        for (const auto& n : clip_->midi->notes)
            if (n.muted) mutedBefore_.push_back(n.id.value);
        std::sort(mutedBefore_.begin(), mutedBefore_.end());
    }
    solo_ = pitch;
    mutedRows_.set();
    mutedRows_.reset(static_cast<std::size_t>(pitch));
    stale_ = true;                                              // also when there is no note to change
    editNow(ui.tr("Solo row", "独奏一行"), [&](MidiContent& m) -> Result<void> {
        for (auto& n : m.notes) n.muted = n.pitch != pitch;
        return {};
    });
    ui.requestFrame();
}

// ------------------------------------------------------------------------------------------- changes
// What the clip would be; nothing when the change fails or leaves it as it is.
std::optional<MidiContent> StepModel::changed(const Change& fn) const {
    if (!clip_) return std::nullopt;
    MidiContent next = clip_->midi.get();
    if (!fn(next) || isSame(next, clip_->midi.get())) return std::nullopt;
    return next;
}

// A clip that was only suggested so far is the one that is worked on from now on.
void StepModel::adoptClip() {
    auto& e = ui.editor();
    if (e.clip == clip_->id) return;
    e.clip = clip_->id;
    e.notes.clear();
    e.notify();
}

void StepModel::edit(const std::string& label, const Change& fn) {
    auto next = changed(fn);
    if (!next) return;
    adoptClip();
    (void)gesture.edit(label, [&, id = clip_->id](Project& p) { return edit::setMidiContent(p, id, std::move(*next)); }).ok();
    refresh();                                                  // the next movement of the mouse counts on it
}

void StepModel::editNow(const std::string& label, const Change& fn) {
    edit(label, fn);
    gesture.end();
}

void StepModel::editMerged(const std::string& label, const std::string& key, const Change& fn) {
    auto next = changed(fn);
    if (!next) return;
    adoptClip();
    ui.edit(label, key, [&, id = clip_->id](Project& p) { (void)edit::setMidiContent(p, id, std::move(*next)).ok(); });
    refresh();
}

steps::NewStep StepModel::newStep(int index) const { return {std::clamp(ui.editor().lastVelocity, 1, 127), isRowMuted(index)}; }

// --------------------------------------------------------------------------------------------- sound
void StepModel::stop(const Sounding& note) { ui.engine().auditionNote(note.track, note.pitch, 0, false); }

void StepModel::audition(int index, int velocity) {
    if (!track_ || index < 0 || index >= rows_.count() || !ui.editor().auditionNotes) return;
    const Sounding note{track_->id, rows_[index].pitch, ui.now + kShortHit};
    for (auto it = sounding_.begin(); it != sounding_.end();) {
        if (it->pitch == note.pitch && it->track == note.track) {
            stop(*it);
            it = sounding_.erase(it);
        } else {
            ++it;
        }
    }
    ui.engine().auditionNote(note.track, note.pitch, std::clamp(velocity, 1, 127), true);
    sounding_.push_back(note);
    ui.requestFrame();
}

void StepModel::hold(int index, int velocity) {
    release();
    if (!track_ || index < 0 || index >= rows_.count()) return;
    held_ = Sounding{track_->id, rows_[index].pitch, 0.0};
    ui.engine().auditionNote(held_->track, held_->pitch, std::clamp(velocity, 1, 127), true);
}

void StepModel::release() {
    if (const auto note = std::exchange(held_, std::nullopt)) stop(*note);
}

void StepModel::tickAudition() {
    for (auto it = sounding_.begin(); it != sounding_.end();) {
        if (ui.now < it->until) {
            ++it;
            continue;
        }
        stop(*it);
        it = sounding_.erase(it);
    }
    if (!sounding_.empty()) ui.requestFrame();
}

float StepModel::levelOf(int index) const {
    if (index < 0 || index >= rows_.count() || rows_.kind != StepRows::Kind::drumMachine) return 0.0f;
    const int pad = rows_[index].pad;
    const auto visuals = pad >= 0 && pad < 16 ? ui.engine().visuals(rows_.device) : nullptr;
    return visuals ? std::clamp(visuals->values[static_cast<std::size_t>(pad)].load(std::memory_order_relaxed), 0.0f, 1.0f) : 0.0f;
}

std::optional<double> StepModel::playing() const {
    if (!clip_ || !track_) return std::nullopt;
    const auto t = ui.engine().transport();
    if (!t.playing || t.countIn > 0) return std::nullopt;
    const double tick = engine::unswungTick(t.tick, song_->swing);      // the light walks over the steps as they are written
    const auto columnIn = [&](const Clip& c) -> std::optional<double> {
        const auto at = contentAt(c, tick);
        if (!at) return std::nullopt;
        const double column = (*at - static_cast<double>(layout_.origin)) / static_cast<double>(layout_.step);
        return column >= 0.0 && column < layout_.columns() ? std::optional<double>(column) : std::nullopt;
    };
    if (const auto at = columnIn(*clip_)) return at;
    if (clip_->linkGroup != 0)                                  // the same pattern at another place of the song
        for (const auto& c : track_->clips)
            if (c->linkGroup == clip_->linkGroup)
                if (const auto at = columnIn(*c)) return at;
    return std::nullopt;
}

bool StepModel::isAudible() const { return clip_ && track_ && !clip_->muted && !track_->mute && (track_->solo || !song_->anySolo()); }

}  // namespace bitlody::ui::stepgrid
