#pragma once
// Internal to src/api/commands: what the command files share, and one registration function per file.
// All.cpp calls them; everybody else uses registerSongCommands() from api/Session.h.
#include "api/Command.h"
#include "api/commands/support/Clipboard.h"
#include "api/commands/support/Listening.h"
#include "api/commands/support/Samples.h"
#include "api/commands/support/Sounds.h"
#include "api/commands/support/Worker.h"
#include "gfx/Canvas.h"

#include <cstdint>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace bitlody::cmd {

// What commands remember between calls. One per registry, so one per session; the commands own it together.
class Memory {
public:
    PresetStore& presets(Session& session) {
        if (!presets_) {
            const auto& dir = session.options().settingsDir;
            presets_ = std::make_unique<PresetStore>(dir == juce::File() ? juce::File() : dir.getChildFile("Presets"));
        }
        return *presets_;
    }
    SampleIndex& samples() noexcept { return samples_; }        // for background threads
    Worker& worker() noexcept { return worker_; }
    // Fonts and what else pictures are drawn with. Takes a moment the first time; not shared with the window.
    gfx::Resources& drawing() {
        if (!drawing_) drawing_ = std::make_unique<gfx::Resources>();
        return *drawing_;
    }

    // What "analyze" measured before, so that the next answer can say what has changed since.
    struct Heard {
        HearingPtr hearing;
        std::uint64_t revision = 0;
        bool proposal = false;
        bool whole = false;                                     // the whole song, however long it was
    };
    std::vector<Heard>& heard(Session& session) {
        watch(session);
        return heard_;
    }
    Clipboard& clipboard(Session& session) {
        watch(session);
        return clipboard_;
    }

    std::set<std::string> exported;                             // files written by the export commands, which may be replaced without asking

private:
    void watch(Session& session) {
        if (songWatch_) return;
        songWatch_ = std::make_unique<Connection>(session.document().changed.connect([this](const DocumentChange& c) {
            if (c.kind != DocumentChange::Kind::load) return;
            heard_.clear();                                     // another song
            clipboard_.leaveSong();
        }));
    }

    std::unique_ptr<PresetStore> presets_;
    std::unique_ptr<gfx::Resources> drawing_;
    std::vector<Heard> heard_;
    Clipboard clipboard_;
    std::unique_ptr<Connection> songWatch_;
    SampleIndex samples_;
    Worker worker_;                                             // goes first: its jobs use what is above
};
using MemoryPtr = std::shared_ptr<Memory>;

// Palette colours by number or name ("blue").
Result<int> readColor(const Json& value, const std::string& name);

void addOverviewCommands(CommandRegistry&, const MemoryPtr&);       // song_read
void addNoteCommands(CommandRegistry&, const MemoryPtr&);           // notes_read, notes_write
void addNoteEditCommands(CommandRegistry&, const MemoryPtr&);       // notes_transform and the commands for single notes
void addGenerateCommands(CommandRegistry&, const MemoryPtr&);       // generate: chords, bass, drums, variations
void addTrackCommands(CommandRegistry&, const MemoryPtr&);          // track_edit and the commands for single tracks
void addClipCommands(CommandRegistry&, const MemoryPtr&);           // clip_edit and the commands for single clips
void addDeviceCommands(CommandRegistry&, const MemoryPtr&);         // device_edit, single devices, presets
void addSongCommands(CommandRegistry&, const MemoryPtr&);           // song_edit: tempo, meter, key, sections, time
void addAutomationCommands(CommandRegistry&, const MemoryPtr&);     // automation_write and automation lanes
void addLibraryCommands(CommandRegistry&, const MemoryPtr&);        // library_search, device_info, sample folders
void addSystemCommands(CommandRegistry&, const MemoryPtr&);         // plug-in scan, MIDI inputs, audio device
void addMidiMapCommands(CommandRegistry&, const MemoryPtr&);        // knobs of MIDI controllers that drive parameters
void addTransportCommands(CommandRegistry&, const MemoryPtr&);      // transport, loop, metronome
void addLookCommands(CommandRegistry&, const MemoryPtr&);           // look: pictures of the song
void addAnalyzeCommands(CommandRegistry&, const MemoryPtr&);        // analyze: how it sounds, in numbers
void addExportCommands(CommandRegistry&, const MemoryPtr&);         // export_audio, render_preview
void addFreezeCommands(CommandRegistry& registry, const MemoryPtr& memory);
void addMediaCommands(CommandRegistry&, const MemoryPtr&);          // media_import, midi_import, midi_export
void addClipboardCommands(CommandRegistry&, const MemoryPtr&);      // copy, cut, paste and the like for what is selected

}  // namespace bitlody::cmd
