#pragma once
// A dry render for audition or transcription, with the source clip at its original song time.
// Keeps all clip edits but excludes other clips, buses and master effects.
#include "core/Model.h"

namespace bitlody {

bool sameDryClip(const Clip& a, const Clip& b) noexcept;
ProjectPtr dryClipSong(const Project& song, Clip clip);

}  // namespace bitlody
