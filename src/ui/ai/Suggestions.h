#pragma once
// Things to ask that fit what the user is doing: how to begin with an empty song, what could be done with the selected
// clip, what comes after the last answer.
#include "api/EditorState.h"
#include "assistant/Conversation.h"
#include "assistant/Text.h"
#include "core/Model.h"

#include <cstddef>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

struct Suggestion {
    std::string icon;
    assistant::Words label;                 // on the button
    assistant::Words text;                  // what is asked
    friend bool operator==(const Suggestion& a, const Suggestion& b) { return a.icon == b.icon && a.label.en == b.label.en; }
};

std::vector<Suggestion> suggestionsFor(const Project& song, const EditorState& editor, const assistant::Conversation& conversation, std::size_t most = 4);

}  // namespace bitlody::ui::ai
