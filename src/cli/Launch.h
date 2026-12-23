#pragma once
#include <string>
#include <vector>

namespace bitlody::cli {

// Starts a program that lives on by itself: it shares no input or output with this one and does not end
// with it or with the terminal. On macOS `program` may be an application bundle, which opens behind the
// other windows, because the user is working in another program at that moment.
bool startDetached(const std::string& program, const std::vector<std::string>& arguments);

}  // namespace bitlody::cli
