#include "app/Autosave.h"

#include "api/Recovery.h"

namespace bitlody {

Autosave::Autosave(Session& session)
    : session_(session), window_("autosave-" + juce::Uuid().toDashedString()), lock_(recovery::lockName(window_)) {
    if (session.options().settingsDir == juce::File() || !lock_.enter(0)) return;
    recovery::markActive(window_, true);
    changed_ = session.document().changed.connect([this](const DocumentChange& change) {
        if (change.kind == DocumentChange::Kind::load)
            writer_.add([this] { recovery::clear(session_.options().settingsDir, window_); savedRevision_ = 0; });
    });
    startTimer(20000);
}

Autosave::~Autosave() {
    stopTimer();
    writer_.wait();
    recovery::clear(session_.options().settingsDir, window_);
    recovery::markActive(window_, false);
}

void Autosave::timerCallback() {
    if (++ticks_ % 180 == 0) session_.engine().media().keepWorkingFolder();
    auto& doc = session_.document();
    if (writer_.busy() || doc.inGroup() || juce::ModifierKeys::currentModifiers.isAnyMouseButtonDown()) return;
    session_.engine().capturePluginStates();
    if (!doc.isModified()) {
        if (savedRevision_.exchange(0) != 0) writer_.add([this] { recovery::clear(session_.options().settingsDir, window_); });
        return;
    }
    if (doc.revision() == savedRevision_) return;
    writer_.add([this, revision = doc.revision(), project = doc.snapshot(), settings = session_.options().settingsDir,
                 song = session_.songFile(), media = session_.engine().media().folder()] {
        if (recovery::write(settings, window_, revision, *project, song, media)) savedRevision_ = revision;
    });
}

}  // namespace bitlody
