#pragma once
// Sections that the instruments with analog voices have in common: poly synth, sampler, SoundFont player, pluck.
#include "ui/devices/DeviceBody.h"

#include <functional>
#include <string>

namespace bitlody::ui::bodies {

// See VoiceFilterPicture for the numbers.
void addFilterSection(DeviceLink& link, DeviceBody& body, int firstType, int liveCutoff);
Section& addEnvelopeSection(DeviceLink& link, DeviceBody& body, Caption title, const std::string& prefix, std::function<float()> level);
// Mode, voices, glide, bend range... as far as the device has them. scope: with the output as a picture.
Section& addVoiceSection(DeviceLink& link, DeviceBody& body, int columns, bool scope);

}  // namespace bitlody::ui::bodies
