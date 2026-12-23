#pragma once
// The inside of a device card: everything below its title. Most devices are made of sections, which stand side
// by side, or above each other where the height allows it. Every device has a body made for it (bodies/), and
// createDeviceBody() knows them all.
#include "ui/devices/DeviceLink.h"
#include "ui/devices/Section.h"

#include <memory>
#include <utility>
#include <vector>

namespace bitlody::ui {

class DeviceBody : public View {
public:
    static constexpr float kGap = 6.0f;

    explicit DeviceBody(DeviceLink& link);

    // How wide it wants to be at this height, both without the frame of the card.
    virtual float widthFor(float height);
    virtual void deviceChanged() {}                         // the song has a new state of the device
    void relayout();                                        // the words have changed
    void resized() override;

    // For bodies that are put together somewhere else, see bodies/Bodies.h.
    Section& section(Caption title, int columns);
    // In the same place as another section; the body decides which of them is visible.
    Section& alternative(Section& leader, Caption title, int columns);

protected:
    DeviceLink& link_;

private:
    struct Column { std::vector<Section*> sections; float width = 0.0f, least = 0.0f; };
    std::vector<Column> columnsFor(float height) const;
    std::vector<std::unique_ptr<Section>> sections_;
    std::vector<std::pair<Section*, Section*>> alternatives_;      // section, leader
};

// For any device: built-in, plug-in, or one that this version does not know.
std::unique_ptr<DeviceBody> createDeviceBody(DeviceLink& link);

}  // namespace bitlody::ui
