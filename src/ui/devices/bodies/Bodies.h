#pragma once
// The panels of all built-in devices, one function for each. Only createDeviceBody() needs them.
#include "ui/devices/DeviceBody.h"

#include <memory>

namespace bitlody::ui::bodies {

using Body = std::unique_ptr<DeviceBody>;

// Instruments
Body chip(DeviceLink& link);
Body fm(DeviceLink& link);
Body drums(DeviceLink& link);
Body poly(DeviceLink& link);
Body sampler(DeviceLink& link);
Body soundFont(DeviceLink& link);
Body pluck(DeviceLink& link);

// Audio effects
Body eq(DeviceLink& link);
Body filter(DeviceLink& link);
Body compressor(DeviceLink& link);
Body limiter(DeviceLink& link);
Body gate(DeviceLink& link);
Body transient(DeviceLink& link);
Body ducker(DeviceLink& link);
Body saturator(DeviceLink& link);
Body crusher(DeviceLink& link);
Body lofi(DeviceLink& link);
Body delay(DeviceLink& link);
Body reverb(DeviceLink& link);
Body chorus(DeviceLink& link);
Body flanger(DeviceLink& link);
Body phaser(DeviceLink& link);
Body tremolo(DeviceLink& link);
Body stutter(DeviceLink& link);
Body stereo(DeviceLink& link);

// Note effects
Body arp(DeviceLink& link);
Body chord(DeviceLink& link);
Body scale(DeviceLink& link);
Body noteEcho(DeviceLink& link);
Body humanize(DeviceLink& link);

// Everything else
Body plugin(DeviceLink& link);
Body generic(DeviceLink& link);         // made from the parameter groups, for devices without a panel of their own
Body unknown(DeviceLink& link);         // a type of a newer version

}  // namespace bitlody::ui::bodies
