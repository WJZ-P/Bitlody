#pragma once
// The parameter that a command means: what an automation lane or a MIDI controller drives.
#include "api/commands/support/Operations.h"
#include "core/Model.h"
#include "devices/Param.h"

#include <string>

namespace bitlody::cmd {

struct Target {
    TrackId track;                      // owner of the parameter, also for device parameters
    ParamRef ref;
    ParamSpec spec;
    double fixed = 0.0;                 // the value without automation
};

// From the arguments "track", "device" and "param". "param" is "volume", "pan", "mute", "send:Reverb", a parameter
// of "device", or the id of an automation lane.
Result<Target> readTarget(EditScope& scope, const Args& args);
// A value for it in its own unit: "-6dB", "800Hz", "30R".
Result<double> readTargetValue(EditScope& scope, const Target& target, const Json& value, const std::string& name);

}  // namespace bitlody::cmd
