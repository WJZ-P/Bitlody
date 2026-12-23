#include "api/commands/support/MediaFiles.h"

#include "api/commands/support/Paths.h"

#include <algorithm>
#include <functional>

namespace bitlody::cmd {

namespace {

// Calls fn(Json& value) for every text under the key "sample", on all levels.
Result<void> eachSample(Json& state, const std::function<Result<void>(Json&)>& fn) {
    if (state.is_array())
        for (auto& e : state)
            if (auto r = eachSample(e, fn); !r) return r;
    if (state.is_object())
        for (auto it = state.begin(); it != state.end(); ++it) {
            if (it.key() == "sample" && it->is_string() && !it->get_ref<const std::string&>().empty()) {
                if (auto r = fn(*it); !r) return r;
            } else if (auto r = eachSample(*it, fn); !r) {
                return r;
            }
        }
    return {};
}

}  // namespace

Result<MediaId> importMedia(EditScope& s, const juce::File& file) {
    MediaPool& pool = s.session().engine().media();
    for (const auto& m : s.song.media)
        if (pool.fileOf(m) == file) return m.id;
    auto media = pool.import(file);
    if (!media) return media.error();
    for (const auto& m : s.song.media)
        if (m.file == media->file) return m.id;
    media->id = s.song.makeId<MediaId>();
    s.song.media.push_back(*media);
    return media->id;
}

Result<void> importSamples(EditScope& s, Json& state) {
    return eachSample(state, [&](Json& sample) -> Result<void> {
        const auto text = sample.get<std::string>();
        if (const auto id = MediaId::parse(text)) {
            if (s.song.findMedia(*id)) return {};
            return makeError("not_found", "sample: the song has no audio file " + text + ".", "Give the path of a file; it is imported.");
        }
        const auto file = readExistingFile(text, "sample", s.session().songFile().getParentDirectory());
        if (!file) return file.error();
        const auto id = importMedia(s, *file);
        if (!id) return id.error();
        sample = id->str();
        return {};
    });
}

Result<void> exportSamples(Session& session, const Project& project, Json& state, const juce::File& folder) {
    return eachSample(state, [&](Json& sample) -> Result<void> {
        const auto id = MediaId::parse(sample.get<std::string>());
        if (!id) return {};         // already a path
        const Media* media = project.findMedia(*id);
        const juce::File from = media ? session.engine().media().fileOf(*media) : juce::File();
        if (!from.existsAsFile()) return makeError("not_found", "The audio file of the sample " + (media ? "\"" + media->name + "\"" : id->str()) + " is missing.");
        juce::File to = from;
        if (folder != juce::File()) {
            to = folder.getChildFile(from.getFileName());
            if (!to.existsAsFile() || !to.hasIdenticalContentTo(from)) {
                to = unusedFile(to);
                if (!folder.createDirectory() || !from.copyFileTo(to)) return makeError("write_failed", "Could not write " + pathText(to) + ".", "Check that the settings folder is writable.");
            }
        }
        sample = pathText(to);
        return {};
    });
}

}  // namespace bitlody::cmd
