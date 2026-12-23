#include "devices/Device.h"

namespace bitlody {

Device makeDevice(const DeviceSpec& spec, const DevicePreset* preset) {
    Device d;
    d.type = spec.type;
    d.name = spec.name;
    for (const auto& p : spec.params) d.params[p.id] = p.def;
    if (!preset && !spec.presets.empty()) preset = &spec.presets.front();
    if (preset) {
        for (const auto& [id, value] : preset->params)
            if (const int i = spec.paramIndex(id); i >= 0) d.params[id] = spec.params[static_cast<std::size_t>(i)].clamp(value);
        if (!preset->state.is_null()) d.state = Cow<Json>(preset->state);
    }
    return d;
}

const char* toString(DeviceKind k) noexcept {
    switch (k) {
        case DeviceKind::instrument: return "instrument";
        case DeviceKind::noteEffect: return "note_effect";
        case DeviceKind::audioEffect: return "audio_effect";
    }
    return "audio_effect";
}

}  // namespace bitlody
