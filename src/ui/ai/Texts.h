#pragma once
// What the AI panel says about times, changes and problems, in the language of the interface.
#include "assistant/Assistant.h"
#include "core/Diff.h"
#include "ui/UiContext.h"

#include <string>
#include <vector>

namespace bitlody::ui::ai {

inline const std::string& say(const UiContext& ui, const assistant::Words& w) { return ui.tr(w.en, w.zh); }

std::string agoText(const UiContext& ui, double time, double now);              // "just now", "5 min ago", "yesterday", "3 Dec"
std::string barsText(const UiContext& ui, int first, int last);                 // "bars 5–8", "bar 12"

// What changed, the biggest thing first: "+8 notes · Bass". With `most` 1 only that. Names that occur in `said`, the text
// in front of this one, are not repeated: "+8 notes".
std::string changeText(const UiContext& ui, const ProjectDiff& d, const Project& before, const Project& after, std::size_t most = 2, const std::string& said = {});
// The bars in which something was changed; first 0 when that cannot be said (a fader was moved...).
struct BarRange { int first = 0, last = 0; };
struct TickRange { Tick start = 0, end = 0; };
TickRange placeOf(const ProjectDiff& d, const Project& before, const Project& after);      // end 0: nowhere
BarRange barsOf(const Project& song, TickRange range);

// The first thing that was changed and that this song has, to lead the user there. Nothing for a new tempo.
struct Spot {
    TrackId track;
    ClipId clip;
    DeviceId device;
    bool any() const noexcept { return track || clip || device; }
};
Spot spotOf(const ProjectDiff& d, const Project& song);
void goTo(const UiContext& ui, const Spot& spot);                               // scrolls the panels there

// What Bitlody says when a turn did not end as it should (Entry::Kind::notice).
struct NoticeText {
    std::string title, advice;                                                  // the advice may be empty
    enum class Help { none, setup, newConversation } help = Help::none;         // what the button offers besides trying again
    std::string retry;                                                          // on the button that goes on, where that is possible
    bool problem = true;                                                        // false: it is only said
};
NoticeText noticeText(const UiContext& ui, const assistant::Entry& entry, const assistant::Setup& setup);

// Who answers, in a few words: "Claude Code", "Claude Opus 5.6", "qwen3:14b".
std::string serviceName(const UiContext& ui, const assistant::Setup& setup);
// Why a key or an address does not work.
std::string setupProblem(const UiContext& ui, const Error& error);

}  // namespace bitlody::ui::ai
