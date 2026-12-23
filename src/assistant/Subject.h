#pragma once
// Something in the song that the user talks about: a track, a clip, a device, some bars or the selected notes. In
// the panel it is a small tag above the text; the model gets a line with everything it needs to find it.
#include "api/EditorState.h"
#include "core/Json.h"
#include "core/Model.h"

#include <optional>
#include <string>
#include <vector>

namespace bitlody::assistant {

struct Subject {
    enum class Kind { track, clip, device, bars, notes };
    Kind kind = Kind::track;
    std::string id;                         // "t3" "c12" "d7" "bars:7680-15360" "notes:c12"
    std::string name;                       // what it is called: "Bass"; bars and notes have none, see label()
    int first = 0, last = 0;                // bars, counted from 1
    int count = 0;                          // notes
    std::string line;                       // for the model: "clip c12 \"Bass A\" on track t3 \"Bass\", bars 9-12"

    std::string label(bool chinese) const;  // "Bass", "Bars 5–8", "3 notes"
    Json toJson() const;
    static std::optional<Subject> fromJson(const Json& j);
};

// Null when the id means nothing in this song.
std::optional<Subject> subjectOf(const Project& song, const EditorState& editor, const std::string& id);
// What is selected right now, the most precise things only: notes, otherwise clips, otherwise the track; and the bars.
std::vector<std::string> selectedSubjects(const Project& song, const EditorState& editor);
// Tracks, clips and devices whose name contains the text, best matches first; everything when it is empty.
std::vector<Subject> findSubjects(const Project& song, const EditorState& editor, const std::string& text, std::size_t most);

}  // namespace bitlody::assistant
