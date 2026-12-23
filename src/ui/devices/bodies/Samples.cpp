#include "ui/devices/bodies/Samples.h"

#include "engine/Engine.h"

#include <utility>

namespace bitlody::ui {

StateKnob::StateKnob(DeviceLink& link, ParamSpec spec, std::function<double()> read, std::function<void(Json&, double)> write) : Knob(link.ui, std::move(spec)), link_(link), read_(std::move(read)) {
    radius = 14.0f;
    tint = link.tint;
    onChange = [this, write = std::move(write)](double v) { link_.changeState(ui.tr(this->spec().name, this->spec().nameZh), [&](Json& state) { write(state, v); }); };
    onEnd = [this] { link_.release(); };
}

void StateKnob::tick(double dt) {
    if (std::exchange(seen_, link_.revision()) != link_.revision()) {
        tint = link_.tint;
        setValue(read_());
    }
    Knob::tick(dt);
}

void StateKnob::mouseWheelMove(const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel) {
    if (e.mods.isAltDown()) Knob::mouseWheelMove(e, wheel);
    else View::mouseWheelMove(e, wheel);
}

const Media* sampleMedia(const Project& song, const std::string& sample) {
    const auto id = MediaId::parse(sample);
    return id ? song.findMedia(*id) : nullptr;
}

std::string sampleName(const Project& song, const std::string& sample) {
    if (sample.empty()) return {};
    if (const Media* m = sampleMedia(song, sample)) return m->name.empty() ? fromJuce(juce::File::createFileWithoutCheckingPath(toJuce(m->file)).getFileNameWithoutExtension()) : m->name;
    return juce::File::isAbsolutePath(toJuce(sample)) ? fromJuce(juce::File(toJuce(sample)).getFileNameWithoutExtension()) : sample;
}

WaveformPeaksPtr samplePeaks(UiContext& ui, const std::string& sample) {
    if (const Media* m = sampleMedia(ui.project(), sample)) return ui.engine().media().peaks(*m);
    return juce::File::isAbsolutePath(toJuce(sample)) ? ui.engine().media().peaksForFile(juce::File(toJuce(sample))) : nullptr;
}

std::vector<std::string> droppedFiles(const DragItem& item) {
    std::vector<std::string> paths;
    if (item.kind != "file" || !item.data.is_object()) return paths;
    if (const auto list = item.data.find("paths"); list != item.data.end() && list->is_array())
        for (const auto& p : *list)
            if (p.is_string()) paths.push_back(p.get<std::string>());
    if (paths.empty() && item.data.contains("path") && item.data["path"].is_string()) paths.push_back(item.data["path"].get<std::string>());
    return paths;
}

std::string droppedAudio(const DragItem& item) {
    if (item.kind == "media" && item.data.is_object() && item.data.contains("media") && item.data["media"].is_string()) return item.data["media"].get<std::string>();
    const auto files = droppedFiles(item);
    if (files.empty()) return {};
    const juce::File file(toJuce(files.front()));
    return juce::WildcardFileFilter(MediaPool::supportedPatterns(), {}, {}).isFileSuitable(file) ? files.front() : std::string();
}

FileQuestion chooseFile(UiContext& ui, const std::string& title, const juce::String& patterns, std::function<void(std::string)> done) {
    // The place of the last file, as people keep their samples together.
    const std::string last = ui.session.settings().get<std::string>("devices.sample_folder", "");
    const juce::File start = last.empty() ? juce::File::getSpecialLocation(juce::File::userMusicDirectory) : juce::File(toJuce(last));
    auto chooser = std::make_unique<juce::FileChooser>(toJuce(ui.shown(title)), start, patterns);
    UiContext* context = &ui;
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles, [context, done = std::move(done)](const juce::FileChooser& answer) {
        const juce::File file = answer.getResult();
        if (file == juce::File()) return;
        context->session.settings().set("devices.sample_folder", fromJuce(file.getParentDirectory().getFullPathName()));
        done(fromJuce(file.getFullPathName()));
    });
    return chooser;
}

bool patchState(DeviceLink& link, Json patch) {
    Json params = Json::object();
    params["device"] = link.id.str();
    params["state"] = std::move(patch);
    return link.ui.run("device_set_state", std::move(params));
}

}  // namespace bitlody::ui
