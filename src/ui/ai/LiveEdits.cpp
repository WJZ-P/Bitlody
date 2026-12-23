#include "ui/ai/LiveEdits.h"

#include <algorithm>
#include <charconv>
#include <iterator>
#include <utility>

namespace bitlody::ui::ai {

LiveEdits::LiveEdits(UiContext& ui) : ui_(ui) {
    // Not at once: a drag changes the song with every move of the mouse, and the answer only matters when it is over.
    connections_.push_back(ui.doc().changed.connect([this](const DocumentChange&) { startTimer(120); }));
    refresh();
}

void LiveEdits::refresh() {
    static constexpr std::size_t kMost = 150;       // older edits are too far away to be taken back with one click
    stopTimer();
    std::set<std::uint64_t> entries;
    std::set<std::string> turns;
    const auto& history = ui_.doc().history();
    const auto first = std::find_if(history.begin(), history.end(), [](const HistoryEntry& e) { return e.actor.isAi(); });
    if (first != history.end()) {
        const auto count = std::min(kMost, static_cast<std::size_t>(std::distance(first, history.end())));
        if (const auto list = ui_.ask("history", {{"action", "list"}, {"count", static_cast<int>(count)}}))
            for (const auto& e : list->data.value("entries", Json::array())) {
                if (!e.value("ai", false) || e.value("state", std::string()) != "applied") continue;
                const std::string id = e.value("id", std::string());
                std::uint64_t number = 0;
                if (id.size() > 1) std::from_chars(id.data() + 1, id.data() + id.size(), number);
                entries.insert(number);
                if (const auto turn = e.find("turn"); turn != e.end() && turn->is_string()) turns.insert(turn->get<std::string>());
            }
    }
    if (entries == entries_ && turns == turns_) return;
    entries_ = std::move(entries);
    turns_ = std::move(turns);
    ui_.requestFrame();
    changed();
}

}  // namespace bitlody::ui::ai
