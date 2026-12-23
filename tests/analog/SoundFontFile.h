#pragma once
// Writes small SoundFont 2 files, so that the player can be tested without a large download.
#include <juce_core/juce_core.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::testing {

struct FontSample {
    std::vector<float> frames;
    int sampleRate = 44100, root = 60;
    int loopStart = 0, loopEnd = 0;                     // equal: no loop; the end is the first frame after it
};
struct FontZone {
    int sample = 0;
    int lowKey = 0, highKey = 127;
    std::vector<std::pair<int, int>> generators{};      // number and amount as in the SoundFont specification
};
struct FontProgram {
    std::string name;
    int bank = 0, program = 0;
    std::vector<FontZone> zones;
};

class FontWriter {
public:
    static std::string write(const std::vector<FontSample>& samples, const std::vector<FontProgram>& programs) {
        std::string audio, shdr;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            const FontSample& s = samples[i];
            const auto start = static_cast<std::uint32_t>(audio.size() / 2);
            for (const float f : s.frames) u16(audio, static_cast<int>(std::lround(std::clamp(f, -1.0f, 1.0f) * 32767.0f)));
            audio.append(46 * 2, '\0');                 // silence between samples, as the specification asks for
            text(shdr, "sample " + std::to_string(i), 20);
            u32(shdr, start);
            u32(shdr, start + static_cast<std::uint32_t>(s.frames.size()));
            u32(shdr, start + static_cast<std::uint32_t>(s.loopStart));
            u32(shdr, start + static_cast<std::uint32_t>(s.loopEnd));
            u32(shdr, static_cast<std::uint32_t>(s.sampleRate));
            shdr += static_cast<char>(s.root);
            shdr += '\0';
            u16(shdr, 0);
            u16(shdr, 1);                               // mono
        }
        text(shdr, "EOS", 46);

        // One instrument per program: the presets only refer to them.
        std::string phdr, pbag, pgen, inst, ibag, igen;
        int instrumentZones = 0;
        for (std::size_t i = 0; i < programs.size(); ++i) {
            const FontProgram& p = programs[i];
            text(phdr, p.name, 20);
            u16(phdr, p.program);
            u16(phdr, p.bank);
            u16(phdr, static_cast<int>(i));
            phdr.append(12, '\0');
            u16(pbag, static_cast<int>(pgen.size() / 4));
            u16(pbag, 0);
            u16(pgen, 41);                              // instrument
            u16(pgen, static_cast<int>(i));
            text(inst, p.name, 20);
            u16(inst, instrumentZones);
            for (const FontZone& z : p.zones) {
                u16(ibag, static_cast<int>(igen.size() / 4));
                u16(ibag, 0);
                u16(igen, 43);                          // key range
                u16(igen, z.lowKey | z.highKey << 8);
                for (const auto& [number, amount] : z.generators) {
                    u16(igen, number);
                    u16(igen, amount);
                }
                const FontSample& s = samples[static_cast<std::size_t>(z.sample)];
                u16(igen, 54);                          // loop
                u16(igen, s.loopEnd > s.loopStart ? 1 : 0);
                u16(igen, 53);                          // sample
                u16(igen, z.sample);
                ++instrumentZones;
            }
        }
        text(phdr, "EOP", 24);
        u16(phdr, static_cast<int>(programs.size()));
        phdr.append(12, '\0');
        u16(pbag, static_cast<int>(pgen.size() / 4));
        u16(pbag, 0);
        pgen.append(4, '\0');
        text(inst, "EOI", 20);
        u16(inst, instrumentZones);
        u16(ibag, static_cast<int>(igen.size() / 4));
        u16(ibag, 0);
        igen.append(4, '\0');

        const std::string info = chunk("ifil", std::string("\x02\x00\x01\x00", 4)) + chunk("INAM", "Bitlody tes" + std::string(1, '\0'));
        const std::string tables = chunk("phdr", phdr) + chunk("pbag", pbag) + chunk("pmod", std::string(10, '\0')) + chunk("pgen", pgen) + chunk("inst", inst)
                                 + chunk("ibag", ibag) + chunk("imod", std::string(10, '\0')) + chunk("igen", igen) + chunk("shdr", shdr);
        return chunk("RIFF", "sfbk" + chunk("LIST", "INFO" + info) + chunk("LIST", "sdta" + chunk("smpl", audio)) + chunk("LIST", "pdta" + tables));
    }

private:
    static void u16(std::string& to, int v) {
        to += static_cast<char>(v & 0xff);
        to += static_cast<char>(v >> 8 & 0xff);
    }
    static void u32(std::string& to, std::uint32_t v) {
        u16(to, static_cast<int>(v & 0xffff));
        u16(to, static_cast<int>(v >> 16));
    }
    static void text(std::string& to, std::string s, std::size_t size) {
        s.resize(size, '\0');
        to += s;
    }
    static std::string chunk(const std::string& id, const std::string& content) {
        std::string out = id;
        u32(out, static_cast<std::uint32_t>(content.size()));
        return out + content + (content.size() % 2 ? std::string(1, '\0') : std::string());
    }
};

// A tone with whole periods in its loop. `harmonics` of 1 is a sine, more make a saw.
inline FontSample fontTone(int periodFrames, int periods, int root, int harmonics = 1, bool loop = true, float level = 0.5f) {
    FontSample s;
    s.root = root;
    s.frames.resize(static_cast<std::size_t>(periodFrames * periods));
    for (std::size_t i = 0; i < s.frames.size(); ++i)
        for (int h = 1; h <= harmonics; ++h)
            s.frames[i] += level / static_cast<float>(h) * static_cast<float>(std::sin(2.0 * std::numbers::pi * h * static_cast<double>(i % static_cast<std::size_t>(periodFrames)) / periodFrames));
    if (loop) {
        s.loopStart = periodFrames;
        s.loopEnd = periodFrames * (periods - 1);
    }
    return s;
}

// A file that disappears with the test.
class TempFont {
public:
    explicit TempFont(const std::string& bytes) : file_(juce::File::createTempFile(".sf2")) { write(bytes); }
    ~TempFont() { file_.deleteFile(); }
    TempFont(const TempFont&) = delete;
    TempFont& operator=(const TempFont&) = delete;
    void write(const std::string& bytes) const {
        juce::FileOutputStream out(file_);
        out.setPosition(0);
        out.truncate();
        out.write(bytes.data(), bytes.size());
    }
    std::string path() const { return file_.getFullPathName().toStdString(); }

private:
    juce::File file_;
};

}  // namespace bitlody::testing
