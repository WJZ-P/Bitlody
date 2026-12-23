#pragma once
// What the panels of instruments with files and data of their own have in common: knobs for numbers in the
// state of a device, choosing and dropping audio files, and the pictures of those files.
#include "core/Json.h"
#include "engine/MediaPool.h"
#include "ui/Overlay.h"
#include "ui/devices/DeviceLink.h"
#include "ui/controls/Value.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

// A knob for a number in the state of a device. It is no parameter, so it can neither be automated nor learned.
class StateKnob final : public Knob {
public:
    StateKnob(DeviceLink& link, ParamSpec spec, std::function<double()> read, std::function<void(Json& state, double value)> write);
    void refresh() { seen_ = 0; requestFrame(); }           // read() gives another number now
    void tick(double dt) override;
    void mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) override;

private:
    DeviceLink& link_;
    std::function<double()> read_;
    std::uint64_t seen_ = 0;
};

// A sample in the state of a device is a media id ("f4") or the path of a file.
const Media* sampleMedia(const Project& song, const std::string& sample);
std::string sampleName(const Project& song, const std::string& sample);          // as people know it
WaveformPeaksPtr samplePeaks(UiContext& ui, const std::string& sample);          // null while they are being worked out, see MediaPool::peaksReady

std::string droppedAudio(const DragItem& item);                                  // media id or path, empty when it is something else
std::vector<std::string> droppedFiles(const DragItem& item);                     // all paths
// Asks for a file. patterns: "*.wav;*.aiff". The question goes away together with what is returned, so keep it in the view
// that wants the answer.
using FileQuestion = std::unique_ptr<juce::FileChooser>;
[[nodiscard]] FileQuestion chooseFile(UiContext& ui, const std::string& title, const juce::String& patterns, std::function<void(std::string path)> done);

// Merges a patch into the state of the device through the command, which copies files into the song.
bool patchState(DeviceLink& link, Json patch);

}  // namespace bitlody::ui
