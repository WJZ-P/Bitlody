#include "ui/pianoroll/Roll.h"

#include "core/Edit.h"
#include "core/Music.h"
#include "devices/Device.h"
#include "devices/chip/ChipInstruments.h"
#include "engine/graph/Notes.h"

#include <utility>

namespace bitlody::ui::roll {

const std::vector<Note> Roll::kNoNotes;

namespace {

constexpr int kMostBarsAtOnce = 8;              // of a clip that is opened for the first time
constexpr double kWidestTick = 1.6;             // units: a 1/128 note is then 48 wide

// The keys around these notes.
struct PitchRange { int low = 127, high = 0; bool empty() const noexcept { return high < low; } };
PitchRange rangeOf(const std::vector<Note>& notes) {
    PitchRange r;
    for (const auto& n : notes) {
        r.low = std::min(r.low, static_cast<int>(n.pitch));
        r.high = std::max(r.high, static_cast<int>(n.pitch));
    }
    return r;
}

bool prefersFlatNames(const Key& key) {
    // Keys that are written with flats: F, Bb, Eb, Ab, Db major and their relatives.
    const ScaleDef* scale = findScale(key.scale);
    const bool minor = scale != nullptr && scale->steps.size() > 2 && scale->steps[2] == 3;
    const int major = static_cast<int>(floorMod(key.root + (minor ? 3 : 0), 12));
    return major == 5 || major == 10 || major == 3 || major == 8 || major == 1;
}

}  // namespace

bool playsDrums(const Track& track) {
    for (const auto& d : track.devices) {
        const DeviceSpec* spec = d->isPlugin() ? nullptr : findDeviceSpec(d->type);
        if (spec != nullptr && spec->noteNames && !spec->noteNames(*d->state).empty()) return true;
    }
    return false;
}

Roll::Roll(UiContext& context) : ui(context), audition(context), song_(context.doc().snapshot()) {
    scale_ = ui.session.settings().get<bool>("roll.scaleHighlight", true);
    time.setScales(1.0e-4, kWidestTick);
    rows.setContent(0.0, 128.0);
    rows.setScales(kLeastRow, kMostRow);
    rows.place(127.0 - 72.0, kUsualRow, false);
    refresh();
}

bool Roll::refresh() {
    song_ = ui.doc().snapshot();
    tempo_ = TempoMap(*song_);
    const Track* owner = nullptr;
    const Clip* c = song_->findClip(ui.editor().clip, &owner);
    audio_ = c != nullptr && c->type == ClipType::audio;
    track_ = owner;
    clip_ = audio_ ? nullptr : c;
    frame_ = clip_ != nullptr ? ClipFrame(*clip_) : ClipFrame{};
    room_ = edit::kMaxPosition;
    if (clip_ != nullptr)
        for (const auto& other : track_->clips)
            if (other->id != clip_->id && other->start >= frame_.end) room_ = std::min(room_, other->start);
    longest_ = 0;
    for (const auto& n : notes()) longest_ = std::max(longest_, n.length);
    readSelection();
    readNames();

    const bool another = clipId() != placed_;
    if (another) {
        motion.clear();
        hovered = {};
        if (placed_ && !pending_) places_[placed_] = {time.targetStart() - static_cast<double>(placedStart_), time.targetScale(), rows.targetStart(), rows.targetScale()};
        placed_ = clipId();
        pending_ = true;
    }
    placedStart_ = frame_.start;
    const Tick moved = frame_.origin - std::exchange(placedOrigin_, frame_.origin);
    const double along = time.targetStart() + static_cast<double>(moved);      // before the new limits hold it back
    updateLimits();
    if (!another && moved != 0) time.scrollTo(along, false);      // the clip went elsewhere and takes the view along
    if (another && time.length() > 0.0) {
        if (const auto known = places_.find(placed_); known != places_.end()) {
            pending_ = false;
            time.place(static_cast<double>(frame_.start) + known->second.start, known->second.scale, false);
            rows.place(known->second.top, known->second.row, false);
            updateLimits();
        } else {
            fit(false);
        }
    }
    return another;
}

const Note* Roll::find(NoteId id) const noexcept {
    if (!id) return nullptr;
    for (const auto& n : notes())
        if (n.id == id) return &n;
    return nullptr;
}

// ---------------------------------------------------------------------------------------- the part on show
void Roll::setSize(double width, double height) {
    time.setLength(width);
    rows.setLength(height);
    rows.setScales(std::max(static_cast<double>(kLeastRow), std::min(static_cast<double>(kMostRow), height / 128.0)), kMostRow);
    updateLimits();
    if (pending_ && width > 0.0 && height > 0.0) fit(false);
}

void Roll::updateLimits() {
    if (clip_ == nullptr) {
        time.setContent(0.0, static_cast<double>(tempo_.barStart(kMostBarsAtOnce)));
        return;
    }
    const double bars = static_cast<double>(4 * tempo_.barLengthAt(frame_.end)), half = time.length() / time.targetScale() * 0.5;
    const double low = static_cast<double>(std::max<Tick>(0, std::min(frame_.start, frame_.origin)));
    double high = static_cast<double>(frame_.end) + std::max(bars, half);
    if (!frame_.loops)
        for (const auto& n : notes()) high = std::max(high, static_cast<double>(frame_.origin + n.end()));
    time.setContent(low, high);
    time.setScales(std::min(time.length() / std::max(1.0, high - low), 0.02), kWidestTick);
}

void Roll::fit(bool smooth) {
    pending_ = false;
    if (clip_ == nullptr) {
        time.show(0.0, static_cast<double>(tempo_.barStart(4)), smooth);
        return;
    }
    // Eight bars of a long clip: those around the playhead if it is inside.
    int bar = tempo_.barIndexAt(frame_.start);
    const double heard = ui.engine().transport().tick;
    const Tick end = tempo_.barStart(bar + kMostBarsAtOnce);
    if (frame_.end > end && heard >= static_cast<double>(end) && heard < static_cast<double>(frame_.end)) bar += (tempo_.barIndexAt(static_cast<Tick>(heard)) - bar) / kMostBarsAtOnce * kMostBarsAtOnce;
    const Tick from = std::max(frame_.start, tempo_.barStart(bar)), to = std::min(frame_.end, tempo_.barStart(bar + kMostBarsAtOnce));
    time.show(static_cast<double>(from), static_cast<double>(std::max(to, from + kTicksPerBeat)), smooth);
    updateLimits();                             // depend on the zoom

    PitchRange range = rangeOf(notes());
    if (range.empty())                          // what the track plays elsewhere is the best guess
        for (const auto& other : track_->clips) {
            const PitchRange r = rangeOf(other->midi->notes);
            range.low = std::min(range.low, r.low);
            range.high = std::max(range.high, r.high);
        }
    const double middle = range.empty() ? 127.5 - 66.0 : 127.5 - 0.5 * (range.low + range.high);
    const double row = rows.targetScale();
    rows.place(middle - rows.length() / row * 0.5, row, smooth);
}

void Roll::showAll(bool smooth) {
    if (clip_ == nullptr) return fit(smooth);
    time.show(static_cast<double>(frame_.start), static_cast<double>(frame_.end), smooth);
    const PitchRange range = rangeOf(notes());
    if (range.empty()) return;
    // A row above and below; never higher than usual, large rows with few notes look lost.
    const double from = 127.0 - range.high - 1.0, to = 128.0 - range.low + 1.0;
    const double row = std::clamp(rows.length() / (to - from), rows.smallest(), static_cast<double>(kUsualRow));
    rows.place((from + to) * 0.5 - rows.length() / row * 0.5, row, smooth);
}

void Roll::revealNotes(const std::vector<NoteId>& ids, bool smooth) {
    double from = 0.0, to = 0.0;
    PitchRange range;
    bool any = false;
    for (const auto& n : notes()) {
        if (std::find(ids.begin(), ids.end(), n.id) == ids.end()) continue;
        // In a loop the pass that is on show, if there is one.
        const int pass = frame_.passAt(static_cast<Tick>(time.targetStart() + time.length() / time.targetScale() * 0.5));
        const double s = static_cast<double>(frame_.toSong(n.start, pass)), e = s + static_cast<double>(n.length);
        from = any ? std::min(from, s) : s;
        to = any ? std::max(to, e) : e;
        any = true;
        range.low = std::min(range.low, static_cast<int>(n.pitch));
        range.high = std::max(range.high, static_cast<int>(n.pitch));
    }
    if (!any) return;
    time.reveal(from, to, 24.0, smooth);
    rows.reveal(127.0 - range.high, 128.0 - range.low, rows.targetScale(), smooth);
}

// ---------------------------------------------------------------------------------------- selection
void Roll::readSelection() {
    selection_ = clip_ != nullptr ? ui.editor().notes : std::vector<NoteId>{};
    std::sort(selection_.begin(), selection_.end());
}

void Roll::select(std::vector<NoteId> ids) {
    std::sort(ids.begin(), ids.end());
    ids.erase(std::unique(ids.begin(), ids.end()), ids.end());
    if (ids == selection_) return;
    selection_ = ids;
    ui.editor().notes = std::move(ids);
    ui.editor().notify();
    ui.requestFrame();
}

std::vector<Note> Roll::selectedNotes() const {
    std::vector<Note> out;
    if (selection_.empty()) return out;
    for (const auto& n : notes())
        if (isSelected(n.id)) out.push_back(n);
    return out;
}

std::optional<Shown> Roll::noteAt(double tick, int pitch) const {
    std::optional<Shown> found;
    visit(tick, tick + 1.0, [&](const Shown& s) {
        if (s.note->pitch != pitch || static_cast<double>(s.start) > tick || static_cast<double>(s.end()) <= tick) return;
        // Selected ones are drawn above the others, later ones above earlier ones.
        if (!found || isSelected(s.note->id) || !isSelected(found->note->id)) found = s;
    });
    return found;
}

void Roll::drawWith(Tick length, int velocity) {
    EditorState& e = ui.editor();
    if (e.lastLength == length && e.lastVelocity == velocity) return;
    e.lastLength = length;
    e.lastVelocity = velocity;
    e.notify();
}

void Roll::markLine(Tick song) {
    if (song == line_) return;
    line_ = song;
    snapLine = static_cast<double>(song);
    snapFlash.trigger();
    ui.requestFrame();
}

// ------------------------------------------------------------------------------------------- pitches
void Roll::readNames() {
    const Key& key = song_->key;
    for (int c = 0; c < 12; ++c) inKey_[static_cast<std::size_t>(c)] = inScale(c, key.root, key.scale);

    std::shared_ptr<const Device> instrument;
    const DeviceSpec* spec = nullptr;
    if (track_ != nullptr)
        for (const auto& d : track_->devices) {
            if (d->isPlugin()) continue;
            const DeviceSpec* s = findDeviceSpec(d->type);
            if (s == nullptr || s->kind != DeviceKind::instrument) continue;
            instrument = d.share();
            spec = s;
        }
    const int style = prefersFlatNames(key) ? 1 : 0;
    if (instrument == namedAfter_ && ui.chinese == namesChinese_ && style == namesKey_) return;
    namedAfter_ = instrument;
    namesChinese_ = ui.chinese;
    namesKey_ = style;

    for (int p = 0; p < 128; ++p) names_[static_cast<std::size_t>(p)] = noteName(p, style == 1);
    drums_ = false;
    named_.reset();
    const auto name = [this](int pitch, std::string text) {
        const auto row = static_cast<std::size_t>(std::clamp(pitch, 0, 127));
        names_[row] = std::move(text);
        named_.set(row);
        drums_ = true;
    };
    if (spec == nullptr || !spec->noteNames) return;
    if (spec->type == "drums") {
        const auto settings = drumPadSettings(*instrument->state);
        for (std::size_t i = 0; i < settings.size() && i < drumPads().size(); ++i) name(settings[i].note, !settings[i].name.empty() ? settings[i].name : ui.chinese ? drumPads()[i].nameZh : drumPads()[i].name);
        return;
    }
    for (const auto& [pitch, text] : spec->noteNames(*instrument->state))
        if (pitch >= 0 && pitch < 128 && !text.empty()) name(pitch, text);
}

void Roll::setHighlight(bool on) {
    scale_ = on;
    ui.session.settings().set("roll.scaleHighlight", on);
    ui.requestFrame();
}

int Roll::allowed(int pitch) const {
    pitch = std::clamp(pitch, 0, 127);
    return keepsScale() ? std::clamp(snapToScale(pitch, song_->key.root, song_->key.scale), 0, 127) : pitch;
}

bool Roll::willSound(const Shown& s) const noexcept {
    if (s.note->chance >= 100) return true;
    engine::PlayNote note;                      // as the engine sees it, which throws the same dice
    note.id = s.note->id.value;
    note.tick = s.start;
    note.chance = s.note->chance;
    return note.chance > 0 && engine::chanceAllows(note, loopPass);
}

void Roll::hear(const Audition::Notes& notes, double seconds) {
    if (track_ != nullptr && wantsToHear()) audition.play(track_->id, notes, seconds);
}

}  // namespace bitlody::ui::roll
