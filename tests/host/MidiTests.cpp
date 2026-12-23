// MIDI bytes to events and back, and the hub that opens the keyboards.
#include "Support.h"

#include "host/MidiEvents.h"
#include "host/MidiHub.h"

#include <array>
#include <atomic>
#include <chrono>
#include <iterator>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <thread>

using namespace bitlody;
using namespace bitlody::testing;
using Catch::Approx;
using Type = Event::Type;

namespace {

std::vector<Event> decode(const std::vector<std::uint8_t>& bytes) {
    const auto d = host::decodeMidi(bytes.data(), static_cast<int>(bytes.size()));
    return {d.begin(), d.end()};
}

// "on 60", "off 60", "cc 64=0", "bend 8192", "pressure 5"; channels other than the first are added: "on 60 ch3"
std::vector<std::string> written(host::MidiWriter& writer) {
    std::vector<std::string> out;
    for (const auto item : writer.buffer()) {
        const auto m = item.getMessage();
        juce::String s;
        if (m.isNoteOn()) s << "on " << m.getNoteNumber();
        else if (m.isNoteOff()) s << "off " << m.getNoteNumber();
        else if (m.isController()) s << "cc " << m.getControllerNumber() << "=" << m.getControllerValue();
        else if (m.isPitchWheel()) s << "bend " << m.getPitchWheelValue();
        else if (m.isChannelPressure()) s << "pressure " << m.getChannelPressureValue();
        else s << "?";
        if (m.getChannel() != 1) s << " ch" << m.getChannel();
        out.push_back(fromJuce(s));
    }
    return out;
}

Event event(Type type, float value = 0.0f, int number = 0, int channel = 0) { return {type, static_cast<std::uint8_t>(number), static_cast<std::uint8_t>(channel), 0, value, 0}; }

using Lines = std::vector<std::string>;

}  // namespace

// --------------------------------------------------------------------------------------- bytes to events
TEST_CASE("MIDI messages become events") {
    SECTION("notes") {
        const auto on = decode({0x93, 64, 127});
        REQUIRE(on.size() == 1);
        CHECK(on[0].type == Type::noteOn);
        CHECK(on[0].pitch == 64);
        CHECK(on[0].channel == 3);
        CHECK(on[0].value == 1.0f);
        CHECK(on[0].noteId == 0);
        CHECK(decode({0x90, 0, 1}).at(0).value == Approx(1.0 / 127.0));
        CHECK(decode({0x90, 64, 0}).at(0).type == Type::noteOff);       // velocity 0
        const auto off = decode({0x8f, 127, 90}).at(0);
        CHECK(off.type == Type::noteOff);
        CHECK(off.pitch == 127);
        CHECK(off.channel == 15);
    }
    SECTION("controllers, wheel and pressure") {
        const auto cc = decode({0xb2, 74, 127}).at(0);
        CHECK(cc.type == Type::control);
        CHECK(cc.pitch == 74);
        CHECK(cc.channel == 2);
        CHECK(cc.value == 1.0f);
        CHECK(decode({0xe0, 0x00, 0x00}).at(0).value == -1.0f);
        CHECK(decode({0xe0, 0x00, 0x40}).at(0).value == 0.0f);
        CHECK(decode({0xe0, 0x7f, 0x7f}).at(0).value == 1.0f);
        CHECK(decode({0xe0, 0x00, 0x60}).at(0).value == Approx(0.5).margin(0.001));
        CHECK(decode({0xd0, 127}).at(0).type == Type::pressure);
        CHECK(decode({0xd0, 127}).at(0).value == 1.0f);
    }
    SECTION("messages about the whole channel") {
        CHECK(decode({0xb0, 119, 0}).at(0).type == Type::control);
        CHECK(decode({0xb0, 120, 0}).at(0).type == Type::allSoundOff);
        CHECK(decode({0xb0, 122, 0}).empty());                          // keyboard connected to its own sounds
        for (const std::uint8_t cc : {123, 124, 125, 126, 127}) CHECK(decode({0xb4, cc, 0}).at(0).type == Type::allNotesOff);
        CHECK(decode({0xb4, 123, 0}).at(0).channel == 4);

        const auto reset = decode({0xb0, 121, 0});
        REQUIRE(reset.size() == 5);
        for (const auto& e : reset) CHECK(e.value == (e.type == Type::control && e.pitch == 11 ? 1.0f : 0.0f));     // expression rests at the top
    }
    SECTION("the rest is ignored") {
        CHECK(decode({}).empty());
        CHECK(decode({0xf8}).empty());                      // clock
        CHECK(decode({0xfe}).empty());                      // active sensing
        CHECK(decode({0xf0, 1, 2, 3, 0xf7}).empty());       // sysex
        CHECK(decode({0xf2, 1, 2}).empty());                // song position
        CHECK(decode({0xa0, 60, 5}).empty());               // pressure of one key
        CHECK(decode({0xc0, 5}).empty());                   // program change
        CHECK(decode({0x90}).empty());                      // cut off
        CHECK(decode({0x90, 60}).empty());
        CHECK(decode({60, 100, 0}).empty());                // no status
    }
    SECTION("bytes that are not allowed inside of a message stay in range") {
        const auto e = decode({0x90, 0xff, 0xff}).at(0);
        CHECK(e.pitch == 127);
        CHECK(e.value == 1.0f);
    }
}

// --------------------------------------------------------------------------------------- events to bytes
TEST_CASE("events survive the way through MIDI") {
    host::MidiWriter writer;
    const Event in[] = {event(Type::noteOn, 100.0f / 127.0f, 60, 5), event(Type::control, 64.0f / 127.0f, 7, 5), event(Type::pitchBend, -1.0f, 0, 5), event(Type::pitchBend, 1.0f, 0, 5),
                        event(Type::pitchBend, 0.25f, 0, 5), event(Type::pressure, 0.5f, 0, 5), event(Type::noteOff, 0.0f, 60, 5)};
    int frame = 0;
    for (const auto& e : in) writer.add(e, frame += 10);
    std::vector<Event> out;
    std::vector<int> frames;
    for (const auto m : writer.buffer())
        for (const auto& e : host::decodeMidi(m.data, m.numBytes)) {
            out.push_back(e);
            frames.push_back(m.samplePosition);
        }
    REQUIRE(out.size() == std::size(in));
    CHECK(frames == std::vector<int>{10, 20, 30, 40, 50, 60, 70});
    for (std::size_t i = 0; i < out.size(); ++i) {
        CAPTURE(i);
        CHECK(out[i].type == in[i].type);
        CHECK(out[i].channel == 5);
        CHECK(out[i].pitch == in[i].pitch);
        CHECK(out[i].value == Approx(in[i].value).margin(0.005));
    }
}

TEST_CASE("values out of range are kept in range") {
    host::MidiWriter writer;
    writer.add(event(Type::noteOn, 0.0f, 60), 0);       // must not turn into a note-off
    writer.add(event(Type::noteOn, 9.0f, 61), 0);
    writer.add(event(Type::control, -3.0f, 7), 0);
    writer.add(event(Type::control, std::numeric_limits<float>::quiet_NaN(), 7), 0);
    writer.add(event(Type::pitchBend, 5.0f), 0);
    writer.add(event(Type::pitchBend, std::numeric_limits<float>::quiet_NaN()), 0);
    CHECK(written(writer) == Lines{"on 60", "on 61", "cc 7=0", "cc 7=0", "bend 16383", "bend 8192"});
    const auto first = *writer.buffer().begin();
    CHECK(first.getMessage().getVelocity() == 1);
}

TEST_CASE("a plug-in gets exactly one note-off per note-on") {
    host::MidiWriter writer;
    SECTION("struck again while held: released first, and the late note-off is dropped") {
        writer.add(noteOn(60, 1.0f, 0, 1), 0);
        writer.add(noteOn(60, 1.0f, 0, 2), 10);
        writer.add(noteOff(60, 0, 1), 20);
        CHECK(written(writer) == Lines{"on 60", "off 60", "on 60"});
        writer.clear();
        writer.add(noteOff(60, 0, 2), 0);
        writer.add(noteOff(60, 0, 2), 0);
        CHECK(written(writer) == Lines{"off 60"});
    }
    SECTION("live notes have no id and fit every note") {
        writer.add(noteOn(60, 1.0f, 0, 7), 0);
        writer.add(noteOff(60), 0);
        writer.add(noteOn(61, 1.0f), 0);
        writer.add(noteOff(61, 0, 8), 0);
        CHECK(written(writer) == Lines{"on 60", "off 60", "on 61", "off 61"});
    }
    SECTION("channels are independent") {
        writer.add(noteOn(60, 1.0f, 0, 1, 0), 0);
        writer.add(noteOn(60, 1.0f, 0, 2, 3), 0);
        writer.add(noteOff(60, 0, 1, 0), 0);
        CHECK(written(writer) == Lines{"on 60", "on 60 ch4", "off 60"});
    }
    SECTION("a note-off out of nowhere is not passed on") {
        writer.add(noteOff(60), 0);
        CHECK(written(writer).empty());
    }
}

TEST_CASE("ending all notes releases the keys one by one, because not every plug-in knows the short way") {
    host::MidiWriter writer;
    writer.add(noteOn(60, 1.0f, 0, 1), 0);
    writer.add(noteOn(72, 1.0f, 0, 2, 9), 0);
    writer.add(event(Type::pitchBend, 1.0f), 0);
    writer.clear();
    writer.add(event(Type::allNotesOff), 5);
    CHECK(written(writer) == Lines{"off 60", "cc 64=0", "cc 123=0", "off 72 ch10", "cc 64=0 ch10", "cc 123=0 ch10"});
    writer.clear();
    writer.endNotes(0, false);                  // nothing is left to be ended
    CHECK(written(writer).empty());
    writer.endNotes(0, true);                   // but the wheel is still up
    CHECK(written(writer) == Lines{"cc 64=0", "cc 123=0", "cc 120=0", "cc 121=0", "bend 8192", "cc 64=0 ch10", "cc 123=0 ch10", "cc 120=0 ch10", "cc 121=0 ch10", "bend 8192 ch10"});
    writer.clear();
    writer.endNotes(0, true);
    CHECK(written(writer).empty());
}

TEST_CASE("the worst block fits into the MIDI buffer and leaves no note hanging") {
    host::MidiWriter writer;
    std::uint32_t id = 1;
    std::set<int> sounding;
    const auto listen = [&] {
        for (const auto m : writer.buffer())
            for (const auto& e : host::decodeMidi(m.data, m.numBytes)) {
                const int key = e.channel * 128 + e.pitch;
                if (e.type == Type::noteOn) sounding.insert(key);
                else if (e.type == Type::noteOff) sounding.erase(key);
            }
    };
    // Every key of every channel is down ...
    for (int key = 0; key < 16 * 128; ++key) {
        if (key % EventBuffer::kCapacity == 0) writer.clear();
        writer.add(noteOn(key % 128, 1.0f, 0, id++, key / 128), 0);
        if (key % EventBuffer::kCapacity == EventBuffer::kCapacity - 1) listen();
    }
    REQUIRE(sounding.size() == 16 * 128);
    // ... and then the block alternates between single notes and silence.
    {
        const NoHeapScope guard;
        writer.clear();
        writer.endNotes(0, true);
        for (int i = 0; i < EventBuffer::kCapacity; ++i) {
            if (i % 2 == 0) writer.add(noteOn(i % 128, 1.0f, 0, id++, i % 16), 0);
            else writer.add(event(Type::allSoundOff), 0);
        }
        CHECK(guard.count() == 0);
    }
    listen();
    CHECK(sounding.empty());
}

// ------------------------------------------------------------------------------------------------- hub
namespace {

struct Listener {
    std::mutex mutex;
    std::vector<LiveMidi> heard;
    std::size_t count() { const std::lock_guard lock(mutex); return heard.size(); }
    std::vector<LiveMidi> take() { const std::lock_guard lock(mutex); return std::exchange(heard, {}); }
    std::function<void(const LiveMidi&)> sink() {
        return [this](const LiveMidi& m) { const std::lock_guard lock(mutex); heard.push_back(m); };
    }
};

// A keyboard without hardware. Windows has no such thing in the interface JUCE uses there.
struct VirtualKeyboard {
    const std::string name = "Bitlody Test " + fromJuce(juce::Uuid().toString().substring(0, 8));
    std::unique_ptr<juce::MidiOutput> port;
    // The whole computer sees it. Tests that run at the same time would hear each other, so they take turns.
   #if JUCE_WINDOWS
    juce::InterProcessLock turn{"bitlody-test-midi"};
   #else
    juce::InterProcessLock turn{juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("bitlody-test-midi.lock").getFullPathName()};
   #endif

    VirtualKeyboard() { turn.enter(60000); }
    ~VirtualKeyboard() { unplug(); }
    // Another socket: another identifier, as with USB on Windows.
    bool plugIn(int socket = 1) {
        // JUCE takes a part of the identifier from its random numbers when the program has no bundle, as here.
        // The first use of MIDI draws some, too.
        juce::MidiInput::getAvailableDevices();
        juce::Random::getSystemRandom().setSeed(socket);
        port = juce::MidiOutput::createNewDevice(toJuce(name));
        return port != nullptr;
    }
    // Returns when the system has noticed.
    void unplug() {
        if (!port) return;
        port.reset();
        pumpUntil([&] {
            const auto all = juce::MidiInput::getAvailableDevices();
            return std::none_of(all.begin(), all.end(), [&](const auto& d) { return fromJuce(d.name) == name; });
        }, 5000);
    }
    void send(const juce::MidiMessage& m) { port->sendMessageNow(m); }
    std::optional<MidiInputInfo> in(const MidiHub& hub) const {
        for (const auto& i : hub.inputs())
            if (i.name == name) return i;
        return std::nullopt;
    }
};

}  // namespace

TEST_CASE("injected notes reach the engine and light up the keys") {
    MidiHub hub;
    Listener listener;
    hub.setSink(listener.sink());
    const auto before = hub.activity();
    const double start = juce::Time::getMillisecondCounterHiRes() * 0.001;
    auto on = noteOn(60, 0.5f);
    on.frame = 99;
    hub.inject(on);
    hub.inject(noteOn(60, 0.5f, 0, 0, 1));              // the same key on another channel
    CHECK(hub.isKeyDown(60));
    CHECK_FALSE(hub.isKeyDown(61));
    hub.inject(noteOff(60));
    CHECK(hub.isKeyDown(60));
    hub.inject(noteOff(60));                            // twice
    CHECK(hub.isKeyDown(60));
    hub.inject(noteOff(60, 0, 0, 1));
    CHECK_FALSE(hub.isKeyDown(60));
    CHECK_FALSE(hub.isKeyDown(-1));
    CHECK_FALSE(hub.isKeyDown(128));
    CHECK(hub.activity() == before + 5);

    const auto heard = listener.take();
    REQUIRE(heard.size() == 5);
    CHECK(heard[0].event.pitch == 60);
    CHECK(heard[0].event.value == 0.5f);
    CHECK(heard[0].event.frame == 0);
    CHECK(heard[0].device == -1);
    CHECK(heard[0].time >= start);
    CHECK(heard[0].time <= juce::Time::getMillisecondCounterHiRes() * 0.001);

    hub.inject(noteOn(10, 1.0f));
    hub.inject(noteOn(20, 1.0f));
    hub.inject(event(Type::allNotesOff));
    CHECK_FALSE(hub.isKeyDown(10));
    CHECK_FALSE(hub.isKeyDown(20));

    hub.setSink(nullptr);
    hub.inject(noteOn(60, 1.0f));
    CHECK(hub.isKeyDown(60));
    CHECK(listener.count() == 3);
}

TEST_CASE("the controller that moved last is remembered for MIDI learn") {
    MidiHub hub;
    CHECK_FALSE(hub.takeLastController().has_value());
    hub.inject(event(Type::control, 0.25f, 74, 2));
    hub.inject(event(Type::control, 0.75f, 7, 15));
    hub.inject(noteOn(60, 1.0f));
    const auto c = hub.takeLastController();
    REQUIRE(c.has_value());
    CHECK(c->device == -1);
    CHECK(c->channel == 15);
    CHECK(c->number == 7);
    CHECK(c->value == 0.75f);
    CHECK_FALSE(hub.takeLastController().has_value());
    hub.inject(event(Type::control, 0.0f, 0, 0));       // everything zero is a message, too
    CHECK(hub.takeLastController().has_value());
}

TEST_CASE("a controller that drives a parameter does not reach the instrument as well") {
    MidiHub hub;
    Listener listener;
    hub.setSink(listener.sink());
    std::vector<int> seen;
    hub.setControllerFilter([&](const MidiHub::Controller& c) {
        seen.push_back(c.device * 10000 + c.channel * 1000 + c.number);
        return c.number == 74;
    });
    hub.inject(event(Type::control, 0.5f, 74, 1));
    hub.inject(event(Type::control, 0.5f, 7, 1));
    hub.inject(noteOn(60, 1.0f));
    CHECK(seen == std::vector<int>{-10000 + 1074, -10000 + 1007});
    const auto heard = listener.take();
    REQUIRE(heard.size() == 2);
    CHECK(heard[0].event.pitch == 7);
    CHECK(heard[1].event.type == Type::noteOn);
    hub.inject(event(Type::control, 0.75f, 74, 1));
    CHECK(hub.takeLastController()->number == 74);      // MIDI learn sees it in any case

    // Whoever takes the filter away may die right after.
    std::atomic<bool> inside{false}, finished{false};
    hub.setControllerFilter([&](const MidiHub::Controller&) {
        inside = true;
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        finished = true;
        return true;
    });
    std::thread player([&] { hub.inject(event(Type::control, 1.0f, 74)); });
    while (!inside) std::this_thread::yield();
    hub.setControllerFilter({});
    CHECK(finished);
    player.join();
    listener.take();
    hub.inject(event(Type::control, 1.0f, 74));
    CHECK(listener.count() == 1);
}

TEST_CASE("messages of several sources arrive one at a time") {
    MidiHub hub;
    std::atomic<bool> busy{false}, overlapped{false};
    int heard = 0;                                      // on purpose not atomic
    hub.setSink([&](const LiveMidi&) {
        if (busy.exchange(true)) overlapped = true;
        ++heard;
        busy = false;
    });
    std::vector<std::thread> threads;
    for (int t = 0; t < 4; ++t)
        threads.emplace_back([&hub, t] { for (int i = 0; i < 5000; ++i) hub.inject(i % 2 == 0 ? noteOn(60 + t, 1.0f) : noteOff(60 + t)); });
    for (auto& t : threads) t.join();
    CHECK_FALSE(overlapped);
    CHECK(heard == 20000);
    for (int t = 0; t < 4; ++t) CHECK_FALSE(hub.isKeyDown(60 + t));
}

TEST_CASE("keyboards are opened when they appear and let go of their notes when they vanish") {
    Listener listener;
    MidiHub hub;
    hub.setSink(listener.sink());
    int changes = 0;
    const auto connection = hub.devicesChanged.connect([&] {
        CHECK(juce::MessageManager::existsAndIsCurrentThread());
        ++changes;
    });
    VirtualKeyboard keyboard;
    if (!keyboard.plugIn()) SKIP("this system has no virtual MIDI devices");

    REQUIRE(pumpUntil([&] { return keyboard.in(hub).has_value(); }));
    CHECK(changes >= 1);
    CHECK(keyboard.in(hub)->enabled);
    CHECK(keyboard.in(hub)->connected);
    const auto id = keyboard.in(hub)->id;
    const auto wait = [&](std::size_t n) { return pumpUntil([&] { return listener.count() >= n; }); };
    listener.take();        // other devices of this computer are none of our business

    const double before = juce::Time::getMillisecondCounterHiRes() * 0.001;
    keyboard.send(juce::MidiMessage::noteOn(2, 64, static_cast<juce::uint8>(100)));
    keyboard.send(juce::MidiMessage::midiClock());
    keyboard.send(juce::MidiMessage::noteOn(2, 64, static_cast<juce::uint8>(0)));
    keyboard.send(juce::MidiMessage::controllerEvent(1, 74, 127));
    keyboard.send(juce::MidiMessage::pitchWheel(1, 0));
    REQUIRE(wait(4));
    auto heard = listener.take();
    REQUIRE(heard.size() == 4);
    CHECK(heard[0].event.type == Type::noteOn);
    CHECK(heard[0].event.pitch == 64);
    CHECK(heard[0].event.channel == 1);
    CHECK(heard[0].event.value == Approx(100.0 / 127.0));
    CHECK(heard[0].time >= before - 0.01);
    CHECK(heard[0].time <= juce::Time::getMillisecondCounterHiRes() * 0.001);
    REQUIRE(heard[0].device >= 0);
    CHECK(hub.inputs().at(static_cast<std::size_t>(heard[0].device)).id == id);
    CHECK(heard[1].event.type == Type::noteOff);
    CHECK(heard[2].event.type == Type::control);
    CHECK(heard[3].event.value == -1.0f);
    const auto learned = hub.takeLastController();
    REQUIRE(learned.has_value());
    CHECK(learned->device == heard[0].device);
    CHECK(learned->number == 74);

    SECTION("switched off by the user") {
        keyboard.send(juce::MidiMessage::noteOn(1, 60, 1.0f));
        REQUIRE(wait(1));
        changes = 0;
        hub.setEnabled(id, false);
        CHECK(changes == 1);
        CHECK_FALSE(keyboard.in(hub)->enabled);
        CHECK_FALSE(hub.isKeyDown(60));
        REQUIRE(listener.count() == 2);                 // the key was released
        CHECK(listener.take()[1].event.type == Type::noteOff);
        keyboard.send(juce::MidiMessage::noteOn(1, 60, 1.0f));
        pump(100);
        CHECK(listener.count() == 0);
        hub.setEnabled(id, false);                      // no news
        CHECK(changes == 1);
        hub.setEnabled(id, true);
        keyboard.send(juce::MidiMessage::noteOn(1, 62, 1.0f));
        REQUIRE(wait(1));
        CHECK(listener.take()[0].event.pitch == 62);
    }
    SECTION("unplugged while keys and pedal are down, and plugged in again") {
        keyboard.send(juce::MidiMessage::noteOn(1, 60, 1.0f));
        keyboard.send(juce::MidiMessage::noteOn(3, 67, 1.0f));
        keyboard.send(juce::MidiMessage::controllerEvent(3, 64, 127));
        REQUIRE(wait(3));
        listener.take();
        keyboard.unplug();
        REQUIRE(pumpUntil([&] { return !keyboard.in(hub)->connected; }));
        heard = listener.take();
        REQUIRE(heard.size() == 3);
        CHECK(heard[0].event.type == Type::noteOff);
        CHECK(heard[0].event.pitch == 60);
        CHECK(heard[1].event.pitch == 67);
        CHECK(heard[1].event.channel == 2);
        CHECK(heard[2].event.type == Type::control);
        CHECK(heard[2].event.pitch == 64);
        CHECK(heard[2].event.value == 0.0f);
        CHECK_FALSE(hub.isKeyDown(60));

        const auto count = hub.inputs().size();
        const int socket = GENERATE(1, 99);             // the same or another one
        REQUIRE(keyboard.plugIn(socket));
        REQUIRE(pumpUntil([&] { return keyboard.in(hub)->connected; }));
        CHECK((keyboard.in(hub)->id == id) == (socket == 1));
        CHECK(hub.inputs().size() == count);            // the same place in the list
        keyboard.send(juce::MidiMessage::noteOn(1, 61, 1.0f));
        REQUIRE(wait(1));
        CHECK(listener.take()[0].event.pitch == 61);
    }
    SECTION("the hub goes away while somebody is playing") {
        for (int round = 0; round < 5; ++round) {
            Listener other;
            auto second = std::make_unique<MidiHub>();
            second->setSink(other.sink());
            REQUIRE(keyboard.in(*second).has_value());
            std::atomic<bool> stop{false};
            std::thread player([&] {
                while (!stop) {
                    keyboard.send(juce::MidiMessage::noteOn(1, 60, 1.0f));
                    keyboard.send(juce::MidiMessage::noteOff(1, 60));
                }
            });
            REQUIRE(pumpUntil([&] { return other.count() > 0; }));
            second.reset();
            const auto last = other.count();
            pump(20);
            CHECK(other.count() == last);               // nobody calls into what is gone
            stop = true;
            player.join();
        }
    }
}

TEST_CASE("a keyboard that was switched off stays off when it is plugged in") {
    VirtualKeyboard keyboard;
    if (!keyboard.plugIn()) SKIP("this system has no virtual MIDI devices");
    std::string id;
    {
        const MidiHub hub;
        REQUIRE(pumpUntil([&] { return keyboard.in(hub).has_value(); }));
        id = keyboard.in(hub)->id;
    }
    keyboard.unplug();
    // The next start of the app: the settings are applied before the keyboard is there.
    Listener listener;
    MidiHub hub;
    hub.setEnabled(id, false);
    CHECK_FALSE(keyboard.in(hub).has_value());
    hub.setSink(listener.sink());
    REQUIRE(keyboard.plugIn());
    REQUIRE(pumpUntil([&] { return keyboard.in(hub).has_value(); }));
    CHECK(keyboard.in(hub)->id == id);
    CHECK_FALSE(keyboard.in(hub)->enabled);
    keyboard.send(juce::MidiMessage::noteOn(1, 60, 1.0f));
    pump(100);
    CHECK_FALSE(hub.isKeyDown(60));

    // Settings pages show whether it is there, even while it is off.
    int changes = 0;
    const auto connection = hub.devicesChanged.connect([&] { ++changes; });
    keyboard.unplug();
    CHECK(pumpUntil([&] { return changes == 1; }));
    CHECK_FALSE(keyboard.in(hub)->connected);
    hub.setEnabled(id, true);
    CHECK(changes == 2);
    CHECK(keyboard.in(hub)->enabled);
    hub.setEnabled("nobody", false);
    CHECK(changes == 2);
}
