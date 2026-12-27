#include "ui/main/SongFiles.h"

#include "api/Recovery.h"
#include "engine/Engine.h"
#include "ui/controls/Choice.h"
#include "ui/Overlay.h"
#include "ui/song/DragItems.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui {

namespace {

constexpr const char *kSongFolder = "files.songs", *kImportFolder = "files.import";      // settings
constexpr const char* kExtension = "bitlody";

std::string pathOf(const juce::File& file) { return fromJuce(file.getFullPathName()); }

}  // namespace

SongFiles::SongFiles(UiContext& context) : ui_(context) {
    choose = [this](const Question& question, Answer answer) { askSystem(question, std::move(answer)); };
}

SongFiles::~SongFiles() = default;

void SongFiles::askSystem(const Question& q, Answer answer) {
    using Flags = juce::FileBrowserComponent;
    const int flags = q.kind == Question::Kind::saveSong ? Flags::saveMode | Flags::canSelectFiles | Flags::warnAboutOverwriting
                                                         : Flags::openMode | Flags::canSelectFiles | (q.kind == Question::Kind::import ? Flags::canSelectMultipleItems : 0);
    chooser_ = std::make_unique<juce::FileChooser>(toJuce(ui_.shown(q.title)), q.start, q.patterns);
    chooser_->launchAsync(flags, [answer = std::move(answer)](const juce::FileChooser& chooser) {
        std::vector<juce::File> files;
        for (const auto& f : chooser.getResults()) files.push_back(f);
        answer(std::move(files));
    });
}

juce::File SongFiles::folder(const char* key) const {
    if (const auto open = ui_.session.songFile(); open != juce::File()) return open.getParentDirectory();
    const juce::File last(toJuce(ui_.session.settings().get<std::string>(key, {})));
    if (last != juce::File() && last.isDirectory()) return last;
    const auto music = juce::File::getSpecialLocation(juce::File::userMusicDirectory);
    const auto own = music.getChildFile("Bitlody");
    return own.isDirectory() ? own : music;
}

void SongFiles::remember(const char* key, const juce::File& file) { ui_.session.settings().set(key, pathOf(file.getParentDirectory())); }

void SongFiles::newSong() {
    confirmDiscard([this] { ui_.run("song_new", {{"discard", true}}); });
}

void SongFiles::open(bool bypassPlugins) {
    choose({Question::Kind::openSong, bypassPlugins ? ui_.tr("Open without plug-ins", "旁路插件打开") : ui_.tr("Open song", "打开歌曲"), folder(kSongFolder), juce::String("*.") + kExtension}, [this, bypassPlugins](std::vector<juce::File> files) {
        if (files.empty()) return;
        remember(kSongFolder, files.front());
        open(files.front(), bypassPlugins);
    });
}

void SongFiles::open(const juce::File& file, bool bypassPlugins) {
    confirmDiscard([this, file, bypassPlugins] {
        if (!ui_.run("song_open", {{"path", pathOf(file)}, {"discard", true}, {"bypass_plugins", bypassPlugins}})) return;
        if (ui_.overlay && std::any_of(ui_.project().media.begin(), ui_.project().media.end(), [this](const auto& m) { return !ui_.engine().media().fileOf(m).existsAsFile(); }))
            ui_.overlay->toast(ui_.label("locate.alert"), Overlay::Tone::warning, ui_.label("locate.action"), [this] { locateMissing(); });
    });
}

void SongFiles::chooseRecovery() {
    if (!ui_.overlay) return;
    const auto copies = recovery::points(ui_.session.options().settingsDir);
    if (copies.empty()) return ui_.overlay->toast(ui_.label("recover.empty"));
    std::vector<Dropdown::Option> choices;
    for (const auto& copy : copies) {
        const auto label = copy.getLastModificationTime().formatted("%Y-%m-%d  %H:%M:%S") + "    " + juce::File::descriptionOfSizeInBytes(copy.getSize());
        choices.push_back({Caption(fromJuce(label)), {}, fromJuce(copy.getFileName())});
    }
    auto selected = std::make_shared<std::string>(choices.front().id);
    auto chooser = std::make_unique<Dropdown>(ui_, choices);
    chooser->id = "recovery.point";
    chooser->setSize(350, 32);
    chooser->onChange = [selected, choices](int index) { *selected = choices.at(static_cast<std::size_t>(index)).id; };
    const auto restore = [this, selected](bool safe) {
        confirmDiscard([this, selected, safe] { ui_.run("song_recover", {{"id", *selected}, {"bypass_plugins", safe}, {"discard", true}}); });
    };
    using Role = DialogButton::Role;
    ui_.overlay->showDialog(ui_.label("recover.title"), std::move(chooser),
        {{ui_.label("recover.later"), Role::cancel, {}},
         {ui_.label("recover.open"), Role::normal, [restore] { restore(false); }},
         {ui_.label("recover.safe"), Role::primary, [restore] { restore(true); }}});
}

void SongFiles::locateMissing() {
    if (!ui_.overlay) return;
    const auto missing = ui_.ask("media_missing");
    if (!missing) return;
    std::vector<Dropdown::Option> choices;
    for (const auto& m : missing->data.at("missing"))
        choices.push_back({Caption(m.at("id").get<std::string>() + "   " + m.at("file").get<std::string>()), {}, m.at("id").get<std::string>()});
    if (choices.empty()) return ui_.overlay->toast(ui_.label("locate.empty"));
    auto selected = std::make_shared<std::string>(choices.front().id);
    auto chooser = std::make_unique<Dropdown>(ui_, choices);
    chooser->id = "relink.media";
    chooser->verbatim = true;
    chooser->setSize(360, 32);
    chooser->onChange = [selected, choices](int index) { *selected = choices.at(static_cast<std::size_t>(index)).id; };
    using Role = DialogButton::Role;
    ui_.overlay->showDialog(ui_.label("locate.title"), std::move(chooser),
        {{ui_.tr("Cancel", "取消"), Role::cancel, {}},
         {ui_.label("locate.choose"), Role::primary, [this, selected, snapshot = ui_.doc().snapshot()] {
             choose({Question::Kind::import, ui_.tr("Locate audio", "定位音频文件"), folder(kImportFolder), MediaPool::supportedPatterns()},
                    [this, selected, snapshot](std::vector<juce::File> files) {
                        if (files.empty() || ui_.doc().snapshot() != snapshot) return;
                        ui_.run("media_relink", {{"media", *selected}, {"file", pathOf(files.front())}});
                    });
         }}});
}

void SongFiles::write(const juce::File& file, std::function<void()> then) {
    const bool first = file != ui_.session.songFile();
    // The chooser has asked already whether an existing file may be replaced.
    if (!ui_.run(first ? "song_save_as" : "song_save", first ? Json{{"path", pathOf(file)}, {"overwrite", true}} : Json::object())) return;
    if (ui_.overlay != nullptr) ui_.overlay->toast(ui_.tr("Saved ", "已保存 ") + fromJuce(file.getFileNameWithoutExtension()), Overlay::Tone::success);
    if (then) then();
}

void SongFiles::save(std::function<void()> then) {
    if (const auto file = ui_.session.songFile(); file != juce::File()) write(file, std::move(then));
    else saveAs(std::move(then));
}

void SongFiles::saveAs(std::function<void()> then) {
    const auto& name = ui_.project().name;
    const juce::String suggestion = name.empty() || name == "Untitled" ? juce::String(toJuce(ui_.tr("New song", "新歌"))) : juce::File::createLegalFileName(toJuce(name));
    const auto file = ui_.session.songFile() != juce::File() ? ui_.session.songFile() : folder(kSongFolder).getChildFile(suggestion + "." + kExtension);
    choose({Question::Kind::saveSong, ui_.tr("Save song as", "歌曲另存为"), file, juce::String("*.") + kExtension}, [this, then = std::move(then)](std::vector<juce::File> files) {
        if (files.empty()) return;
        const auto chosen = files.front().withFileExtension(kExtension);
        remember(kSongFolder, chosen);
        write(chosen, then);
    });
}

void SongFiles::importFiles() {
    choose({Question::Kind::import, ui_.tr("Import audio or MIDI", "导入音频或 MIDI"), folder(kImportFolder), MediaPool::supportedPatterns() + ";*.mid;*.midi"}, [this](std::vector<juce::File> files) {
        if (files.empty()) return;
        remember(kImportFolder, files.front());
        import(files);
    });
}

void SongFiles::import(const std::vector<juce::File>& files) {
    const DragItem item = fileDrag(ui_, files);
    const auto playhead = static_cast<Tick>(std::llround(std::max(0.0, ui_.engine().transport().tick)));
    if (contentOf(item) == DragContent::song) open(files.front());
    else dropAsNewTrack(ui_, item, {}, playhead);
}

void SongFiles::confirmDiscard(std::function<void()> then) {
    if (!ui_.doc().isModified() || ui_.overlay == nullptr) {
        then();
        return;
    }
    using Role = DialogButton::Role;
    std::vector<DialogButton> buttons;
    buttons.push_back({ui_.tr("Cancel", "取消"), Role::cancel, {}});
    buttons.push_back({ui_.tr("Don't save", "不保存"), Role::danger, then});
    buttons.push_back({ui_.tr("Save", "保存"), Role::primary, [this, then] { save(then); }});
    ui_.overlay->showDialog(ui_.tr("Save your changes?", "要保存修改吗？"), ui_.tr("The song has changes that are not saved yet.", "这首歌还有没保存的修改。"), std::move(buttons));
}

}  // namespace bitlody::ui
