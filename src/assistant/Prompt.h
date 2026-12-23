#pragma once
// What the assistant is told about itself and about Bitlody. The same text for every song and every request, so that
// it is read from the cache; whatever changes is part of the messages.
#include <string>

namespace bitlody::assistant {
std::string systemPrompt();
}
