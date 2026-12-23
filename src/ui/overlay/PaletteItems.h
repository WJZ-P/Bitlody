#pragma once
// What the command palette offers, how it is found and what it asks for. Without views, so that it can be
// tested by itself.
#include "ui/overlay/CommandPalette.h"
#include "ui/overlay/Search.h"

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::ui {

// Everything Bitlody offers on its own: commands, other actions that have a shortcut, tracks, devices with their
// presets, plug-ins and settings.
std::vector<PaletteItem> paletteItems(UiContext& ui);

// ------------------------------------------------------------------------------------------ search
struct PaletteHit {
    std::size_t item = 0;
    float score = 0.0f;
    bool recent = false;
    std::vector<bool> used;         // characters of the title that were typed
    bool byOtherName = false;       // found by the title in the other language, which should then be shown as well
    std::string answer;             // "tempo 128": what is left for the first question
};

class PaletteSearch {
public:
    // `recent`: ids, the newest first.
    PaletteSearch(std::vector<PaletteItem> items, std::vector<std::string> recent, bool chinese);

    const std::vector<PaletteItem>& items() const noexcept { return items_; }
    std::vector<PaletteItem>& items() noexcept { return items_; }
    // Best first. With nothing typed: the recent ones, then those that can be browsed.
    std::vector<PaletteHit> find(std::string_view typed);

private:
    struct Texts { SearchText title, other, note, words; };
    void prepare();
    float match(const Texts& texts, std::u32string_view term, PaletteHit& hit) const;

    std::vector<PaletteItem> items_;
    std::vector<int> age_;          // 0: used last; -1: not lately
    std::vector<std::size_t> recent_;
    std::vector<Texts> texts_;      // made when the first character is typed
    bool chinese_;
};

// --------------------------------------------------------------------------------------- questions
struct PaletteQuestion {
    std::string param;
    Caption title;                  // "Tempo"
    Caption hint;                   // "Beats per minute, e.g. 128"
    bool required = false;
    struct Choice { Json value; Caption title; Color color{0, 0, 0, 0}; };
    std::vector<Choice> choices;    // empty: anything can be typed
};

// What an item can be asked for, required things first.
std::vector<PaletteQuestion> questionsFor(UiContext& ui, const PaletteItem& item);

}  // namespace bitlody::ui
