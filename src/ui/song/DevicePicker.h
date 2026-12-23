#pragma once
// A popup to choose an instrument or an effect: built-in devices with their presets and installed plug-ins.
// Typing searches in both languages and by pinyin; arrows and Return work without leaving the search field.
//
//     showDevicePicker(ui, *plus_, plus_->area(), {DeviceKind::audioEffect}, [this](const PickedDevice& d) {
//         ui.run("device_add", {{"track", track_.str()}, {"device", d.device}, {"preset", d.preset}});
//     });
#include "devices/Device.h"
#include "ui/View.h"

#include <functional>
#include <string>
#include <vector>

namespace bitlody::ui {

struct PickedDevice {
    std::string device;             // for the "device" parameter of commands: a type, or the identifier of a plug-in
    std::string preset;             // empty: as it comes
    std::string name;               // in the language of the interface
    DeviceKind kind = DeviceKind::audioEffect;

    Json params(TrackId track) const;       // for device_add
};

void showDevicePicker(UiContext& ui, View& owner, RectF anchor, std::vector<DeviceKind> kinds, std::function<void(const PickedDevice&)> choose);

}  // namespace bitlody::ui
