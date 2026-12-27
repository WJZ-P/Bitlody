// The editor for audio clips: the recording with the clip as a window onto it, and the settings of the clip beside it.
// This file puts the parts together and gives them the keys and menus of the panel. What they share: AudioModel.h.
#include "core/AudioTime.h"
#include "engine/Engine.h"
#include "ui/Panels.h"
#include "ui/SongWatch.h"
#include "ui/audioclip/AudioInspector.h"
#include "ui/audioclip/AudioModel.h"
#include "ui/audioclip/AudioTools.h"
#include "ui/audioclip/Slicing.h"
#include "ui/audioclip/TranscriptionView.h"
#include "ui/audioclip/WaveOverview.h"
#include "ui/audioclip/WaveView.h"
#include "ui/controls/Control.h"
#include "ui/controls/Indicators.h"
#include "ui/controls/Paint.h"
#include "ui/controls/Scroll.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/DragItems.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::audioclip {

namespace {

constexpr int kMargin = 8;

// What can be done with a part of the clip.
enum class PartAction { play, loop, crop, split, mute, remove };
struct PartEntry { PartAction action; const char *id, *icon, *en, *zh; };
constexpr PartEntry kPartActions[] = {
    {PartAction::play, "audio.part.play", "headphones", "Hear the selection", "试听所选"},
    {PartAction::loop, "audio.part.loop", "repeat", "Loop the selection", "循环所选"},
    {PartAction::crop, "audio.part.crop", "arrows-in-simple", "Keep only the selection", "只留所选"},
    {PartAction::split, "audio.part.split", "scissors", "Cut out as a clip of its own", "切成独立片段"},
    {PartAction::mute, "audio.part.mute", "speaker-slash", "Mute the selection", "静音所选"},
    {PartAction::remove, "audio.part.remove", "trash", "Delete the selection", "删除所选"},
};

// Little buttons that appear at the selection.
class SelectionBar final : public View {
public:
    SelectionBar(UiContext& context, std::function<void(PartAction)> act) : View(context) {
        for (const auto& entry : kPartActions) {
            auto button = std::make_unique<IconButton>(ui, entry.icon, Caption{entry.en, entry.zh}, Button::Look::flat);
            button->id = entry.id;
            button->focusable = false;
            button->onClick = [act, action = entry.action] { act(action); };
            addAndMakeVisible(*button);
            buttons_.push_back(std::move(button));
        }
        setSize(static_cast<int>(buttons_.size()) * 26 + 6, 30);
    }
    void resized() override {
        int x = 4;
        for (auto& b : buttons_) {
            b->setBounds(x, 3, 24, 24);
            x += 26;
        }
    }
    // Where it goes, or nothing to let it fade away.
    void place(std::optional<juce::Point<int>> at) {
        if (at.has_value() == shown_ && (!at || *at == to_)) return;
        if (at) {
            if (!shown_ && there_.value() < 0.05f) setTopLeftPosition(*at);
            to_ = *at;
        }
        shown_ = at.has_value();
        there_.set(shown_ ? 1.0f : 0.0f);
        if (shown_) setVisible(true);
        requestFrame();
    }
    void tick(double dt) override {
        if (ui.reducedMotion) there_.snap(there_.target());
        if (there_.step(dt)) requestFrame();
        if (getPosition() != to_) setTopLeftPosition(to_);
        opacity = std::clamp(there_.value(), 0.0f, 1.0f);
        slideY = 5.0f * (1.0f - opacity);
        if (!shown_ && !there_.moving() && isVisible()) setVisible(false);
    }
    void draw(Canvas& c) override {
        const Overdraw room(c, area());
        c.shadow({0.0f, 2.0f, area().w, area().h}, 7.0f, 9.0f, theme().shadow);
        c.box(area(), theme().popup, 7.0f);
        c.outline(area(), theme().line, 7.0f);
    }

private:
    std::vector<std::unique_ptr<IconButton>> buttons_;
    Spring there_{0.0f, 0.14f};
    juce::Point<int> to_;
    bool shown_ = false;
};

class AudioEditor final : public View, public ShortcutTarget, public DropTarget, public DockTools, public Locator {
public:
    explicit AudioEditor(UiContext& context);
    ~AudioEditor() override;

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void visibilityChanged() override;
    std::string hintText() override { return {}; }
    bool keyPressed(const juce::KeyPress& key) override;
    void mouseDown(const juce::MouseEvent& e) override;
    std::function<void()> actionFor(const std::string& id) override;

    bool canDrop(const DragItem& item, float x, float y) override;
    void drop(const DragItem& item, float x, float y) override;

    View* dockTools() override;
    std::optional<RectF> locate(TrackId track, ClipId clip, DeviceId device, bool scrollThere) override;

private:
    void takeSong(const DocumentChange& change);
    void showEmpty();
    void placeBar();
    void followPlayhead();

    // ---- What keys, menus and buttons do
    Range part() const;                                         // the selection, or the whole clip
    void act(PartAction action);
    void split();
    void slip(Tick by, double seconds);
    void zoomTo(Range range);
    void zoomToggle();
    void step(int by);
    void sliceToClips();
    void sliceToSampler();
    void openMenu(float x, float y);                            // in the waveform

    AudioModel model_{ui, *this};
    AudioTools tools_{ui, model_};
    WaveOverview overview_{ui, model_};
    WaveView wave_{ui, model_};
    ScrollView side_{ui};
    AudioInspector* inspector_ = nullptr;                       // in side_
    SelectionBar bar_;
    Spinner spinner_{ui};
    std::unique_ptr<EmptyState> empty_;
    AudioModel::Content emptyFor_ = AudioModel::Content::clip;
    ClipId clip_;
    std::uint64_t changes_ = 0;                                 // of the model, as last seen
    bool docked_ = false, chinese_ = true, waits_ = false;      // waits_: the user looks elsewhere, the playhead has to come back first
    std::optional<std::pair<double, double>> zoomedFrom_;       // what was on screen before zooming to the selection
    double seenStart_ = 0.0;
    Connection song_;
};

AudioEditor::AudioEditor(UiContext& context) : View(context), bar_(context, [this](PartAction action) { act(action); }) {
    id = "audio_clip";
    setWantsKeyboardFocus(true);
    auto inspector = std::make_unique<AudioInspector>(ui, model_);
    inspector_ = inspector.get();
    inspector_->onSliceToClips = [this] { sliceToClips(); };
    inspector_->onSliceToSampler = [this] { sliceToSampler(); };
    side_.setContent(std::move(inspector));
    side_.contentHeight = [](int) { return AudioInspector::kHeight; };
    side_.edge = &Theme::panel;
    tools_.onZoomClip = [this] { zoomToggle(); };
    tools_.onZoomAll = [this] { model_.axis.showAll(); requestFrame(); };
    tools_.onSplit = [this] { split(); };
    wave_.onMenu = [this](float x, float y) { openMenu(x, y); };
    spinner_.setSpinning(false);
    for (View* v : {static_cast<View*>(&overview_), static_cast<View*>(&wave_), static_cast<View*>(&side_), static_cast<View*>(&tools_), static_cast<View*>(&spinner_)}) addAndMakeVisible(v);
    wave_.addChildComponent(bar_);
    spinner_.setInterceptsMouseClicks(false, false);
    song_ = ui.watch->songChanged.connect([this](const DocumentChange& change, const ProjectDiff*) { takeSong(change); });
}

AudioEditor::~AudioEditor() {
    if (ui.overlay != nullptr && (ui.overlay->isOpenFor(*this) || ui.overlay->isOpenFor(wave_))) ui.overlay->close();
}

View* AudioEditor::dockTools() {
    if (!std::exchange(docked_, true)) resized();
    return &tools_;
}

std::optional<RectF> AudioEditor::locate(TrackId, ClipId clip, DeviceId device, bool scrollThere) {
    if (device || !clip || model_.clip() == nullptr || clip != model_.clip()->id) return std::nullopt;
    if (scrollThere) model_.axis.showAll();
    const RectF in = wave_.areaIn(*this), window = wave_.windowArea();
    return RectF{in.x + window.x, in.y + window.y, window.w, window.h};
}

// --------------------------------------------------------------------------------------------- layout
void AudioEditor::resized() {
    if (getWidth() <= 0 || getHeight() <= 0) return;
    auto r = getLocalBounds();
    if (!docked_) tools_.setBounds(r.removeFromTop(metrics::dockTabs));
    const bool clip = model_.content() == AudioModel::Content::clip;
    const bool side = clip && getWidth() >= 560, strip = clip && r.getHeight() >= 190;
    wave_.setVisible(clip);
    side_.setVisible(side);
    overview_.setVisible(strip);
    if (empty_) empty_->setBounds(r);
    if (!clip) return;
    r.removeFromBottom(kMargin);
    r.removeFromLeft(kMargin);
    if (!docked_) r.removeFromTop(0);
    else r.removeFromTop(2);
    if (side) side_.setBounds(r.removeFromRight(AudioInspector::kWidth).withTrimmedBottom(-kMargin + 2));
    else r.removeFromRight(kMargin);
    if (strip) {
        overview_.setBounds(r.removeFromTop(WaveOverview::kHeight));
        r.removeFromTop(4);
    }
    wave_.setBounds(r);
    spinner_.setBounds(wave_.getBounds().withSizeKeepingCentre(28, 28));
    side_.layOut();
    requestFrame();
}

void AudioEditor::draw(Canvas& c) {
    if (docked_) {
        c.rect({0.0f, 0.0f, area().w, area().h - theme().panelRadius}, theme().panel);
        gfx::BoxStyle foot;
        foot.fill = theme().panel;
        foot.radius = theme().panelRadius;
        foot.corners = gfx::bottomCorners;
        c.box({0.0f, area().h - 2.0f * theme().panelRadius, area().w, 2.0f * theme().panelRadius}, foot);
    } else {
        c.box(area(), theme().panel, theme().panelRadius);
    }
}

// What stands here while there is no recording, and what to do about it.
void AudioEditor::showEmpty() {
    const auto content = model_.content();
    if (content == emptyFor_ && chinese_ == ui.chinese) return;
    emptyFor_ = content;
    empty_.reset();
    UiContext* u = &ui;
    if (content == AudioModel::Content::clip) return;
    if (content == AudioModel::Content::midi) {
        empty_ = std::make_unique<EmptyState>(ui, "music-notes", Caption{"This clip has notes", "这是一个 MIDI 片段"}, Caption{"Its notes are edited in the piano roll. Recordings and samples open here.", "音符在钢琴卷帘里编辑；录音和采样在这里打开。"});
        empty_->setAction({"Open the piano roll", "打开钢琴卷帘"}, "piano-roll", [u] { u->run("ui_show", {{"panel", "piano_roll"}}); });
    } else if (content == AudioModel::Content::emptyTrack) {
        empty_ = std::make_unique<EmptyState>(ui, "waveform", Caption{"No recording on this track yet", "这条音轨还没有录音"}, Caption{"Drop an audio file here, or arm the track and record.", "把音频文件拖到这里，或者准备录音后开始录制。"});
        empty_->setAction({"Import audio", "导入音频"}, "download-simple", [u] { u->window.importFiles(); });
    } else {
        empty_ = std::make_unique<EmptyState>(ui, "waveform", Caption{"Pick an audio clip to edit it", "选一个音频片段来编辑"}, Caption{"Its range, fades, gain, pitch and speed are set here, and it can be sliced.", "在这里改它的范围、淡化、增益、音高和速度，也可以切片。"});
        empty_->setAction({"Import audio", "导入音频"}, "download-simple", [u] { u->window.importFiles(); });
    }
    empty_->id = "audio.empty";
    addAndMakeVisible(*empty_);
}

void AudioEditor::tick(double dt) {
    model_.refresh();
    const bool changed = std::exchange(changes_, model_.changes()) != model_.changes(), language = chinese_ != ui.chinese;      // also by what refreshed it in between
    const ClipId shown = model_.clip() != nullptr ? model_.clip()->id : ClipId{};
    if (shown != clip_) {
        clip_ = shown;
        wave_.letGo();
        wave_.clipChanged();
        zoomedFrom_.reset();
        waits_ = false;
    }
    if (changed || language) {
        showEmpty();
        if (language || wave_.isVisible() != (model_.content() == AudioModel::Content::clip) || empty_) resized();
        chinese_ = ui.chinese;
        tools_.refresh();
    }
    model_.tick(dt);
    followPlayhead();
    placeBar();
    // Decoding is usually so fast that a spinner would only flicker.
    const bool waiting = model_.clip() != nullptr && model_.recording() == AudioModel::Recording::loading && model_.picture.isEmpty();
    if (waiting) requestFrame();
    spinner_.setSpinning((waiting && ui.now - model_.loadingSince() > 0.25) || model_.audition.isPreparing());
}

void AudioEditor::takeSong(const DocumentChange& change) {
    const ClipId before = clip_;
    model_.refresh();
    if (model_.clip() == nullptr || model_.clip()->id != before) wave_.letGo();         // what it held is not there any more
    if (!isShowing() && !ui.reducedMotion) return;
    if (model_.clip() != nullptr && model_.clip()->id == before) wave_.songChanged(change);
}

void AudioEditor::visibilityChanged() {
    if (isVisible()) return;
    wave_.cancelDrag();
    model_.audition.stop();
}

// The buttons stand at the lower end of the selection as long as nothing is being dragged.
void AudioEditor::placeBar() {
    const RectF r = wave_.selectionArea();
    if (model_.clip() == nullptr || model_.selection.empty() || wave_.isDragging() || r.w < 1.0f) {
        bar_.place(std::nullopt);
        return;
    }
    const int x = std::clamp(static_cast<int>(r.cx()) - bar_.getWidth() / 2, 4, std::max(4, wave_.getWidth() - bar_.getWidth() - 4));
    bar_.place(juce::Point<int>(x, std::max(0, static_cast<int>(r.bottom()) - bar_.getHeight() - 14)));
}

void AudioEditor::followPlayhead() {
    const bool playing = ui.engine().transport().playing || model_.audition.isPlaying();
    const auto tick = model_.playhead();
    WaveAxis& axis = model_.axis;
    if (!playing || !tick || !ui.editor().followPlayhead || model_.clip() == nullptr || wave_.isDragging() || axis.isWhole()) {
        waits_ = false;
        seenStart_ = axis.targetStart();
        return;
    }
    const double place = model_.time().placeAt(*tick), visible = axis.targetEnd() - axis.targetStart(), at = (place - axis.targetStart()) / visible;
    const bool inside = at >= 0.0 && at <= 0.92;
    if (axis.targetStart() != seenStart_ && !inside) waits_ = true;             // the user has scrolled away
    seenStart_ = axis.targetStart();
    if (inside) waits_ = false;
    if (inside || waits_ || place < axis.low() || place > axis.high()) return;
    axis.scrollTo(place - 0.08 * visible, !ui.reducedMotion);
    seenStart_ = axis.targetStart();
    requestFrame();
}

// ---------------------------------------------------------------------------------------------- keys
bool AudioEditor::keyPressed(const juce::KeyPress& key) {
    using K = juce::KeyPress;
    if (key.isKeyCode(K::escapeKey) && wave_.cancelDrag()) return true;
    if (model_.clip() != nullptr && !key.getModifiers().isAnyModifierKeyDown()) {
        if (key.isKeyCode(K::leftKey) || key.isKeyCode(K::rightKey)) {
            step(key.isKeyCode(K::leftKey) ? -1 : 1);
            return true;
        }
        if (key.isKeyCode(K::pageUpKey) || key.isKeyCode(K::pageDownKey)) {
            model_.axis.scrollBy((key.isKeyCode(K::pageUpKey) ? -0.85 : 0.85) * model_.axis.width());
            requestFrame();
            return true;
        }
    }
    return runShortcut(ui, key, scope::audio | (ui.watch->proposal() != nullptr ? static_cast<unsigned>(scope::proposal) : 0u));
}

Range AudioEditor::part() const { return model_.selection.empty() ? Range{model_.clip()->start, model_.clip()->end()} : model_.selection; }

std::function<void()> AudioEditor::actionFor(const std::string& action) {
    if (model_.clip() == nullptr) return {};
    const bool selected = !model_.selection.empty();
    const Tick grid = ui.editor().grid > 0 ? ui.editor().grid : kTicks16th;
    if (action == "view.zoom_in") return [this] { wave_.zoomBy(1.5); };
    if (action == "view.zoom_out") return [this] { wave_.zoomBy(1.0 / 1.5); };
    if (action == "view.zoom_in_vertical") return [this] { model_.setZoomY(model_.zoomY() * 1.5f); };
    if (action == "view.zoom_out_vertical") return [this] { model_.setZoomY(model_.zoomY() / 1.5f); };
    if (action == "view.zoom_selection") return [this] { zoomToggle(); };
    if (action == "view.zoom_all") return [this] { model_.axis.showAll(); requestFrame(); };
    if (action == "loop.selection") return [this] { act(PartAction::loop); };
    if (action == "transport.to_selection") return [this] { ui.engine().setPosition(part().start); requestFrame(); };
    if (action == "edit.split") return [this] { split(); };
    if (action == "edit.join" && ui.editor().clips.size() > 1 && ui.editor().isSelected(model_.clip()->id)) return [this] { ui.run("audio_join"); };
    if (action == "edit.nudge_left") return [this, grid] { slip(-grid, 0.0); };
    if (action == "edit.nudge_right") return [this, grid] { slip(grid, 0.0); };
    if (action == "edit.nudge_left_fine") return [this] { slip(0, -0.005); };
    if (action == "edit.nudge_right_fine") return [this] { slip(0, 0.005); };
    if (action == "edit.select_all") return [this] { model_.selection = {model_.clip()->start, model_.clip()->end()}; requestFrame(); };
    if (action == "edit.select_none" && selected) return [this] { model_.selection = {}; requestFrame(); };
    if (action == "edit.delete" && selected) return [this] { act(PartAction::remove); };
    if (action == "edit.rename") return [this] { renameClip(ui, model_.clip()->id); };
    if (action == "menu.context") return [this] {
        const RectF at = model_.selection.empty() ? wave_.windowArea() : wave_.selectionArea();
        openMenu(at.cx(), at.cy());
    };
    return {};
}

void AudioEditor::mouseDown(const juce::MouseEvent& e) {
    Control::finishTyping(ui);
    takeFocus();
    View::mouseDown(e);
}

// To the next line of the grid, or to the next slice.
void AudioEditor::step(int by) {
    const double now = ui.engine().transport().tick;
    double to = -1.0;
    if (model_.showsCuts) {
        std::vector<Tick> stops = model_.cutTicks();
        stops.insert(stops.begin(), model_.clip()->start);
        for (const Tick t : stops) {
            const auto at = static_cast<double>(t);
            if (by > 0 && at > now + 1.0 && (to < 0.0 || at < to)) to = at;
            if (by < 0 && at < now - 1.0) to = std::max(to, at);
        }
    } else {
        const Tick grid = ui.editor().grid > 0 ? ui.editor().grid : kTicks16th;
        to = static_cast<double>(by > 0 ? snapTickDown(static_cast<Tick>(now), grid) + grid : snapTickUp(static_cast<Tick>(std::ceil(now)), grid) - grid);
    }
    if (to >= 0.0) ui.engine().setPosition(static_cast<Tick>(to));
    requestFrame();
}

void AudioEditor::zoomTo(Range range) {
    const double from = model_.time().placeAt(static_cast<double>(range.start)), to = model_.time().placeAt(static_cast<double>(range.end)), air = (to - from) * 0.03;
    model_.axis.show(from - air, to + air);
    requestFrame();
}

void AudioEditor::zoomToggle() {
    if (zoomedFrom_) {
        model_.axis.show(zoomedFrom_->first, zoomedFrom_->second);
        zoomedFrom_.reset();
        requestFrame();
        return;
    }
    zoomedFrom_ = std::pair{model_.axis.targetStart(), model_.axis.targetEnd()};
    zoomTo(part());
}

// --------------------------------------------------------------------------------------------- edits
void AudioEditor::split() {
    const auto at = static_cast<Tick>(std::llround(ui.engine().transport().tick));
    if (!model_.selection.empty()) {
        act(PartAction::split);
        return;
    }
    const Clip& c = *model_.clip();
    if (at <= c.start || at >= c.end()) {
        if (ui.overlay != nullptr) ui.overlay->toast(ui.tr("Put the playhead inside of the clip first", "先把播放头放到片段里"));
        return;
    }
    ui.run("clip_split", {{"clip", c.id.str()}, {"at", barBeat(ui.project(), at)}});
}

void AudioEditor::slip(Tick by, double seconds) {
    const ClipTime time = model_.time();
    const double begin = time.begin() + (by != 0 ? time.placeAt(static_cast<double>(model_.clip()->start + by)) - time.begin() : seconds);
    const ClipId id = model_.clip()->id;
    // Holding the key is one step for undo.
    ui.edit(ui.tr("Slip clip", "滑移片段"), "audio.slip." + id.str(), [&](Project& p) {
        if (Clip* c = p.editClip(id)) c->audio.offsetSeconds = time.offsetFor(std::clamp(begin, 0.0, time.seconds()));
    });
}

void AudioEditor::act(PartAction action) {
    if (model_.clip() == nullptr) return;
    const Range range = part();
    ClipId next = model_.clip()->id;
    const auto open = [this](ClipId id) {
        model_.selection = {};
        if (ui.project().findClip(id) != nullptr) model_.openClip(id);
    };
    switch (action) {
        case PartAction::play:
            if (model_.audition.isActive()) model_.audition.stop();
            else model_.audition.play(model_.song(), *model_.clip(), range.start, range.end);
            break;
        case PartAction::loop: ui.run("loop_set", {{"start", barBeat(ui.project(), range.start)}, {"end", barBeat(ui.project(), range.end)}}); break;
        case PartAction::crop:
            model_.editNow(ui.tr("Crop clip", "裁剪片段"), [&](Project& p, ClipId id) -> Result<void> {
                if (const auto r = edit::resizeClip(p, id, edit::Edge::end, range.end); !r) return r.error();
                if (const auto r = edit::resizeClip(p, id, edit::Edge::start, range.start); !r) return r.error();
                return {};
            });
            model_.selection = {};
            break;
        case PartAction::split:
            if (model_.editNow(ui.tr("Cut out", "切出一段"), [&](Project& p, ClipId id) -> Result<void> {
                    const auto piece = cutOut(p, id, range.start, range.end);
                    if (!piece) return piece.error();
                    next = *piece;
                    return {};
                }))
                open(next);
            break;
        case PartAction::mute:
            if (model_.editNow(ui.tr("Mute a part", "静音一段"), [&](Project& p, ClipId id) -> Result<void> {
                    const auto piece = cutOut(p, id, range.start, range.end);
                    if (!piece) return piece.error();
                    next = *piece;
                    edit::ClipChanges mute;
                    mute.muted = true;
                    return edit::setClips(p, {*piece}, mute);
                }))
                open(next);
            break;
        case PartAction::remove: {
            const TrackId track = model_.track()->id;
            if (!model_.editNow(ui.tr("Delete a part", "删除一段"), [&](Project& p, ClipId id) -> Result<void> {
                    const auto piece = cutOut(p, id, range.start, range.end);
                    if (!piece) return piece.error();
                    return edit::removeClips(p, {*piece});
                }))
                break;
            // Stays with what is left of the clip: the part before, else the one behind.
            if (ui.project().findClip(next) == nullptr)
                if (const Track* t = ui.project().findTrack(track))
                    for (const auto& c : t->clips)
                        if (c->start >= range.start && c->type == ClipType::audio) {
                            next = c->id;
                            break;
                        }
            open(next);
            break;
        }
    }
    requestFrame();
}

void AudioEditor::sliceToClips() {
    std::vector<ClipId> pieces;
    const auto at = model_.cutTicks();
    if (at.empty() || !model_.editNow(ui.tr("Slice clip", "切开片段"), [&](Project& p, ClipId id) -> Result<void> {
            auto cut = cutClip(p, id, at);
            if (!cut) return cut.error();
            pieces = std::move(*cut);
            return {};
        }))
        return;
    auto& e = ui.editor();
    e.clips = pieces;
    e.notify();
    if (ui.overlay == nullptr) return;
    UiContext* u = &ui;
    const std::string count = std::to_string(pieces.size());
    ui.overlay->toast(ui.chinese ? "切成了 " + count + " 个片段" : count + " clips", Overlay::Tone::success, ui.tr("Undo", "撤销"), [u] { u->run("edit_undo"); });
}

void AudioEditor::sliceToSampler() {
    Sliced made;
    const std::string name = model_.clip()->name.empty() ? model_.media() != nullptr ? model_.media()->name : std::string() : model_.clip()->name;
    if (!model_.editNow(ui.tr("Slice to sampler", "切片到采样器"), [&](Project& p, ClipId id) -> Result<void> {
            const auto done = audioclip::sliceToSampler(p, id, model_.cuts(), ui.chinese ? name + " 切片" : name + " slices");
            if (!done) return done.error();
            made = *done;
            return {};
        }))
        return;
    if (ui.overlay == nullptr) return;
    UiContext* u = &ui;
    const std::string count = std::to_string(made.pieces);
    ui.overlay->toast(ui.chinese ? count + " 片已放到新轨道的采样器里" : count + " slices are on the keys of a sampler, on a new track", Overlay::Tone::success, ui.tr("Show", "打开"), [u, made] {
        if (u->project().findClip(made.clip) == nullptr) return;
        auto& e = u->editor();
        e.clip = made.clip;
        e.track = made.track;
        e.tracks.clear();
        e.notes.clear();
        e.clips = {made.clip};
        e.notify();
        u->run("ui_show", {{"panel", "step_grid"}});
    });
}

// ---------------------------------------------------------------------------------------------- menu
void AudioEditor::openMenu(float x, float y) {
    if (ui.overlay == nullptr || model_.clip() == nullptr) return;
    const Clip& clip = *model_.clip();
    const ClipId id = clip.id;
    const juce::Component::SafePointer<AudioEditor> alive(this);
    const auto here = static_cast<Tick>(std::llround(std::max(0.0, model_.time().tickAt(model_.axis.placeAt(x)))));
    const auto mine = [alive](std::function<void(AudioEditor&)> fn) {
        return [alive, fn = std::move(fn)] { if (alive != nullptr && alive->model_.clip() != nullptr) fn(*alive); };
    };
    std::vector<MenuItem> items;
    if (!model_.selection.empty() && here >= model_.selection.start && here < model_.selection.end) {
        for (const auto& entry : kPartActions) {
            items.push_back(item(ui.tr(entry.en, entry.zh), entry.icon, mine([action = entry.action](AudioEditor& e) { e.act(action); })));
            items.back().danger = entry.action == PartAction::remove;
        }
        items.push_back(item(ui.tr("Zoom to the selection", "放大到所选"), "arrows-out-line-horizontal", mine([](AudioEditor& e) { e.zoomTo(e.part()); })));
        items.push_back(MenuItem::line());
    }
    const bool inside = here > clip.start && here < clip.end();
    items.push_back(item(ui.tr("Split here", "在这里切开"), "scissors", mine([here](AudioEditor& e) { e.ui.run("clip_split", {{"clip", e.model_.clip()->id.str()}, {"at", barBeat(e.ui.project(), here)}}); })));
    items.push_back(item(ui.tr("Fade in up to here", "淡入到这里"), {}, mine([here](AudioEditor& e) {
        edit::ClipChanges changes;
        changes.fadeIn = here - e.model_.clip()->start;
        e.model_.changeNow(e.ui.tr("Fade in", "淡入"), changes);
    })));
    items.push_back(item(ui.tr("Fade out from here", "从这里淡出"), {}, mine([here](AudioEditor& e) {
        edit::ClipChanges changes;
        changes.fadeOut = e.model_.clip()->end() - here;
        e.model_.changeNow(e.ui.tr("Fade out", "淡出"), changes);
    })));
    for (std::size_t i = items.size() - 3; i < items.size(); ++i) items[i].enabled = inside;
    const Tick period = clip.loop ? clip.loopLength : 0;
    const Tick local = here - clip.start + clip.offset;
    const Tick sourceAt = period > 0 ? floorMod(local, period) : local;
    const Tick span = period > 0 ? period : clip.length + clip.offset;
    std::vector<AudioAnchor> points = clip.audio.warp;
    if (!points.empty()) points.pop_back();   // the fixed end belongs to the edit operation
    std::vector<MenuItem> anchors;
    const auto add = [&](std::string title, std::vector<AudioAnchor> changed) {
        Json list = Json::array();
        for (const auto& point : changed) list.push_back({{"at", ticksToBeats(point.at)}, {"source", ticksToBeats(point.source)}});
        anchors.push_back(commandItem(ui, "clip_warp", {{"clip", id.str()}, {"anchors", std::move(list)}}, {}, std::move(title)));
    };
    // Move a transient to the playhead, or pin it so neighbouring edits cannot move it.
    if (inside && sourceAt > 0 && sourceAt < span) {
        const Tick source = static_cast<Tick>(std::llround(warpTick(clip.audio.warp, static_cast<double>(sourceAt))));
        const auto setPoint = [&](std::string label, Tick at) {
            auto changed = points;
            std::erase_if(changed, [&](const auto& point) { return point.at == sourceAt; });
            changed.push_back({at, source});
            std::sort(changed.begin(), changed.end(), [](const auto& a, const auto& b) { return a.at < b.at; });
            add(std::move(label), std::move(changed));
            anchors.back().enabled = at > 0 && at < span;
        };
        setPoint(ui.label("audio.pin"), sourceAt);
        const Tick destination = static_cast<Tick>(std::llround(ui.engine().transport().tick));
        setPoint(ui.label("audio.playhead"), sourceAt + destination - here);
        const Tick nearest = wave_.nearestGrid(here);
        setPoint(ui.label("audio.grid"), sourceAt + nearest - here);
    }
    if (!points.empty()) {
        const auto near = std::min_element(points.begin(), points.end(), [sourceAt](const AudioAnchor& a, const AudioAnchor& b) { return std::abs(a.at - sourceAt) < std::abs(b.at - sourceAt); });
        points.erase(near);
        add(ui.label("audio.remove"), std::move(points));
        add(ui.label("audio.reset"), {});
    }
    if (!anchors.empty()) items.push_back(submenu(ui.label("audio.warp"), "arrows-out-line-horizontal", std::move(anchors)));
    items.push_back(submenu(ui.tr("Normalise", "归一化"), "arrow-line-up", inspector_->normaliseMenu()));
    const auto transcribe = [alive, id, range = part()](bool piano) {
        if (alive && alive->ui.editor().clip == id) previewNotes(*alive, id, range.start, range.end, piano);
    };
    items.push_back(submenu(model_.selection.empty() ? ui.label("transcribe.clip") : ui.label("transcribe.range"), "music-notes",
        {item(ui.label("transcribe.melody"), "waveform", [transcribe] { transcribe(false); }),
         item(ui.label("transcribe.piano"), "piano-keys", [transcribe] { transcribe(true); })}));
    items.push_back(item(ui.tr("Hear the whole recording", "试听整个素材"), "headphones", mine([](AudioEditor& e) { e.model_.audition.playFile(e.model_.song(), e.model_.media() != nullptr ? e.model_.media()->id : MediaId{}); })));
    items.push_back(MenuItem::line());
    for (auto& entry : clipMenu(ui, id)) items.push_back(std::move(entry));
    ui.overlay->showContextMenu(std::move(items), wave_, x, y);
}

// ---------------------------------------------------------------------------------------------- drops
bool AudioEditor::canDrop(const DragItem& item, float, float) {
    if (contentOf(item) != DragContent::audio || model_.content() == AudioModel::Content::clip) return false;
    if (model_.content() == AudioModel::Content::emptyTrack && model_.track() != nullptr) return canDropOnTrack(ui, item, model_.track()->id);
    return canDropAsNewTrack(ui, item);
}

void AudioEditor::drop(const DragItem& item, float, float) {
    if (model_.content() == AudioModel::Content::emptyTrack && model_.track() != nullptr) dropOnTrack(ui, item, model_.track()->id);
    else dropAsNewTrack(ui, item, {}, static_cast<Tick>(std::max(0.0, ui.engine().transport().tick)));
}

}  // namespace

}  // namespace bitlody::ui::audioclip

namespace bitlody::ui {

std::unique_ptr<View> createAudioEditor(UiContext& ui) { return std::make_unique<audioclip::AudioEditor>(ui); }

}  // namespace bitlody::ui
