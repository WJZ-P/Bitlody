#include "api/Archive.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <utility>

namespace bitlody {

namespace {

constexpr std::uint32_t kLocal = 0x04034b50, kCentral = 0x02014b50, kEnd = 0x06054b50, kEnd64 = 0x06064b50, kLocator64 = 0x07064b50;
constexpr std::uint64_t kFull = 0xffffffffu;            // "the real value is in the ZIP64 part"
constexpr std::size_t kPiece = std::size_t{1} << 20;
constexpr std::uint16_t kUtf8 = 1 << 11;

// ------------------------------------------------------------------------------------------ checksum
using CrcTables = std::array<std::array<std::uint32_t, 256>, 8>;

constexpr CrcTables makeCrcTables() {
    CrcTables t{};
    for (std::uint32_t i = 0; i < 256; ++i) {
        std::uint32_t c = i;
        for (int k = 0; k < 8; ++k) c = (c >> 1) ^ ((c & 1u) != 0 ? 0xedb88320u : 0u);
        t[0][i] = c;
    }
    for (std::size_t n = 1; n < 8; ++n)
        for (std::size_t i = 0; i < 256; ++i) t[n][i] = (t[n - 1][i] >> 8) ^ t[0][t[n - 1][i] & 0xffu];
    return t;
}
constexpr CrcTables kCrc = makeCrcTables();

// Eight bytes at a time: recordings are large.
class Crc {
public:
    void add(const void* data, std::size_t bytes) noexcept {
        const auto* p = static_cast<const unsigned char*>(data);
        std::uint32_t c = value_;
        for (; bytes >= 8; bytes -= 8, p += 8) {
            const std::uint32_t low = c ^ (std::uint32_t{p[0]} | std::uint32_t{p[1]} << 8 | std::uint32_t{p[2]} << 16 | std::uint32_t{p[3]} << 24);
            c = kCrc[7][low & 0xffu] ^ kCrc[6][(low >> 8) & 0xffu] ^ kCrc[5][(low >> 16) & 0xffu] ^ kCrc[4][low >> 24] ^ kCrc[3][p[4]] ^ kCrc[2][p[5]] ^ kCrc[1][p[6]] ^ kCrc[0][p[7]];
        }
        for (; bytes > 0; --bytes, ++p) c = (c >> 8) ^ kCrc[0][(c ^ *p) & 0xffu];
        value_ = c;
    }
    std::uint32_t value() const noexcept { return ~value_; }

private:
    std::uint32_t value_ = 0xffffffffu;
};

// -------------------------------------------------------------------------------------------- numbers
void put(std::string& s, std::uint64_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) s.push_back(static_cast<char>((v >> (8 * i)) & 0xffu));
}

std::uint64_t get(const std::string& s, std::size_t at, int bytes) {
    std::uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v |= std::uint64_t{static_cast<unsigned char>(s[at + static_cast<std::size_t>(i)])} << (8 * i);
    return v;
}

std::uint32_t timeOf(const juce::Time& t) {
    const auto year = static_cast<std::uint32_t>(std::clamp(t.getYear(), 1980, 2107) - 1980);
    return year << 25 | static_cast<std::uint32_t>(t.getMonth() + 1) << 21 | static_cast<std::uint32_t>(t.getDayOfMonth()) << 16 | static_cast<std::uint32_t>(t.getHours()) << 11 |
           static_cast<std::uint32_t>(t.getMinutes()) << 5 | static_cast<std::uint32_t>(t.getSeconds() / 2);
}

std::string localHeader(const ArchiveEntry& e) {
    const bool large = e.size >= kFull || e.packed >= kFull;
    std::string s;
    put(s, kLocal, 4);
    put(s, large ? 45 : 20, 2);
    put(s, kUtf8, 2);
    put(s, e.deflated ? 8 : 0, 2);
    put(s, e.time, 4);
    put(s, e.crc, 4);
    put(s, large ? kFull : e.packed, 4);
    put(s, large ? kFull : e.size, 4);
    put(s, e.name.size(), 2);
    put(s, large ? 20 : 0, 2);
    s += e.name;
    if (large) {
        put(s, 1, 2);
        put(s, 16, 2);
        put(s, e.size, 8);
        put(s, e.packed, 8);
    }
    return s;
}

std::string centralHeader(const ArchiveEntry& e) {
    std::string extra;
    for (const std::uint64_t v : {e.size, e.packed, e.at})
        if (v >= kFull) put(extra, v, 8);
    std::string s;
    put(s, kCentral, 4);
    put(s, 45, 2);
    put(s, extra.empty() ? 20 : 45, 2);
    put(s, kUtf8, 2);
    put(s, e.deflated ? 8 : 0, 2);
    put(s, e.time, 4);
    put(s, e.crc, 4);
    put(s, std::min(e.packed, kFull), 4);
    put(s, std::min(e.size, kFull), 4);
    put(s, e.name.size(), 2);
    put(s, extra.empty() ? 0 : extra.size() + 4, 2);
    put(s, 0, 2);                       // comment
    put(s, 0, 2);                       // disk
    put(s, 0, 2);
    put(s, 0, 4);
    put(s, std::min(e.at, kFull), 4);
    s += e.name;
    if (!extra.empty()) {
        put(s, 1, 2);
        put(s, extra.size(), 2);
        s += extra;
    }
    return s;
}

// -------------------------------------------------------------------------------------------- reading
std::string bytesAt(juce::InputStream& in, std::uint64_t at, std::uint64_t count) {
    std::string s(static_cast<std::size_t>(count), '\0');
    if (!in.setPosition(static_cast<juce::int64>(at))) return {};
    std::size_t done = 0;
    while (done < s.size()) {
        const int n = in.read(s.data() + done, static_cast<int>(std::min(s.size() - done, kPiece)));
        if (n <= 0) return {};
        done += static_cast<std::size_t>(n);
    }
    return s;
}

// The directory that ends with the record at `end`; false when it is not one or not complete.
bool readDirectory(juce::InputStream& in, std::uint64_t end, std::vector<ArchiveEntry>& entries) {
    const auto record = bytesAt(in, end, 22);
    if (record.size() != 22 || get(record, 0, 4) != kEnd) return false;
    std::uint64_t count = get(record, 10, 2), size = get(record, 12, 4), at = get(record, 16, 4), last = end;
    if (count == 0xffff || size == kFull || at == kFull) {
        if (end < 20) return false;
        const auto locator = bytesAt(in, end - 20, 20);
        if (locator.size() != 20 || get(locator, 0, 4) != kLocator64) return false;
        last = get(locator, 8, 8);
        if (last > end - 20) return false;
        const auto large = bytesAt(in, last, 56);
        if (large.size() != 56 || get(large, 0, 4) != kEnd64) return false;
        count = get(large, 32, 8);
        size = get(large, 40, 8);
        at = get(large, 48, 8);
    }
    if (size > last || at != last - size || size > (std::uint64_t{1} << 30)) return false;
    const auto text = bytesAt(in, at, size);
    if (text.size() != size) return false;
    entries.clear();
    std::size_t p = 0;
    for (std::uint64_t i = 0; i < count; ++i) {
        if (p + 46 > text.size() || get(text, p, 4) != kCentral) return false;
        const auto name = static_cast<std::size_t>(get(text, p + 28, 2)), extra = static_cast<std::size_t>(get(text, p + 30, 2)), comment = static_cast<std::size_t>(get(text, p + 32, 2));
        if (p + 46 + name + extra + comment > text.size()) return false;
        ArchiveEntry e;
        const auto method = get(text, p + 10, 2);
        if (method != 0 && method != 8) return false;
        e.deflated = method == 8;
        e.time = static_cast<std::uint32_t>(get(text, p + 12, 4));
        e.crc = static_cast<std::uint32_t>(get(text, p + 16, 4));
        e.packed = get(text, p + 20, 4);
        e.size = get(text, p + 24, 4);
        e.at = get(text, p + 42, 4);
        e.name = text.substr(p + 46, name);
        for (std::size_t x = p + 46 + name, stop = x + extra; x + 4 <= stop;) {
            const auto kind = get(text, x, 2);
            const auto length = static_cast<std::size_t>(get(text, x + 2, 2));
            if (x + 4 + length > stop) break;
            if (kind == 1) {
                std::size_t from = x + 4;
                for (std::uint64_t* v : {&e.size, &e.packed, &e.at})
                    if (*v == kFull) {
                        if (from + 8 > x + 4 + length) return false;
                        *v = get(text, from, 8);
                        from += 8;
                    }
            }
            x += 4 + length;
        }
        if (e.at >= at || e.packed > at - e.at || (!e.deflated && e.packed != e.size)) return false;
        entries.push_back(std::move(e));
        p += 46 + name + extra + comment;
    }
    return true;
}

Error damaged(const juce::File& file) { return makeError("bad_file", file.getFileName().toStdString() + " is damaged."); }

}  // namespace

bool ArchiveReader::looksLikeOne(const juce::File& file) {
    juce::FileInputStream in(file);
    char head[4] = {};
    return in.openedOk() && in.read(head, 4) == 4 && head[0] == 'P' && head[1] == 'K' && head[2] == 3 && head[3] == 4;
}

Result<ArchiveReader> ArchiveReader::open(const juce::File& file) {
    juce::FileInputStream in(file);
    if (!in.openedOk()) return makeError("read_failed", "Could not read " + file.getFullPathName().toStdString() + ".");
    ArchiveReader reader;
    reader.file_ = file;
    const auto length = static_cast<std::uint64_t>(in.getTotalLength());
    if (length < 22) return damaged(file);
    // Normally the record is the very end. Otherwise something was being added when the program or the computer
    // stopped: everything from before is still in place, so the last complete directory further ahead is valid.
    if (readDirectory(in, length - 22, reader.entries_)) return reader;
    std::uint64_t stop = length - 22;           // records may start before this
    while (stop > 0) {
        const std::uint64_t from = stop > kPiece ? stop - kPiece : 0;
        const auto text = bytesAt(in, from, std::min<std::uint64_t>(stop - from + 3, length - from));
        for (std::size_t i = text.size() < 4 ? 0 : text.size() - 3; i-- > 0;)
            if (text[i] == 'P' && get(text, i, 4) == kEnd && readDirectory(in, from + i, reader.entries_)) {
                reader.repaired_ = true;
                return reader;
            }
        stop = from;
    }
    return damaged(file);
}

const ArchiveEntry* ArchiveReader::find(const std::string& name) const noexcept {
    const auto i = std::find_if(entries_.begin(), entries_.end(), [&](const ArchiveEntry& e) { return e.name == name; });
    return i == entries_.end() ? nullptr : &*i;
}

std::unique_ptr<juce::InputStream> ArchiveReader::raw(const ArchiveEntry& e) const {
    auto in = std::make_unique<juce::FileInputStream>(file_);
    if (!in->openedOk()) return nullptr;
    const auto header = bytesAt(*in, e.at, 30);
    if (header.size() != 30 || get(header, 0, 4) != kLocal) return nullptr;
    const auto start = e.at + 30 + get(header, 26, 2) + get(header, 28, 2);
    return std::make_unique<juce::SubregionStream>(in.release(), static_cast<juce::int64>(start), static_cast<juce::int64>(e.packed), true);
}

Result<std::string> ArchiveReader::read(const ArchiveEntry& e, std::uint64_t most) const {
    if (e.size > most) return makeError("too_large", e.name + " in " + file_.getFileName().toStdString() + " is too large.");
    auto in = raw(e);
    if (in == nullptr) return damaged(file_);
    if (e.deflated) in = std::make_unique<juce::GZIPDecompressorInputStream>(in.release(), true, juce::GZIPDecompressorInputStream::deflateFormat, static_cast<juce::int64>(e.size));
    std::string text(static_cast<std::size_t>(e.size), '\0');
    std::size_t done = 0;
    while (done < text.size()) {
        const int n = in->read(text.data() + done, static_cast<int>(std::min(text.size() - done, kPiece)));
        if (n <= 0) return damaged(file_);
        done += static_cast<std::size_t>(n);
    }
    Crc crc;
    crc.add(text.data(), text.size());
    if (crc.value() != e.crc) return damaged(file_);
    return text;
}

Result<void> ArchiveReader::extract(const ArchiveEntry& e, const juce::File& to) const {
    auto in = raw(e);
    if (in == nullptr) return damaged(file_);
    if (e.deflated) in = std::make_unique<juce::GZIPDecompressorInputStream>(in.release(), true, juce::GZIPDecompressorInputStream::deflateFormat, static_cast<juce::int64>(e.size));
    Crc crc;
    std::uint64_t left = e.size;
    {
        juce::FileOutputStream out(to);
        if (!out.openedOk() || !out.setPosition(0) || out.truncate().failed()) return makeError("write_failed", "Could not write " + to.getFullPathName().toStdString() + ".");
        std::vector<char> piece(static_cast<std::size_t>(std::min<std::uint64_t>(std::max<std::uint64_t>(left, 1), kPiece)));
        while (left > 0) {
            const int n = in->read(piece.data(), static_cast<int>(std::min<std::uint64_t>(left, piece.size())));
            if (n <= 0) break;
            crc.add(piece.data(), static_cast<std::size_t>(n));
            if (!out.write(piece.data(), static_cast<std::size_t>(n))) return makeError("write_failed", "Could not write " + to.getFullPathName().toStdString() + ".", "Check that there is space on the disk.");
            left -= static_cast<std::uint64_t>(n);
        }
    }
    return left == 0 && crc.value() == e.crc ? Result<void>() : Result<void>(damaged(file_));
}

// -------------------------------------------------------------------------------------------- writing
ArchiveWriter::ArchiveWriter(juce::FileOutputStream& out, std::vector<ArchiveEntry> kept) : out_(out), entries_(std::move(kept)) {}

Result<void> ArchiveWriter::failed() const { return makeError("write_failed", "Could not write " + out_.getFile().getFullPathName().toStdString() + ".", "Check that the folder is writable and that there is space on the disk."); }

Result<void> ArchiveWriter::begin(ArchiveEntry& e) {
    e.at = static_cast<std::uint64_t>(out_.getPosition());
    if (e.time == 0) e.time = timeOf(juce::Time::getCurrentTime());
    const auto header = localHeader(e);
    return out_.write(header.data(), header.size()) ? Result<void>() : failed();
}

Result<void> ArchiveWriter::add(const std::string& name, const std::string& data, bool deflate) {
    ArchiveEntry e;
    e.name = name;
    e.deflated = deflate;
    e.size = data.size();
    Crc crc;
    crc.add(data.data(), data.size());
    e.crc = crc.value();
    juce::MemoryOutputStream packed;
    if (deflate) {
        juce::GZIPCompressorOutputStream press(packed, 6, juce::GZIPCompressorOutputStream::windowBitsRaw);
        press.write(data.data(), data.size());
        press.flush();
    } else {
        packed.write(data.data(), data.size());
    }
    e.packed = packed.getDataSize();
    if (auto r = begin(e); !r) return r;
    if (!out_.write(packed.getData(), packed.getDataSize())) return failed();
    entries_.push_back(std::move(e));
    return {};
}

Result<void> ArchiveWriter::addFile(const std::string& name, const juce::File& file) {
    juce::FileInputStream in(file);
    if (!in.openedOk()) return makeError("read_failed", "Could not read " + file.getFullPathName().toStdString() + ".");
    ArchiveEntry e;
    e.name = name;
    e.size = e.packed = static_cast<std::uint64_t>(in.getTotalLength());
    e.time = timeOf(file.getLastModificationTime());
    if (auto r = begin(e); !r) return r;
    Crc crc;
    std::uint64_t left = e.size;
    std::vector<char> piece(kPiece);
    while (left > 0) {
        const int n = in.read(piece.data(), static_cast<int>(std::min<std::uint64_t>(left, piece.size())));
        if (n <= 0) return makeError("read_failed", "Could not read all of " + file.getFullPathName().toStdString() + ".");
        crc.add(piece.data(), static_cast<std::size_t>(n));
        if (!out_.write(piece.data(), static_cast<std::size_t>(n))) return failed();
        left -= static_cast<std::uint64_t>(n);
    }
    // Only now the checksum is known.
    e.crc = crc.value();
    const auto end = out_.getPosition();
    const auto header = localHeader(e);
    if (!out_.setPosition(static_cast<juce::int64>(e.at)) || !out_.write(header.data(), header.size()) || !out_.setPosition(end)) return failed();
    entries_.push_back(std::move(e));
    return {};
}

Result<void> ArchiveWriter::addRaw(const ArchiveEntry& entry, juce::InputStream& packed) {
    ArchiveEntry e = entry;
    if (auto r = begin(e); !r) return r;
    if (out_.writeFromInputStream(packed, static_cast<juce::int64>(e.packed)) != static_cast<juce::int64>(e.packed)) return failed();
    entries_.push_back(std::move(e));
    return {};
}

Result<void> ArchiveWriter::finish() {
    // What the directory points to has to be on the disk before the directory is.
    out_.flush();
    if (out_.getStatus().failed()) return failed();
    const auto at = static_cast<std::uint64_t>(out_.getPosition());
    std::string s;
    for (const auto& e : entries_) s += centralHeader(e);
    const std::uint64_t size = s.size(), count = entries_.size();
    if (count >= 0xffff || size >= kFull || at >= kFull) {
        const std::uint64_t record = at + size;
        put(s, kEnd64, 4);
        put(s, 44, 8);
        put(s, 45, 2);
        put(s, 45, 2);
        put(s, 0, 4);
        put(s, 0, 4);
        put(s, count, 8);
        put(s, count, 8);
        put(s, size, 8);
        put(s, at, 8);
        put(s, kLocator64, 4);
        put(s, 0, 4);
        put(s, record, 8);
        put(s, 1, 4);
    }
    put(s, kEnd, 4);
    put(s, 0, 2);
    put(s, 0, 2);
    put(s, std::min<std::uint64_t>(count, 0xffff), 2);
    put(s, std::min<std::uint64_t>(count, 0xffff), 2);
    put(s, std::min(size, kFull), 4);
    put(s, std::min(at, kFull), 4);
    put(s, 0, 2);
    if (!out_.write(s.data(), s.size())) return failed();
    out_.flush();
    return out_.getStatus().failed() ? failed() : Result<void>();
}

}  // namespace bitlody
