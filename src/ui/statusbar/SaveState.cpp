#include "ui/statusbar/SaveState.h"

#include "engine/Engine.h"
#include "ui/View.h"

#include <algorithm>
#include <string>
#include <utility>

namespace bitlody::ui::statusbar {

namespace {

constexpr int kLookEvery = 3000;                    // milliseconds; the autosave writes every 20 seconds at most
constexpr juce::int64 kTail = 8192;                 // what the autosave adds about the song is at the end of the file

// Several programs can be running and all keep their copies in the same folder.
bool belongsTo(const juce::File& copy, const std::string& media) {
    juce::FileInputStream in(copy);
    if (!in.openedOk()) return false;
    in.setPosition(std::max<juce::int64>(0, in.getTotalLength() - kTail));
    juce::MemoryBlock end;
    in.readIntoMemoryBlock(end, static_cast<int>(kTail));
    const std::string text(static_cast<const char*>(end.getData()), end.getSize());
    const auto about = text.rfind("\"autosave\"");
    return about != std::string::npos && text.find(Json(media).dump(), about) != std::string::npos;
}

}  // namespace

std::optional<juce::Time> findCopy(const juce::File& folder, juce::Time since, const std::string& media) {
    std::optional<juce::Time> newest;
    for (const auto& f : folder.findChildFiles(juce::File::findFiles, false, "autosave-*.bitlody")) {
        const auto time = f.getLastModificationTime();
        if (time >= since && (!newest || time > *newest) && belongsTo(f, media)) newest = time;
    }
    return newest;
}

SaveState::SaveState(UiContext& context) : ui_(context) {
    connections_.push_back(ui_.doc().changed.connect([this](const DocumentChange& change) {
        if (change.kind == DocumentChange::Kind::load) {
            ++song_;
            keptAt_ = {};
        }
        changedAt_ = juce::Time::getCurrentTime();
        changed();
    }));
    connections_.push_back(ui_.session.songFileChanged.connect([this] { changed(); }));
}

SaveState::State SaveState::state() const {
    if (!ui_.doc().isModified()) return ui_.session.songFile() == juce::File() ? State::fresh : State::saved;
    return keptAt_ != juce::Time() && keptAt_ >= changedAt_ ? State::kept : State::changed;
}

void SaveState::poll() {
    const auto& settings = ui_.session.options().settingsDir;
    const auto now = juce::Time::getCurrentTime();
    if (looking_ || settings == juce::File() || state() != State::changed || (now - lookedAt_).inMilliseconds() < kLookEvery) return;
    looking_ = true;
    lookedAt_ = now;
    const auto found = std::make_shared<std::optional<juce::Time>>();
    ui_.inBackground([found, folder = settings.getChildFile("Autosave"), since = changedAt_, media = fromJuce(ui_.engine().media().folder().getFullPathName())] { *found = findCopy(folder, since, media); },
                     [this, found, song = song_, alive = std::weak_ptr<int>(alive_)] {
                         if (alive.expired()) return;
                         looking_ = false;
                         if (!*found || song != song_) return;
                         keptAt_ = **found;
                         changed();
                     });
}

}  // namespace bitlody::ui::statusbar
