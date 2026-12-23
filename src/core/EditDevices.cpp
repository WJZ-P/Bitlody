// Editing operations on device chains.
#include "core/Edit.h"

#include <algorithm>
#include <cassert>
#include <cmath>

namespace bitlody::edit {

namespace {

std::string quoted(const Track& t) { return t.id.str() + " \"" + t.name + "\""; }

Result<void> checkTakes(const Track& t, DeviceRole role) {
    if (role == DeviceRole::audioEffect || t.type == TrackType::instrument) return {};
    return makeError("wrong_type", quoted(t) + " (" + toString(t.type) + " track) takes audio effects only.", "Instruments and note effects go on instrument tracks.");
}

int positionOf(const Track& t, DeviceId id) {
    const auto it = std::find_if(t.devices.begin(), t.devices.end(), [&](const auto& d) { return d->id == id; });
    return static_cast<int>(it - t.devices.begin());
}

// Puts a device in front of the one at `index` (< 0: last), but never outside of the section of its role.
// An instrument takes the place of the one that was there; what referred to that is left to the caller.
void insertInto(Track& t, Cow<Device> device, const RoleOf& roleOf, int index) {
    const DeviceRole role = roleOf(*device);
    if (role == DeviceRole::instrument)
        for (std::size_t i = t.devices.size(); i-- > 0;)
            if (roleOf(*t.devices[i]) == role) {
                t.devices.erase(t.devices.begin() + static_cast<std::ptrdiff_t>(i));
                if (index > static_cast<int>(i)) --index;
            }

    std::size_t first = 0, last = t.devices.size();
    for (std::size_t i = 0; i < t.devices.size(); ++i)
        if (roleOf(*t.devices[i]) < role) first = i + 1;
    for (std::size_t i = t.devices.size(); i-- > first;)
        if (roleOf(*t.devices[i]) > role) last = i;
    const std::size_t place = index < 0 ? last : std::clamp(static_cast<std::size_t>(index), first, last);
    t.devices.insert(t.devices.begin() + static_cast<std::ptrdiff_t>(place), std::move(device));
}

}  // namespace

Result<DeviceId> addDevice(Project& p, TrackId id, Device device, const RoleOf& roleOf, int index) {
    assert(roleOf);
    const auto track = requireTrack(p, id);
    if (!track) return track.error();
    if (device.type.empty()) return makeError("invalid_params", "The device has no type.");
    if (const auto r = checkTakes(**track, roleOf(device)); !r) return r.error();
    device.id = p.makeId<DeviceId>();
    if (device.name.empty()) device.name = device.isPlugin() ? device.plugin.name : device.type;
    const DeviceId result = device.id;
    insertInto(*p.editTrack(id), std::move(device), roleOf, index);
    dropDanglingReferences(p);
    return result;
}

Result<void> removeDevice(Project& p, DeviceId id) {
    const Track* owner = nullptr;
    if (const auto device = requireDevice(p, id, &owner); !device) return device.error();
    auto& devices = p.editTrack(owner->id)->devices;
    devices.erase(std::remove_if(devices.begin(), devices.end(), [&](const auto& d) { return d->id == id; }), devices.end());
    dropDanglingReferences(p);
    return {};
}

Result<void> moveDevice(Project& p, DeviceId id, const RoleOf& roleOf, TrackId target, int index) {
    assert(roleOf);
    const Track* owner = nullptr;
    const auto device = requireDevice(p, id, &owner);
    if (!device) return device.error();
    if (!target) target = owner->id;
    const auto track = requireTrack(p, target);
    if (!track) return track.error();
    if (const auto r = checkTakes(**track, roleOf(**device)); !r) return r;

    const int from = positionOf(*owner, id);
    if (target == owner->id && index > from) --index;       // the places behind move up when it is taken out
    Track& source = *p.editTrack(owner->id);
    Cow<Device> moved = source.devices[static_cast<std::size_t>(from)];
    source.devices.erase(source.devices.begin() + from);
    Track& t = *p.editTrack(target);
    insertInto(t, std::move(moved), roleOf, index);
    if (&t != &source) {
        for (const auto& l : source.automation)
            if (l->target.device == id) t.automation.push_back(l);
        for (auto& m : p.midiMap)
            if (m.target.device == id) m.track = target;
    }
    dropDanglingReferences(p);
    return {};
}

Result<DeviceId> duplicateDevice(Project& p, DeviceId id, const RoleOf& roleOf, TrackId target, int index) {
    assert(roleOf);
    const Track* owner = nullptr;
    const auto device = requireDevice(p, id, &owner);
    if (!device) return device.error();
    if (!target) target = owner->id;
    const auto track = requireTrack(p, target);
    if (!track) return track.error();
    const DeviceRole role = roleOf(**device);
    if (const auto r = checkTakes(**track, role); !r) return r.error();
    if (role == DeviceRole::instrument && target == owner->id) return makeError("not_possible", "A track has only one instrument, so \"" + (*device)->name + "\" cannot be duplicated on " + quoted(*owner) + ".", "Duplicate the whole track, or copy it to another track.");
    if (target == owner->id && index < 0) index = positionOf(*owner, id) + 1;

    Device copy = **device;
    copy.id = p.makeId<DeviceId>();
    const DeviceId result = copy.id;
    insertInto(*p.editTrack(target), std::move(copy), roleOf, index);
    dropDanglingReferences(p);
    return result;
}

void restoreChains(Project& p, const RoleOf& roleOf) {
    assert(roleOf);
    const auto restore = [&](Cow<Track>& ref) {
        std::vector<std::pair<DeviceRole, Cow<Device>>> chain;
        DeviceId newest;
        for (const auto& d : ref->devices) {
            chain.emplace_back(roleOf(*d), d);
            if (chain.back().first == DeviceRole::instrument && newest < d->id) newest = d->id;
        }
        chain.erase(std::remove_if(chain.begin(), chain.end(), [&](const auto& d) { return d.first == DeviceRole::instrument && d.second->id != newest; }), chain.end());
        const auto byRole = [](const auto& a, const auto& b) { return a.first < b.first; };
        if (chain.size() == ref->devices.size() && std::is_sorted(chain.begin(), chain.end(), byRole)) return;
        std::stable_sort(chain.begin(), chain.end(), byRole);
        auto& devices = ref.edit().devices;
        devices.clear();
        for (auto& d : chain) devices.push_back(std::move(d.second));
    };
    for (auto& t : p.tracks) restore(t);
    restore(p.master);
    dropDanglingReferences(p);
}

Result<void> setDeviceParams(Project& p, DeviceId id, const std::map<std::string, double>& values) {
    const auto device = requireDevice(p, id);
    if (!device) return device.error();
    for (const auto& [param, value] : values)
        if (param.empty() || !std::isfinite(value)) return makeError("invalid_params", param.empty() ? "A parameter without an id was given." : "The value of \"" + param + "\" must be a number.");
    Device& d = *p.editDevice(id);
    for (const auto& [param, value] : values) d.params[param] = d.isPlugin() ? std::clamp(value, 0.0, 1.0) : value;
    return {};
}

}  // namespace bitlody::edit
