#pragma once
#include <json.hpp>

#include <string>

namespace bitlody {

// Insertion-ordered so that saved songs and API answers read in a sensible order.
using Json = nlohmann::ordered_json;

// Pretty printer for files people and AIs read: two-space indentation, but arrays that contain only
// plain values (a note, a colour list...) stay on one line.
std::string prettyJson(const Json& value);

// Rounds to `digits` decimals so that numbers print as 0.5 instead of 0.5000000001.
double roundTo(double value, int digits);

}  // namespace bitlody
