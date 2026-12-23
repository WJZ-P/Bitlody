#include "api/commands/support/OutputFiles.h"

#include "api/Session.h"
#include "api/commands/support/Paths.h"
#include "api/commands/support/Reading.h"

#include <algorithm>

namespace bitlody::cmd {

namespace {

// Four letters that stand for a file as it is now.
std::string confirmCode(const juce::File& file) {
    const std::string text = pathText(file) + "|" + std::to_string(file.getSize()) + "|" + std::to_string(file.getLastModificationTime().toMilliseconds());
    std::uint32_t h = 2166136261u;                      // FNV-1a
    for (const char c : text) h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
    std::string code;
    for (int i = 0; i < 4; ++i, h /= 32) code += "abcdefghjkmnpqrstuvwxyz23456789a"[h % 32];
    return code;
}

}  // namespace

juce::File outputFolder(Session& session) {
    if (session.songFile() != juce::File()) return session.songFile().getParentDirectory();
    return juce::File::getSpecialLocation(juce::File::userMusicDirectory).getChildFile("Bitlody");
}

juce::String legalFileName(const std::string& name) {
    const auto legal = juce::File::createLegalFileName(toJuce(name)).trim();
    return legal.isEmpty() ? juce::String("Song") : legal;
}

std::string sizeText(std::int64_t bytes) {
    const double size = static_cast<double>(bytes);
    return bytes >= 1000000 ? numberText(size / 1.0e6, 1) + " MB" : numberText(std::max(1.0, size / 1.0e3), 0) + " kB";
}

Result<OutputFile> chooseOutput(const CommandContext& context, const std::set<std::string>& own, const juce::File& wanted, const Args& args) {
    if (!wanted.exists()) return OutputFile{wanted, {}};
    if (!args.boolean("overwrite")) {
        const auto other = unusedFile(wanted);
        return OutputFile{other, fromJuce(wanted.getFileName()) + " exists already, so the new file is called " + fromJuce(other.getFileName()) + "."};
    }
    const auto code = confirmCode(wanted);
    if (context.actor.isAi() && own.count(pathText(wanted)) == 0 && args.text("confirm") != code)
        return makeError("needs_ok", "This replaces " + pathText(wanted) + " (" + sizeText(wanted.getSize()) + "), which was not written by you. Nothing was written.",
                         "Ask the user first. To go ahead, repeat the call with \"confirm\": \"" + code + "\". Without \"overwrite\" a new name is used.");
    return OutputFile{wanted, {}};
}

}  // namespace bitlody::cmd
