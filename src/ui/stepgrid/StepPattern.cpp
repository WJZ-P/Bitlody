#include "ui/stepgrid/StepPattern.h"

#include "dsp/Oscillator.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>

namespace bitlody::ui::stepgrid {

namespace {

Tick distanceToGrid(Tick at, Tick grid) noexcept { return std::abs(floorMod(at + grid / 2, grid) - grid / 2); }

Note makeNote(const StepLayout& layout, int pitch, int column, const steps::NewStep& options) {
    Note n;
    n.pitch = static_cast<std::uint8_t>(std::clamp(pitch, 0, 127));
    n.velocity = static_cast<std::uint8_t>(std::clamp(options.velocity, 1, 127));
    n.muted = options.muted;
    n.start = layout.startOf(column);
    n.length = layout.step;
    return n;
}

}  // namespace

// ------------------------------------------------------------------------------------------- columns
int StepLayout::columnOf(Tick contentStart) const noexcept {
    if (contentStart < origin || contentStart >= end() || step <= 0) return -1;
    return std::min(static_cast<int>((contentStart - origin + std::max<Tick>(0, step / 8 - 1)) / step), columns() - 1);
}

StepLayout layoutOf(const Clip& clip, Tick step) noexcept {
    StepLayout l;
    l.step = std::max<Tick>(1, step);
    if (clip.loop && clip.loopLength > 0) {
        l.span = clip.loopLength;
    } else {
        l.origin = clip.offset;
        l.span = clip.length;
    }
    return l;
}

std::optional<double> contentAt(const Clip& clip, double songTick) noexcept {
    const double inside = songTick - static_cast<double>(clip.start);
    if (inside < 0.0 || inside >= static_cast<double>(clip.length)) return std::nullopt;
    const double at = static_cast<double>(clip.offset) + inside;
    if (!clip.loop || clip.loopLength <= 0) return at;
    const auto loop = static_cast<double>(clip.loopLength);
    return at - std::floor(at / loop) * loop;
}

// ------------------------------------------------------------------------------------------- lengths
const std::vector<StepSize>& stepSizes() {
    static const std::vector<StepSize> sizes = {
        {kTicksPerBeat / 2, "8", "1/8", false},   {kTicksPerBeat / 4, "16", "1/16", false},   {kTicksPerBeat / 8, "32", "1/32", false},
        {kTicksPerBeat / 3, "8t", "1/8T", true},  {kTicksPerBeat / 6, "16t", "1/16T", true},  {kTicksPerBeat / 12, "32t", "1/32T", true},
    };
    return sizes;
}

const StepSize& stepSize(std::string_view id) noexcept {
    const auto& sizes = stepSizes();
    const auto it = std::find_if(sizes.begin(), sizes.end(), [&](const StepSize& s) { return id == s.id; });
    return it != sizes.end() ? *it : sizes[1];
}

const StepSize& bestStepSize(const Clip& clip) noexcept {
    const StepLayout window = layoutOf(clip, kTicks16th);
    const auto shareOnGrid = [&](Tick grid) {
        int all = 0, on = 0;
        for (const auto& n : clip.midi->notes) {
            if (window.columnOf(n.start) < 0) continue;
            ++all;
            // Played or humanised notes are near their step rather than on it.
            if (distanceToGrid(n.start - window.origin, grid) <= std::max<Tick>(12, grid / 10)) ++on;
        }
        return all == 0 ? 1.0 : static_cast<double>(on) / all;
    };
    const StepSize* best = &stepSize("16");
    double share = shareOnGrid(best->ticks);
    if (share >= 0.8) return *best;                             // what everybody expects, unless it hardly fits
    for (const char* id : {"16t", "32", "32t"})
        if (const auto& s = stepSize(id); shareOnGrid(s.ticks) > share + 0.1) {
            best = &s;
            share = shareOnGrid(s.ticks);
        }
    return *best;
}

// --------------------------------------------------------------------------------------------- table
void StepTable::clear() {
    rows_.clear();
    content_ = {};
}

void StepTable::build(const Clip& clip, const StepLayout& layout, const RowOfPitch& rowOfPitch, int rows) {
    content_ = clip.midi;
    rows_.resize(static_cast<std::size_t>(std::max(0, rows)));
    for (auto& r : rows_) r.clear();
    const auto& notes = content_->notes;
    for (std::size_t i = 0; i < notes.size(); ++i) {
        const Note& n = notes[i];
        if (n.start >= layout.end()) break;
        const int row = rowOfPitch[n.pitch & 127u], column = layout.columnOf(n.start);
        if (row == kNoRow || column < 0) continue;
        auto& list = rows_[static_cast<std::size_t>(row)];
        if (list.empty() || list.back().column != column) {     // the notes are sorted, so the columns come in order
            Step s;
            s.column = column;
            s.note = static_cast<std::uint32_t>(i);
            s.velocity = n.velocity;
            s.chance = n.chance;
            s.start = n.start;
            s.muted = true;
            list.push_back(s);
        }
        Step& s = list.back();
        ++s.hits;
        s.end = std::max(s.end, n.end());
        s.muted = s.muted && n.muted;
    }
    for (auto& list : rows_)
        for (auto& s : list) {
            if (s.hits < 2) continue;
            const auto room = static_cast<double>(layout.startOf(s.column + 1) - s.start);
            int i = 0;
            visitNotes(s, layout, [&](const Note& n) {
                if (std::abs(static_cast<double>(n.start - s.start) - room * i / s.hits) > 2.0) s.even = false;
                ++i;
            });
        }
}

const Step* StepTable::find(int row, int column) const noexcept {
    if (row < 0 || row >= rows()) return nullptr;
    const auto& list = rows_[static_cast<std::size_t>(row)];
    const auto it = std::lower_bound(list.begin(), list.end(), column, [](const Step& s, int c) { return s.column < c; });
    return it != list.end() && it->column == column ? &*it : nullptr;
}

bool StepTable::isMuted(int row) const noexcept {
    if (row < 0 || row >= rows()) return false;
    const auto& list = rows_[static_cast<std::size_t>(row)];
    return !list.empty() && std::all_of(list.begin(), list.end(), [](const Step& s) { return s.muted; });
}

// ------------------------------------------------------------------------------------------- changes
namespace steps {

Result<void> put(MidiContent& content, const StepLayout& layout, int pitch, int column, const NewStep& options) {
    if (column < 0 || column >= layout.columns()) return {};
    auto& notes = content.notes;
    if (std::any_of(notes.begin(), notes.end(), [&](const Note& n) { return n.pitch == pitch && layout.columnOf(n.start) == column; })) return {};
    const Note added = makeNote(layout, pitch, column, options);
    for (auto& n : notes)
        if (n.pitch == pitch && n.start < added.start && n.end() > added.start) n.length = added.start - n.start;
    notes.push_back(added);
    return {};
}

Result<void> clear(MidiContent& content, const StepLayout& layout, int pitch, int column) {
    std::erase_if(content.notes, [&](const Note& n) { return n.pitch == pitch && layout.columnOf(n.start) == column; });
    return {};
}

int valueOf(const Step& step, Value value) noexcept { return value == Value::velocity ? step.velocity : value == Value::chance ? step.chance : step.hits; }

int limited(Value value, int number) noexcept { return value == Value::velocity ? std::clamp(number, 1, 127) : value == Value::chance ? std::clamp(number, 0, 100) : std::clamp(number, 1, kMostRepeats); }

int standard(Value value) noexcept { return value == Value::repeats ? 1 : 100; }

namespace {

// The first note of the step keeps its place; the time from there to the next step is divided.
void repeat(MidiContent& content, const StepLayout& layout, int pitch, int column, int count) {
    const auto inStep = [&](const Note& n) { return n.pitch == pitch && layout.columnOf(n.start) == column; };
    auto& notes = content.notes;
    const auto first = std::find_if(notes.begin(), notes.end(), inStep);
    if (first == notes.end() || std::count_if(notes.begin(), notes.end(), inStep) == count) return;
    Note part = *first;
    const Tick from = part.start, room = std::max<Tick>(count, layout.startOf(column + 1) - from);
    std::erase_if(notes, inStep);
    for (int i = 0; i < count; ++i) {
        const Tick start = from + room * i / count;
        part.start = start;
        part.length = count == 1 ? layout.step : from + room * (i + 1) / count - start;
        notes.push_back(part);
        part.id = {};                                           // only the first one is still the same note
    }
}

}  // namespace

Result<void> set(MidiContent& content, const StepLayout& layout, int pitch, int column, Value value, int number) {
    number = limited(value, number);
    if (value == Value::repeats) {
        repeat(content, layout, pitch, column, number);
        return {};
    }
    for (auto& n : content.notes) {
        if (n.pitch != pitch || layout.columnOf(n.start) != column) continue;
        (value == Value::velocity ? n.velocity : n.chance) = static_cast<std::uint8_t>(number);
    }
    return {};
}

Result<void> clearRow(MidiContent& content, const StepLayout& layout, int pitch) {
    std::erase_if(content.notes, [&](const Note& n) { return n.pitch == pitch && layout.columnOf(n.start) >= 0; });
    return {};
}

Result<void> fillRow(MidiContent& content, const StepLayout& layout, int pitch, int every, const NewStep& options) {
    if (auto r = clearRow(content, layout, pitch); !r) return r;
    for (int column = 0; column < layout.columns(); column += std::max(1, every)) content.notes.push_back(makeNote(layout, pitch, column, options));
    return {};
}

Result<void> setRowMuted(MidiContent& content, int pitch, bool muted) {
    for (auto& n : content.notes)
        if (n.pitch == pitch) n.muted = muted;
    return {};
}

Result<void> rotate(MidiContent& content, const StepLayout& layout, int pitch, int by) {
    if (layout.span <= 0) return {};
    for (auto& n : content.notes)
        if ((pitch < 0 || n.pitch == pitch) && layout.columnOf(n.start) >= 0) n.start = layout.origin + floorMod(n.start - layout.origin + layout.step * by, layout.span);
    return {};
}

std::vector<bool> figureOf(const Euclid& euclid) {
    if (euclid.length <= 0) return {};
    const int hits = std::clamp(euclid.hits, 0, euclid.length);
    // Bjorklund's method: deal the rests out to the hits, then the groups that are left over to the others, until at
    // most one of them is left.
    std::vector<std::vector<bool>> groups(static_cast<std::size_t>(hits), {true}), left(static_cast<std::size_t>(euclid.length - hits), {false});
    while (left.size() > 1 && !groups.empty()) {
        const std::size_t n = std::min(groups.size(), left.size());
        const auto& longer = groups.size() > n ? groups : left;
        std::vector<std::vector<bool>> rest(longer.begin() + static_cast<std::ptrdiff_t>(n), longer.end());
        for (std::size_t i = 0; i < n; ++i) groups[i].insert(groups[i].end(), left[i].begin(), left[i].end());
        groups.resize(n);
        left = std::move(rest);
    }
    std::vector<bool> out;
    for (const auto* part : {&groups, &left})
        for (const auto& g : *part) out.insert(out.end(), g.begin(), g.end());
    std::rotate(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(floorMod(euclid.rotation, euclid.length)), out.end());
    return out;
}

Result<void> euclid(MidiContent& content, const StepLayout& layout, int pitch, const Euclid& euclid, const NewStep& options) {
    if (auto r = clearRow(content, layout, pitch); !r) return r;
    const auto figure = figureOf(euclid);
    for (int column = 0; column < layout.columns() && !figure.empty(); ++column)
        if (figure[static_cast<std::size_t>(column) % figure.size()]) content.notes.push_back(makeNote(layout, pitch, column, options));
    return {};
}

Result<void> randomise(MidiContent& content, const StepLayout& layout, int pitch, double density, std::uint32_t seed, const NewStep& options) {
    if (auto r = clearRow(content, layout, pitch); !r) return r;
    dsp::Random random(seed);
    for (int column = 0; column < layout.columns(); ++column) {
        const Tick inBeat = floorMod(layout.step * column, kTicksPerBeat);
        const double weight = inBeat == 0 ? 1.35 : inBeat == kTicksPerBeat / 2 ? 1.05 : 0.8;
        const float dice = random.unit(), accent = random.unit();
        if (dice >= density * weight) continue;
        NewStep s = options;
        s.velocity = static_cast<int>(std::lround(static_cast<double>(options.velocity) * (inBeat == 0 ? 0.85 + 0.15 * accent : 0.6 + 0.35 * accent)));
        content.notes.push_back(makeNote(layout, pitch, column, s));
    }
    return {};
}

Result<void> randomiseVelocity(MidiContent& content, const StepLayout& layout, int pitch, int range, std::uint32_t seed) {
    dsp::Random random(seed);
    for (auto& n : content.notes) {
        if (n.pitch != pitch || layout.columnOf(n.start) < 0) continue;
        n.velocity = static_cast<std::uint8_t>(std::clamp(n.velocity + static_cast<int>(std::lround(random.bipolar() * static_cast<float>(range))), 1, 127));
    }
    return {};
}

std::vector<Note> copyRow(const MidiContent& content, const StepLayout& layout, int pitch) {
    std::vector<Note> out;
    for (Note n : content.notes) {
        if (n.pitch != pitch || layout.columnOf(n.start) < 0) continue;
        n.id = {};
        n.start -= layout.origin;
        out.push_back(n);
    }
    return out;
}

Result<void> pasteRow(MidiContent& content, const StepLayout& layout, int pitch, const std::vector<Note>& notes) {
    if (auto r = clearRow(content, layout, pitch); !r) return r;
    for (Note n : notes) {
        n.id = {};
        n.pitch = static_cast<std::uint8_t>(std::clamp(pitch, 0, 127));
        n.start += layout.origin;
        if (layout.columnOf(n.start) >= 0) content.notes.push_back(n);
    }
    return {};
}

Result<void> setLength(Project& project, ClipId id, Tick length) {
    const auto clip = edit::requireClip(project, id);
    if (!clip) return clip.error();
    const Tick start = (*clip)->start;
    if ((*clip)->loop && (*clip)->loopLength > 0) {
        if (auto r = edit::setClipLoop(project, id, true, length); !r) return r;
        if (project.findClip(id)->length >= length) return {};  // long enough to play the whole pattern once
    }
    const auto moved = edit::resizeClip(project, id, edit::Edge::end, start + length);
    return moved ? Result<void>() : Result<void>(moved.error());
}

Result<void> doubleLength(Project& project, ClipId id) {
    const auto clip = edit::requireClip(project, id);
    if (!clip) return clip.error();
    const StepLayout layout = layoutOf(**clip, kTicks16th);
    const auto copied = edit::editNotes(project, id, [&](MidiContent& m) -> Result<void> {
        // What was hidden behind the end makes room for the copy.
        const auto hidden = [&](Tick at) { return at >= layout.end() && at < layout.end() + layout.span; };
        std::erase_if(m.notes, [&](const Note& n) { return hidden(n.start); });
        std::erase_if(m.controls, [&](const ControlPoint& c) { return hidden(c.pos); });
        for (std::size_t i = 0, count = m.notes.size(); i < count; ++i) {
            Note n = m.notes[i];
            if (n.start < layout.origin || n.start >= layout.end()) continue;
            n.id = {};
            n.start += layout.span;
            m.notes.push_back(n);
        }
        for (std::size_t i = 0, count = m.controls.size(); i < count; ++i) {
            ControlPoint c = m.controls[i];
            if (c.pos < layout.origin || c.pos >= layout.end()) continue;
            c.pos += layout.span;
            m.controls.push_back(c);
        }
        return {};
    });
    if (!copied) return copied;
    return setLength(project, id, layout.span * 2);
}

}  // namespace steps
}  // namespace bitlody::ui::stepgrid
