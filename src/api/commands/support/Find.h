#pragma once
// Finds tracks, clips, devices, automation lanes and sounds from what a caller wrote: an id ("t4") or a
// unique name ("Bass", upper and lower case do not matter). Errors list what exists or comes close.
#include "api/commands/support/Reading.h"
#include "core/Model.h"
#include "core/Result.h"
#include "devices/Device.h"
#include "host/PluginHost.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bitlody::cmd {

// The names that come closest to a wrong one, best first; empty when nothing is similar.
std::vector<std::string> closest(std::string_view wanted, const std::vector<std::string>& names, std::size_t count = 3);
// "Did you mean ...?" from closest(), otherwise "<label>: a, b, c." with at most 20 names.
std::string suggestion(std::string_view wanted, const std::vector<std::string>& names, const std::string& label);
bool sameName(std::string_view a, std::string_view b);      // ignores case and blanks around it

Result<TrackId> findTrack(const Project& project, const std::string& text);         // also "master"
// `within`: look only on this track (empty = in the whole song).
Result<ClipId> findClip(const Project& project, const std::string& text, TrackId within = {});
// Also "Bass/EQ" (track/device), "instrument" for the instrument of `within`, and the type ("eq").
Result<DeviceId> findDevice(const Project& project, const std::string& text, TrackId within = {});

Result<MarkerId> findMarker(const Project& project, const std::string& text);       // markers and sections

// Parameter of a device by id ("cutoff") or name ("Cutoff", "截止"); -1 with an error text in `hint`.
Result<int> findParam(const std::vector<ParamSpec>& params, const std::string& text, const std::string& owner);

// Parses a list such as "drums, t4, Lead" or ["drums", "t4"].
Result<std::vector<TrackId>> findTracks(const Project& project, const Json& value, const std::string& name);

}  // namespace bitlody::cmd
