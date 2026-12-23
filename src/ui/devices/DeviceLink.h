#pragma once
// The connection between a card of the device chain and "its" device. One per card; everything inside the card
// shares it: knobs, pictures, menus. It answers what a parameter is now, writes changes into the song, and
// keeps what the running processor tells.
//
// A value comes in four flavours:
//     value     what the song says; changes are made to this one
//     live      what is heard: automation counts as well
//     shown     follows `live` a little softer. Pictures are drawn with it, so that all of them glide
//     proposed  what it would be after accepting the pending proposal of an AI
//
//     Param cutoff = link.param("cutoff");
//     link.change({{cutoff, 800.0}});      // any number of times while the mouse moves
//     link.release();                      // the end of the gesture: all of it is one undo step
#include "api/MidiMapper.h"
#include "core/Model.h"
#include "devices/Device.h"
#include "ui/Anim.h"
#include "ui/UiContext.h"
#include "ui/controls/Control.h"

#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bitlody::ui {

class DeviceLink;

// One parameter of a built-in device. Cheap to copy and to keep; lives as long as the link.
class Param {
public:
    Param() = default;
    bool exists() const noexcept { return link_ != nullptr; }
    const ParamSpec& spec() const noexcept;
    ParamRef ref() const;
    int index() const noexcept { return index_; }

    double value() const noexcept;
    double live() const noexcept;
    double shown() const noexcept;
    float place() const noexcept;                       // `shown` on the scale of a knob, 0..1
    int choice() const noexcept { return static_cast<int>(std::lround(live())); }
    bool on() const noexcept { return live() >= 0.5; }
    bool isAutomated() const noexcept;
    std::optional<double> proposed() const;             // only when it differs from the value

    friend bool operator==(const Param& a, const Param& b) noexcept { return a.link_ == b.link_ && a.index_ == b.index_; }

private:
    friend class DeviceLink;
    Param(const DeviceLink* link, int index) noexcept : link_(link), index_(index) {}
    const DeviceLink* link_ = nullptr;
    int index_ = -1;
};

class DeviceLink {
public:
    DeviceLink(UiContext& context, TrackId owner, Cow<Device> device);
    DeviceLink(const DeviceLink&) = delete;
    DeviceLink& operator=(const DeviceLink&) = delete;

    UiContext& ui;
    const TrackId track;
    const DeviceId id;
    const DeviceSpec* const spec;                       // null for plug-ins and for types this version does not know

    // ---- What it is now
    const Device& device() const noexcept { return *device_; }
    const Json& state() const noexcept { return *device_->state; }
    Param param(std::string_view name) const noexcept;  // of this name; one that does not exist() when there is none
    const DeviceVisuals* visuals() const noexcept { return visuals_.get(); }
    float visual(int index) const noexcept { return visuals_ ? visuals_->values[static_cast<std::size_t>(index)].load(std::memory_order_relaxed) : 0.0f; }
    const Device* proposed() const;                     // null when no proposal changes it
    bool isActive() const noexcept { return active_; }  // sound comes out of it, so meters and pictures move
    Tint tint = &Theme::accent;                         // colour of knobs and pictures: the one of the track

    // Counts every change that knobs or pictures may want to react to. `shape` only counts what changes a curve.
    std::uint64_t revision() const noexcept { return revision_; }
    std::uint64_t shape() const noexcept { return shape_; }
    void touch() noexcept { ++revision_; ++shape_; }

    // ---- Changes to the song
    using Values = std::vector<std::pair<Param, double>>;
    void change(const Values& values, const std::string& label = {});      // part of a gesture
    void set(Param param, double value);                                   // a gesture of its own
    void changeState(const std::string& label, const std::function<void(Json&)>& fn);
    void setState(const std::string& label, const std::function<void(Json&)>& fn) { changeState(label, fn); release(); }
    void release();                                                        // ends the gesture

    // ---- For the card around it, once per frame and when the song has changed
    bool follow(const Cow<Device>& device);             // true when it is a new state of the device
    void tick(double dt);

private:
    friend class Param;
    struct Glide { double value = 0.0, live = 0.0; Spring shown{0.0f, 0.10f}; bool automated = false; };
    void read();
    void readLanes();
    std::string key() const { return "device:" + id.str(); }

    Cow<Device> device_;
    std::vector<Glide> glides_;                         // in the order of DeviceSpec::params
    std::vector<int> automated_;
    std::uint64_t lanesOf_ = 0;                         // the revision of the song that automated_ was made for
    std::shared_ptr<const DeviceVisuals> visuals_;
    std::uint64_t revision_ = 1, shape_ = 1;
    bool active_ = false, chinese_ = false, overrode_ = false;
    Connection learning_;
};

}  // namespace bitlody::ui
