#include "ui/topbar/ExportView.h"

#include "api/ErrorText.h"
#include "api/commands/support/OutputFiles.h"
#include "api/commands/support/Paths.h"
#include "api/commands/support/Reading.h"
#include "ui/Overlay.h"
#include "ui/song/SongMenus.h"
#include "ui/topbar/Text.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <string_view>
#include <utility>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

namespace {

constexpr int kGap = 16, kControl = 26, kCaption = 15;
constexpr int kAround = 134;                             // title, buttons and margins of the dialog
constexpr double kLookEvery = 1.0;                       // seconds, whether the file exists

constexpr std::array<int, 3> kDepths{16, 24, 32};
constexpr std::array<int, 5> kRates{44100, 48000, 88200, 96000, 192000};
constexpr std::array<const char*, 3> kCodecs{"wav", "flac", "ogg"};

struct LevelChoice { const char *id, *en, *zh; ExportOrder::Level level; double lufs; };
constexpr LevelChoice kLevels[] = {
    {"as_is", "As it is", "保持原样", ExportOrder::Level::asItIs, 0.0},
    {"streaming", "-14 LUFS, streaming", "-14 LUFS 流媒体", ExportOrder::Level::loudness, -14.0},
    {"podcast", "-16 LUFS, podcast", "-16 LUFS 播客", ExportOrder::Level::loudness, -16.0},
    {"club", "-9 LUFS, club", "-9 LUFS 舞曲", ExportOrder::Level::loudness, -9.0},
    {"broadcast", "-23 LUFS, broadcast", "-23 LUFS 广播", ExportOrder::Level::loudness, -23.0},
    {"peak", "Peaks at -1 dB", "峰值到 -1 dB", ExportOrder::Level::peak, 0.0},
};

std::vector<Dropdown::Option> levelOptions() {
    std::vector<Dropdown::Option> options;
    for (const LevelChoice& l : kLevels) options.push_back({Caption(l.en, l.zh)});
    return options;
}

std::vector<Dropdown::Option> rateOptions() {
    std::vector<Dropdown::Option> options;
    for (const int rate : kRates) options.push_back({Caption(cmd::numberText(rate / 1000.0, 1) + " kHz")});
    return options;
}

template <class Values, class Value>
int indexOf(const Values& values, const Value& wanted, int fallback) {
    const auto it = std::find(std::begin(values), std::end(values), wanted);
    return it == std::end(values) ? fallback : static_cast<int>(it - std::begin(values));
}

std::string text(const ShortText& t) { return std::string(t.view()); }

std::string loudnessText(const UiContext& ui, const ExportResult& r) {
    if (r.isSilent()) return ui.tr("Silent", "没有声音");
    return text(ShortText().decimal(r.lufs, 1)) + " LUFS · " + ui.tr("peak ", "峰值 ") + text(ShortText().decimal(r.truePeakDb, 1)) + " dB";
}

std::string filesText(const UiContext& ui, const ExportResult& r) {
    if (r.files.empty()) return {};
    const std::string first = fromJuce(r.files.front().file.getFileName());
    return r.files.size() == 1 ? first : first + ui.tr(" and ", " 等 ") + std::to_string(r.files.size() - (ui.chinese ? 0 : 1)) + ui.tr(" more", " 个文件");
}

// The two errors that happen in real life, short and in the language of the interface; the others come as they are.
std::string errorText(const UiContext& ui, const Error& e) {
    if (e.code == "out_of_memory") return ui.tr("There is not enough memory. Take a shorter part, a lower sample rate, or no tracks besides the mix.", "内存不够。请缩短范围、降低采样率，或者不导出分轨。");
    if (e.code == "write_failed") return ui.tr("This folder cannot be written to. Check its permissions and the space on the disk, or choose another one.", "写不进这个文件夹。请检查权限和磁盘空间，或者换一个文件夹。");
    if (ui.chinese) return bitlody::errorText(e, true);
    return e.hint.empty() ? e.message : e.message + " " + e.hint;
}

// The end of a path says most, so it is shortened at the front.
std::string pathThatFits(UiContext& ui, const juce::File& folder, float width) {
    juce::String path = folder.getFullPathName();
   #if ! JUCE_WINDOWS
    const juce::String home = juce::File::getSpecialLocation(juce::File::userHomeDirectory).getFullPathName();
    if (path.startsWith(home)) path = "~" + path.substring(home.length());
   #endif
    const auto fits = [&](const juce::String& p) { return ui.gfx.text.measure(fonts::small, fromJuce(p)) <= width; };
    const juce::juce_wchar separator = juce::File::getSeparatorChar();
    juce::String shown = path;
    while (!fits(shown)) {
        const int cut = path.indexOfChar(1, separator);
        if (cut < 0) break;
        path = path.substring(cut);
        shown = juce::String::fromUTF8("\xe2\x80\xa6") + path;
    }
    return fromJuce(shown);
}

// The dialog is gone: the result comes as a message.
void report(UiContext& ui, const std::function<void(const juce::File&)>& reveal, const ExportResult& r) {
    if (ui.overlay == nullptr) return;
    if (r.isCancelled()) ui.overlay->toast(ui.tr("Export cancelled", "已取消导出"));
    else if (r.error) ui.overlay->toast(errorText(ui, *r.error), Overlay::Tone::error);
    else ui.overlay->toast(filesText(ui, r) + " · " + loudnessText(ui, r), r.warnings.empty() ? Overlay::Tone::success : Overlay::Tone::warning, ui.tr("Show", "查看"), [reveal, file = r.files.front().file] { reveal(file); });
}

void askSystemForFolder(UiContext& ui, const juce::File& now, ExportSystem::Answer answer) {
    const auto chooser = std::make_shared<juce::FileChooser>(toJuce(ui.shown(ui.tr("Folder for the export", "导出到哪个文件夹"))), now);
    // The chooser has to live until it has an answer.
    chooser->launchAsync(juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectDirectories, [chooser, answer = std::move(answer)](const juce::FileChooser& c) { answer(c.getResult()); });
}

}  // namespace

// ---------------------------------------------------------------------------------------- the name
class ExportView::NameField final : public TextField {
public:
    explicit NameField(UiContext& context) : TextField(context, {"File name", "文件名"}) {
        maxLength = 120;
        // What no system or only some of them allow in a name. A song made on a Mac may be sent to Windows.
        accepts = [](char32_t c) { return c >= 32 && std::u32string_view(U"\\/:*?\"<>|").find(c) == std::u32string_view::npos; };
    }
    void setEnding(std::string ending) {
        if (ending_ == ending) return;
        ending_ = std::move(ending);
        trailing = ui.gfx.text.measure(fonts::body, ending_) + 14.0f;
        TextField::resized();
        requestFrame();
    }
    void draw(Canvas& c) override {
        TextField::draw(c);
        const gfx::ScopedAlpha dim(c, fade());
        c.textIn(fonts::body, {area().w - trailing, 0.0f, trailing - 9.0f, area().h}, ending_, theme().textFaint, Align::right);
    }

private:
    std::string ending_;
};

// ------------------------------------------------------------------------------------- the dialog
ExportView::ExportView(UiContext& context, ExportPage page, ExportSystem system)
    : View(context), system_(std::move(system)),
      tabs_(context, {{"audio", "waveform", {"Audio", "音频"}, {}, {}}, {"midi", "music-notes", {"MIDI", "MIDI"}, {}, {}}}, page == ExportPage::midi ? 1 : 0), picture_(context), range_(context),
      format_(context, {{"wav", {}, {"WAV"}, {"Uncompressed, for further work", "不压缩，适合后续制作"}, {}}, {"flac", {}, {"FLAC"}, {"Smaller without any loss", "无损，但更小"}, {}}, {"ogg", {}, {"Ogg"}, {"Small, for sending around", "很小，方便分享"}, {}}}),
      depth_(context, {}), rate_(context, rateOptions(), 1),
      files_(context, {{"mix", {}, {"One mix", "一个混音"}, {}, {}}, {"stems", {}, {"Mix + tracks", "混音 + 分轨"}, {"The mix, and a file for every track", "混音，再加每条轨道一个文件"}, {}}}), ring_(context, {"Ring out", "留尾音"}),
      tail_(context, ParamSpec::linear("tail", "At most", "最长", 0.5, 60.0, 8.0, "s")), level_(context, levelOptions()),
      tracks_(context, {{"all", {}, {"All tracks", "全部轨道"}, {}, {}}}), swing_(context, {"With the swing", "带上摇摆"}), name_(std::make_unique<NameField>(context)), path_(context, {}, "folder-open"), note_(context), replace_(context, {"Replace it", "覆盖它"}), strip_(context),
      low_(context.overlay != nullptr && context.overlay->getHeight() < kHeight + kAround) {
    id = "export";
    setWantsKeyboardFocus(true);                         // so that Return arrives here
    if (!system_.reveal) system_.reveal = [](const juce::File& file) { file.revealToUser(); };
    if (!system_.chooseFolder) system_.chooseFolder = [u = &ui](const juce::File& now, ExportSystem::Answer answer) { askSystemForFolder(*u, now, std::move(answer)); };

    // ---- As it was the last time
    const Settings& s = ui.session.settings();
    format_.setIndex(indexOf(kCodecs, s.get("export.format", std::string("wav")), 0));
    updateDepths();
    rate_.setIndex(indexOf(kRates, s.get("export.rate", 48000), 1));
    files_.setIndex(s.get("export.stems", false) ? 1 : 0);
    const std::string level = s.get("export.level", std::string("as_is"));
    for (std::size_t i = 0; i < std::size(kLevels); ++i)
        if (level == kLevels[i].id) level_.setIndex(static_cast<int>(i));
    ringSong_ = s.get("export.ring_song", true);
    ringPart_ = s.get("export.ring_part", false);
    tail_.setValue(s.get("export.tail", 8.0));
    swing_.setOn(s.get("export.swing", true));
    folder_ = cmd::outputFolder(ui.session);
    if (const juce::File last(toJuce(s.get("export.folder", std::string()))); last.isDirectory()) folder_ = last;

    // ---- Names for tests and AIs
    tabs_.id = "export.page";
    range_.id = "export.range";
    format_.id = "export.format";
    depth_.id = "export.depth";
    rate_.id = "export.rate";
    files_.id = "export.files";
    ring_.id = "export.ring";
    tail_.id = "export.tail";
    level_.id = "export.level";
    tracks_.id = "export.tracks";
    swing_.id = "export.swing";
    name_->id = "export.name";
    path_.id = "export.folder";
    replace_.id = "export.replace";

    path_.align = Align::left;
    path_.font = fonts::small;
    path_.iconTint = Tint(&Theme::textDim);
    replace_.tint = &Theme::warn;
    tail_.steps = {0.5};
    level_.setTip({"Turns the file up or down to reach this loudness", "把整个文件调到这个响度"});
    ring_.setTip({"Goes on after the end until reverbs and echoes have died away", "结束后继续，直到混响和回声消失"});
    tail_.setTip({"At most this long; silence is cut off", "最多这么长，静音会剪掉"});
    swing_.setTip({"Shifts the notes the way they are heard", "音符按听到的摇摆位置写入"});

    tabs_.onChange = [this](int) { resized(); optionChanged(); };
    range_.onChange = [this](int) { ring_.setOn(range_.index() == 0 ? ringSong_ : ringPart_); optionChanged(); };
    format_.onChange = [this](int) { updateDepths(); optionChanged(); };
    depth_.onChange = rate_.onChange = files_.onChange = level_.onChange = tracks_.onChange = [this](int) { optionChanged(); };
    ring_.onToggle = [this](bool on) { (range_.index() == 0 ? ringSong_ : ringPart_) = on; optionChanged(); };
    tail_.onChange = [this](double) { optionChanged(); };
    swing_.onToggle = replace_.onToggle = [this](bool) { optionChanged(); };
    name_->onChange = [this](const std::string&) { optionChanged(); };
    path_.onClick = [this] { chooseFolder(); };
    path_.onMenu = [this](float x, float y) { ui.overlay->showContextMenu(folderMenu(), path_, x, y); };
    strip_.main.onClick = [this] { press(); };
    strip_.again.onClick = [this] { optionChanged(); };

    for (View* v : {static_cast<View*>(name_.get()), static_cast<View*>(&path_), static_cast<View*>(&tabs_), static_cast<View*>(&picture_), static_cast<View*>(&range_), static_cast<View*>(&format_), static_cast<View*>(&depth_), static_cast<View*>(&rate_), static_cast<View*>(&files_),
                    static_cast<View*>(&ring_), static_cast<View*>(&tail_), static_cast<View*>(&level_), static_cast<View*>(&tracks_), static_cast<View*>(&swing_), static_cast<View*>(&note_), static_cast<View*>(&replace_), static_cast<View*>(&strip_)})
        addAndMakeVisible(*v);
    ring_.setOn(ringSong_);
    updateRanges();
    setSize(kWidth, low_ ? kHeight - kPicture - 8 : kHeight);
    setFolder(folder_);
    chinese_ = ui.chinese;
    optionChanged();
}

ExportView::~ExportView() = default;

// ----------------------------------------------------------------------------------------- choices
std::string ExportView::formatId() const { return codec() == Codec::flac ? "flac" : codec() == Codec::ogg ? "ogg" : "wav" + std::to_string(kDepths[static_cast<std::size_t>(std::clamp(depth_.index(), 0, 2))]); }

juce::String ExportView::extension() const { return isMidi() ? ".mid" : codec() == Codec::flac ? ".flac" : codec() == Codec::ogg ? ".ogg" : ".wav"; }

juce::File ExportView::target() const { return folder_.getChildFile(cmd::legalFileName(name_->text()) + extension()); }

ExportOrder ExportView::order() const {
    ExportOrder o;
    o.file = target();
    o.replace = replace_.isVisible() && replace_.isOn();
    o.format = formatId();
    o.sampleRate = kRates[static_cast<std::size_t>(std::max(0, rate_.index()))];
    o.start = range_.range().start;
    o.end = range_.range().end;
    o.tailSeconds = ring_.isOn() ? tail_.value() : 0.0;
    o.stems = files_.index() == 1;
    const LevelChoice& level = kLevels[std::max(0, level_.index())];
    o.level = level.level;
    o.lufs = level.lufs;
    return o;
}

void ExportView::updateDepths() {
    std::vector<Segmented::Item> items;
    int index = 0;
    if (codec() == Codec::wav) {
        items = {{"16", {}, {"16 bit", "16 位"}, {"For CDs and old devices", "用于 CD 和旧设备"}, {}}, {"24", {}, {"24 bit", "24 位"}, {"The usual choice", "通常的选择"}, {}}, {"32", {}, {"32 float", "32 浮点"}, {"Keeps even what is too loud", "过响的部分也完整保留"}, {}}};
        index = indexOf(kDepths, ui.session.settings().get("export.depth", 24), 1);
    } else {
        items = {{"fixed", {}, codec() == Codec::flac ? Caption("24 bit", "24 位") : Caption("224 kbit/s"), {}, {}}};
    }
    depth_.setItems(std::move(items));
    depth_.setIndex(index);
}

void ExportView::updateRanges() {
    const Project& p = ui.project();
    const EditorState& e = ui.editor();
    const cmd::BarTime time(p);
    const auto make = [&](Caption name, Caption missing, Tick start, Tick end) {
        ExportRange r;
        r.name = std::move(name);
        r.missing = std::move(missing);
        r.start = start;
        r.end = std::max(start, end);
        if (!r.exists()) return r;
        r.seconds = time.map().ticksToSeconds(static_cast<double>(r.end)) - time.map().ticksToSeconds(static_cast<double>(r.start));
        // A song may end anywhere, but nobody counts beats there.
        const cmd::Span span{r.start, r.end};
        r.text = ui.tr("Bars ", "") + time.shortText(start == 0 && end == p.contentEnd() ? time.wholeBars(span) : span) + ui.tr("", " 小节") + " · " + cmd::clockText(r.seconds);
        return r;
    };
    Tick from = e.rangeStart, to = e.rangeEnd;
    if (to <= from) {
        from = to = 0;
        for (const ClipId clip : e.clips)
            if (const Clip* c = p.findClip(clip)) {
                from = to == 0 ? c->start : std::min(from, c->start);
                to = std::max(to, c->end());
            }
    }
    range_.setRanges({make({"Whole song", "整首歌"}, {"No clips yet", "还没有片段"}, 0, p.contentEnd()), make({"Loop", "循环区"}, {"No loop range", "没有循环区"}, p.loop.start, p.loop.end), make({"Selection", "所选范围"}, {"Nothing selected", "没有选中内容"}, from, to)});
    ring_.setOn(range_.index() == 0 ? ringSong_ : ringPart_);       // it goes back to the song when its range has gone

    const auto selected = e.selectedTracks();
    if (tracks_.items().size() != (selected.empty() ? 1u : 2u) || (!selected.empty() && tracks_.items().back().id != std::to_string(selected.size()))) {
        std::vector<Segmented::Item> items{{"all", {}, {"All tracks", "全部轨道"}, {}, {}}};
        if (!selected.empty()) items.push_back({std::to_string(selected.size()), {}, {"Selected (" + std::to_string(selected.size()) + ")", "所选（" + std::to_string(selected.size()) + "）"}, {}, {}});
        const int index = tracks_.index();
        tracks_.setItems(std::move(items));
        tracks_.setIndex(selected.empty() ? 0 : index);
    }
}

void ExportView::updateName() {
    const Project& p = ui.project();
    std::string wanted = ui.session.songFile() != juce::File() ? fromJuce(ui.session.songFile().getFileNameWithoutExtension()) : p.name;
    wanted = fromJuce(cmd::legalFileName(wanted));
    if (!isMidi() && range_.index() == 1) wanted += ui.tr(" (loop)", "（循环）");
    if (!isMidi() && range_.index() == 2) wanted += ui.tr(" (part)", "（选段）");
    if (wanted != suggestion_ && (name_->text() == suggestion_ || suggestion_.empty())) name_->setText(wanted);
    suggestion_ = wanted;
    name_->setEnding(fromJuce(extension()));
}

void ExportView::setFolder(const juce::File& folder) {
    folder_ = folder;
    path_.setText(Caption(pathThatFits(ui, folder, static_cast<float>(path_.getWidth()) - 36.0f)));
    path_.tooltip = fromJuce(folder.getFullPathName());
    path_.hint = std::string(ui.tr("Folder ", "文件夹 ")) + path_.tooltip + " · " + ui.tr("Click to choose another one", "点击另选一个");
}

void ExportView::chooseFolder() {
    system_.chooseFolder(folder_, [view = juce::Component::SafePointer<ExportView>(this)](const juce::File& folder) {
        if (view == nullptr || folder == juce::File()) return;
        view->setFolder(folder);
        view->ui.session.settings().set("export.folder", fromJuce(folder.getFullPathName()));
        view->optionChanged();
    });
}

std::vector<MenuItem> ExportView::folderMenu() {
    const juce::File beside = cmd::outputFolder(ui.session);
    std::vector<MenuItem> items{item(ui.tr("Choose...", "选择…"), "folder-open", [this] { chooseFolder(); }), item(ui.session.songFile() != juce::File() ? ui.tr("Next to the song", "歌曲旁边") : ui.tr("Music folder", "音乐文件夹"), "folder", [this, beside] {
                                    setFolder(beside);
                                    ui.session.settings().set("export.folder", nullptr);
                                    optionChanged();
                                })};
    items.back().checked = folder_ == beside;
    items.push_back(MenuItem::line());
    items.push_back(item(ui.tr("Show this folder", "打开这个文件夹"), "arrow-square-out", [reveal = system_.reveal, folder = folder_] { reveal(folder); }));
    items.back().enabled = folder_.isDirectory();
    return items;
}

void ExportView::optionChanged() {
    if (phase_ == Phase::running) return;
    if (phase_ != Phase::ready) {
        phase_ = Phase::ready;
        replace_.setOn(false);                           // it was meant for the file that has just been written
        picture_.showSong();
    }
    updateName();
    const juce::File file = target();
    taken_ = file.exists() ? file : juce::File();
    picture_.setNotesOnly(isMidi());
    if (isMidi()) picture_.setRange(0, range_.ranges()[0].end, 0.0);
    else picture_.setRange(range_.range().start, range_.range().end, ring_.isOn() ? tail_.value() : 0.0);
    tail_.setEnabled(ring_.isOn());
    depth_.setEnabled(codec() == Codec::wav);
    updateNote();
    updateStrip();
    requestFrame();
}

void ExportView::enableOptions(bool enabled) {
    for (View* v : {static_cast<View*>(name_.get()), static_cast<View*>(&path_), static_cast<View*>(&tabs_), static_cast<View*>(&range_), static_cast<View*>(&format_), static_cast<View*>(&rate_), static_cast<View*>(&files_), static_cast<View*>(&ring_), static_cast<View*>(&level_), static_cast<View*>(&tracks_),
                    static_cast<View*>(&swing_), static_cast<View*>(&replace_)})
        v->setEnabled(enabled);
    depth_.setEnabled(enabled && codec() == Codec::wav);
    tail_.setEnabled(enabled && ring_.isOn());
}

void ExportView::remember() const {
    Settings& s = ui.session.settings();
    if (isMidi()) return s.set("export.swing", swing_.isOn());
    s.set("export.format", kCodecs[static_cast<std::size_t>(format_.index())]);
    if (codec() == Codec::wav) s.set("export.depth", kDepths[static_cast<std::size_t>(depth_.index())]);
    s.set("export.rate", kRates[static_cast<std::size_t>(std::max(0, rate_.index()))]);
    s.set("export.stems", files_.index() == 1);
    s.set("export.level", kLevels[std::max(0, level_.index())].id);
    s.set("export.tail", tail_.value());
    s.set("export.ring_song", ringSong_);
    s.set("export.ring_part", ringPart_);
}

// ------------------------------------------------------------------------------------------- texts
void ExportView::updateNote() {
    const auto inQuotes = [this](const juce::File& f) { return ui.tr("\"", "“") + fromJuce(f.getFileName()) + ui.tr("\"", "”"); };
    bool asksToReplace = false;
    std::vector<std::string> lines;
    std::string icon = "info";
    Tint tint = &Theme::textFaint;
    if (phase_ == Phase::done && !result_.warnings.empty()) {
        for (const Caption& w : result_.warnings) lines.push_back(w.in(ui));
        icon = "warning.fill";
        tint = &Theme::warn;
    } else if (phase_ == Phase::done) {
        if (std::abs(result_.gainDb) >= 0.05) lines.push_back(std::string(result_.gainDb > 0.0 ? ui.tr("Turned up by ", "整体调高了 ") : ui.tr("Turned down by ", "整体调低了 ")) + text(ShortText().decimal(std::abs(result_.gainDb), 1)) + ui.tr(" dB to get there.", " dB。"));
    } else if (phase_ == Phase::running) {
        lines.push_back(ui.tr("You can close this and go on: a message tells when it is done.", "可以关掉这里继续做歌，完成时会有提示。"));
    } else if (!range_.ranges()[0].exists()) {
        lines.push_back(ui.tr("There is nothing to export yet.", "还没有可以导出的内容。"));
    } else if (name_->isEmpty()) {
        lines.push_back(ui.tr("Give the file a name.", "给文件起个名字吧。"));
        icon = "warning-circle";
        tint = &Theme::warn;
    } else if (taken_ != juce::File()) {
        asksToReplace = true;
        lines.push_back(replace_.isOn() ? inQuotes(taken_) + ui.tr(" will be replaced.", " 会被覆盖。") : inQuotes(taken_) + ui.tr(" exists already. The new one will be ", " 已经存在，新文件会叫 ") + inQuotes(cmd::unusedFile(taken_)) + ui.tr(".", "。"));
        icon = "warning-circle";
        tint = &Theme::warn;
    } else if (isMidi()) {
        lines.push_back(ui.tr("Tempo, meter, key and markers go along. Audio, effects and muted parts stay out.", "速度、拍号、调和标记会一起写入，循环会展开。音频、效果和静音的部分不会写入。"));
    } else if (kLevels[std::max(0, level_.index())].level != ExportOrder::Level::asItIs) {
        lines.push_back(ui.tr("Only the level of the file is changed, never the dynamics. Its peaks stay below -1 dB.", "只调整文件的音量，不改变动态，峰值保持在 -1 dB 以下。"));
    } else if (files_.index() == 1) {
        lines.push_back(ui.tr("All files begin at the same place, so they line up in any program.", "所有文件从同一处开始，放进任何软件都能对齐。"));
    } else if (range_.index() == 1 && !ring_.isOn()) {
        lines.push_back(ui.tr("Cut exactly at the end, so that it repeats without a gap.", "在结尾处精确切断，可以无缝循环。"));
    }
    if (lines.empty()) icon.clear();
    note_.set(std::move(lines), std::move(icon), tint);
    replace_.setVisible(asksToReplace);
    const int width = asksToReplace ? replace_.idealWidth() : 0;
    note_.setSize(getWidth() - (width > 0 ? width + 12 : 0), note_.getHeight());
}

void ExportView::updateStrip() {
    const ExportRange& r = isMidi() ? range_.ranges()[0] : range_.range();
    strip_.main.look = phase_ == Phase::running || phase_ == Phase::done ? Button::Look::normal : Button::Look::primary;
    switch (phase_) {
        case Phase::ready: {
            const ExportOrder o = order();
            const int files = ExportJob::fileCount(ui.project(), o);
            std::string title, detail = fromJuce(o.file.getFileName());
            if (isMidi()) {
                const auto selected = ui.editor().selectedTracks();
                int count = 0;
                for (const auto& t : ui.project().tracks)
                    if ((tracks_.index() == 0 ? !t->mute : std::find(selected.begin(), selected.end(), t->id) != selected.end()) && std::any_of(t->clips.begin(), t->clips.end(), [](const auto& c) { return c->type == ClipType::midi && !c->muted; })) ++count;
                title = std::to_string(count) + (ui.chinese ? " 条轨道" : count == 1 ? " track" : " tracks") + " · " + cmd::clockText(r.seconds);
            } else {
                const double perSecond = o.format == "ogg" ? 28000.0 : o.sampleRate * 2.0 * (o.format == "flac" ? 3.0 * 0.6 : static_cast<double>(kDepths[static_cast<std::size_t>(std::clamp(depth_.index(), 0, 2))]) / 8.0);
                title = cmd::clockText(r.seconds) + ui.tr(" · about ", " · 约 ") + cmd::sizeText(static_cast<std::int64_t>(r.seconds * perSecond * files));
                if (files > 1) detail += ui.tr(" and ", " 和 ") + std::to_string(files - 1) + (ui.chinese ? " 个分轨文件" : files == 2 ? " track" : " tracks");
            }
            strip_.main.setText({"Export", "导出"});
            strip_.main.setIcon("export");
            strip_.main.setEnabled(r.exists() && !name_->isEmpty());
            strip_.show(ExportStrip::State::ready, std::move(title), std::move(detail));
            break;
        }
        case Phase::running: {
            const float progress = job_ ? job_->progress() : 0.0f;
            const double passed = ui.now - began_;
            std::string left;
            if (passed > 1.2 && progress > 0.03f) {
                const int seconds = static_cast<int>(std::ceil(passed * (1.0 - progress) / progress));
                left = ui.tr("about ", "还要约 ") + std::to_string(seconds) + ui.tr(" s left", " 秒");
            }
            strip_.main.setText({"Cancel", "取消"});
            strip_.main.setIcon({});
            strip_.main.setEnabled(true);
            strip_.setProgress(progress);
            strip_.show(ExportStrip::State::running, std::string(job_ && job_->isWriting() ? ui.tr("Writing", "正在写入") : ui.tr("Rendering", "正在渲染")) + " " + std::to_string(static_cast<int>(progress * 100.0f)) + "%", std::move(left));
            break;
        }
        case Phase::done:
        case Phase::failed: break;                       // set once, by whoever got there
    }
}

// ---------------------------------------------------------------------------------------- the work
void ExportView::press() {
    switch (phase_) {
        case Phase::ready:
        case Phase::failed: return start();
        case Phase::running:
            if (job_) job_->cancel();
            return;
        case Phase::done: return system_.reveal(written_);
    }
}

void ExportView::start() {
    if (phase_ == Phase::running) return;
    if (phase_ == Phase::failed) optionChanged();        // looks again what is in the folder
    if (!strip_.main.isEnabled()) return;
    remember();
    takeFocus();                                         // the fields are about to be switched off
    if (isMidi()) startMidi();
    else startAudio();
}

void ExportView::startAudio() {
    const ExportOrder what = order();
    phase_ = Phase::running;
    began_ = ui.now;
    result_ = ExportResult();
    enableOptions(false);
    picture_.showProgress(0.0f);
    job_ = ExportJob::start(ui, what, [view = juce::Component::SafePointer<ExportView>(this), u = &ui, reveal = system_.reveal](const ExportResult& result) {
        // A closed dialog lives a little longer than it is seen.
        if (view != nullptr && view->getParentComponent() != nullptr) view->finished(result);
        else report(*u, reveal, result);
    });
    updateNote();
    updateStrip();
    requestFrame();
}

void ExportView::finished(const ExportResult& result) {
    job_.reset();
    result_ = result;
    enableOptions(true);
    if (result.isCancelled()) {
        phase_ = Phase::done;                            // only so that optionChanged() cleans up
        optionChanged();
        note_.set({ui.tr("Cancelled. No file was written.", "已取消，没有写入文件。")}, "info", &Theme::textFaint);
        return;
    }
    if (result.error) return failed(errorText(ui, *result.error));
    phase_ = Phase::done;
    written_ = result.files.front().file;
    picture_.showWaveform(result.picture);
    strip_.main.setText({"Show in folder", "在文件夹中显示"});
    strip_.main.setIcon("folder-open");
    strip_.main.setEnabled(true);
    strip_.main.look = Button::Look::normal;
    strip_.show(ExportStrip::State::done, loudnessText(ui, result), filesText(ui, result) + " · " + cmd::clockText(result.seconds) + " · " + cmd::sizeText(result.bytes()));
    updateNote();
    requestFrame();
}

void ExportView::startMidi() {
    Json params = Json::object();
    params["file"] = cmd::pathText(target());
    params["overwrite"] = replace_.isVisible() && replace_.isOn();
    params["swing"] = swing_.isOn();
    if (tracks_.index() == 1) {
        Json tracks = Json::array();
        for (const TrackId t : ui.editor().selectedTracks()) tracks.push_back(t.str());
        params["track"] = std::move(tracks);
    }
    // Not through ui.run(): what goes wrong is told in the dialog.
    CommandContext context{ui.session, ui.doc(), Actor::user()};
    const auto answer = ui.session.commands().executeNow(context, "midi_export", std::move(params));
    if (!answer) return failed(errorText(ui, answer.error()));
    phase_ = Phase::done;
    result_ = ExportResult();
    for (const auto& w : answer->warnings) result_.warnings.emplace_back(w);
    written_ = juce::File(toJuce(answer->data.value("file", std::string())));
    const auto tracks = answer->data.value("tracks", std::int64_t{0}), notes = answer->data.value("notes", std::int64_t{0});
    strip_.main.setText({"Show in folder", "在文件夹中显示"});
    strip_.main.setIcon("folder-open");
    strip_.main.look = Button::Look::normal;
    strip_.show(ExportStrip::State::done, ui.chinese ? cmd::withCommas(notes) + " 个音符，" + std::to_string(tracks) + " 条轨道" : cmd::plural(notes, "note") + " on " + cmd::plural(tracks, "track"), fromJuce(written_.getFileName()) + " · " + cmd::sizeText(written_.getSize()));
    updateNote();
    requestFrame();
}

void ExportView::failed(const std::string& message) {
    phase_ = Phase::failed;
    picture_.showSong();
    strip_.main.setText({"Try again", "重试"});
    strip_.main.setIcon({});
    strip_.main.setEnabled(true);
    strip_.main.look = Button::Look::primary;
    strip_.show(ExportStrip::State::failed, ui.tr("That did not work", "没有成功"), ui.tr("No file was written.", "没有写入文件。"));
    note_.set({message}, "warning.fill", &Theme::danger);
    replace_.setVisible(false);
    requestFrame();
}

void ExportView::leave() {
    if (phase_ != Phase::running || job_ == nullptr) return;
    ui.overlay->toast(ui.tr("The export goes on in the background", "导出会在后台继续"), Overlay::Tone::info, ui.tr("Cancel", "取消"), [job = std::weak_ptr<ExportJob>(job_)] {
        if (const auto running = job.lock()) running->cancel();
    });
}

// ------------------------------------------------------------------------------------------- frame
void ExportView::resized() {
    const int w = getWidth(), column = (w - 2 * kGap) / 3, second = column + kGap, third = 2 * second;
    const bool midi = isMidi();
    int y = 0;
    tabs_.setBounds(0, y, std::min(w, tabs_.idealWidth()), 28);
    y += 28 + 10;
    // MIDI has fewer choices. The picture gets their room and shows the notes.
    const int picture = low_ ? 0 : kPicture + 8;
    picture_.setBounds(0, y, w, midi ? picture + 42 + 14 + kCaption + kControl - 2 : kPicture);
    picture_.setVisible(midi || !low_);
    y += picture;
    range_.setBounds(0, y, w, 42);
    y += 42 + 14 + kCaption;
    format_.setBounds(0, y, column, kControl);
    depth_.setBounds(second, y, column, kControl);
    rate_.setBounds(third, y, w - third, kControl);
    y += kControl + 12 + kCaption;
    files_.setBounds(0, y, column, kControl);
    ring_.setBounds(second, y, column - 66, kControl);
    tail_.setBounds(second + column - 62, y, 62, kControl);
    level_.setBounds(third, y, w - third, kControl);
    tracks_.setBounds(0, y, second + column, kControl);
    swing_.setBounds(third, y, w - third, kControl);
    y += kControl + 12 + kCaption;
    name_->setBounds(0, y, second + column, kControl);
    path_.setBounds(third, y, w - third, kControl);
    y += kControl + 6;
    note_.setBounds(0, y, w, 30);
    replace_.setBounds(w - replace_.idealWidth(), y + 2, replace_.idealWidth(), kControl);
    y += 30 + 8;
    strip_.setBounds(0, y, w, 54);

    for (View* v : {static_cast<View*>(&range_), static_cast<View*>(&format_), static_cast<View*>(&depth_), static_cast<View*>(&rate_), static_cast<View*>(&files_), static_cast<View*>(&ring_), static_cast<View*>(&tail_), static_cast<View*>(&level_)}) v->setVisible(!midi);
    tracks_.setVisible(midi);
    swing_.setVisible(midi);
    requestFrame();
}

bool ExportView::keyPressed(const juce::KeyPress& key) {
    if (!key.isKeyCode(juce::KeyPress::returnKey)) return false;
    if (phase_ != Phase::running) press();               // Return never cancels
    return true;
}

void ExportView::tick(double dt) {
    // The dialog itself would not know what to do with Return, so the keyboard comes here when no control needs it.
    if (ui.focused != nullptr && ui.focused->isParentOf(this)) takeFocus();
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        revision_ = 0;
        setFolder(folder_);
        resized();
    }
    if (phase_ == Phase::running) {
        if (job_) picture_.showProgress(job_->progress());
        updateStrip();
        requestFrame();
        return;
    }
    untilLook_ -= dt;
    const bool look = untilLook_ <= 0.0;                 // somebody else may put a file there or take it away
    if (look) untilLook_ = kLookEvery;
    if (phase_ == Phase::ready && (revision_ != ui.doc().revision() || (look && target().exists() != (taken_ != juce::File())))) {
        revision_ = ui.doc().revision();
        updateRanges();
        optionChanged();
    }
}

void ExportView::caption(Canvas& c, const View& control, const char* english, const char* chinese) const {
    if (!control.isVisible()) return;
    c.textIn(fonts::small, {static_cast<float>(control.getX()) + 1.0f, static_cast<float>(control.getY() - kCaption - 1), 200.0f, static_cast<float>(kCaption)}, ui.tr(english, chinese), theme().textDim);
}

void ExportView::draw(Canvas& c) {
    caption(c, format_, "Format", "格式");
    caption(c, depth_, "Quality", "精度");
    caption(c, rate_, "Sample rate", "采样率");
    caption(c, files_, "Files", "文件");
    caption(c, ring_, "End", "结尾");
    caption(c, level_, "Loudness", "响度");
    caption(c, tracks_, "Tracks", "轨道");
    caption(c, swing_, "Timing", "时值");
    caption(c, *name_, "File name", "文件名");
    caption(c, path_, "Folder", "文件夹");
}

}  // namespace bitlody::ui::topbar
