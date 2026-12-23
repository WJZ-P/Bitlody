#pragma once
// Writes notes into the song, from text (see music/NoteText.h) or from a list. Used by notes_write and by
// everything that makes notes of its own.
//
// Bars in the text are bars of the song. Every block may begin with what it belongs to. "[c14]", as notes_read
// writes it, means the content of that clip, so its repeats and linked clips change with it. A track name,
// "[Bass]", means what is heard on that track in these bars and nothing else: every bar goes into the clip that
// is there, clips grow when the text goes on directly behind them, and what is left over gets new clips.
#include "api/commands/support/Operations.h"

namespace bitlody::cmd {

// Parameters: "text" or "notes"; "track" or "clip" for lines without a target of their own; "bars"; and "mode", which
// is "replace" (default), "merge" or "clear".
Result<Outcome> writeNotes(EditScope& scope, const Args& args);

}  // namespace bitlody::cmd
