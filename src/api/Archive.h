#pragma once
// ZIP files, as the container of songs (SongFile.h). Beyond what juce::ZipFile does: files and entries of more
// than 4 GB (ZIP64), adding to an existing file without writing it anew, and finding the last complete state of
// a file whose writing was interrupted. Not for the audio thread.
#include "core/Result.h"

#include <juce_core/juce_core.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace bitlody {

struct ArchiveEntry {
    std::string name;                   // UTF-8, "/" between folders
    bool deflated = false;
    std::uint32_t crc = 0, time = 0;    // time in the format of ZIP
    std::uint64_t packed = 0, size = 0;
    std::uint64_t at = 0;               // where its header starts
    // The room it takes in the file, without its line in the directory.
    std::uint64_t bytes() const noexcept { return 30 + name.size() + (size >= 0xffffffffu ? 20 : 0) + packed; }
};

class ArchiveReader {
public:
    static Result<ArchiveReader> open(const juce::File& file);
    static bool looksLikeOne(const juce::File& file);   // by its first bytes

    const std::vector<ArchiveEntry>& entries() const noexcept { return entries_; }
    const ArchiveEntry* find(const std::string& name) const noexcept;
    bool wasRepaired() const noexcept { return repaired_; }     // the end was damaged; this is the state before

    Result<std::string> read(const ArchiveEntry& entry, std::uint64_t most) const;
    Result<void> extract(const ArchiveEntry& entry, const juce::File& to) const;
    // The packed bytes as they are, for copying an entry into another archive.
    std::unique_ptr<juce::InputStream> raw(const ArchiveEntry& entry) const;

private:
    juce::File file_;
    std::vector<ArchiveEntry> entries_;
    bool repaired_ = false;
};

class ArchiveWriter {
public:
    // Writes at the current position of `out`. `kept`: entries that are in the file already.
    explicit ArchiveWriter(juce::FileOutputStream& out, std::vector<ArchiveEntry> kept = {});

    Result<void> add(const std::string& name, const std::string& data, bool deflate);
    Result<void> addFile(const std::string& name, const juce::File& file);          // stored, not deflated
    Result<void> addRaw(const ArchiveEntry& entry, juce::InputStream& packed);
    // The directory at the end. Without it nothing that was added counts.
    Result<void> finish();

private:
    Result<void> begin(ArchiveEntry& entry);
    Result<void> failed() const;

    juce::FileOutputStream& out_;
    std::vector<ArchiveEntry> entries_;
};

}  // namespace bitlody
