#pragma once
// Errors are written for AIs and scripts, in English. This is what a person reads in the window.
#include "core/Result.h"

#include <string>

namespace bitlody {

// In English the message as it is. In Chinese a sentence for its code; where the code says too little, the original
// follows in brackets.
std::string errorText(const Error& error, bool chinese);

}  // namespace bitlody
