#pragma once
// Devices as commands see them: the parameters of a device in the song (built-in or plug-in) as text with
// units, and where new devices come from: the built-in ones, their presets, presets saved by the user and
// installed plug-ins, all found by name.
#include "api/Session.h"
#include "api/commands/support/Find.h"
#include "api/commands/support/Reading.h"
#include "core/Edit.h"

#include <juce_core/juce_core.h>

#include <optional>
#include <string>
#include <vector>

namespace bitlody::cmd {

// ------------------------------------------------------------------------------------- parameters
// Everything needed to read and write the parameters of one device of the song.
class DeviceParams {
public:
    DeviceParams(Session& session, const Device& device);

    const std::vector<ParamSpec>& specs() const noexcept { return specs_; }     // empty for a plug-in that is not loaded
    const DeviceSpec* builtin() const noexcept { return builtin_; }             // null for plug-ins
    // The value in the song. A plug-in parameter that the song does not override: what the plug-in has now.
    double value(const ParamSpec& spec) const;
    std::string text(const ParamSpec& spec, double value) const;                // "1.20 kHz"
    Result<double> read(const ParamSpec& spec, const Json& value, Warnings& warnings) const;
    // Finds a parameter; explains why when the plug-in is still loading or missing.
    // The answer points into this object, so it cannot be asked of a temporary one.
    Result<const ParamSpec*> find(const std::string& name) const&;
    Result<const ParamSpec*> find(const std::string& name) const&& = delete;
    // True when the value differs from the default (built-in devices) or is set in the song (plug-ins).
    bool isChanged(const ParamSpec& spec) const;

private:
    Session& session_;
    const Device& device_;
    const DeviceSpec* builtin_ = nullptr;
    std::vector<ParamSpec> specs_;
};

// What a device is, for the functions in core/Edit.h that order the chain.
edit::RoleOf roleOf(Session& session);
// Conversion of automation values, for the functions in core/Edit.h that cut curves.
edit::ScaleOf scaleOf();
// The parameter an automation lane or a caller refers to: of a device, or "volume", "pan", "mute", "send:t4".
// Null when it is unknown.
std::optional<ParamSpec> targetSpec(Session& session, const Project& project, const ParamRef& target);
std::string targetValueText(Session& session, const Project& project, const ParamRef& target, double value);
std::string targetName(const Project& project, const Track& track, const ParamRef& target);     // "t4 Bass volume", "t4 Bass / d7 Filter cutoff"

const Device* instrumentOf(Session& session, const Track& track);
bool isDrumKit(Session& session, const Track& track);       // the instrument has named pads
std::string deviceKindText(const Device& device);           // "chip", "Serum (VST3)"
DeviceKind kindOf(const PluginInfo& plugin) noexcept;

// ---------------------------------------------------------------------------------------- presets
struct UserPreset {
    std::string name, category;
    Device device;                      // without an id
    juce::File instrumentFile;          // optional explicit association, never part of Device
};

// Presets saved by the user, one JSON file each in <settings>/Presets. Without a settings folder (tests)
// they only live in memory.
class PresetStore {
public:
    explicit PresetStore(juce::File folder) : folder_(std::move(folder)) {}
    const juce::File& folder() const noexcept { return folder_; }
    const std::vector<UserPreset>& all();                   // reads the folder again when it has changed
    // No association returns nullptr. Ambiguous or unusable links are an error, never a guessed match.
    Result<const UserPreset*> linkedInstrument(const PluginRef& plugin, const juce::File& file);
    // Fails when there is already a preset of this name for the same device, unless `replace` is set.
    Result<void> save(UserPreset preset, bool replace);
    Result<void> remove(const Device& device, const std::string& name);

private:
    juce::File fileFor(const UserPreset& preset) const;
    juce::File folder_;
    std::vector<UserPreset> items_;
    juce::Time read_;
    bool loaded_ = false;
};
bool sameKind(const Device& a, const Device& b) noexcept;   // same built-in type or same plug-in

// ----------------------------------------------------------------------------------------- sounds
// Something that can be put into the device chain of a track.
struct Sound {
    Device device;                      // ready for edit::addDevice(), without an id
    DeviceKind kind = DeviceKind::audioEffect;
    std::string preset;                 // name of the preset, empty for the plain device
};

// Finds a device by type ("chip"), name ("Chip Synth", "芯片合成器"), preset ("Square Lead", or "chip: Square
// Lead" when several devices have one of that name) or plug-in name. `kind` narrows the search.
Result<Sound> findSound(Session& session, PresetStore& presets, const std::string& text, std::optional<DeviceKind> kind = {});
// A preset for a device that is already there.
Result<Sound> findPreset(PresetStore& presets, const Device& device, const std::string& name);
// Takes over parameters, state and plug-in state. Renames the device when its name says nothing personal,
// so that the song shows which preset is loaded.
void applyPreset(PresetStore& presets, Device& device, const Sound& preset);

}  // namespace bitlody::cmd
