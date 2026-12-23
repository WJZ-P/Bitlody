#include "devices/chip/Presets.h"

#include <utility>
#include <vector>

namespace bitlody::chip {

namespace {

// Values of the choice parameters, to keep the table readable.
enum Wave { pulse, triangle, saw, noise, shortNoise, wavetable };
enum Duty { d12, d25, d50, d75, dFree };
enum Mode { poly, mono, legato };
enum Sequence { off, loop, once };
enum Sync { sFree, s4, s8, s8t, s16, s16t };

Json wave(const char* name) { return {{"wave", name}}; }
Json arp(std::vector<double> steps, int loopFrom = 0) { return {{"arp", std::move(steps)}, {"arpLoop", loopFrom}}; }
Json duty(std::vector<double> widths) { return {{"duty", std::move(widths)}}; }

}  // namespace

// Volumes: C4 E4 G4 C5 at velocity 100 peaks at about -9 dBFS, a single note of a mono preset likewise.
std::vector<DevicePreset> chipPresets() {
    return {
        makePreset("Square One", "方波一号", kLead, {{"duty1", d50}, {"decay", 500}, {"sustain", 65}, {"release", 90}, {"volume", -6}}),
        makePreset("Pulse Hero", "脉冲英雄", kLead, {{"duty1", d25}, {"mode", legato}, {"glide", 45}, {"vibrato", 22}, {"vibrato_rate", 6}, {"vibrato_delay", 320}, {"decay", 500}, {"sustain", 80}, {"release", 120}, {"volume", 0}}),
        makePreset("Robot Duet", "机器人二重奏", kLead, {{"duty1", d12}, {"wave2", pulse}, {"duty2", d50}, {"detune", 9}, {"mix", 45}, {"spread", 60}, {"mode", mono}, {"vibrato", 14}, {"vibrato_delay", 400}, {"decay", 500}, {"sustain", 75}, {"release", 140}, {"volume", 0}}),
        makePreset("Forest Flute", "森林之笛", kLead, {{"wave1", triangle}, {"mode", legato}, {"glide", 60}, {"attack", 28}, {"decay", 500}, {"sustain", 85}, {"release", 200}, {"vibrato", 18}, {"vibrato_rate", 5.2}, {"vibrato_delay", 380}, {"burst", 9}, {"burst_time", 90}, {"tone", 7000}, {"volume", -2}}),
        makePreset("Duty Dancer", "占空比舞者", kLead, {{"duty_seq", loop}, {"duty_rate", 14}, {"wave2", pulse}, {"interval", -12}, {"detune", 5}, {"mix", 25}, {"sustain", 75}, {"release", 130}, {"volume", -10}}, duty({12.5, 18, 25, 36, 50, 36, 25, 18})),
        makePreset("Saw Captain", "锯齿船长", kLead, {{"wave1", saw}, {"unison", 3}, {"unison_detune", 20}, {"spread", 65}, {"mode", legato}, {"glide", 55}, {"decay", 700}, {"sustain", 78}, {"release", 200}, {"vibrato", 12}, {"vibrato_delay", 450}, {"tone", 9000}, {"volume", -0.5}}),
        makePreset("Fifth Fanfare", "五度号角", kLead, {{"duty1", d25}, {"wave2", pulse}, {"duty2", d25}, {"interval", 7}, {"detune", 4}, {"mix", 42}, {"spread", 40}, {"attack", 6}, {"decay", 700}, {"sustain", 70}, {"release", 170}, {"sweep", -1}, {"sweep_time", 45}, {"tone", 8000}, {"volume", -10}}),
        makePreset("Broken Handheld", "坏掉的掌机", kLead, {{"duty1", d50}, {"volume_steps", 1}, {"authentic", 1}, {"bits", 4}, {"rate", 11000}, {"mode", mono}, {"vibrato", 30}, {"vibrato_rate", 7}, {"vibrato_delay", 200}, {"decay", 900}, {"sustain", 60}, {"volume", 0}}),

        makePreset("Triangle Bass", "三角贝斯", kBass, {{"wave1", triangle}, {"mode", mono}, {"sustain", 100}, {"release", 40}, {"velocity", 30}, {"volume", -1.5}}),
        makePreset("Kick Bass", "鼓点贝斯", kBass, {{"wave1", triangle}, {"mode", mono}, {"sweep", 19}, {"sweep_time", 38}, {"burst", 35}, {"burst_time", 25}, {"decay", 700}, {"sustain", 55}, {"release", 60}, {"volume", 2}}),
        makePreset("Pulse Bass", "脉冲贝斯", kBass, {{"duty1", d25}, {"wave2", triangle}, {"detune", 0}, {"mix", 38}, {"spread", 0}, {"mode", mono}, {"decay", 600}, {"sustain", 40}, {"release", 70}, {"tone", 3200}, {"volume", 2}}),
        makePreset("Dungeon Bass", "地下城贝斯", kBass, {{"duty1", d50}, {"wave2", pulse}, {"duty2", d50}, {"interval", -12}, {"detune", 6}, {"mix", 45}, {"spread", 15}, {"mode", legato}, {"glide", 40}, {"decay", 1200}, {"sustain", 60}, {"release", 120}, {"tone", 1500}, {"volume", 4}}),
        makePreset("Growl Bass", "低吼贝斯", kBass, {{"wave1", wavetable}, {"wave2", saw}, {"mix", 30}, {"spread", 0}, {"mode", mono}, {"bits", 5}, {"tone", 3800}, {"decay", 900}, {"sustain", 55}, {"release", 80}, {"volume", 6}}, wave("vocal")),
        makePreset("Slap Cartridge", "卡带击弦", kBass, {{"duty_seq", once}, {"duty_rate", 55}, {"mode", mono}, {"decay", 900}, {"sustain", 15}, {"release", 60}, {"burst", 22}, {"burst_time", 14}, {"tone", 5500}, {"volume", 2.5}}, duty({6, 12.5, 25, 37, 50})),

        makePreset("Major Arp", "大三琶音", kArp, {{"duty1", d25}, {"arp", loop}, {"arp_rate", 30}, {"decay", 900}, {"sustain", 55}, {"release", 200}, {"volume", -7.5}}, arp({0, 4, 7, 12})),
        makePreset("Minor Arp", "小三琶音", kArp, {{"duty1", d25}, {"arp", loop}, {"arp_rate", 30}, {"decay", 900}, {"sustain", 55}, {"release", 200}, {"volume", -7.5}}, arp({0, 3, 7, 12})),
        makePreset("Dream Seventh", "梦幻七和弦", kArp, {{"wave1", triangle}, {"wave2", pulse}, {"duty2", d12}, {"interval", 12}, {"detune", 5}, {"mix", 28}, {"spread", 50}, {"arp", loop}, {"arp_sync", s16t}, {"attack", 4}, {"decay", 2500}, {"sustain", 45}, {"release", 700}, {"tone", 8000}, {"volume", -11}}, arp({0, 4, 7, 11, 14, 11, 7, 4})),
        makePreset("Octave Runner", "八度跑者", kArp, {{"duty1", d50}, {"arp", loop}, {"arp_sync", s16}, {"decay", 400}, {"sustain", 60}, {"release", 80}, {"burst", 12}, {"burst_time", 14}, {"volume", -5}}, arp({0, 12})),
        makePreset("Boss Battle", "魔王战", kArp, {{"duty1", d12}, {"wave2", saw}, {"interval", -12}, {"detune", 0}, {"mix", 35}, {"spread", 0}, {"arp", loop}, {"arp_rate", 24}, {"decay", 700}, {"sustain", 70}, {"release", 120}, {"tone", 9500}, {"volume", -4}}, arp({0, 3, 6, 9})),
        makePreset("Chord Stab", "和弦重音", kArp, {{"duty1", d25}, {"arp", loop}, {"arp_rate", 60}, {"decay", 900}, {"sustain", 0}, {"release", 250}, {"burst", 18}, {"burst_time", 20}, {"volume", -7.5}}, arp({12, 0, 4, 7}, 1)),

        makePreset("Music Box", "八音盒", kBell, {{"wave1", triangle}, {"wave2", triangle}, {"interval", 24}, {"detune", 3}, {"mix", 30}, {"spread", 35}, {"decay", 3500}, {"sustain", 0}, {"release", 2000}, {"velocity", 75}, {"volume", -10}}),
        makePreset("Crystal Bell", "水晶铃", kBell, {{"wave1", wavetable}, {"wave2", triangle}, {"interval", 19}, {"detune", 2}, {"mix", 38}, {"spread", 60}, {"decay", 6000}, {"sustain", 0}, {"release", 3000}, {"velocity", 75}, {"tone", 12000}, {"volume", -6}}, wave("glass")),
        makePreset("Save Point", "存档点", kBell, {{"wave1", wavetable}, {"unison", 2}, {"unison_detune", 8}, {"spread", 80}, {"attack", 2}, {"decay", 7000}, {"sustain", 0}, {"release", 4000}, {"vibrato", 7}, {"vibrato_rate", 4.5}, {"vibrato_delay", 0}, {"tone", 9000}, {"volume", -5}}, wave("bell")),

        makePreset("Cloud Kingdom", "云端王国", kPad, {{"duty1", d50}, {"unison", 4}, {"unison_detune", 22}, {"spread", 95}, {"attack", 650}, {"decay", 3500}, {"sustain", 80}, {"release", 2500}, {"tone", 2600}, {"velocity", 40}, {"volume", -10.5}}),
        makePreset("Underwater Level", "水下关卡", kPad, {{"wave1", triangle}, {"wave2", wavetable}, {"interval", 12}, {"detune", 8}, {"mix", 36}, {"unison", 2}, {"unison_detune", 14}, {"spread", 90}, {"attack", 480}, {"decay", 3000}, {"sustain", 85}, {"release", 2200}, {"vibrato", 16}, {"vibrato_rate", 0.7}, {"vibrato_delay", 0}, {"tone", 1900}, {"velocity", 40}, {"volume", -10.5}}, wave("vocal")),
        makePreset("Pixel Strings", "像素弦乐", kPad, {{"wave1", saw}, {"unison", 4}, {"unison_detune", 20}, {"spread", 85}, {"attack", 220}, {"decay", 2500}, {"sustain", 82}, {"release", 1000}, {"vibrato", 7}, {"vibrato_rate", 5}, {"vibrato_delay", 600}, {"tone", 4200}, {"velocity", 45}, {"volume", -10.5}}),
        makePreset("Sprite Choir", "精灵合唱", kPad, {{"wave1", wavetable}, {"wave2", triangle}, {"mix", 40}, {"unison", 4}, {"unison_detune", 18}, {"spread", 90}, {"attack", 320}, {"decay", 2500}, {"sustain", 85}, {"release", 1400}, {"vibrato", 11}, {"vibrato_rate", 4.8}, {"vibrato_delay", 500}, {"tone", 3600}, {"velocity", 45}, {"volume", -10}}, wave("vocal")),

        makePreset("Pixel Pluck", "像素拨弦", kPluck, {{"duty_seq", once}, {"duty_rate", 40}, {"decay", 1100}, {"sustain", 0}, {"release", 500}, {"velocity", 70}, {"volume", -7.5}}, duty({12.5, 18, 25, 33, 42, 50})),
        makePreset("Tiny Harp", "迷你竖琴", kPluck, {{"wave1", wavetable}, {"wave2", triangle}, {"interval", 12}, {"detune", 3}, {"mix", 30}, {"spread", 45}, {"decay", 2800}, {"sustain", 0}, {"release", 1600}, {"burst", 5}, {"burst_time", 14}, {"tone", 9000}, {"velocity", 75}, {"volume", -8}}, wave("harp")),
        makePreset("Paper Koto", "纸琴", kPluck, {{"duty1", d12}, {"wave2", triangle}, {"detune", 0}, {"mix", 45}, {"spread", 20}, {"sweep", 0.7}, {"sweep_time", 60}, {"decay", 1800}, {"sustain", 0}, {"release", 800}, {"burst", 14}, {"burst_time", 12}, {"tone", 7500}, {"velocity", 75}, {"volume", -10.5}}),
        makePreset("Toy Piano", "玩具钢琴", kKeys, {{"duty1", d50}, {"wave2", triangle}, {"interval", 24}, {"detune", 6}, {"mix", 38}, {"spread", 30}, {"decay", 2200}, {"sustain", 0}, {"release", 300}, {"burst", 10}, {"burst_time", 10}, {"tone", 6500}, {"velocity", 80}, {"volume", -5}}),
        makePreset("Chip Organ", "芯片风琴", kOrgan, {{"wave1", wavetable}, {"wave2", triangle}, {"interval", 12}, {"detune", 4}, {"mix", 35}, {"spread", 60}, {"attack", 4}, {"sustain", 100}, {"release", 80}, {"vibrato", 9}, {"vibrato_rate", 6.4}, {"vibrato_delay", 0}, {"velocity", 20}, {"tone", 9000}, {"volume", -13}}, wave("organ")),

        makePreset("Jump", "跳跃", kEffect, {{"duty1", d50}, {"mode", mono}, {"sweep", -16}, {"sweep_time", 300}, {"decay", 1300}, {"sustain", 0}, {"release", 1300}, {"volume", 4}}),
        makePreset("Coin", "金币", kEffect, {{"duty1", d50}, {"octave", 1}, {"mode", mono}, {"arp", once}, {"arp_rate", 13}, {"decay", 2600}, {"sustain", 0}, {"release", 2600}, {"volume", 1.5}}, arp({0, 5})),
        makePreset("Laser", "激光", kEffect, {{"duty1", d25}, {"wave2", shortNoise}, {"detune", 0}, {"mix", 18}, {"spread", 0}, {"mode", mono}, {"sweep", 40}, {"sweep_time", 240}, {"decay", 1200}, {"sustain", 0}, {"release", 1200}, {"volume", 1}}),
        makePreset("Power-Up", "升级", kEffect, {{"duty1", d25}, {"wave2", pulse}, {"duty2", d50}, {"interval", 12}, {"detune", 3}, {"mix", 28}, {"spread", 50}, {"mode", mono}, {"arp", once}, {"arp_rate", 20}, {"decay", 6000}, {"sustain", 0}, {"release", 2800}, {"volume", 0}}, arp({0, 4, 7, 12, 5, 9, 12, 17, 7, 11, 14, 19, 24})),
        makePreset("Explosion", "爆炸", kEffect, {{"wave1", noise}, {"octave", -2}, {"mode", mono}, {"sweep", 24}, {"sweep_time", 1300}, {"decay", 4000}, {"sustain", 0}, {"release", 4000}, {"burst", 60}, {"burst_time", 180}, {"bits", 9}, {"rate", 16000}, {"volume", 1}}),
        makePreset("Game Over", "游戏结束", kEffect, {{"duty1", d50}, {"wave2", triangle}, {"interval", -12}, {"detune", 0}, {"mix", 40}, {"spread", 0}, {"mode", mono}, {"arp", once}, {"arp_rate", 6}, {"vibrato", 35}, {"vibrato_rate", 7}, {"vibrato_delay", 900}, {"decay", 5000}, {"sustain", 0}, {"release", 5000}, {"volume", 0.5}}, arp({0, -1, -2, -3, -5, -8, -12})),
        makePreset("Alarm", "警报", kEffect, {{"duty1", d25}, {"mode", mono}, {"arp", loop}, {"arp_rate", 5}, {"sustain", 100}, {"release", 80}, {"volume", -1.5}}, arp({0, 6})),
        makePreset("Snow Wind", "雪原之风", kEffect, {{"wave1", noise}, {"octave", 1}, {"wave2", noise}, {"interval", -12}, {"mix", 50}, {"spread", 100}, {"vibrato", 200}, {"vibrato_rate", 0.35}, {"vibrato_delay", 0}, {"attack", 1200}, {"decay", 3000}, {"sustain", 80}, {"release", 3000}, {"tone", 2400}, {"volume", -3}}),
        makePreset("Noise Snare", "噪声军鼓", kEffect, {{"wave1", noise}, {"wave2", triangle}, {"interval", -12}, {"detune", 0}, {"mix", 45}, {"spread", 0}, {"mode", mono}, {"sweep", 7}, {"sweep_time", 60}, {"decay", 420}, {"sustain", 0}, {"release", 420}, {"velocity", 80}, {"volume", 2.5}}),
    };
}

}  // namespace bitlody::chip
