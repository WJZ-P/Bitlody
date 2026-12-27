#include "ui/browser/Listener.h"

#include "api/ErrorText.h"
#include "devices/analog/SoundFont.h"
#include "engine/Engine.h"
#include "host/InstrumentFile.h"
#include "ui/browser/Format.h"

#include <exception>
#include <string>
#include <utility>

namespace bitlody::ui::browser {

Tick Listener::here() const { return static_cast<Tick>(ui_.engine().transport().tick); }

void Listener::toggle(const Entry& e) {
    if (!Shelves::canListen(e.kind)) return;
    const std::string key = e.key();
    if (audition_.isBusyWith(key)) audition_.stop();
    else if (e.kind == Entry::Kind::file || e.kind == Entry::Kind::media) playFile(key, e);
    else if (e.kind == Entry::Kind::clip) playClip(key, e);
    else playSound(key, e);
}

void Listener::playFile(const std::string& key, const Entry& e) {
    const juce::File file = fileOf(ui_, e);
    if (!file.existsAsFile()) {
        audition_.fail(key, ui_.tr("The file is not there any more.", "文件已经不在了。"));
        return;
    }
    if (e.instrumentFile()) {
        const auto choice = shelves_.instrument(e);
        Catalogue::Sound sound;
        sound.name = fromJuce(file.getFileNameWithoutExtension());
        if (file.hasFileExtension("sf2")) {
            sound.type = "soundfont";
            sound.device = makeDevice(*findDeviceSpec("soundfont"));
        } else if (choice.preset && choice.plugin) {
            sound.device = choice.preset->device;
            sound.device.plugin = choice.plugin->ref;
        } else if (choice.state == InstrumentChoice::State::verify && choice.plugin) {
            sound.device.type = "plugin";
            sound.device.plugin = choice.plugin->ref;
        } else {
            audition_.fail(key, choice.hint);
            return;
        }
        // Keep the audition in its own project. A VST3 preset is prepared in the same disposable
        // helper as instrument_load and never touches the live plug-in.
        auto phrase = phraseFor(sound, ui_.project(), here(), ui_.chinese);
        const auto& options = ui_.session.options();
        audition_.playPhrase(key, [phrase = std::move(phrase), file, program = options.scannerProgram, settings = options.settingsDir]() mutable -> Result<Phrase> {
            if (phrase.project.tracks.empty() || phrase.project.tracks.front()->devices.empty()) return makeError("not_ready", "No preview instrument.");
            auto& device = phrase.project.tracks.front().edit().devices.front().edit();
            if (file.hasFileExtension("sf2")) {
                const auto path = fromJuce(file.getFullPathName());
                const auto presets = listSoundFontPresets(path);
                if (!presets) return presets.error();
                if (presets->empty()) return makeError("invalid_file", "This SoundFont contains no programs.");
                device.state.edit() = {{"file", path}, {"bank", presets->front().bank}, {"program", presets->front().program}};
            } else if (file.hasFileExtension("vstpreset")) {
                try {
                    auto state = host::loadVst3Preset(device.plugin, file, program, settings);
                    if (!state) return state.error();
                    device.pluginState = std::move(*state);
                } catch (const std::exception& ex) {
                    return makeError("load_failed", ex.what());
                }
            }
            return std::move(phrase);
        }, {});
        return;
    }
    if (e.kind == Entry::Kind::media) {
        const auto id = MediaId::parse(e.id);
        const Media* m = id ? ui_.project().findMedia(*id) : nullptr;
        audition_.playFile(key, file, m != nullptr ? m->seconds() : 0.0);
        return;
    }
    const auto* facts = shelves_.samples.facts(e.id);
    if (facts != nullptr && facts->broken) {
        audition_.fail(key, ui_.tr("This file cannot be read.", "这个文件读不了，可能已损坏。"));
        return;
    }
    if (isMidiFile(e.id)) {
        audition_.playPhrase(key, [file, chinese = ui_.chinese] { return phraseOfMidiFile(file, chinese); }, std::to_string(file.getLastModificationTime().toMilliseconds()));
        return;
    }
    if (facts == nullptr || !inTempo || facts->bpm <= 0.0) {
        audition_.playFile(key, file, facts != nullptr ? facts->seconds : 0.0);
        return;
    }
    Phrase loop = loopInTempo(file, *facts, ui_.project(), here());
    const std::string context = "tempo " + fixed(loop.project.tempo.front().bpm, 3);
    audition_.playPhrase(key, std::move(loop), context);
}

void Listener::playClip(const std::string& key, const Entry& e) {
    const auto id = ClipId::parse(e.id);
    auto phrase = id ? phraseOfClip(ui_.project(), *id, ui_.chinese) : Result<Phrase>(makeError("not_found", {}));
    if (phrase) audition_.playPhrase(key, std::move(*phrase), "song " + std::to_string(ui_.doc().revision()));
    else audition_.fail(key, errorText(phrase.error(), ui_.chinese));
}

void Listener::playSound(const std::string& key, const Entry& e) {
    if (const auto problem = shelves_.presetProblem(e); !problem.empty()) return audition_.fail(key, problem);
    const auto sound = shelves_.catalogue.soundOf(e);
    if (!sound) return;
    const Project& song = ui_.project();
    Phrase phrase = phraseFor(*sound, song, here(), ui_.chinese);
    // Presets of the user can be saved again under the same name, and a plug-in may sound different every time.
    const bool keeps = !sound->device.isPlugin() && !shelves_.catalogue.isUserPreset(e);
    const std::string context = keeps ? fixed(phrase.project.tempo.front().bpm, 2) + " " + std::to_string(song.key.root) + " " + song.key.scale : std::string();
    audition_.playPhrase(key, std::move(phrase), context);
}

}  // namespace bitlody::ui::browser
