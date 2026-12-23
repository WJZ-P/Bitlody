#pragma once
// `bitlody-cli setup`: tells how an AI program is connected to Bitlody, or does it.
#include <string>
#include <vector>

namespace bitlody::cli {

// `arguments`: [client] [--write] [--home <folder>] [--json]. Returns the exit code.
int runSetup(const std::vector<std::string>& arguments);

}  // namespace bitlody::cli
