#pragma once
// Files that commands write: where they go when nobody said, and what happens to a file that is there already.
#include "api/Command.h"
#include "core/Result.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <set>
#include <string>

namespace bitlody::cmd {

juce::File outputFolder(Session& session);              // next to the song, otherwise "Bitlody" in the music folder
juce::String legalFileName(const std::string& name);    // what every system accepts; "Song" when nothing is left
std::string sizeText(std::int64_t bytes);               // "12.4 MB"

struct OutputFile {
    juce::File file;
    std::string note;                                   // why it is not called as wanted; usually empty
};
// Files are never replaced silently: when one is there the new file gets another name. With the parameter "overwrite"
// it is replaced, but an AI has to ask the user first and then sends the code from the error as "confirm". Files in
// `own`, which this session has written itself, may always be replaced.
Result<OutputFile> chooseOutput(const CommandContext& context, const std::set<std::string>& own, const juce::File& wanted, const Args& args);

}  // namespace bitlody::cmd
