#include "api/server/CommandSearch.h"

#include "api/server/Text.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <string_view>
#include <utility>

namespace bitlody::server {

namespace {

// Words that say nothing about a command.
constexpr const char* kNoise[] = {"a", "an", "the", "to", "of", "in", "on", "for", "and", "or", "how", "i", "my", "me", "with", "all", "this", "that", "is", "it", "do", "can", "from", "by", "at", "please", "make", "turn"};

// Other words for what the names of commands are made of. A query word counts as found when one of its
// alternatives is; the word itself counts a little more.
constexpr std::pair<std::string_view, const char*> kAlternatives[] = {
    {"delete", "remove"}, {"erase", "remove clear"}, {"cut", "split"}, {"slice", "split"}, {"chop", "split"}, {"copy", "duplicate"}, {"clone", "duplicate"}, {"create", "add new"}, {"new", "add"}, {"rename", "set name"},
    {"change", "set"}, {"modify", "set"}, {"adjust", "set"},
    {"volume", "level db"}, {"louder", "volume level db"}, {"quieter", "volume level db"}, {"bpm", "tempo"}, {"speed", "tempo"}, {"signature", "meter"}, {"scale", "key"}, {"render", "export"}, {"bounce", "export"},
    {"mp3", "export"}, {"wav", "export audio"}, {"vst", "plugin"}, {"vst3", "plugin"}, {"effect", "device"}, {"instrument", "device"}, {"synth", "device"}, {"sound", "library preset device"}, {"picture", "screenshot look"},
    {"click", "metronome"}, {"section", "marker"}, {"part", "marker clip"}, {"revert", "undo history"}, {"quantise", "quantize"}, {"colour", "color"}, {"theme", "settings"}, {"language", "settings"}, {"option", "settings"},
    {"轨道", "track"}, {"音轨", "track"}, {"片段", "clip"}, {"音符", "note"}, {"和弦", "chord generate"}, {"鼓", "drum"}, {"贝斯", "bass"}, {"旋律", "melody generate note"}, {"音量", "volume level db"}, {"声像", "pan"},
    {"发送", "send"}, {"混响", "reverb device"}, {"延迟", "delay device"}, {"均衡", "eq device"}, {"压缩", "compressor device"}, {"效果", "effect device"}, {"乐器", "instrument device"}, {"音色", "preset library device"},
    {"预设", "preset"}, {"插件", "plugin device"}, {"参数", "param device"}, {"自动化", "automation"}, {"速度", "tempo"}, {"拍号", "meter"}, {"调性", "key"}, {"保存", "save"}, {"另存", "save"}, {"打开", "open"}, {"新建", "new add"},
    {"导出", "export"}, {"导入", "import add"}, {"录音", "record"}, {"播放", "play transport"}, {"停止", "stop"}, {"撤销", "undo history"}, {"重做", "redo history"}, {"历史", "history"}, {"提案", "proposal"},
    {"截图", "screenshot look"}, {"设置", "settings set"}, {"复制", "duplicate copy"}, {"删除", "remove delete"}, {"改名", "rename set"}, {"重命名", "rename set"}, {"修改", "set"}, {"更改", "set"}, {"调整", "set"}, {"小节", "bar time"}, {"分割", "split"}, {"切开", "split"}, {"静音", "mute"},
    {"独奏", "solo"}, {"量化", "quantize"}, {"移调", "transpose"}, {"段落", "marker section"}, {"标记", "marker"}, {"循环", "loop"}, {"节拍器", "metronome"}, {"分析", "analyze"}, {"响度", "analyze loudness"},
    {"选择", "select"}, {"选中", "select"}, {"颜色", "color"}, {"分组", "group"}, {"编组", "group"}, {"冻结", "freeze"},
};
constexpr double kAlternative = 0.9;

struct Wanted {
    std::vector<std::vector<std::string>> words;        // each with its alternatives; English, lower case
    std::vector<std::string> chinese;                   // pairs of characters
};

bool isWordChar(char c) { return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9'); }

std::vector<std::string> wordsOf(std::string_view text) {
    std::vector<std::string> out;
    std::string word;
    for (const char raw : text) {
        const char c = raw >= 'A' && raw <= 'Z' ? static_cast<char>(raw - 'A' + 'a') : raw;
        if (isWordChar(c)) word += c;
        else if (!word.empty()) out.push_back(std::exchange(word, {}));
    }
    if (!word.empty()) out.push_back(std::move(word));
    return out;
}

// Neighbouring pairs of the characters outside ASCII: Chinese has no blanks between words, and pairs are
// what most of its words are made of.
std::vector<std::string> pairsOf(const std::string& text) {
    std::vector<std::string> out;
    std::string previous;
    std::size_t run = 0;
    for (std::size_t i = 0; i < text.size();) {
        const auto lead = static_cast<unsigned char>(text[i]);
        const std::size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        const std::string character = text.substr(i, length);
        i += length;
        if (length == 1) {
            if (run == 1) out.push_back(previous);
            run = 0;
            continue;
        }
        if (++run > 1) out.push_back(previous + character);
        previous = character;
    }
    if (run == 1) out.push_back(previous);
    return out;
}

Wanted read(const std::string& query) {
    Wanted w;
    for (auto& word : wordsOf(query)) {
        if (std::any_of(std::begin(kNoise), std::end(kNoise), [&](const char* noise) { return word == noise; })) continue;
        std::vector<std::string> group = {word};
        for (const auto& [from, to] : kAlternatives)
            if (word == from || (word.size() > from.size() && word.compare(0, from.size(), from) == 0 && word.substr(from.size()) == "s"))
                for (auto& other : wordsOf(to)) group.push_back(std::move(other));
        w.words.push_back(std::move(group));
    }
    for (const auto& [from, to] : kAlternatives)
        if (!isWordChar(from.front()) && query.find(from) != std::string::npos) w.words.push_back(wordsOf(to));
    w.chinese = pairsOf(query);
    return w;
}

// 1 for the same word, less for "render" and "rendering".
double likeness(const std::string& a, const std::string& b) {
    if (a == b) return 1.0;
    const auto shorter = std::min(a.size(), b.size()), longer = std::max(a.size(), b.size());
    if (shorter < 3 || longer - shorter > 4 || a.compare(0, shorter, b, 0, shorter) != 0) return 0.0;
    return longer - shorter == 1 ? 0.95 : 0.7;
}

double best(const std::string& word, const std::vector<std::string>& among) {
    double found = 0.0;
    for (const auto& other : among) found = std::max(found, likeness(word, other));
    return found;
}

double scoreOf(const Command& c, const Wanted& w) {
    std::string params;
    for (const auto& p : c.params) params += p.name + " ";
    const auto name = wordsOf(c.name), title = wordsOf(c.title), description = wordsOf(c.description), parameters = wordsOf(params);
    double total = 0.0;
    std::size_t hits = 0;
    const auto count = [&](double score) {
        total += score;
        hits += score > 0.0 ? 1u : 0u;
    };
    for (const auto& group : w.words) {
        double found = 0.0;
        for (const auto& word : group) {
            const double score = std::max({10.0 * best(word, name), 7.0 * best(word, title), 3.0 * best(word, parameters), 3.0 * best(word, description)});
            found = std::max(found, &word == &group.front() ? score : score * kAlternative);
        }
        count(found);
    }
    for (const auto& pair : w.chinese) count(c.titleZh.find(pair) != std::string::npos ? 8.0 : 0.0);
    const std::size_t asked = w.words.size() + w.chinese.size();
    // Names with fewer words that were not asked for are closer: "clip_split" before "clip_split_at_markers".
    return asked == 0 ? 0.0 : total * static_cast<double>(hits) / static_cast<double>(asked) - 0.1 * static_cast<double>(name.size());
}

}  // namespace

std::vector<const Command*> searchCommands(const CommandRegistry& registry, const std::string& query) {
    const Wanted wanted = read(query);
    std::vector<std::pair<double, const Command*>> ranked;
    for (const auto& c : registry.all())
        if (const double score = scoreOf(*c, wanted); score >= 1.0) ranked.emplace_back(score, c.get());
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<const Command*> out;
    for (const auto& [score, command] : ranked)
        if (score >= ranked.front().first * 0.2) out.push_back(command);
    return out;
}

}  // namespace bitlody::server
