// Panels without pictures of their own: made from the parameter groups, and what is shown for a device that this
// version of the program does not have.
#include "ui/controls/Indicators.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"

#include <memory>
#include <string>

namespace bitlody::ui::bodies {

Body generic(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    std::string group;
    Section* section = nullptr;
    for (const auto& p : link.spec->params) {
        if (section == nullptr || p.group != group) {
            group = p.group;
            section = &body->section(group.empty() ? Caption{"Settings", "设置"} : Caption{p.group, p.groupZh}, 6);
            if (body->getNumChildComponents() == 1) section->picture(std::make_unique<ScopePicture>(link), {48.0f, 90.0f, 120.0f});
        }
        if (p.isToggle()) section->toggle(p.id);
        else if (p.isChoice()) section->choice(p.id, 4);
        else section->knob(p.id);
    }
    return body;
}

namespace {

class Unknown final : public DeviceBody {
public:
    explicit Unknown(DeviceLink& link)
        : DeviceBody(link), message_(link.ui, "question", {"Unknown device", "未知设备"}, {"This version of Bitlody has no \"" + link.device().type + "\". Its settings stay in the song.", "这个版本的 Bitlody 没有“" + link.device().type + "”，它的设置会原样保留在歌曲里。"}) { addAndMakeVisible(message_); }
    float widthFor(float) override { return 230.0f; }
    void resized() override { message_.setBounds(getLocalBounds()); }

private:
    EmptyState message_;
};

}  // namespace

Body unknown(DeviceLink& link) { return std::make_unique<Unknown>(link); }

}  // namespace bitlody::ui::bodies
