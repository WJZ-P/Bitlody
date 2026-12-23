#include "ui/ai/Suggestions.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui::ai {

namespace {

constexpr Tick kBar = 4 * kTicksPerBeat;

bool isDrums(const Track& t) {
    return std::any_of(t.devices.begin(), t.devices.end(), [](const auto& d) { return d->type == "drums"; });
}

// By name, or because its first clip stays low.
bool isBass(const Track& t) {
    const std::string name = assistant::lowerCase(t.name);
    for (const char* word : {"bass", "贝斯", "低音", "贝司"})
        if (name.find(word) != std::string::npos) return true;
    if (isDrums(t)) return false;
    for (const auto& c : t.clips) {
        const auto& notes = c->midi->notes;
        if (c->type != ClipType::midi || notes.empty()) continue;
        long sum = 0;
        const std::size_t count = std::min<std::size_t>(notes.size(), 64);
        for (std::size_t i = 0; i < count; ++i) sum += notes[i].pitch;
        return sum < 46 * static_cast<long>(count);
    }
    return false;
}

struct Song {
    int clips = 0, tracks = 0;              // tracks with clips
    bool drums = false, bass = false, tuned = false;
    explicit Song(const Project& p) {
        for (const auto& t : p.tracks) {
            if (t->clips.empty()) continue;
            ++tracks;
            clips += static_cast<int>(t->clips.size());
            const bool d = isDrums(*t), b = !d && isBass(*t);
            drums = drums || d;
            bass = bass || b;
            tuned = tuned || (!d && !b);
        }
    }
};

void beginnings(std::vector<Suggestion>& out) {
    out.push_back({"drum", {"Start with a beat", "先来一段鼓"}, {"Set the tempo to 88 and write a laid-back 4-bar boom-bap drum pattern.", "把速度设为 88，写 4 小节松弛的 boom-bap 鼓点。"}});
    out.push_back({"piano-keys", {"Chords to build on", "写一组和弦"}, {"Write 8 bars of chords in A minor for a warm electric piano, with smooth voice leading.", "用温暖的电钢琴写 8 小节 A 小调和弦，声部连接要顺。"}});
    out.push_back({"music-notes", {"A small 8-bit tune", "做一首 8-bit 小曲"}, {"Make a 16-bar chiptune sketch: drums, bass, chords and a catchy lead.", "做一首 16 小节的 8-bit 小样：鼓、贝斯、和弦，再加一条抓耳的主旋律。"}});
    out.push_back({"question", {"What can you do?", "你能做什么？"}, {"What can you do in Bitlody? Answer in a few lines.", "你能在 Bitlody 里做什么？用几句话说明。"}});
}

void forClip(std::vector<Suggestion>& out, const Clip& clip, const Track& track) {
    if (clip.type == ClipType::audio) {
        out.push_back({"magic-wand", {"Clean it up", "让它更干净"}, {"Clean this up: cut rumble and harsh frequencies, and even out the level.", "清理一下这段录音：去掉低频噪声和刺耳的频段，让音量更平稳。"}});
        out.push_back({"drum", {"Drums for it", "为它配鼓"}, {"Write drums that fit this recording.", "写一段适合这段录音的鼓。"}});
    } else if (isDrums(track)) {
        out.push_back({"drum", {"Add a fill", "加一个过门"}, {"Add a drum fill at the end of this clip that leads into the next part.", "在这个片段结尾加一个过门，带进下一段。"}});
        out.push_back({"waveform", {"More groove", "更有律动"}, {"Give this beat more groove with ghost notes and small changes of velocity.", "用幽灵音和细微的力度变化，让这段节奏更有律动。"}});
    } else {
        out.push_back({"shuffle", {"Vary the second half", "后半段加点变化"}, {"Vary the second half of this clip so that it does not just repeat itself.", "让这个片段的后半段有些变化，不要只是重复。"}});
        out.push_back({"plus", {"Add a harmony", "配一条和声"}, {"Write a harmony for this on a new track, softer than the original.", "为这一段在新轨道上写一条和声，比原来的轻一些。"}});
        out.push_back({"music-notes", {"Continue it", "往下续写"}, {"Continue this for 4 more bars in the same style.", "按同样的风格再续写 4 小节。"}});
    }
}

void forTrack(std::vector<Suggestion>& out, const Track& track) {
    if (track.type == TrackType::instrument) out.push_back({"sliders-horizontal", {"A better sound", "换个更合适的音色"}, {"Find a sound for this track that fits the song better, and set it.", "给这条轨道换一个更适合这首歌的音色。"}});
    out.push_back({"faders", {"Bring it forward", "让它更靠前"}, {"Bring this track forward in the mix without making it much louder.", "让这条轨道在混音里更靠前，但不要只是调大音量。"}});
}

void forSong(std::vector<Suggestion>& out, const Project& p, const Song& song) {
    if (!song.drums) out.push_back({"drum", {"Add drums", "加一段鼓"}, {"Write drums that carry this song, with a small fill every 8 bars.", "为这首歌写一段鼓，每 8 小节加一个小过门。"}});
    if (!song.bass && (song.tuned || song.drums)) out.push_back({"piano-roll", {"Add a bass line", "加一条贝斯"}, {"Write a bass line that follows the chords and locks in with the drums.", "写一条贝斯线，跟着和弦走，并和鼓咬合。"}});
    if (song.tracks >= 4) out.push_back({"ear", {"Check the mix", "检查一下混音"}, {"Listen to the mix and tell me the three things that would help most. Do not change anything yet.", "听一遍混音，告诉我最该改的三处，先不要动手。"}});
    if (p.contentEnd() <= 32 * kBar && song.tracks >= 3) out.push_back({"arrows-left-right", {"Make it a whole song", "扩展成完整的歌"}, {"Arrange this into a whole song with an intro, a verse, a chorus and an ending.", "把它编成一首完整的歌：前奏、主歌、副歌和结尾。"}});
}

// "Shall I start with the bass?"
bool endsWithQuestion(const std::string& answer) {
    const std::string end = answer.size() > 60 ? answer.substr(answer.size() - 60) : answer;
    return end.find('?') != std::string::npos || end.find("？") != std::string::npos;
}

// After an answer.
void follow(std::vector<Suggestion>& out, const assistant::Turn& turn, const std::string& answer) {
    if (turn.reverted) {
        out.push_back({"shuffle", {"Another idea", "换个思路"}, {"I took that back. Try something quite different.", "我撤销了。换个完全不同的思路试试。"}});
        return;
    }
    if (endsWithQuestion(answer)) out.push_back({"check", {"Go ahead", "就这么做"}, {"Good, please do that.", "好，就这么做。"}});
    if (turn.edits == 0 && turn.proposal.empty()) return;
    out.push_back({"shuffle", {"Another version", "再来一个版本"}, {"Make another version with a different idea.", "换个思路，再做一个版本。"}});
    out.push_back({"minus", {"Keep it simpler", "再克制一点"}, {"Make it simpler and softer, so that it supports the rest.", "再简单、再轻一点，让它衬托其他声部。"}});
    out.push_back({"question", {"What did you change?", "改了什么？"}, {"What exactly did you change, and why?", "具体改了什么？为什么这样改？"}});
}

// What is selected first, then the song as a whole.
void forSituation(std::vector<Suggestion>& out, const Project& p, const EditorState& editor, const Song& song) {
    if (song.clips == 0) {
        beginnings(out);
        return;
    }
    std::vector<Suggestion> here;
    const Track* owner = nullptr;
    const Clip* clip = p.findClip(editor.clip, &owner);
    if (clip != nullptr) forClip(here, *clip, *owner);
    else if (const Track* t = p.findTrack(editor.track); t != nullptr && t->type != TrackType::master) forTrack(here, *t);
    if (here.size() > 2) here.resize(2);            // room for the song as a whole
    out.insert(out.end(), here.begin(), here.end());
    forSong(out, p, song);
}

}  // namespace

std::vector<Suggestion> suggestionsFor(const Project& p, const EditorState& editor, const assistant::Conversation& conversation, std::size_t most) {
    std::vector<Suggestion> out;
    const Song song(p);
    if (!conversation.turns.empty()) {
        // Nobody wants to go on right after an error; what helps then is on its notice.
        const auto& last = conversation.entries.empty() ? assistant::Entry() : conversation.entries.back();
        if (last.kind == assistant::Entry::Kind::notice) return out;
        const auto& turn = conversation.turns.back();
        follow(out, turn, last.text);
        // After mere talk something else may be wanted just as well.
        if (turn.edits == 0 && turn.proposal.empty()) forSituation(out, p, editor, song);
    } else {
        forSituation(out, p, editor, song);
    }
    // What was asked in this conversation already is no news.
    const auto asked = [&](const Suggestion& s) {
        return std::any_of(conversation.entries.begin(), conversation.entries.end(), [&](const assistant::Entry& e) { return e.kind == assistant::Entry::Kind::user && (e.text == s.text.en || e.text == s.text.zh); });
    };
    if (conversation.turns.empty() || conversation.turns.back().edits == 0) out.erase(std::remove_if(out.begin(), out.end(), asked), out.end());
    if (out.size() > most) out.resize(most);
    return out;
}

}  // namespace bitlody::ui::ai
