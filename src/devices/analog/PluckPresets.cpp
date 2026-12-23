// Factory sounds of "pluck". A preset lists what differs from the defaults, which are the first preset.
#include "devices/analog/Instruments.h"

namespace bitlody::analog {

std::vector<DevicePreset> pluckPresets() {
    const auto guitar = [](const char* name, const char* zh, std::map<std::string, double> p) { return makePreset(name, zh, "Guitar", "吉他", std::move(p)); };
    const auto bass = [](const char* name, const char* zh, std::map<std::string, double> p) { return makePreset(name, zh, "Bass", "贝斯", std::move(p)); };
    const auto world = [](const char* name, const char* zh, std::map<std::string, double> p) { return makePreset(name, zh, "World", "民族", std::move(p)); };
    const auto keys = [](const char* name, const char* zh, std::map<std::string, double> p) { return makePreset(name, zh, "Keys", "键盘", std::move(p)); };
    const auto orchestral = [](const char* name, const char* zh, std::map<std::string, double> p) { return makePreset(name, zh, "Orchestral", "管弦", std::move(p)); };
    const auto synth = [](const char* name, const char* zh, std::map<std::string, double> p) { return makePreset(name, zh, "Synth", "合成", std::move(p)); };
    return {
        guitar("Nylon Guitar", "尼龙弦吉他", {}),
        guitar("Steel Guitar", "钢弦吉他", {{"position", 13}, {"hardness", 66}, {"noise", 12}, {"decay", 7500}, {"damping", 17}, {"stiffness", 18}, {"body_amount", 50}, {"release", 130}, {"spread", 20}, {"gain", -1}}),
        guitar("12-String Guitar", "十二弦吉他", {{"position", 12}, {"hardness", 72}, {"noise", 12}, {"decay", 6500}, {"damping", 15}, {"stiffness", 18}, {"strings", 2}, {"detune", 7}, {"body_amount", 45}, {"release", 150}, {"spread", 45}, {"gain", -2.5}}),
        guitar("Clean Electric", "清音电吉他", {{"position", 16}, {"hardness", 58}, {"noise", 5}, {"pickup", 24}, {"decay", 9000}, {"damping", 22}, {"stiffness", 15}, {"body", 0}, {"tone", 5200}, {"release", 110}, {"spread", 10}, {"gain", -7.5}}),
        guitar("Muted Electric", "闷音电吉他", {{"position", 11}, {"hardness", 70}, {"noise", 10}, {"pickup", 14}, {"decay", 6000}, {"damping", 25}, {"stiffness", 15}, {"mute", 72}, {"body", 0}, {"tone", 4200}, {"release", 60}, {"spread", 10}, {"gain", -4.5}}),
        guitar("Funk Guitar", "放克吉他", {{"position", 9}, {"hardness", 74}, {"noise", 14}, {"pickup", 9}, {"decay", 5000}, {"damping", 18}, {"stiffness", 12}, {"mute_velocity", 90}, {"body", 0}, {"tone", 7500}, {"release", 45}, {"velocity", 55}, {"spread", 15}, {"gain", -8}}),
        guitar("Ukulele", "尤克里里", {{"position", 24}, {"hardness", 42}, {"noise", 7}, {"decay", 1300}, {"decay_key", 30}, {"damping", 40}, {"body_amount", 70}, {"release", 140}}),
        guitar("Mandolin", "曼陀林", {{"position", 10}, {"hardness", 78}, {"noise", 14}, {"decay", 2000}, {"damping", 14}, {"stiffness", 14}, {"strings", 1}, {"detune", 6}, {"body_amount", 55}, {"release", 150}, {"spread", 40}, {"gain", -3}}),

        bass("Finger Bass", "指弹贝斯", {{"position", 22}, {"hardness", 36}, {"noise", 4}, {"pickup", 13}, {"decay", 6000}, {"decay_key", 35}, {"damping", 38}, {"stiffness", 14}, {"tension", 10}, {"body", 0}, {"tone", 2600}, {"release", 90}, {"spread", 0}, {"gain", 3.5}}),
        bass("Pick Bass", "拨片贝斯", {{"position", 11}, {"hardness", 74}, {"noise", 12}, {"pickup", 10}, {"decay", 6500}, {"decay_key", 35}, {"damping", 25}, {"stiffness", 18}, {"tension", 12}, {"body", 0}, {"tone", 4500}, {"release", 80}, {"spread", 0}, {"gain", 1}}),
        bass("Upright Bass", "低音提琴拨弦", {{"position", 32}, {"hardness", 24}, {"noise", 10}, {"decay", 1500}, {"decay_key", 25}, {"damping", 52}, {"stiffness", 8}, {"tension", 18}, {"body", 5}, {"body_amount", 75}, {"spread", 0}, {"gain", 4.5}}),

        orchestral("Harp", "竖琴", {{"position", 38}, {"hardness", 38}, {"noise", 3}, {"decay", 5500}, {"decay_key", 55}, {"damping", 34}, {"tension", 2}, {"body", 2}, {"release", 3500}, {"voices", 32}, {"spread", 70}, {"gain", -0.5}}),
        orchestral("Pizzicato", "弦乐拨奏", {{"position", 28}, {"hardness", 34}, {"noise", 12}, {"decay", 420}, {"decay_key", 30}, {"damping", 50}, {"tension", 8}, {"strings", 1}, {"detune", 9}, {"body", 2}, {"body_amount", 80}, {"release", 350}, {"spread", 60}, {"gain", -1.5}}),

        world("Koto", "日本筝", {{"position", 9}, {"hardness", 72}, {"noise", 12}, {"decay", 3200}, {"decay_key", 50}, {"damping", 26}, {"stiffness", 10}, {"tension", 32}, {"body", 3}, {"body_amount", 65}, {"release", 900}, {"spread", 40}, {"wheel_vibrato", 60}, {"gain", -0.5}}),
        world("Guzheng", "古筝", {{"position", 11}, {"hardness", 68}, {"noise", 8}, {"decay", 6500}, {"damping", 17}, {"stiffness", 14}, {"tension", 22}, {"body", 3}, {"body_amount", 50}, {"release", 2400}, {"voices", 24}, {"spread", 50}, {"wheel_vibrato", 70}, {"gain", -1.5}}),
        world("Pipa", "琵琶", {{"position", 8}, {"hardness", 84}, {"noise", 20}, {"decay", 1500}, {"decay_key", 40}, {"damping", 24}, {"stiffness", 8}, {"tension", 20}, {"body", 3}, {"body_amount", 70}, {"release", 260}, {"spread", 20}, {"wheel_vibrato", 60}, {"gain", -0.5}}),
        world("Shamisen", "三味线", {{"position", 7}, {"hardness", 88}, {"noise", 45}, {"decay", 1100}, {"decay_key", 30}, {"damping", 30}, {"tension", 26}, {"buzz", 22}, {"body", 4}, {"body_amount", 85}, {"release", 200}, {"spread", 10}, {"wheel_vibrato", 50}, {"gain", -1.5}}),
        world("Banjo", "班卓琴", {{"position", 9}, {"hardness", 82}, {"noise", 10}, {"decay", 1300}, {"decay_key", 25}, {"damping", 14}, {"stiffness", 12}, {"tension", 8}, {"body", 4}, {"body_amount", 65}, {"release", 220}, {"spread", 20}, {"gain", 0.5}}),
        world("Sitar", "西塔琴", {{"position", 8}, {"hardness", 70}, {"noise", 8}, {"decay", 7000}, {"decay_key", 40}, {"damping", 12}, {"stiffness", 6}, {"tension", 30}, {"buzz", 70}, {"strings", 1}, {"detune", 5}, {"body", 3}, {"body_amount", 45}, {"release", 1500}, {"bend_range", 5}, {"wheel_vibrato", 70}, {"gain", -4}}),
        world("Yangqin", "扬琴", {{"position", 14}, {"hardness", 60}, {"noise", 3}, {"decay", 4500}, {"damping", 15}, {"stiffness", 16}, {"strings", 1}, {"detune", 7}, {"body", 3}, {"body_amount", 40}, {"release", 2500}, {"voices", 24}, {"spread", 60}, {"gain", -3}}),

        keys("Harpsichord", "羽管键琴", {{"position", 9}, {"hardness", 92}, {"decay", 5000}, {"damping", 10}, {"stiffness", 8}, {"tension", 0}, {"strings", 2}, {"detune", 2}, {"body", 3}, {"body_amount", 35}, {"release", 110}, {"velocity", 10}, {"gain", -6.5}}),
        keys("Music Box", "八音盒", {{"position", 50}, {"hardness", 34}, {"noise", 0}, {"decay", 3500}, {"decay_key", 55}, {"damping", 66}, {"tension", 0}, {"chime", 62}, {"body", 6}, {"release", 3500}, {"voices", 24}, {"spread", 60}, {"velocity", 60}, {"gain", -3.5}}),
        keys("Kalimba", "卡林巴", {{"position", 45}, {"hardness", 26}, {"decay", 1500}, {"decay_key", 40}, {"damping", 74}, {"tension", 4}, {"chime", 48}, {"body_amount", 70}, {"release", 1500}, {"spread", 50}, {"gain", -1.5}}),

        synth("Digital Pluck", "数字拨弦", {{"position", 25}, {"hardness", 80}, {"noise", 75}, {"decay", 2600}, {"decay_key", 60}, {"damping", 22}, {"tension", 0}, {"body", 0}, {"release", 700}, {"spread", 50}, {"gain", -4.5}}),
        synth("Glass Strings", "玻璃弦", {{"position", 30}, {"hardness", 62}, {"noise", 20}, {"decay", 9000}, {"decay_key", 40}, {"damping", 8}, {"stiffness", 78}, {"tension", 0}, {"strings", 1}, {"detune", 9}, {"body", 0}, {"release", 4000}, {"voices", 24}, {"spread", 80}, {"gain", -6}}),
        synth("Rubber Band", "橡皮筋", {{"position", 40}, {"noise", 4}, {"decay", 550}, {"decay_key", 15}, {"damping", 60}, {"tension", 90}, {"buzz", 12}, {"body_amount", 70}, {"mode", 1}, {"glide", 45}, {"release", 200}, {"spread", 0}, {"gain", 10}}),
    };
}

}  // namespace bitlody::analog
