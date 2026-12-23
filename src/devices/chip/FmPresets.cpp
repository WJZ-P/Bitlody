#include "devices/chip/Presets.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::chip {

namespace {

// Values of the choice parameters, to keep the table readable.
enum Wave { sine, half, absolute, quarter };
enum Mode { poly, mono, legato };
enum Lfo { lfoSine, lfoTriangle, lfoSquare, lfoSaw, lfoRandom };
enum Dac { clean, nineBit, lofi };
constexpr double kFixed = -1.0;         // as ratio: the operator runs at .hz

struct Op {
    double ratio = 1.0;                 // may have a fraction; 0.5 is allowed
    double hz = 440.0;
    double detune = 0.0, level = 0.0, velocity = 50.0, scale = 0.0;                             // scale: dB per octave
    double attack = 1.0, decay = 1000.0, sustain = 70.0, release = 200.0, rate = 0.0;           // rate: faster on high notes
    bool tremolo = false;
    Wave wave = sine;
};

void put(std::map<std::string, double>& out, int number, const Op& op) {
    const std::string id = "op" + std::to_string(number) + "_";
    const double coarse = op.ratio < 1.0 ? 0.0 : static_cast<double>(static_cast<int>(op.ratio));     // the choice 0 is the ratio 0.5
    if (op.ratio == kFixed) {
        out[id + "fixed"] = 1.0;
        out[id + "freq"] = op.hz;
    } else {
        out[id + "ratio"] = coarse;
        out[id + "fine"] = op.ratio < 1.0 ? op.ratio - 0.5 : op.ratio - coarse;
    }
    out[id + "wave"] = op.wave;
    out[id + "detune"] = op.detune;
    out[id + "level"] = op.level;
    out[id + "velocity"] = op.velocity;
    out[id + "level_scale"] = op.scale;
    out[id + "attack"] = op.attack;
    out[id + "decay"] = op.decay;
    out[id + "sustain"] = op.sustain;
    out[id + "release"] = op.release;
    out[id + "rate_scale"] = op.rate;
    out[id + "tremolo"] = op.tremolo ? 1.0 : 0.0;
}

}  // namespace

// Volumes: C4 E4 G4 C5 at velocity 100 peaks at about -9 dBFS, a single note of a mono preset likewise.
std::vector<DevicePreset> fmPresets(const std::vector<ParamSpec>& params) {
    const auto fm = [&](const char* name, const char* nameZh, PresetCategory category, std::map<std::string, double> values, const Op& op1, const Op& op2, const Op& op3 = {}, const Op& op4 = {}) {
        put(values, 1, op1);
        put(values, 2, op2);
        put(values, 3, op3);
        put(values, 4, op4);
        for (const auto& p : params)
            if (const auto it = values.find(p.id); it != values.end() && it->second == p.def) values.erase(it);
        return makePreset(name, nameZh, category, std::move(values));
    };
    return {
        // ---- Keys
        fm("Console Piano", "主机电钢琴", kKeys, {{"algorithm", 4}, {"spread", 25}, {"volume", -6}},
           {.ratio = 14, .level = 26, .velocity = 85, .scale = -4, .decay = 900, .sustain = 0, .rate = 30}, {.level = 58, .decay = 7000, .sustain = 0, .release = 350, .rate = 30},
           {.level = 44, .velocity = 70, .scale = -2, .decay = 5000, .sustain = 0, .rate = 30}, {.detune = 2, .level = 88, .decay = 9000, .sustain = 0, .release = 400, .rate = 30}),
        fm("Velvet Keys", "丝绒电钢", kKeys, {{"algorithm", 4}, {"spread", 60}, {"lfo_rate", 4.6}, {"lfo_amp", 28}, {"volume", -6.5}},
           {.level = 33, .velocity = 75, .scale = -2, .decay = 4500, .sustain = 0, .rate = 25}, {.detune = -3, .level = 88, .attack = 2, .decay = 10000, .sustain = 0, .release = 450, .rate = 25, .tremolo = true},
           {.ratio = 2, .level = 26, .velocity = 85, .decay = 1800, .sustain = 0, .rate = 25}, {.detune = 3, .level = 56, .attack = 2, .decay = 9000, .sustain = 0, .release = 450, .rate = 25, .tremolo = true}),
        fm("Crystal Piano", "水晶钢琴", kKeys, {{"algorithm", 4}, {"spread", 40}, {"volume", -5.5}},
           {.ratio = 7, .level = 27, .velocity = 80, .scale = -3, .decay = 2200, .sustain = 0, .rate = 35}, {.level = 85, .decay = 8000, .sustain = 0, .release = 500, .rate = 35},
           {.ratio = 3, .level = 30, .velocity = 80, .scale = -3, .decay = 3500, .sustain = 0, .rate = 35}, {.ratio = 2, .detune = 2, .level = 58, .decay = 6000, .sustain = 0, .release = 500, .rate = 35}),
        fm("Funky Clav", "放克古钢琴", kKeys, {{"algorithm", 4}, {"feedback", 45}, {"volume", -7}},
           {.ratio = 2, .level = 50, .velocity = 60, .scale = -3, .decay = 3500, .sustain = 0, .rate = 30}, {.level = 85, .decay = 5000, .sustain = 0, .release = 90, .rate = 30},
           {.ratio = 5, .level = 40, .velocity = 85, .scale = -4, .decay = 900, .sustain = 0, .rate = 30}, {.level = 70, .decay = 4500, .sustain = 0, .release = 90, .rate = 30}),
        fm("Harpsichord", "羽管键琴", kKeys, {{"algorithm", 4}, {"feedback", 50}, {"volume", -6.5}},
           {.ratio = 3, .level = 45, .velocity = 20, .scale = -3, .decay = 6000, .sustain = 0, .rate = 30}, {.level = 78, .velocity = 20, .decay = 7000, .sustain = 0, .release = 150, .rate = 30},
           {.ratio = 5, .level = 42, .velocity = 20, .scale = -3, .decay = 5000, .sustain = 0, .rate = 30}, {.ratio = 2, .detune = 2, .level = 62, .velocity = 20, .decay = 5500, .sustain = 0, .release = 150, .rate = 30}),

        // ---- Basses
        fm("Mega Bass", "十六位贝斯", kBass, {{"algorithm", 4}, {"feedback", 72}, {"mode", mono}, {"volume", 1}},
           {.level = 46, .decay = 2500, .sustain = 35, .release = 100}, {.level = 85, .velocity = 40, .decay = 4000, .sustain = 60, .release = 90},
           {.ratio = 3, .level = 44, .velocity = 80, .decay = 700, .sustain = 0}, {.level = 80, .velocity = 40, .decay = 3500, .sustain = 40, .release = 90}),
        fm("Solid Bass", "结实贝斯", kBass, {{"algorithm", 3}, {"feedback", 40}, {"mode", mono}, {"volume", 0}},
           {.ratio = 5, .level = 34, .velocity = 80, .decay = 350, .sustain = 0}, {.ratio = 2, .level = 38, .velocity = 70, .decay = 1300, .sustain = 20},
           {.level = 42, .velocity = 60, .decay = 3000, .sustain = 40}, {.level = 100, .velocity = 40, .decay = 5000, .sustain = 65, .release = 90}),
        fm("Slap Bass", "拍弦贝斯", kBass, {{"algorithm", 3}, {"feedback", 75}, {"mode", mono}, {"volume", -1}},
           {.level = 50, .velocity = 85, .decay = 500, .sustain = 0}, {.ratio = 7, .level = 34, .velocity = 85, .decay = 900, .sustain = 0},
           {.level = 47, .velocity = 70, .decay = 3500, .sustain = 20}, {.level = 100, .velocity = 40, .decay = 7000, .sustain = 40, .release = 80}),
        fm("Wah Bass", "哇音贝斯", kBass, {{"algorithm", 4}, {"feedback", 60}, {"mode", legato}, {"glide", 60}, {"lfo_wave", lfoTriangle}, {"lfo_rate", 2.7}, {"lfo_amp", 85}, {"volume", 3.5}},
           {.level = 56, .decay = 4000, .sustain = 80, .tremolo = true}, {.level = 85, .velocity = 40, .decay = 4000, .sustain = 80, .release = 120},
           {.ratio = 2, .level = 40, .decay = 4000, .sustain = 80, .tremolo = true}, {.ratio = 0.5, .level = 78, .velocity = 40, .decay = 4000, .sustain = 80, .release = 120}),
        fm("Deep Sub", "深潜低音", kBass, {{"algorithm", 6}, {"mode", legato}, {"glide", 70}, {"sweep", 5}, {"sweep_time", 60}, {"volume", 2.5}},
           {.level = 18, .decay = 3000, .sustain = 50}, {.level = 100, .velocity = 30, .decay = 9000, .sustain = 70, .release = 180}, {.ratio = 2, .level = 32, .velocity = 60, .decay = 1500, .sustain = 25, .release = 120}),

        // ---- Bells
        fm("Tubular Bells", "管钟", kBell, {{"algorithm", 4}, {"spread", 50}, {"volume", -5.5}},
           {.ratio = 3.5, .detune = 3, .level = 40, .velocity = 65, .scale = -2, .decay = 12000, .sustain = 0, .release = 6000}, {.detune = -3, .level = 85, .decay = 16000, .sustain = 0, .release = 7000},
           {.ratio = 3.5, .detune = -4, .level = 34, .velocity = 65, .scale = -2, .decay = 7000, .sustain = 0, .release = 6000}, {.detune = 2, .level = 52, .decay = 13000, .sustain = 0, .release = 7000}),
        fm("Glass Bell", "玻璃铃", kBell, {{"algorithm", 4}, {"spread", 70}, {"volume", -6}},
           {.ratio = 7.07, .level = 26, .velocity = 70, .scale = -3, .decay = 5000, .sustain = 0, .release = 3000}, {.ratio = 2, .level = 72, .decay = 9000, .sustain = 0, .release = 4000},
           {.ratio = 3.51, .level = 28, .velocity = 70, .scale = -3, .decay = 7000, .sustain = 0, .release = 3000}, {.level = 82, .decay = 11000, .sustain = 0, .release = 4000}),
        fm("Ice Chimes", "冰晶风铃", kBell, {{"algorithm", 7}, {"spread", 85}, {"volume", -3}},
           {.level = 80, .decay = 11000, .sustain = 0, .release = 5000, .rate = 20}, {.ratio = 2.76, .level = 62, .velocity = 60, .decay = 7000, .sustain = 0, .release = 4000, .rate = 20},
           {.ratio = 5.4, .level = 46, .velocity = 75, .scale = -3, .decay = 4500, .sustain = 0, .release = 3000, .rate = 20}, {.ratio = 8.93, .level = 36, .velocity = 90, .scale = -5, .decay = 2200, .sustain = 0, .release = 2000, .rate = 20}),

        // ---- Mallets
        fm("Marimba", "马林巴", kMallet, {{"algorithm", 4}, {"spread", 20}, {"volume", -3.5}},
           {.ratio = 4, .level = 30, .velocity = 85, .scale = -3, .decay = 350, .sustain = 0, .rate = 50}, {.level = 95, .velocity = 60, .decay = 1900, .sustain = 0, .release = 900, .rate = 50},
           {.ratio = 5, .level = 30, .velocity = 85, .scale = -4, .decay = 130, .sustain = 0, .rate = 50}, {.ratio = 4, .level = 38, .velocity = 75, .scale = -3, .decay = 600, .sustain = 0, .release = 400, .rate = 50}),
        fm("Vibraphone", "颤音琴", kMallet, {{"algorithm", 4}, {"spread", 35}, {"lfo_rate", 5.4}, {"lfo_amp", 45}, {"volume", -4}},
           {.ratio = 4, .level = 22, .velocity = 80, .scale = -3, .decay = 1500, .sustain = 0, .rate = 30}, {.level = 92, .velocity = 60, .decay = 12000, .sustain = 0, .release = 1500, .rate = 30, .tremolo = true},
           {.ratio = 3, .level = 24, .velocity = 85, .decay = 250, .sustain = 0, .rate = 30}, {.ratio = 4, .level = 38, .velocity = 70, .scale = -3, .decay = 5000, .sustain = 0, .release = 1000, .rate = 30, .tremolo = true}),
        fm("Kalimba", "卡林巴", kMallet, {{"algorithm", 4}, {"spread", 20}, {"volume", -4.5}},
           {.ratio = 6.3, .level = 32, .velocity = 80, .scale = -4, .decay = 300, .sustain = 0, .rate = 40}, {.level = 92, .velocity = 60, .decay = 3600, .sustain = 0, .release = 1800, .rate = 40},
           {.ratio = kFixed, .hz = 610, .level = 40, .velocity = 85, .decay = 80, .sustain = 0}, {.ratio = 2, .level = 34, .velocity = 70, .decay = 1500, .sustain = 0, .release = 900, .rate = 40}),

        // ---- Brass and strings
        fm("Brass Section", "铜管合奏", kBrass, {{"algorithm", 4}, {"feedback", 66}, {"spread", 55}, {"sweep", -0.6}, {"sweep_time", 90}, {"lfo_rate", 5.2}, {"lfo_delay", 600}, {"lfo_pitch", 9}, {"volume", -6}},
           {.detune = 2, .level = 48, .velocity = 70, .scale = -1.5, .attack = 45, .decay = 1500, .sustain = 75, .release = 160}, {.detune = -5, .level = 85, .attack = 22, .decay = 2000, .sustain = 85, .release = 180},
           {.level = 46, .velocity = 70, .scale = -3, .attack = 70, .decay = 1500, .sustain = 75, .release = 160}, {.detune = 5, .level = 60, .attack = 30, .decay = 2000, .sustain = 85, .release = 180}),
        fm("Soft Horn", "柔和圆号", kBrass, {{"algorithm", 4}, {"feedback", 35}, {"spread", 20}, {"sweep", -0.3}, {"sweep_time", 80}, {"lfo_rate", 4.8}, {"lfo_delay", 700}, {"lfo_pitch", 7}, {"volume", -7.5}},
           {.level = 31, .velocity = 75, .scale = -3, .attack = 90, .decay = 2500, .sustain = 70, .release = 200}, {.level = 90, .attack = 55, .decay = 2500, .sustain = 88, .release = 260},
           {.ratio = 2, .level = 20, .velocity = 75, .attack = 120, .decay = 2500, .sustain = 60, .release = 200}, {.detune = 3, .level = 62, .attack = 70, .decay = 2500, .sustain = 88, .release = 260}),
        fm("Synth Strings", "合成弦乐", kStrings, {{"algorithm", 4}, {"feedback", 70}, {"spread", 85}, {"lfo_rate", 5}, {"lfo_delay", 500}, {"lfo_pitch", 8}, {"volume", -8}},
           {.level = 45, .velocity = 40, .scale = -1.5, .attack = 200, .decay = 3000, .sustain = 85, .release = 700}, {.detune = -6, .level = 85, .velocity = 40, .attack = 240, .decay = 3000, .sustain = 90, .release = 900},
           {.ratio = 2, .level = 34, .velocity = 40, .scale = -3, .attack = 300, .decay = 3000, .sustain = 85, .release = 700}, {.detune = 6, .level = 85, .velocity = 40, .attack = 280, .decay = 3000, .sustain = 90, .release = 900}),

        // ---- Organs
        fm("Drawbar Organ", "拉杆风琴", kOrgan, {{"algorithm", 7}, {"lfo_rate", 6.6}, {"lfo_pitch", 7}, {"volume", -8}},
           {.ratio = 0.5, .level = 72, .velocity = 15, .sustain = 100, .release = 60}, {.level = 82, .velocity = 15, .sustain = 100, .release = 60},
           {.ratio = 2, .level = 60, .velocity = 15, .sustain = 100, .release = 60}, {.ratio = 3, .level = 66, .velocity = 40, .scale = -2, .decay = 900, .sustain = 45, .release = 60}),
        fm("Church Organ", "教堂管风琴", kOrgan, {{"algorithm", 7}, {"feedback", 26}, {"spread", 75}, {"volume", -8}},
           {.level = 74, .velocity = 0, .attack = 45, .sustain = 100, .release = 450}, {.ratio = 2, .detune = 2, .level = 68, .velocity = 0, .attack = 30, .sustain = 100, .release = 400},
           {.ratio = 4, .detune = -2, .level = 52, .velocity = 0, .scale = -2, .attack = 22, .sustain = 100, .release = 350}, {.ratio = 0.5, .level = 66, .velocity = 0, .attack = 60, .sustain = 100, .release = 500}),

        // ---- Leads
        fm("Arcade Lead", "街机主音", kLead, {{"algorithm", 4}, {"feedback", 68}, {"mode", legato}, {"glide", 45}, {"lfo_rate", 5.8}, {"lfo_delay", 350}, {"lfo_pitch", 22}, {"volume", 0}},
           {.level = 50, .velocity = 60, .scale = -1, .decay = 1800, .sustain = 72, .release = 120}, {.level = 90, .velocity = 40, .attack = 3, .decay = 2500, .sustain = 80, .release = 130},
           {.ratio = 2, .level = 34, .velocity = 60, .scale = -2, .decay = 1200, .sustain = 50, .release = 120}, {.detune = 6, .level = 72, .velocity = 40, .attack = 3, .decay = 2500, .sustain = 80, .release = 130}),
        fm("Ocarina", "陶笛", kLead, {{"algorithm", 4}, {"mode", legato}, {"glide", 55}, {"sweep", -0.4}, {"sweep_time", 60}, {"lfo_rate", 5.1}, {"lfo_delay", 450}, {"lfo_pitch", 16}, {"volume", -1}},
           {.level = 14, .velocity = 60, .attack = 30, .sustain = 80, .release = 120}, {.level = 95, .velocity = 40, .attack = 24, .decay = 2500, .sustain = 88, .release = 170},
           {.ratio = 5, .level = 48, .velocity = 80, .decay = 120, .sustain = 0}, {.ratio = 3, .level = 24, .velocity = 60, .attack = 8, .decay = 300, .sustain = 15, .release = 90}),
        fm("Metal Guitar", "金属吉他", kLead, {{"algorithm", 0}, {"feedback", 62}, {"lfo_rate", 5.6}, {"lfo_delay", 500}, {"lfo_pitch", 14}, {"dac", nineBit}, {"volume", -11}},
           {.level = 46, .velocity = 40, .decay = 5000, .sustain = 60}, {.ratio = 3, .level = 30, .velocity = 40, .scale = -3, .decay = 4000, .sustain = 60},
           {.level = 44, .velocity = 40, .scale = -2, .decay = 7000, .sustain = 75}, {.level = 92, .velocity = 30, .decay = 9000, .sustain = 75, .release = 140}),
        fm("Sound Card Lead", "声卡主音", kLead, {{"algorithm", 4}, {"feedback", 55}, {"mode", mono}, {"lfo_rate", 6.2}, {"lfo_delay", 300}, {"lfo_pitch", 18}, {"dac", lofi}, {"volume", 7}},
           {.level = 40, .velocity = 50, .decay = 1500, .sustain = 65, .release = 90, .wave = half}, {.level = 85, .velocity = 40, .decay = 2500, .sustain = 80, .release = 100, .wave = half},
           {.level = 30, .velocity = 50, .decay = 1500, .sustain = 65, .release = 90}, {.ratio = 2, .detune = 4, .level = 50, .velocity = 40, .decay = 2500, .sustain = 80, .release = 100, .wave = absolute}),

        // ---- Pads
        fm("Warm Fog", "暖雾", kPad, {{"algorithm", 4}, {"feedback", 45}, {"spread", 90}, {"lfo_rate", 0.4}, {"lfo_amp", 45}, {"volume", -10}},
           {.level = 34, .velocity = 40, .scale = -3, .attack = 1400, .decay = 5000, .sustain = 75, .release = 1800, .tremolo = true}, {.detune = -6, .level = 85, .velocity = 30, .attack = 700, .decay = 5000, .sustain = 88, .release = 2400},
           {.level = 30, .velocity = 40, .scale = -3, .attack = 1800, .decay = 5000, .sustain = 75, .release = 1800}, {.detune = 6, .level = 85, .velocity = 30, .attack = 800, .decay = 5000, .sustain = 88, .release = 2400}),
        fm("Aurora", "极光", kPad, {{"algorithm", 4}, {"spread", 100}, {"lfo_wave", lfoTriangle}, {"lfo_rate", 0.23}, {"lfo_amp", 80}, {"volume", -8}},
           {.ratio = 5, .level = 27, .velocity = 40, .scale = -3, .attack = 900, .sustain = 90, .release = 2500, .tremolo = true}, {.detune = -4, .level = 82, .velocity = 30, .attack = 550, .decay = 6000, .sustain = 85, .release = 3000},
           {.ratio = 3, .level = 24, .velocity = 40, .scale = -3, .attack = 1600, .sustain = 90, .release = 2500}, {.ratio = 2, .detune = 4, .level = 62, .velocity = 30, .attack = 900, .decay = 6000, .sustain = 85, .release = 3000}),
        fm("Space Choir", "星际合唱", kPad, {{"algorithm", 5}, {"feedback", 40}, {"spread", 95}, {"lfo_rate", 4.7}, {"lfo_delay", 700}, {"lfo_pitch", 12}, {"volume", -7}},
           {.level = 26, .velocity = 40, .scale = -2, .attack = 500, .sustain = 80, .release = 1200}, {.detune = -7, .level = 80, .velocity = 30, .attack = 380, .decay = 4000, .sustain = 90, .release = 1600},
           {.ratio = 2, .detune = 5, .level = 54, .velocity = 30, .attack = 450, .decay = 4000, .sustain = 85, .release = 1500}, {.detune = 7, .level = 78, .velocity = 30, .attack = 420, .decay = 4000, .sustain = 90, .release = 1600}),

        // ---- Effects
        fm("Flying Saucer", "飞碟", kEffect, {{"algorithm", 4}, {"mode", mono}, {"spread", 60}, {"lfo_rate", 6.5}, {"lfo_pitch", 420}, {"volume", 0.5}},
           {.ratio = 2.41, .level = 36, .attack = 200, .sustain = 100, .release = 900}, {.level = 82, .attack = 120, .sustain = 100, .release = 1200},
           {.ratio = 1.5, .level = 30, .attack = 400, .sustain = 100, .release = 900}, {.ratio = 2, .level = 60, .attack = 300, .sustain = 100, .release = 1200}),
        fm("Metal Hit", "金属撞击", kEffect, {{"algorithm", 4}, {"feedback", 50}, {"mode", mono}, {"spread", 50}, {"volume", 0}},
           {.ratio = 3.57, .level = 62, .velocity = 70, .decay = 4500, .sustain = 0, .release = 4000}, {.level = 85, .decay = 7000, .sustain = 0, .release = 5000},
           {.ratio = 5.43, .level = 56, .velocity = 70, .decay = 3000, .sustain = 0, .release = 3000}, {.ratio = 2.76, .level = 74, .decay = 5000, .sustain = 0, .release = 4000}),
        fm("Zap", "电击枪", kEffect, {{"algorithm", 0}, {"feedback", 60}, {"mode", mono}, {"sweep", 36}, {"sweep_time", 260}, {"volume", 1.5}},
           {.level = 42, .decay = 700, .sustain = 0}, {.ratio = 2, .level = 44, .decay = 900, .sustain = 0}, {.ratio = 1.5, .level = 46, .decay = 1000, .sustain = 0}, {.level = 95, .decay = 1300, .sustain = 0, .release = 1300}),
        fm("Robot Mumble", "机器人嘟囔", kEffect, {{"algorithm", 4}, {"feedback", 60}, {"mode", mono}, {"lfo_wave", lfoRandom}, {"lfo_rate", 9}, {"lfo_pitch", 700}, {"lfo_amp", 70}, {"dac", lofi}, {"volume", 1.5}},
           {.level = 50, .sustain = 100, .release = 80, .tremolo = true}, {.level = 85, .sustain = 100, .release = 90, .wave = half}, {.ratio = 3, .level = 44, .sustain = 100, .release = 80, .tremolo = true}, {.level = 65, .sustain = 100, .release = 90}),
        fm("Engine Room", "引擎室", kEffect, {{"algorithm", 2}, {"feedback", 48}, {"mode", mono}, {"octave", -2}, {"lfo_wave", lfoTriangle}, {"lfo_rate", 7}, {"lfo_pitch", 60}, {"volume", -5}},
           {.level = 52, .attack = 300, .sustain = 100, .release = 700}, {.ratio = 0.5, .level = 46, .attack = 300, .sustain = 100, .release = 700}, {.ratio = 3, .level = 44, .attack = 300, .sustain = 100, .release = 700}, {.level = 100, .attack = 250, .sustain = 100, .release = 900}),
        fm("Power Kick", "能量底鼓", kEffect, {{"algorithm", 4}, {"feedback", 40}, {"mode", mono}, {"octave", -2}, {"sweep", 34}, {"sweep_time", 90}, {"volume", 2}},
           {.level = 30, .velocity = 70, .decay = 200, .sustain = 0}, {.level = 100, .velocity = 40, .decay = 1000, .sustain = 0, .release = 1000}, {.ratio = 7, .level = 60, .velocity = 80, .decay = 40, .sustain = 0}, {.level = 60, .velocity = 60, .decay = 150, .sustain = 0, .release = 150}),
    };
}

}  // namespace bitlody::chip
