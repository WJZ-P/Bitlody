#include "ui/overlay/Shortcuts.h"

#include "ui/Overlay.h"
#include "ui/overlay/CommandPalette.h"
#include "ui/overlay/OverlayView.h"

#include <algorithm>
#include <functional>
#include <iterator>
#include <memory>
#include <utility>

namespace bitlody::ui {

namespace {

// ------------------------------------------------------------------------------------------- keys
struct NamedKey {
    const char* name;       // in descriptions
    int code;
    const char* windows;    // for people
    const char* mac;
};

// The codes are variables in JUCE, different on each platform, so this cannot be a constant.
const std::vector<NamedKey>& namedKeys() {
    using K = juce::KeyPress;
    static const std::vector<NamedKey> keys = {
        {"space", K::spaceKey, "Space", "Space"}, {"enter", K::returnKey, "Enter", "↩"}, {"esc", K::escapeKey, "Esc", "Esc"}, {"tab", K::tabKey, "Tab", "⇥"},
        {"backspace", K::backspaceKey, "Backspace", "⌫"}, {"del", K::deleteKey, "Del", "⌦"}, {"ins", K::insertKey, "Ins", "Ins"},
        {"home", K::homeKey, "Home", "Home"}, {"end", K::endKey, "End", "End"}, {"pageup", K::pageUpKey, "PgUp", "PgUp"}, {"pagedown", K::pageDownKey, "PgDn", "PgDn"},
        {"left", K::leftKey, "←", "←"}, {"right", K::rightKey, "→", "→"}, {"up", K::upKey, "↑", "↑"}, {"down", K::downKey, "↓", "↓"},
        {"f1", K::F1Key, "F1", "F1"}, {"f2", K::F2Key, "F2", "F2"}, {"f3", K::F3Key, "F3", "F3"}, {"f4", K::F4Key, "F4", "F4"}, {"f5", K::F5Key, "F5", "F5"}, {"f6", K::F6Key, "F6", "F6"},
        {"f7", K::F7Key, "F7", "F7"}, {"f8", K::F8Key, "F8", "F8"}, {"f9", K::F9Key, "F9", "F9"}, {"f10", K::F10Key, "F10", "F10"}, {"f11", K::F11Key, "F11", "F11"}, {"f12", K::F12Key, "F12", "F12"},
        {"num0", K::numberPad0, "Num 0", "Num 0"}, {"num1", K::numberPad1, "Num 1", "Num 1"}, {"num2", K::numberPad2, "Num 2", "Num 2"}, {"num3", K::numberPad3, "Num 3", "Num 3"}, {"num4", K::numberPad4, "Num 4", "Num 4"},
        {"num5", K::numberPad5, "Num 5", "Num 5"}, {"num6", K::numberPad6, "Num 6", "Num 6"}, {"num7", K::numberPad7, "Num 7", "Num 7"}, {"num8", K::numberPad8, "Num 8", "Num 8"}, {"num9", K::numberPad9, "Num 9", "Num 9"},
        {"num*", K::numberPadMultiply, "Num *", "Num *"}, {"num+", K::numberPadAdd, "Num +", "Num +"}, {"num-", K::numberPadSubtract, "Num -", "Num -"}, {"num/", K::numberPadDivide, "Num /", "Num /"}, {"num.", K::numberPadDecimalPoint, "Num .", "Num ."},
        {"play", K::playKey, "Play", "Play"}, {"stop", K::stopKey, "Stop", "Stop"}, {"forward", K::fastForwardKey, "Next", "Next"}, {"rewind", K::rewindKey, "Prev", "Prev"},
    };
    return keys;
}

const NamedKey* namedKey(int code) {
    const auto& keys = namedKeys();
    const auto it = std::find_if(keys.begin(), keys.end(), [&](const NamedKey& k) { return k.code == code; });
    return it == keys.end() ? nullptr : &*it;
}

bool isLetterOrDigit(int code) { return (code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9'); }

// The key a character is on, for characters that need Shift on an American keyboard.
int withoutShift(int code) {
    static constexpr std::string_view shifted = "~!@#$%^&*()_+{}|:\"<>?", plain = "`1234567890-=[]\\;',./";
    const auto at = code > 0 && code < 128 ? shifted.find(static_cast<char>(code)) : std::string_view::npos;
    return at == std::string_view::npos ? code : plain[at];
}

#if JUCE_WINDOWS
// Windows does not tell the number pad and the main keys apart, except for digits without modifiers.
int asNumberPad(int code) {
    using K = juce::KeyPress;
    const int pad = code >= '0' && code <= '9' ? K::numberPad0 + (code - '0') : code == '*' ? K::numberPadMultiply : code == '+' ? K::numberPadAdd : code == '-' ? K::numberPadSubtract
                    : code == '/' ? K::numberPadDivide : code == '.' || code == ',' ? K::numberPadDecimalPoint : 0;
    return pad != 0 && K::isKeyCurrentlyDown(pad) ? pad : code;
}
#endif

// --------------------------------------------------------------------------------------- the table
constexpr unsigned kEditors = scope::arrangement | scope::roll, kTimelines = kEditors | scope::audio, kPatterns = kEditors | scope::steps;

struct Row {
    ShortcutGroup group;
    const char* id;
    unsigned scopes;
    const char* keys;                   // several are separated by spaces, the first one is shown
    const char* macKeys;                // null: the same
    const char *title, *titleZh;
    const char* command = "";
    const char* params = "";            // JSON
};

using G = ShortcutGroup;
constexpr Row kRows[] = {
    {G::transport, "transport.play", scope::everywhere, "space play", nullptr, "Play or stop", "播放/停止", "transport_toggle"},
    {G::transport, "transport.play_return", scope::everywhere, "shift+space", nullptr, "Stop and return to the start", "停止并回到起播处", "transport_toggle_return"},
    {G::transport, "transport.stop", scope::everywhere, "num0 stop", nullptr, "Stop", "停止", "transport_stop"},
    {G::transport, "transport.record", scope::everywhere, "ctrl+r num*", nullptr, "Record", "录音", "transport_record"},
    {G::transport, "transport.loop", scope::everywhere, "/ num/", nullptr, "Loop on or off", "循环开关", "loop_toggle"},
    {G::transport, "loop.start_here", scope::everywhere, "[", nullptr, "Loop starts at the playhead", "循环起点设在播放头", "loop_set", R"({"start":"playhead"})"},
    {G::transport, "loop.end_here", scope::everywhere, "]", nullptr, "Loop ends at the playhead", "循环终点设在播放头", "loop_set", R"({"end":"playhead"})"},
    {G::transport, "loop.selection", kTimelines, "p", nullptr, "Loop the selection", "循环所选范围", "loop_set"},
    {G::transport, "transport.to_selection", kTimelines, "l", nullptr, "Go to the selection", "到选择起点", "transport_seek", R"({"to":"selection"})"},
    {G::transport, "transport.to_start", scope::everywhere, "home num.", nullptr, "Go to the beginning", "到开头", "transport_seek", R"({"to":"start"})"},
    {G::transport, "transport.to_end", scope::everywhere, "end", nullptr, "Go to the end", "到结尾", "transport_seek", R"({"to":"end"})"},
    {G::transport, "transport.to_loop_start", scope::everywhere, "num1 shift+[", nullptr, "Go to the loop start", "到循环起点", "transport_seek", R"({"to":"loop_start"})"},
    {G::transport, "transport.to_loop_end", scope::everywhere, "num2 shift+]", nullptr, "Go to the loop end", "到循环终点", "transport_seek", R"({"to":"loop_end"})"},
    {G::transport, "transport.back", scope::everywhere, ", num- rewind", nullptr, "Back one bar", "后退一小节", "transport_seek", R"({"to":"-1 bar"})"},
    {G::transport, "transport.forward", scope::everywhere, ". num+ forward", nullptr, "Forward one bar", "前进一小节", "transport_seek", R"({"to":"+1 bar"})"},
    {G::transport, "transport.metronome", scope::everywhere, "c", nullptr, "Metronome", "节拍器", "metronome_toggle"},
    {G::transport, "transport.follow", scope::everywhere, "f", nullptr, "Follow the playhead", "画面跟随播放头"},
    {G::transport, "transport.edit_tempo", scope::everywhere, "shift+t", nullptr, "Type the tempo", "输入速度"},
    {G::transport, "transport.edit_position", scope::everywhere, "shift+p", nullptr, "Type the position", "输入位置"},
    {G::transport, "marker.add", scope::everywhere, "ins alt+t", "alt+t", "Add marker", "添加标记", "marker_add"},
    {G::transport, "marker.previous", scope::everywhere, "shift+b", nullptr, "Previous marker", "上一个标记", "transport_seek", R"({"to":"previous_marker"})"},
    {G::transport, "marker.next", scope::everywhere, "shift+n", nullptr, "Next marker", "下一个标记", "transport_seek", R"({"to":"next_marker"})"},

    {G::edit, "edit.undo", scope::everywhere, "ctrl+z", nullptr, "Undo", "撤销", "edit_undo"},
    {G::edit, "edit.redo", scope::everywhere, "ctrl+y ctrl+shift+z", "ctrl+shift+z", "Redo", "重做", "edit_redo"},
    {G::edit, "edit.cut", scope::everywhere, "ctrl+x", nullptr, "Cut", "剪切"},
    {G::edit, "edit.copy", scope::everywhere, "ctrl+c", nullptr, "Copy", "复制"},
    {G::edit, "edit.paste", scope::everywhere, "ctrl+v", nullptr, "Paste", "粘贴"},
    {G::edit, "edit.paste_in_place", kEditors, "ctrl+shift+v", nullptr, "Paste at the original time", "贴回原来的时间"},
    {G::edit, "edit.duplicate", scope::everywhere, "ctrl+d ctrl+b", nullptr, "Duplicate", "重复"},
    {G::edit, "edit.duplicate_linked", scope::everywhere, "ctrl+shift+d", nullptr, "Duplicate as a linked copy", "链接重复"},
    {G::edit, "edit.delete", scope::everywhere, "del backspace", "backspace del", "Delete", "删除"},
    {G::edit, "edit.select_all", scope::everywhere, "ctrl+a", nullptr, "Select all", "全选"},
    {G::edit, "edit.select_none", scope::everywhere, "ctrl+shift+a esc", nullptr, "Select nothing", "全不选"},
    {G::edit, "edit.rename", scope::everywhere, "f2", nullptr, "Rename", "改名"},
    {G::edit, "edit.split", kTimelines, "ctrl+e alt+x", nullptr, "Split at the playhead", "在播放头切开"},
    {G::edit, "edit.join", kTimelines, "ctrl+j", nullptr, "Join", "合并"},
    {G::edit, "edit.mute", kEditors, "alt+m", nullptr, "Mute the selection", "静音所选"},
    {G::edit, "edit.quantize", kPatterns, "q", nullptr, "Quantize", "量化"},
    {G::edit, "edit.quantize_options", kPatterns, "alt+q", nullptr, "Quantize options", "量化面板"},
    {G::edit, "edit.nudge_left", kTimelines, "ctrl+left", nullptr, "Move left by a grid step", "左移一格"},
    {G::edit, "edit.nudge_right", kTimelines, "ctrl+right", nullptr, "Move right by a grid step", "右移一格"},
    {G::edit, "edit.nudge_left_fine", kTimelines, "alt+left", nullptr, "Move left a little", "左移一点"},
    {G::edit, "edit.nudge_right_fine", kTimelines, "alt+right", nullptr, "Move right a little", "右移一点"},
    {G::edit, "grid.snap", scope::everywhere, "j", nullptr, "Snap to the grid", "吸附"},
    {G::edit, "grid.adaptive", scope::everywhere, "alt+0", nullptr, "Grid follows the zoom", "自适应网格"},
    {G::edit, "grid.triplets", scope::everywhere, "alt+,", nullptr, "Triplet grid", "三连音网格"},
    {G::edit, "grid.1", scope::everywhere, "alt+1", nullptr, "Grid 1/1", "网格 1/1"},
    {G::edit, "grid.2", scope::everywhere, "alt+2", nullptr, "Grid 1/2", "网格 1/2"},
    {G::edit, "grid.4", scope::everywhere, "alt+3", nullptr, "Grid 1/4", "网格 1/4"},
    {G::edit, "grid.8", scope::everywhere, "alt+4", nullptr, "Grid 1/8", "网格 1/8"},
    {G::edit, "grid.16", scope::everywhere, "alt+5", nullptr, "Grid 1/16", "网格 1/16"},
    {G::edit, "grid.32", scope::everywhere, "alt+6", nullptr, "Grid 1/32", "网格 1/32"},
    {G::edit, "grid.64", scope::everywhere, "alt+7", nullptr, "Grid 1/64", "网格 1/64"},

    {G::tools, "tool.select", kEditors, "1", nullptr, "Select", "选择工具"},
    {G::tools, "tool.split", kEditors, "3", nullptr, "Scissors", "剪刀"},
    {G::tools, "tool.erase", kEditors, "5", nullptr, "Eraser", "橡皮"},
    {G::tools, "tool.mute", kEditors, "7", nullptr, "Mute tool", "静音工具"},
    {G::tools, "tool.draw", kEditors, "8", nullptr, "Pencil", "画笔"},
    {G::tools, "tool.paint", scope::roll, "0", nullptr, "Brush", "刷子"},
    {G::tools, "tool.toggle", kEditors, "b", nullptr, "Pencil or select", "画笔与选择互换"},

    {G::view, "view.zoom_in", kTimelines, "h", nullptr, "Zoom in", "水平放大"},
    {G::view, "view.zoom_out", kTimelines, "g", nullptr, "Zoom out", "水平缩小"},
    {G::view, "view.zoom_in_vertical", kTimelines, "shift+h", nullptr, "Zoom in vertically", "竖直放大"},
    {G::view, "view.zoom_out_vertical", kTimelines, "shift+g", nullptr, "Zoom out vertically", "竖直缩小"},
    {G::view, "view.zoom_selection", kTimelines, "z", nullptr, "Zoom to the selection and back", "缩放到选择（再按还原）"},
    {G::view, "view.zoom_all", kTimelines, "shift+f", nullptr, "Show everything", "看全部"},
    {G::view, "view.arrangement", scope::everywhere, "ctrl+1 f5", nullptr, "Arrangement", "编曲"},
    {G::view, "view.piano_roll", scope::everywhere, "ctrl+2 f7", nullptr, "Piano roll", "钢琴卷帘", "ui_show", R"({"panel":"piano_roll"})"},
    {G::view, "view.step_grid", scope::everywhere, "ctrl+3 f6", nullptr, "Step grid", "步进格", "ui_show", R"({"panel":"step_grid"})"},
    {G::view, "view.mixer", scope::everywhere, "ctrl+4 f9 f3", nullptr, "Mixer", "混音台", "ui_show", R"({"panel":"mixer"})"},
    {G::view, "view.devices", scope::everywhere, "ctrl+5", nullptr, "Devices", "设备链", "ui_show", R"({"panel":"devices"})"},
    {G::view, "view.audio_clip", scope::everywhere, "ctrl+6", nullptr, "Audio editor", "音频编辑", "ui_show", R"({"panel":"audio_clip"})"},
    {G::view, "view.dock", scope::everywhere, "ctrl+alt+e", nullptr, "Open or close the editors", "底部面板开合"},
    {G::view, "view.browser", scope::everywhere, "f8 ctrl+alt+b", nullptr, "Open or close the browser", "浏览器开合"},
    {G::view, "view.ai_panel", scope::everywhere, "f4 ctrl+alt+r", nullptr, "Open or close the AI panel", "AI 面板开合"},
    {G::view, "view.search_browser", scope::everywhere, "ctrl+f", nullptr, "Search the browser", "搜索浏览器"},
    {G::view, "ai.ask", scope::everywhere, "ctrl+i", nullptr, "Ask AI", "问 AI"},
    {G::view, "ai.accept", scope::proposal, "tab ctrl+enter", nullptr, "Accept the proposal", "接受 AI 建议", "proposal_accept"},
    {G::view, "ai.reject", scope::proposal, "esc ctrl+backspace", nullptr, "Reject the proposal", "放弃 AI 建议", "proposal_reject"},
    {G::view, "ai.compare", scope::roll, "v", nullptr, "Hear the clip before and after the proposal", "对比 AI 建议前后"},
    {G::view, "ui.zoom_in", scope::everywhere, "ctrl+= ctrl+shift+= ctrl+num+", nullptr, "Larger interface", "界面放大"},
    {G::view, "ui.zoom_out", scope::everywhere, "ctrl+- ctrl+num-", nullptr, "Smaller interface", "界面缩小"},
    {G::view, "ui.zoom_auto", scope::everywhere, "ctrl+0 ctrl+num0", nullptr, "Automatic interface size", "界面自动大小"},

    {G::program, "palette.open", scope::everywhere, "ctrl+k ctrl+shift+p", nullptr, "Command palette", "命令面板"},
    {G::program, "typing_keyboard", scope::everywhere, "ctrl+t alt+k", nullptr, "Play notes with the computer keyboard", "键盘演奏"},
    {G::program, "settings.open", scope::everywhere, "ctrl+,", nullptr, "Settings", "设置"},
    {G::program, "shortcuts.open", scope::everywhere, "f1 ctrl+/", nullptr, "Keyboard shortcuts", "快捷键一览"},
    {G::program, "view.fullscreen", scope::everywhere, "f11", "control+ctrl+f", "Full screen", "全屏"},
    {G::program, "song.new", scope::everywhere, "ctrl+n", nullptr, "New song", "新建歌曲"},
    {G::program, "song.open", scope::everywhere, "ctrl+o", nullptr, "Open song", "打开歌曲"},
    {G::program, "song.save", scope::everywhere, "ctrl+s", nullptr, "Save song", "保存歌曲"},
    {G::program, "song.save_as", scope::everywhere, "ctrl+shift+s", nullptr, "Save song as", "歌曲另存为"},
    {G::program, "song.export", scope::everywhere, "ctrl+shift+e", nullptr, "Export audio", "导出音频"},
    {G::program, "program.quit", scope::everywhere, "alt+f4", "ctrl+q", "Quit", "退出", "app_quit"},      // never Ctrl+Q on Windows: for users of FL Studio that is "quantize"
    {G::program, "menu.context", scope::everywhere, "shift+f10", nullptr, "Open the context menu", "打开右键菜单"},

    {G::tracks, "track.mute", scope::everywhere, "m", nullptr, "Mute track", "静音轨道", "track_mute"},
    {G::tracks, "track.solo", scope::everywhere, "s", nullptr, "Solo track", "独奏轨道", "track_solo"},
    {G::tracks, "track.arm", scope::everywhere, "r", nullptr, "Arm track for recording", "轨道待录", "track_arm"},
    {G::tracks, "track.add", scope::arrangement | scope::mixer, "t", nullptr, "Add track", "添加轨道", "track_add"},
    {G::tracks, "track.remove", scope::arrangement | scope::mixer, "shift+del", "shift+backspace", "Delete track", "删除轨道", "track_remove"},
    {G::tracks, "track.group", scope::arrangement | scope::mixer, "ctrl+g", nullptr, "Group tracks", "编组轨道", "track_group"},
    {G::tracks, "track.ungroup", scope::arrangement | scope::mixer, "ctrl+u", nullptr, "Ungroup tracks", "解散编组", "track_ungroup"},
    {G::tracks, "track.automation", scope::arrangement, "a", nullptr, "Show automation", "自动化行"},
    {G::tracks, "clip.open", scope::arrangement, "enter", nullptr, "Open in the editor", "打开编辑器"},
    {G::tracks, "track.fold", scope::arrangement, "u", nullptr, "Fold or unfold", "折叠或展开"},
    {G::tracks, "track.previous", scope::arrangement, "up", nullptr, "Track above", "上一轨"},
    {G::tracks, "track.next", scope::arrangement, "down", nullptr, "Track below", "下一轨"},
    {G::tracks, "clip.previous", scope::arrangement, "left", nullptr, "Previous clip", "前一个片段"},
    {G::tracks, "clip.next", scope::arrangement, "right", nullptr, "Next clip", "后一个片段"},
    {G::tracks, "track.move_up", scope::arrangement, "alt+up", nullptr, "Move track up", "轨道上移", "track_move", R"({"by":-1})"},
    {G::tracks, "track.move_down", scope::arrangement, "alt+down", nullptr, "Move track down", "轨道下移", "track_move", R"({"by":1})"},
    {G::tracks, "track.lower", scope::arrangement, "ctrl+up", nullptr, "Lower track", "轨道变矮"},
    {G::tracks, "track.higher", scope::arrangement, "ctrl+down", nullptr, "Higher track", "轨道变高"},

    {G::notes, "note.up", scope::roll, "up", nullptr, "Semitone up", "升半音"},
    {G::notes, "note.down", scope::roll, "down", nullptr, "Semitone down", "降半音"},
    {G::notes, "note.previous", scope::roll, "left", nullptr, "Previous note", "前一个音符"},
    {G::notes, "note.next", scope::roll, "right", nullptr, "Next note", "后一个音符"},
    {G::notes, "note.octave_up", scope::roll, "shift+up ctrl+up", nullptr, "Octave up", "升八度"},
    {G::notes, "note.octave_down", scope::roll, "shift+down ctrl+down", nullptr, "Octave down", "降八度"},
    {G::notes, "select.extend_left", kEditors, "shift+left", nullptr, "Extend the selection to the left", "向前扩展选择"},
    {G::notes, "select.extend_right", kEditors, "shift+right", nullptr, "Extend the selection to the right", "向后扩展选择"},
    {G::notes, "note.shorter", scope::roll, "alt+shift+left", nullptr, "Shorter by a grid step", "缩短一格"},
    {G::notes, "note.longer", scope::roll, "alt+shift+right", nullptr, "Longer by a grid step", "延长一格"},
    {G::notes, "note.louder", scope::roll, "alt+up", nullptr, "Higher velocity", "力度加"},
    {G::notes, "note.softer", scope::roll, "alt+down", nullptr, "Lower velocity", "力度减"},
    {G::notes, "note.legato", scope::roll, "ctrl+l", nullptr, "Legato", "连奏"},
    {G::notes, "note.strum", scope::roll, "alt+s", nullptr, "Strum", "扫弦"},
    {G::notes, "roll.ghost_notes", scope::roll, "alt+v", nullptr, "Notes of other tracks", "虚影音符"},
    {G::notes, "roll.scale_snap", scope::roll, "k", nullptr, "Only notes of the scale", "音阶吸附"},
    {G::notes, "note.rotate_left", scope::roll | scope::steps, "ctrl+shift+left", nullptr, "Rotate left by a grid step", "整体左移一格（首尾相接）"},
    {G::notes, "note.rotate_right", scope::roll | scope::steps, "ctrl+shift+right", nullptr, "Rotate right by a grid step", "整体右移一格（首尾相接）"},
};

std::vector<KeyCombo> parseKeys(std::string_view text) {
    std::vector<KeyCombo> out;
    for (std::size_t at = 0; at < text.size();) {
        const std::size_t end = std::min(text.find(' ', at), text.size());
        if (const auto key = KeyCombo::parse(text.substr(at, end - at))) out.push_back(*key);
        at = end + 1;
    }
    return out;
}

}  // namespace

// ---------------------------------------------------------------------------------------- KeyCombo
std::optional<KeyCombo> KeyCombo::parse(std::string_view given) {
    std::string text;
    for (const char c : given) text += c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c;
    KeyCombo k;
    std::string_view rest = text;
    const auto cut = [&](std::string_view modifier) {
        if (rest.size() <= modifier.size() + 1 || rest.substr(0, modifier.size()) != modifier || rest[modifier.size()] != '+') return false;
        rest.remove_prefix(modifier.size() + 1);
        return true;
    };
    for (bool more = true; more;) {
        more = false;
        if (cut("ctrl") || cut("cmd") || cut("command")) k.main = more = true;
        else if (cut("shift")) k.shift = more = true;
        else if (cut("alt") || cut("option")) k.alt = more = true;
        else if (cut("control")) k.control = more = true;
    }
    const auto& keys = namedKeys();
    const auto named = std::find_if(keys.begin(), keys.end(), [&](const NamedKey& n) { return rest == n.name; });
    if (named != keys.end()) k.code = named->code;
    else if (rest.size() == 1 && rest[0] > ' ' && rest[0] < 127) k.code = rest[0] >= 'a' && rest[0] <= 'z' ? rest[0] - 32 : rest[0];
    else return std::nullopt;
    return k;
}

KeyCombo KeyCombo::from(const juce::KeyPress& key) {
    const auto mods = key.getModifiers();
    KeyCombo k;
    k.code = key.getKeyCode();
    k.main = mods.isCommandDown();
    k.shift = mods.isShiftDown();
    k.alt = mods.isAltDown();
#if JUCE_MAC
    k.control = mods.isCtrlDown();
#endif
#if JUCE_WINDOWS
    k.code = asNumberPad(k.code);
#endif
    if (k.code >= 'a' && k.code <= 'z') k.code -= 32;
    if (k.shift) k.code = withoutShift(k.code);         // macOS reports "{" for Shift+[, Windows "["
    return k;
}

std::string KeyCombo::describe() const {
    std::string s;
    if (control) s += "control+";
    if (main) s += "ctrl+";
    if (alt) s += "alt+";
    if (shift) s += "shift+";
    if (const auto* named = namedKey(code)) return s + named->name;
    return s + static_cast<char>(code >= 'A' && code <= 'Z' ? code + 32 : code);
}

std::string KeyCombo::text(bool mac) const {
    const auto* named = namedKey(code);
    const std::string key = named != nullptr ? (mac ? named->mac : named->windows) : std::string(1, static_cast<char>(code));
    if (mac) return std::string(control ? "⌃" : "") + (alt ? "⌥" : "") + (shift ? "⇧" : "") + (main ? "⌘" : "") + key;
    return std::string(main || control ? "Ctrl+" : "") + (alt ? "Alt+" : "") + (shift ? "Shift+" : "") + key;
}

std::string shortcutText(const std::string& description) {
    if (const auto key = KeyCombo::parse(description)) return key->text(Shortcuts::isMac());
    // Only keys to hold, "ctrl" or "ctrl+alt": as in a whole combination, without its last key.
    const auto held = description.empty() ? std::nullopt : KeyCombo::parse(description + "+x");
    if (!held) return description;
    std::string text = held->text(Shortcuts::isMac());
    text.pop_back();
    if (!text.empty() && text.back() == '+') text.pop_back();
    return text;
}

const char* nameOf(ShortcutGroup group, bool chinese) {
    switch (group) {
        case ShortcutGroup::transport: return chinese ? "走带" : "Transport";
        case ShortcutGroup::edit: return chinese ? "编辑" : "Editing";
        case ShortcutGroup::tools: return chinese ? "工具" : "Tools";
        case ShortcutGroup::view: return chinese ? "视图" : "View";
        case ShortcutGroup::tracks: return chinese ? "轨道" : "Tracks";
        case ShortcutGroup::notes: return chinese ? "音符" : "Notes";
        case ShortcutGroup::program: break;
    }
    return chinese ? "程序" : "Program";
}

// --------------------------------------------------------------------------------------- Shortcuts
bool Shortcuts::isMac() noexcept {
#if JUCE_MAC
    return true;
#else
    return false;
#endif
}

Shortcuts::Shortcuts(Settings& settings, bool mac) : settings_(settings), mac_(mac) {
    all_.reserve(std::size(kRows));
    for (const Row& r : kRows) {
        Shortcut s;
        s.id = r.id;
        s.command = r.command;
        s.params = *r.params != 0 ? Json::parse(r.params) : Json::object();
        s.title = r.title;
        s.titleZh = r.titleZh;
        s.group = r.group;
        s.scopes = r.scopes;
        s.defaults = parseKeys(mac_ && r.macKeys != nullptr ? r.macKeys : r.keys);
        all_.push_back(std::move(s));
    }
    readSettings();
    settingsChanged_ = settings_.changed.connect([this](const std::string& key) {
        if (key != "shortcuts") return;
        readSettings();
        changed();
    });
}

void Shortcuts::readSettings() {
    const Json own = settings_.get<Json>("shortcuts", Json::object());
    for (auto& s : all_) {
        s.keys = s.defaults;
        const auto it = own.is_object() ? own.find(s.id) : own.end();
        if (it == own.end() || !it->is_array()) continue;
        s.keys.clear();
        for (const auto& key : *it)
            if (key.is_string())
                if (const auto k = KeyCombo::parse(key.get<std::string>())) s.keys.push_back(*k);
    }
}

const Shortcut* Shortcuts::byId(std::string_view id) const {
    const auto it = std::find_if(all_.begin(), all_.end(), [&](const Shortcut& s) { return s.id == id; });
    return it == all_.end() ? nullptr : &*it;
}

const Shortcut* Shortcuts::find(const KeyCombo& key, unsigned scopes) const {
    const Shortcut* best = nullptr;
    const auto rank = [&](const Shortcut& s) { return (s.scopes & scopes & scope::proposal) != 0 ? 3 : (s.scopes & scopes & ~static_cast<unsigned>(scope::everywhere)) != 0 ? 2 : (s.scopes & scope::everywhere) != 0 ? 1 : 0; };
    for (const auto& s : all_)
        if (std::find(s.keys.begin(), s.keys.end(), key) != s.keys.end() && rank(s) > (best != nullptr ? rank(*best) : 0)) best = &s;
    return best;
}

const Shortcut* Shortcuts::find(const juce::KeyPress& press, unsigned scopes, bool typingKeyboard) const {
    KeyCombo key = KeyCombo::from(press);
    if (typingKeyboard && isLetterOrDigit(key.code) && !key.main && !key.alt && !key.control) {
        if (!key.shift) return nullptr;
        key.shift = false;
    }
    if (const Shortcut* s = find(key, scopes)) return s;
    // On some keyboards "/" or "[" need Shift or AltGr. What counts there is the character that was typed.
    const auto typed = static_cast<int>(press.getTextCharacter());
    const bool sign = typed > ' ' && typed < 127 && !isLetterOrDigit(typed) && !(typed >= 'a' && typed <= 'z');
    const bool elsewhere = typed != press.getKeyCode() || (key.shift && withoutShift(typed) == typed);
    if (!sign || !elsewhere || (key.main && !key.alt)) return nullptr;
    KeyCombo character;
    character.code = typed;
    return find(character, scopes);
}

std::string Shortcuts::text(std::string_view id) const {
    const Shortcut* s = byId(id);
    return s == nullptr || s->keys.empty() ? std::string() : s->keys.front().text(mac_);
}

std::string Shortcuts::textForCommand(std::string_view command, const Json& params) const {
    if (command.empty()) return {};
    const Json wanted = params.is_object() ? params : Json::object();
    for (const auto& s : all_)
        if (s.command == command && s.params == wanted) return s.keys.empty() ? std::string() : s.keys.front().text(mac_);
    return {};
}

std::string Shortcuts::tip(std::string label, std::string_view id) const {
    const std::string key = text(id);
    return key.empty() ? label : label + "\t" + key;
}

void Shortcuts::set(std::string_view id, std::vector<KeyCombo> keys) {
    const Shortcut* s = byId(id);
    if (s == nullptr) return;
    Json own = settings_.get<Json>("shortcuts", Json::object());
    if (!own.is_object()) own = Json::object();
    if (keys == s->defaults) {
        own.erase(s->id);
    } else {
        Json list = Json::array();
        for (const auto& k : keys) list.push_back(k.describe());
        own[s->id] = std::move(list);
    }
    settings_.set("shortcuts", std::move(own));         // comes back through settings_.changed
}

void Shortcuts::reset(std::string_view id) {
    if (const Shortcut* s = byId(id)) set(id, s->defaults);
}

void Shortcuts::resetAll() { settings_.set("shortcuts", Json::object()); }

bool Shortcuts::collide(const Shortcut& a, const Shortcut& b) noexcept {
    // A proposal borrows its keys for a moment. A panel that takes a key from the whole window hides something for good.
    if (((a.scopes | b.scopes) & scope::proposal) != 0) return (a.scopes & b.scopes & scope::proposal) != 0;
    return (a.scopes & b.scopes) != 0 || ((a.scopes | b.scopes) & scope::everywhere) != 0;
}

std::vector<Shortcuts::Conflict> Shortcuts::conflicts() const {
    std::vector<Conflict> out;
    for (std::size_t i = 0; i < all_.size(); ++i)
        for (std::size_t j = i + 1; j < all_.size(); ++j) {
            if (!collide(all_[i], all_[j])) continue;
            for (const auto& key : all_[i].keys)
                if (std::find(all_[j].keys.begin(), all_[j].keys.end(), key) != all_[j].keys.end()) out.push_back({&all_[i], &all_[j], key});
        }
    return out;
}

std::vector<const Shortcut*> Shortcuts::alsoOn(const KeyCombo& key, std::string_view exceptId) const {
    std::vector<const Shortcut*> out;
    const Shortcut* own = byId(exceptId);
    for (const auto& s : all_)
        if (&s != own && std::find(s.keys.begin(), s.keys.end(), key) != s.keys.end() && (own == nullptr || collide(s, *own))) out.push_back(&s);
    return out;
}

// ------------------------------------------------------------------------------------- for a window
Shortcuts& shortcuts(UiContext& ui) {
    if (auto* overlay = dynamic_cast<OverlayView*>(ui.overlay)) return overlay->shortcuts();
    // Without a window (tests of a single control) there is nobody to change them, so one set of defaults does.
    static Settings defaults{juce::File()};
    static Shortcuts fallback(defaults);
    return fallback;
}

namespace {

// How a shortcut is carried out right now; null when it cannot be.
std::function<void()> actionOf(UiContext& ui, const Shortcut& s) {
    if (s.id == "palette.open") return [&ui] { openCommandPalette(ui); };
    juce::Component* at = ui.focused.getComponent();
    if (at == nullptr) at = ui.overlay;             // nobody has the keyboard: the window
    for (; at != nullptr; at = at->getParentComponent())
        if (auto* target = dynamic_cast<ShortcutTarget*>(at))
            if (auto action = target->actionFor(s.id)) return action;
    if (s.command.empty() || ui.session.commands().find(s.command) == nullptr) return {};
    return [&ui, command = s.command, params = s.params] { ui.run(command, params); };
}

bool run(UiContext& ui, const Shortcut* s) {
    if (s == nullptr) return false;
    const auto action = actionOf(ui, *s);
    if (action) action();
    return action != nullptr;
}

}  // namespace

bool runShortcut(UiContext& ui, const juce::KeyPress& key, unsigned scopes) { return run(ui, shortcuts(ui).find(key, scopes, ui.editor().typingKeyboard)); }
bool runShortcut(UiContext& ui, std::string_view id) { return run(ui, shortcuts(ui).byId(id)); }

bool canRunShortcut(UiContext& ui, std::string_view id) {
    const Shortcut* s = shortcuts(ui).byId(id);
    return s != nullptr && actionOf(ui, *s) != nullptr;
}

MenuItem shortcutItem(UiContext& ui, std::string_view id, std::string icon) {
    MenuItem item;
    const Shortcut* s = shortcuts(ui).byId(id);
    if (s == nullptr) return item;
    item.text = ui.tr(s->title, s->titleZh);
    item.shortcut = shortcuts(ui).text(id);
    item.icon = std::move(icon);
    item.enabled = canRunShortcut(ui, id);
    item.action = [&ui, name = s->id] { runShortcut(ui, name); };      // asks again: by then the keyboard is back where it was
    return item;
}

}  // namespace bitlody::ui
