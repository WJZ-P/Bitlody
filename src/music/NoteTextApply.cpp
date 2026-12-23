#include "music/NoteTextDetail.h"

#include <algorithm>
#include <cstddef>
#include <cstdlib>
#include <functional>
#include <tuple>
#include <unordered_map>
#include <utility>

namespace bitlody::music {

NoteTextChange applyNoteText(MidiContent& content, const NoteText& text, const NotePlace& place, NoteTextMode mode) {
    enum class State { free, kept, changed };
    auto& notes = content.notes;
    const auto asWritten = detail::rounded(notes, place);
    const auto inside = [&](Tick start, int pitch) {
        return mode != NoteTextMode::bars || std::any_of(text.spans.begin(), text.spans.end(), [&](const NoteText::Span& s) { return start >= s.start && start < s.end && (s.pitch < 0 || s.pitch == pitch); });
    };
    std::vector<State> old(notes.size(), State::free);
    std::vector<bool> found(text.notes.size(), false);
    std::unordered_multimap<Tick, std::size_t> byStart;
    for (std::size_t i = 0; i < notes.size(); ++i) {
        if (!inside(notes[i].start, notes[i].pitch) && !inside(asWritten[i].start, notes[i].pitch)) continue;
        byStart.emplace(notes[i].start, i);
        if (asWritten[i].start != notes[i].start) byStart.emplace(asWritten[i].start, i);
    }

    // Is this what the text would have shown for an existing note, exactly or rounded?
    const auto sameLength = [&](std::size_t i, std::size_t t) {
        const Tick length = text.notes[t].length;
        return text.slack[t].anyLength || length == notes[i].length || length == asWritten[i].length || (text.slack[t].mayGoOn && std::max(notes[i].length, asWritten[i].length) > length);
    };
    const auto sameVelocity = [&](std::size_t i, std::size_t t) { return notes[i].velocity >= text.slack[t].lowestVelocity && notes[i].velocity <= text.slack[t].highestVelocity; };
    // Pairs as many notes of the text as possible with existing ones that fit, by looking for augmenting paths: when
    // notes are doubled, the first choice of one may be the only one for another. Long paths only exist among hundreds of
    // notes at one place; there a pair less does no harm, but running out of stack would.
    constexpr int kLongestPath = 200;
    const auto match = [&](auto fits, auto take) {
        std::vector<std::size_t> partner(notes.size(), text.notes.size()), triedFor(notes.size(), text.notes.size());
        const std::function<bool(std::size_t, std::size_t, int)> pair = [&](std::size_t t, std::size_t round, int path) {
            const auto& wanted = text.notes[t];
            const auto range = byStart.equal_range(wanted.start);
            std::vector<std::size_t> candidates;
            for (auto it = range.first; it != range.second; ++it)
                if (old[it->second] == State::free && fits(it->second, t)) candidates.push_back(it->second);
            const auto rank = [&](std::size_t i) { return std::tuple(asWritten[i].start != wanted.start, std::abs(notes[i].velocity - wanted.velocity), std::abs(asWritten[i].length - wanted.length), i); };
            std::sort(candidates.begin(), candidates.end(), [&](std::size_t x, std::size_t y) { return rank(x) < rank(y); });
            for (const auto i : candidates) {
                if (std::exchange(triedFor[i], round) == round) continue;
                if (partner[i] != text.notes.size() && (path == kLongestPath || !pair(partner[i], round, path + 1))) continue;
                partner[i] = t;
                return true;
            }
            return false;
        };
        for (std::size_t t = 0; t < text.notes.size(); ++t)
            if (!found[t]) pair(t, t, 0);
        for (std::size_t i = 0; i < notes.size(); ++i) {
            if (partner[i] == text.notes.size()) continue;
            found[partner[i]] = true;
            take(i, partner[i]);
        }
    };
    const auto change = [&](std::size_t i, std::size_t t) {
        auto& n = notes[i];
        const auto& wanted = text.notes[t];
        if (!sameLength(i, t)) n.length = wanted.length;
        if (!sameVelocity(i, t)) n.velocity = wanted.velocity;
        n.pitch = wanted.pitch;
        n.chance = wanted.chance;
        n.muted = wanted.muted;
        old[i] = State::changed;
    };
    const auto samePitch = [&](std::size_t i, std::size_t t) { return notes[i].pitch == text.notes[t].pitch; };
    match([&](std::size_t i, std::size_t t) { return samePitch(i, t) && notes[i].chance == text.notes[t].chance && notes[i].muted == text.notes[t].muted && sameLength(i, t) && sameVelocity(i, t); },
          [&](std::size_t i, std::size_t) { old[i] = State::kept; });
    match(samePitch, change);
    // What is left at the same place has another pitch now.
    if (mode != NoteTextMode::merge) match([&](std::size_t i, std::size_t) { return inside(asWritten[i].start, notes[i].pitch); }, change);

    NoteTextChange out;
    std::vector<Note> result;
    for (std::size_t i = 0; i < notes.size(); ++i) {
        out.unchanged += old[i] == State::kept ? 1 : 0;
        out.changed += old[i] == State::changed ? 1 : 0;
        if (old[i] == State::free && mode != NoteTextMode::merge && inside(asWritten[i].start, notes[i].pitch)) ++out.removed;
        else result.push_back(notes[i]);
    }
    for (std::size_t t = 0; t < text.notes.size(); ++t) {
        if (found[t]) continue;
        result.push_back(text.notes[t]);
        ++out.added;
    }
    std::stable_sort(result.begin(), result.end(), noteOrder);
    notes = std::move(result);
    return out;
}

}  // namespace bitlody::music
