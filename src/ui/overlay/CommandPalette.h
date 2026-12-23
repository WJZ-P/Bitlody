#pragma once
// The command palette (Ctrl/Cmd+K): one field that finds everything Bitlody can do. Commands, tracks, instruments,
// effects, presets, plug-ins and settings, by their names in both languages and by pinyin; with nothing typed it
// offers what was used last. Return carries out. What needs an answer first, such as a tempo, asks for it in the
// same field ("tempo 128" says it all at once), and Tab asks for the things that could be said as well.
//
// The palette gathers its items each time it opens. Panels can add their own:
//
//     connection_ = offerInPalette(ui, [this](PaletteOffer& offer) {
//         PaletteItem item;
//         item.title = {"Show samples", "显示采样"};
//         item.run = [this](const Json&) { showSamples(); return true; };
//         offer.items.push_back(std::move(item));
//     });
#include "api/Command.h"
#include "core/Json.h"
#include "core/Signal.h"
#include "ui/controls/Control.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui {

struct PaletteItem {
    std::string id;                                 // the same every time, e.g. "command:edit_undo"; empty: not listed among the recent ones
    Caption title;
    Caption note;                                   // what it is, dimmed behind the title: "Track", "Chip Synth · Lead"
    std::string words;                              // more words to find it by, in any language
    std::string icon;
    Color color{0, 0, 0, 0};                        // of the icon; invisible: the usual one
    std::string shortcut;                           // for people, as from Shortcuts::text()
    bool on = false;                                // in effect right now: gets a check mark
    bool browsable = false;                         // also listed while nothing is typed
    float weight = 0.0f;                            // about -1 .. 1: comes before others that fit equally well
    std::vector<CommandParam> params;               // what it can be told, asked for one after the other; lists and objects are left out
    bool asksFirst = false;                         // needs an answer although no parameter is required
    std::function<bool(const Json& values)> run;    // false: these values will not do, and the palette stays
};

struct PaletteOffer {
    std::vector<PaletteItem> items;
    // Takes a sentence that is no command. Without it the palette only says that it found nothing.
    std::function<void(const std::string& sentence)> askAi;
};

// Opens the palette, or closes it when it is open already. Does nothing while a dialog waits for an answer.
void openCommandPalette(UiContext& ui, const std::string& text = {});

// `fn` runs every time the palette opens, for as long as the connection lives.
[[nodiscard]] Connection offerInPalette(UiContext& ui, std::function<void(PaletteOffer&)> fn);

}  // namespace bitlody::ui
