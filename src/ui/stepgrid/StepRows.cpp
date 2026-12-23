#include "ui/stepgrid/StepRows.h"

#include "core/Music.h"
#include "devices/Device.h"
#include "devices/chip/ChipInstruments.h"

#include <algorithm>
#include <bitset>
#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>

namespace bitlody::ui::stepgrid {

namespace {

using Pitches = std::bitset<128>;

Pitches usedPitches(const Clip& clip) {
    Pitches used;
    for (const auto& n : clip.midi->notes) used.set(n.pitch & 127u);
    return used;
}

struct Instrument {
    const Device* device = nullptr;
    const DeviceSpec* spec = nullptr;
};

Instrument instrumentOf(const Track& track) {
    for (const auto& d : track.devices)
        if (const auto* spec = findDeviceSpec(d->type); spec ? spec->kind == DeviceKind::instrument : false) return {&*d, spec};
    return {};
}

int padColor(int index) noexcept { return (12 - index) & 15; }          // neighbours differ, and the kick is the warm one

std::vector<StepRow> padRows(const Json& state, bool chinese) {
    std::vector<StepRow> rows;
    const auto settings = drumPadSettings(state);
    for (int i = 0; i < kDrumPads; ++i) {
        const auto& info = drumPads()[static_cast<std::size_t>(i)];
        const auto& own = settings[static_cast<std::size_t>(i)];
        StepRow row;
        row.pitch = own.note;
        row.pad = i;
        row.name = !own.name.empty() ? own.name : chinese ? info.nameZh : info.name;
        row.color = padColor(i);
        rows.push_back(std::move(row));
    }
    return rows;
}

std::vector<StepRow> kitRows(const DeviceSpec& spec, const Json& state) {
    std::vector<StepRow> rows;
    for (auto& [pitch, name] : spec.noteNames(state)) {
        StepRow row;
        row.pitch = std::clamp(pitch, 0, 127);
        row.name = std::move(name);
        row.color = padColor(static_cast<int>(rows.size()));
        rows.push_back(std::move(row));
    }
    return rows;
}

StepRow noteRow(int pitch, int color, const Key& key) {
    StepRow row;
    row.pitch = pitch;
    row.name = noteName(pitch);
    row.color = color;
    row.black = isBlackKey(pitch);
    row.root = floorMod(pitch - key.root, 12) == 0;
    return row;
}

// The notes in use and the scale around them: two steps more on both sides, and never less than an octave.
std::vector<StepRow> melodicRows(const Pitches& used, const Key& key, int color, bool usedOnly) {
    int low = 127, high = 0;
    for (int p = 0; p < 128; ++p)
        if (used.test(static_cast<std::size_t>(p))) {
            low = std::min(low, p);
            high = std::max(high, p);
        }
    if (low > high) {
        low = 55;
        high = 67;
        usedOnly = false;                       // an empty clip needs some rows to begin with
    }
    if (const int missing = 12 - (high - low); missing > 0) {
        low -= missing / 2;
        high = low + 12;
    }
    low = std::max(0, stepInScale(std::max(0, low), -2, key.root, key.scale));
    high = std::min(127, stepInScale(std::min(127, high), 2, key.root, key.scale));
    std::vector<StepRow> rows;
    for (int p = high; p >= low; --p)
        if (used.test(static_cast<std::size_t>(p)) || (!usedOnly && inScale(p, key.root, key.scale))) rows.push_back(noteRow(p, color, key));
    return rows;
}

}  // namespace

StepRows readRows(const Project& project, const Track& track, const Clip& clip, const RowOptions& options) {
    StepRows out;
    const Instrument instrument = instrumentOf(track);
    if (instrument.device) out.device = instrument.device->id;
    Pitches used = usedPitches(clip);
    for (const int pitch : options.also)
        if (pitch >= 0 && pitch < 128) used.set(static_cast<std::size_t>(pitch));
    const int color = clip.color >= 0 ? clip.color : track.color;
    std::vector<StepRow> rows;
    if (instrument.device && instrument.device->type == "drums") {
        out.kind = StepRows::Kind::drumMachine;
        rows = padRows(*instrument.device->state, options.chinese);
    } else if (instrument.spec && instrument.spec->noteNames) {
        rows = kitRows(*instrument.spec, *instrument.device->state);
        if (!rows.empty()) out.kind = StepRows::Kind::kit;      // a sound font names its notes only while it plays drums
    }

    const bool sticky = options.before != nullptr && options.before->kind == out.kind;
    if (sticky)
        for (const auto& row : options.before->rows)
            if (options.usedOnly || out.kind == StepRows::Kind::melodic) used.set(static_cast<std::size_t>(row.pitch));

    if (out.kind == StepRows::Kind::melodic) {
        // With the rows of before everything around them is there already; asking for the scale again would let the list
        // grow with every note.
        rows = melodicRows(used, project.key, color, options.usedOnly || sticky);
    } else {
        // Notes without a pad still sound, so they get a row, below the others.
        Pitches named;
        for (const auto& row : rows) named.set(static_cast<std::size_t>(row.pitch));
        if (options.usedOnly && used.any()) rows.erase(std::remove_if(rows.begin(), rows.end(), [&](const StepRow& r) { return !used.test(static_cast<std::size_t>(r.pitch)); }), rows.end());
        for (int p = 0; p < 128; ++p)
            if (used.test(static_cast<std::size_t>(p)) && !named.test(static_cast<std::size_t>(p))) {
                StepRow row = noteRow(p, padColor(static_cast<int>(rows.size())), project.key);
                row.black = row.root = false;
                rows.push_back(std::move(row));
            }
    }

    out.rows = std::move(rows);
    out.rowOfPitch.fill(static_cast<std::int16_t>(StepTable::kNoRow));
    for (int i = 0; i < out.count(); ++i)
        if (auto& slot = out.rowOfPitch[static_cast<std::size_t>(out[i].pitch)]; slot == StepTable::kNoRow) slot = static_cast<std::int16_t>(i);
    return out;
}

void setPad(Project& project, DeviceId drums, int pad, const char* key, Json value) {
    Device* device = project.editDevice(drums);
    if (!device || pad < 0 || pad >= kDrumPads) return;
    Json& state = device->state.edit();
    if (!state.is_object()) state = Json::object();
    Json& pads = state["pads"];
    if (!pads.is_object()) pads = Json::object();
    // A pad may be stored by its note instead of its id ("36"), and the last entry counts.
    const auto& info = drumPads()[static_cast<std::size_t>(pad)];
    std::string name = info.id;
    for (auto it = pads.begin(); it != pads.end(); ++it)
        if (it.key() == info.id || it.key() == std::to_string(info.note)) name = it.key();
    Json& own = pads[name];
    if (!own.is_object()) own = Json::object();
    own[key] = std::move(value);
}

}  // namespace bitlody::ui::stepgrid
