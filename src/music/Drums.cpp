#include "music/Drums.h"

#include <algorithm>

namespace bitlody::music {

const std::vector<DrumSound>& drumSounds() {
    static const std::vector<DrumSound> sounds = {
        {36, "kick", "Kick", "底鼓", "bd k kick1 bassdrum bdrum"},
        {35, "kick2", "Acoustic kick", "原声底鼓", "bd2"},
        {38, "snare", "Snare", "军鼓", "sd sn s snare1"},
        {40, "snare2", "Electric snare", "电子军鼓", "sd2"},
        {39, "clap", "Clap", "拍手", "cp claps handclap"},
        {37, "rim", "Rim shot", "鼓边", "rs rimshot sidestick stick"},
        {42, "hat", "Closed hat", "闭合踩镲", "hh ch hihat hats chh closed closedhihat"},
        {44, "phat", "Pedal hat", "踏板踩镲", "ph pedal pedalhihat"},
        {46, "ohat", "Open hat", "开放踩镲", "oh open openhihat ohh"},
        {50, "tom1", "High tom", "高音嗵鼓", "ht hitom"},
        {48, "tom1b", "High mid tom", "中高音嗵鼓", ""},
        {47, "tom2", "Mid tom", "中音嗵鼓", "mt lowmidtom"},
        {45, "tom2b", "Low tom", "低音嗵鼓", "lt"},
        {43, "tom3", "Floor tom", "落地嗵鼓", "ft highfloortom"},
        {41, "tom3b", "Low floor tom", "低音落地嗵鼓", ""},
        {49, "crash", "Crash", "吊镲", "cr crash1 cymbal cym"},
        {57, "crash2", "Crash 2", "吊镲2", ""},
        {51, "ride", "Ride", "叮叮镲", "rd ride1"},
        {59, "ride2", "Ride 2", "叮叮镲2", ""},
        {53, "bell", "Ride bell", "镲帽", ""},
        {52, "china", "China", "中国镲", "chinese"},
        {55, "splash", "Splash", "水镲", ""},
        {54, "tamb", "Tambourine", "铃鼓", "tb"},
        {56, "cowbell", "Cowbell", "牛铃", "cb"},
        {58, "vibraslap", "Vibraslap", "颤响器", ""},
        {60, "perc1", "High bongo", "高音邦戈", "bongo1 perc bongo"},
        {61, "perc2", "Low bongo", "低音邦戈", "bongo2"},
        {62, "conga1", "Muted conga", "闷音康加", ""},
        {63, "conga2", "High conga", "高音康加", "conga"},
        {64, "conga3", "Low conga", "低音康加", ""},
        {65, "timbale1", "High timbale", "高音天巴", "timbale"},
        {66, "timbale2", "Low timbale", "低音天巴", ""},
        {67, "agogo1", "High agogo", "高音阿哥哥", "agogo"},
        {68, "agogo2", "Low agogo", "低音阿哥哥", ""},
        {69, "cabasa", "Cabasa", "卡巴萨", ""},
        {70, "shaker", "Shaker", "沙锤", "maracas shk sh"},
        {71, "whistle1", "Short whistle", "短哨", "whistle"},
        {72, "whistle2", "Long whistle", "长哨", ""},
        {73, "guiro1", "Short guiro", "短刮瓜", "guiro"},
        {74, "guiro2", "Long guiro", "长刮瓜", ""},
        {75, "claves", "Claves", "响棒", "clave"},
        {76, "block1", "High wood block", "高音木鱼", "woodblock block"},
        {77, "block2", "Low wood block", "低音木鱼", ""},
        {78, "cuica1", "Muted cuica", "闷音奎卡", "cuica"},
        {79, "cuica2", "Open cuica", "开音奎卡", ""},
        {80, "triangle1", "Muted triangle", "闷音三角铁", ""},
        {81, "triangle2", "Open triangle", "三角铁", "triangle"},
    };
    return sounds;
}

const DrumSound* findDrum(int pitch) noexcept {
    for (const auto& s : drumSounds())
        if (s.pitch == pitch) return &s;
    return nullptr;
}

namespace {

// Walks through two names at once, skipping what makes no difference.
bool sameName(std::string_view a, std::string_view b) noexcept {
    const auto next = [](std::string_view& s) {
        while (!s.empty() && (s.front() == ' ' || s.front() == '-' || s.front() == '_')) s.remove_prefix(1);
        if (s.empty()) return '\0';
        const char c = s.front();
        s.remove_prefix(1);
        return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    };
    for (;;) {
        const char x = next(a), y = next(b);
        if (x != y) return false;
        if (x == '\0') return true;
    }
}

}  // namespace

const DrumSound* findDrum(std::string_view name) noexcept {
    if (sameName(name, "")) return nullptr;
    for (const auto& s : drumSounds()) {
        if (sameName(name, s.id) || sameName(name, s.name) || sameName(name, s.nameZh)) return &s;
        std::string_view rest = s.aliases;
        while (!rest.empty()) {
            const std::string_view alias = rest.substr(0, rest.find(' '));
            if (sameName(name, alias)) return &s;
            rest.remove_prefix(std::min(rest.size(), alias.size() + 1));
        }
    }
    return nullptr;
}

}  // namespace bitlody::music
