#pragma once
// Audio files that become part of the song: imported clips and the samples of devices.
#include "api/commands/support/Operations.h"
#include "core/Json.h"

#include <juce_core/juce_core.h>

namespace bitlody::cmd {

// Copies an audio file into the media folder of the song and lists it in the project. A file that the song
// already uses is listed only once.
Result<MediaId> importMedia(EditScope& scope, const juce::File& file);

// Device states name samples by media id or by file: {"sample": "f4"}, {"pads": {"kick": {"sample": "C:/kick.wav"}}}.
// Imports the files, so that the song still works when they are moved or the song is given to somebody else.
Result<void> importSamples(EditScope& scope, Json& state);

// The other way round, for presets, which outlive the song: copies the samples into `folder` and names them by
// path. Without a folder the files stay where they are.
Result<void> exportSamples(Session& session, const Project& project, Json& state, const juce::File& folder);

}  // namespace bitlody::cmd
