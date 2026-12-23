#pragma once
// What can be done with whole devices. Buttons, menus, keys and drags all end up here, so that several selected
// devices are one undo step everywhere.
#include "core/Edit.h"
#include "core/Json.h"
#include "core/Model.h"
#include "ui/UiContext.h"

#include <map>
#include <string>
#include <vector>

namespace bitlody::ui::devices {

edit::DeviceRole roleOf(UiContext& ui, const Device& device);
edit::RoleOf roles(UiContext& ui);                          // the same for functions of core/Edit.h
std::string nameFor(const UiContext& ui, const Device& device);       // as people know it: a preset by its name in their language

using Ids = std::vector<DeviceId>;

void setBypassed(UiContext& ui, const Ids& devices, bool bypassed);
void toggleSolo(UiContext& ui, DeviceId device);            // bypasses all other effects of the track, or switches them on again
void remove(UiContext& ui, const Ids& devices);
void duplicate(UiContext& ui, const Ids& devices);
void replace(UiContext& ui, DeviceId old, Json added);      // another device in its place; added: parameters of device_add without track
void reload(UiContext& ui, DeviceId device);                // lets the engine load a plug-in once more
// In front of `before`, or behind the last device of its kind. copy: the originals stay where they are.
bool move(UiContext& ui, const Ids& devices, TrackId track, DeviceId before, bool copy);

// The clipboard holds text, so devices can also be pasted into another window or a chat.
void copy(UiContext& ui, const Ids& devices);
bool canPaste(UiContext& ui);
bool paste(UiContext& ui, TrackId track, DeviceId before = {});

void randomise(UiContext& ui, DeviceId device);             // every sound-shaping knob a little; volume and tuning stay
void reset(UiContext& ui, DeviceId device);                 // to the preset it is named after, otherwise to the defaults
void savePreset(UiContext& ui, DeviceId device);            // asks for a name

// ---- Presets
struct Preset {
    std::string name;                                       // for the command
    std::string text, category;                             // in the language of the interface
    bool user = false;
    const DevicePreset* factory = nullptr;
};
std::vector<Preset> presetsOf(UiContext& ui, const Device& device);
const DevicePreset* factoryPresetOf(const Device& device);  // the one it is named after
// Something is different from the preset it is named after, or from the defaults.
bool isModified(const Device& device);

// ---- Compare A/B. The state that is not heard waits here, for as long as the window is open.
class Comparisons {
public:
    explicit Comparisons(UiContext& ui) : ui_(ui) {}
    bool isB(DeviceId device) const;
    bool isUsed(DeviceId device) const { return slots_.count(device) > 0; }
    void toggle(DeviceId device);                           // the first time B starts as a copy of A
    void copyToOther(DeviceId device);
    void forgetMissing();
    void clear() { slots_.clear(); }                        // another song

private:
    struct Sound { std::string name; std::map<std::string, double> params; Cow<Json> state; Cow<std::string> pluginState; };
    struct Slot { bool b = false; Sound other; };
    static Sound soundOf(const Device& device) { return {device.name, device.params, device.state, device.pluginState}; }
    UiContext& ui_;
    std::map<DeviceId, Slot> slots_;
};

}  // namespace bitlody::ui::devices
