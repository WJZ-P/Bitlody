#pragma once
// Internal: every effect adds its spec with one function, defined at the end of its source file.
#include "devices/Device.h"
#include "devices/effects/Effect.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::fx {

// Audio effects
void addEq(std::vector<DeviceSpec>&);
void addFilter(std::vector<DeviceSpec>&);
void addCompressor(std::vector<DeviceSpec>&);
void addLimiter(std::vector<DeviceSpec>&);
void addGate(std::vector<DeviceSpec>&);
void addTransient(std::vector<DeviceSpec>&);
void addDucker(std::vector<DeviceSpec>&);
void addSaturator(std::vector<DeviceSpec>&);
void addCrusher(std::vector<DeviceSpec>&);
void addLoFi(std::vector<DeviceSpec>&);
void addDelay(std::vector<DeviceSpec>&);
void addReverb(std::vector<DeviceSpec>&);
void addChorus(std::vector<DeviceSpec>&);
void addFlanger(std::vector<DeviceSpec>&);
void addPhaser(std::vector<DeviceSpec>&);
void addTremolo(std::vector<DeviceSpec>&);
void addStutter(std::vector<DeviceSpec>&);
void addStereo(std::vector<DeviceSpec>&);

// Note effects
void addArp(std::vector<DeviceSpec>&);
void addChord(std::vector<DeviceSpec>&);
void addScale(std::vector<DeviceSpec>&);
void addNoteEcho(std::vector<DeviceSpec>&);
void addHumanize(std::vector<DeviceSpec>&);

// Folders of the browser
struct Category {
    const char* name;
    const char* nameZh;
};
inline constexpr Category kEqAndFilter{"EQ & Filter", "均衡与滤波"};
inline constexpr Category kDynamics{"Dynamics", "动态"};
inline constexpr Category kDistortion{"Distortion", "失真"};
inline constexpr Category kDelayAndReverb{"Delay & Reverb", "延迟与混响"};
inline constexpr Category kModulation{"Modulation", "调制"};
inline constexpr Category kUtility{"Utility", "工具"};
inline constexpr Category kNotes{"Note effects", "音符效果"};

// The fixed part of a spec. icon: a name from assets/icons.
inline DeviceSpec makeSpec(DeviceKind kind, Category category, std::string type, std::string icon, std::string name, std::string zh, std::string help) {
    DeviceSpec s;
    s.type = std::move(type);
    s.icon = std::move(icon);
    s.name = std::move(name);
    s.nameZh = std::move(zh);
    s.kind = kind;
    s.category = category.name;
    s.categoryZh = category.nameZh;
    s.help = std::move(help);
    return s;
}

// The parameter table. Each entry is assigned to the index that the processor uses:
//     Params p(spec, Gate::kCount);
//     p[Gate::kThreshold] = ParamSpec::db("threshold", ...);
class Params {
public:
    Params(DeviceSpec& spec, int count) : list_(spec.params) { list_.resize(static_cast<std::size_t>(count)); }
    ParamSpec& operator[](int index) { return list_[static_cast<std::size_t>(index)]; }

private:
    std::vector<ParamSpec>& list_;
};

inline void addPreset(DeviceSpec& spec, std::string name, std::string zh, Category category, std::map<std::string, double> params, Json state = nullptr) {
    spec.presets.push_back({std::move(name), std::move(zh), category.name, category.nameZh, std::move(params), std::move(state)});
}

}  // namespace bitlody::fx
