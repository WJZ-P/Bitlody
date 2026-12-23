#pragma once
// Operations on clips that only gestures need so far. They follow the rules of core/Edit.h: a function does all of
// its work or returns an Error and leaves the project alone.
#include "core/Edit.h"
#include "core/Model.h"
#include "core/Result.h"

namespace bitlody::ui::arrange {

// Moves the content of a clip inside of its edges, as clip_slip does. It stops where the content or the file begins.
Result<void> slipClip(Project& project, ClipId id, Tick by);

// Pulls an edge and stretches the content to the new length: notes get longer, audio gets another tempo.
Result<void> stretchClip(Project& project, ClipId id, edit::Edge edge, Tick position);

// Repeats a clip up to `end`: a MIDI clip begins to loop, an audio clip gets copies behind it.
Result<void> repeatClip(Project& project, ClipId id, Tick end);

// A new track like the one `source` is, without its clips and automation, behind the last track that is not a return.
Result<TrackId> trackLike(Project& project, TrackId source);

}  // namespace bitlody::ui::arrange
