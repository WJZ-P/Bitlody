#pragma once
// Frozen tracks keep their editable source in the project. The engine and offline renderer
// see a pre-fader audio clip instead, so both paths share routing and mixer automation.
#include "core/Model.h"

namespace bitlody::engine {

ProjectPtr playbackProject(ProjectPtr source);
ProjectPtr isolatedInstrument(const Project& project, const Track& track);

}  // namespace bitlody::engine
