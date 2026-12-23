#pragma once
// Reads and changes whatever a ParamRef points to, the same way for a mixer strip ("volume", "send:t9"),
// a built-in device and a plug-in. Values are in plain units: dB, Hz, 0..1 for plug-ins.
#include "core/Model.h"
#include "devices/Param.h"

#include <optional>

namespace bitlody {

class Engine;

// Null when the parameter does not exist, or the plug-in that has it is not loaded.
std::optional<ParamSpec> findParamSpec(const Engine& engine, const Project& project, const ParamRef& target);

// The value in the song, without automation. Null when the track, device or send is gone. For a plug-in
// parameter that the song does not mention it is what the plug-in has now.
std::optional<double> paramInSong(const Engine& engine, const Project& project, TrackId track, const ParamRef& target, const ParamSpec& spec);

// False when there is nothing to change (the target is gone). The value is limited to the range of `spec`.
bool setParamInSong(Project& project, TrackId track, const ParamRef& target, const ParamSpec& spec, double value);

// What automation makes of the parameter at a position. Null when no lane is switched on for it.
std::optional<double> automatedValue(const Project& project, TrackId track, const ParamRef& target, const ParamSpec& spec, double tick);

}  // namespace bitlody
