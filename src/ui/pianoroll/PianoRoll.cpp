#include "ui/pianoroll/PianoRoll.h"

#include "engine/graph/SongTime.h"
#include "ui/Particles.h"
#include "ui/SongWatch.h"
#include "ui/controls/Controls.h"
#include "ui/pianoroll/Actions.h"
#include "ui/pianoroll/Lanes.h"
#include "ui/pianoroll/Menus.h"
#include "ui/pianoroll/NoteArea.h"
#include "ui/pianoroll/RollKeys.h"
#include "ui/pianoroll/RollRuler.h"
#include "ui/pianoroll/RollToolbar.h"
#include "ui/pianoroll/Transform.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <bitset>
#include <cmath>
#include <initializer_list>
#include <unordered_map>
#include <utility>

namespace bitlody::ui::roll {

namespace {
constexpr int kBarsOfNewClip = 4;
}  // namespace

PianoRoll::PianoRoll(UiContext& context) : View(context), roll_(context), painter_(roll_), compare_(context) {
    id = "piano_roll";
    ruler_ = std::make_unique<RollRuler>(ui, roll_);
    keys_ = std::make_unique<RollKeys>(ui, roll_);
    notes_ = std::make_unique<NoteArea>(ui, roll_, painter_);
    lanes_ = std::make_unique<LaneStack>(ui, roll_, kKeys);
    menus_ = std::make_unique<RollMenus>(roll_, *this, *lanes_);
    toolbar_ = std::make_unique<RollToolbar>(ui, roll_, *menus_, *lanes_, *ruler_);
    acrossBar_ = std::make_unique<ScrollBar>(ui, across_, false);
    downBar_ = std::make_unique<ScrollBar>(ui, down_, true);
    nothing_ = std::make_unique<EmptyState>(ui, "piano-keys", Caption{"No clip is open", "还没有打开片段"}, Caption{"Click a clip in the arrangement, or start with a new one.", "在编曲区点一个片段，或者新建一个，马上开始画音符。"});
    nothing_->setAction({"New clip", "新建片段"}, "plus", [this] { createClip(); }).id = "roll.create";
    audio_ = std::make_unique<EmptyState>(ui, "waveform", Caption{"This is an audio clip", "这是音频片段"}, Caption{"It has a waveform instead of notes.", "它里面是波形，不是音符。"});
    audio_->setAction({"Open the audio editor", "打开音频编辑"}, "waveform", [this] { ui.run("ui_show", {{"panel", "audio_clip"}}); });

    lanes_->onResize = [this] {
        layOut();
        toolbar_->refresh();
    };
    toolbar_->onLayout = [this] { layOut(); };
    notes_->onMenu = [this](View& owner, float x, float y) {
        if (ui.overlay != nullptr) ui.overlay->showContextMenu(menus_->context(owner, x, y, painter_.otherAt(roll_.time.toContent(x), roll_.pitchAt(roll_.rows.toContent(y)))), owner, x, y);
    };
    ruler_->onMenu = [this](float x, float y, Tick at) {
        auto items = menus_->ruler(at);
        items.push_back(toolbar_->chordNames());
        if (ui.overlay != nullptr) ui.overlay->showContextMenu(std::move(items), *ruler_, x, y);
    };
    acrossBar_->onMove = [this] {
        roll_.time.scrollTo(roll_.time.low() + across_.position() / roll_.time.scale(), false);
        roll_.followPaused = roll_.transport.playing;
    };
    downBar_->onMove = [this] { roll_.rows.scrollTo(down_.position() / roll_.rows.scale(), false); };
    auto& bar = toolbar_->proposal();
    bar.onListen = [this] { compare(); };
    bar.onAccept = [this] { actionFor("ai.accept")(); };
    bar.onReject = [this] { actionFor("ai.reject")(); };

    for (View* v : std::initializer_list<View*>{ruler_.get(), keys_.get(), notes_.get(), lanes_.get(), toolbar_.get(), acrossBar_.get(), downBar_.get()}) addAndMakeVisible(v);
    addChildComponent(*nothing_);
    addChildComponent(*audio_);

    connections_.push_back(ui.watch->songChanged.connect([this](const DocumentChange& change, const ProjectDiff* diff) { songChanged(change, diff); }));
    connections_.push_back(ui.watch->proposalChanged.connect([this] { proposalChanged(); }));
    connections_.push_back(ui.editor().changed.connect([this] { editorChanged(); }));
    painter_.songChanged();
    proposalChanged();
    showWhatIsThere();
}

PianoRoll::~PianoRoll() {
    connections_.clear();                       // the clean-up below changes the song once more
    if (roll_.stroke != nullptr && ui.overlay != nullptr) ui.overlay->close();      // a panel with sliders that works on the notes
    cancelGestures();
    compare_.end();
    laying_ = true;                             // the children go one by one, and each of them would ask for a new layout
}

// ------------------------------------------------------------------------------------------- news
void PianoRoll::songChanged(const DocumentChange& change, const ProjectDiff* diff) {
    // The piano roll itself is at work; what the hand moves needs no animation.
    const bool mine = (roll_.stroke != nullptr && roll_.stroke->isApplying()) || compare_.isSwitching(), own = mine && !compare_.isSwitching() && roll_.stroke->followsHand();
    if (change.kind == DocumentChange::Kind::load) {
        abandonGestures();
        compare_.abandon();
        roll_.audition.stop();
        beforeZoom_ = zoomed_ = std::nullopt;
    } else if (roll_.stroke != nullptr && !mine) {
        roll_.stroke->noteForeignChange();
    }
    const bool another = roll_.refresh();
    if (roll_.clip() == nullptr) abandonGestures();
    ruler_->songChanged(diff);
    painter_.songChanged();

    if (diff != nullptr && roll_.clip() != nullptr && !another) {
        const auto notes = std::find_if(diff->notes.begin(), diff->notes.end(), [&](const NoteChanges& n) { return n.clip == roll_.clipId(); });
        // What the hand is doing follows it without delay; only the way back after Esc glides.
        const bool undo = change.kind == DocumentChange::Kind::undo, history = !mine && (undo || change.kind == DocumentChange::Kind::redo);
        if (notes != diff->notes.end() && (!own || undo)) {
            roll_.motion.change(*notes, history, change.actor.isAi() && !history);        // it is the user who undoes what an AI did
            if (history) notes_->showChange(*notes);
        }
    }
    showWhatIsThere();
    proposalChanged();
    if (roll_.stroke == nullptr) toolbar_->refresh();
    requestFrame();
}

void PianoRoll::editorChanged() {
    // Switched on again it follows at once, even if the user has just looked elsewhere.
    if (ui.editor().followPlayhead != std::exchange(following_, ui.editor().followPlayhead)) roll_.followPaused = false;
    const ClipId wanted = ui.editor().clip;
    if (wanted != roll_.clipId() || roll_.clipsChanged()) {
        // When the clip was just deleted this comes in the middle of that change: then there is nothing to put back,
        // and doing so would bring back what somebody else has deleted.
        if (&roll_.song() != &ui.project()) abandonGestures();
        else cancelGestures();
        if (roll_.refresh()) heard_ = ui.engine().transport().tick;
        beforeZoom_ = zoomed_ = std::nullopt;
        ruler_->songChanged(nullptr);
        painter_.songChanged();
        proposalChanged();
        showWhatIsThere();
        layOut();
        notes_->refreshHover();
    } else {
        roll_.readSelection();
    }
    if (roll_.stroke == nullptr) toolbar_->refresh();
    requestFrame();
}

void PianoRoll::proposalChanged() {
    painter_.songChanged();
    ProposalBar& bar = toolbar_->proposal();
    const Proposal* pending = ui.watch->proposal();
    if (compare_.isActive() && pending == nullptr) compare_.decided();
    const NoteChanges* changes = painter_.proposed();
    const bool asks = pending != nullptr && ((changes != nullptr && roll_.clip() != nullptr) || compare_.isActive());
    if (changes != nullptr && asks) proposed_ = *changes;
    if (asks) {
        bar.show(proposed_, pending->state == Proposal::State::drafting);
    } else if (bar.isVisible()) {
        const auto& all = ui.session.proposals().all();
        const bool rejected = !all.empty() && all.back()->state == Proposal::State::rejected;
        if (pending == nullptr && rejected && proposed_.clip == roll_.clipId()) painter_.crumbleProposal(proposed_, *notes_);
        bar.setVisible(false);
        proposed_ = {};
    }
    bar.setListening(compare_.isActive(), compare_.isAfter());
    toolbar_->resized();
    requestFrame();
}

void PianoRoll::showWhatIsThere() {
    const bool there = roll_.clip() != nullptr, was = notes_->isVisible();
    for (View* v : std::initializer_list<View*>{ruler_.get(), keys_.get(), notes_.get(), acrossBar_.get(), downBar_.get()}) v->setVisible(there);
    nothing_->setVisible(!there && !roll_.isAudio());
    audio_->setVisible(roll_.isAudio());
    if (there != was) layOut();                 // shows or hides the lanes
}

void PianoRoll::visibilityChanged() {
    if (isVisible()) {
        requestFrame();
        return;
    }
    cancelGestures();
    compare_.end();
    roll_.audition.stop();
}

bool PianoRoll::cancelGestures() {
    const bool notes = notes_->cancelGesture(), lanes = lanes_->cancelDrag(), ruler = ruler_->cancelDrag();
    return notes || lanes || ruler;
}

void PianoRoll::abandonGestures() {
    if (roll_.stroke != nullptr) roll_.stroke->abandon();       // also that of a panel with sliders
    notes_->abandonGesture();
    lanes_->abandonDrag();
    ruler_->abandonDrag();
}

// ------------------------------------------------------------------------------------------ layout
View* PianoRoll::dockTools() { return toolbar_.get(); }

void PianoRoll::layOut() {
    const int w = getWidth(), h = getHeight();
    if (w <= 0 || h <= 0 || laying_ || toolbar_ == nullptr) return;
    laying_ = true;
    const bool ownTools = toolbar_->getParentComponent() == this;
    const int tools = ownTools ? RollToolbar::kHeight : 0;
    if (ownTools) toolbar_->setBounds(0, 0, w, tools);
    toolbar_->proposal().setBrief(!ownTools);           // the dock asks for the decision itself
    const int left = kMargin + kKeys, right = std::max(left + 40, w - kMargin);
    const int ruler = RollRuler::kHeight + (ruler_->showsChords() ? RollRuler::kChordHeight : 0);
    const int top = tools + (ownTools ? 0 : 1) + ruler + 2, space = std::max(20, h - kMargin - top);
    // The notes come first: in a low panel the lanes give way.
    int lanes = std::min(lanes_->wantedHeight(), std::max(0, space - 90));
    if (lanes < 36) lanes = 0;
    const int bottom = top + space - lanes;
    ruler_->setBounds(left, top - 2 - ruler, right - left, ruler);
    keys_->setBounds(kMargin, top, kKeys - 2, bottom - top);
    notes_->setBounds(left, top, right - left, bottom - top);
    lanes_->setVisible(lanes > 0 && roll_.clip() != nullptr);
    lanes_->setBounds(kMargin, bottom, right - kMargin, lanes);
    lanes_->layOut(lanes);
    acrossBar_->setBounds(left, bottom - ScrollBar::kThickness, right - left - ScrollBar::kThickness, ScrollBar::kThickness);
    downBar_->setBounds(right - ScrollBar::kThickness, top, ScrollBar::kThickness, bottom - top - ScrollBar::kThickness);
    nothing_->setBounds(0, tools, w, h - tools);
    audio_->setBounds(0, tools, w, h - tools);
    roll_.setSize(right - left, bottom - top);
    laying_ = false;
    requestFrame();
}

void PianoRoll::syncBars() {
    const Axis &time = roll_.time, &rows = roll_.rows;
    if (!acrossBar_->isDragged()) {
        across_.setExtent((time.high() - time.low()) * time.scale(), time.length());
        const double at = (time.start() - time.low()) * time.scale();
        if (std::abs(at - across_.position()) > 0.5) acrossBar_->wake();
        across_.moveTo(at, false);
    }
    if (!downBar_->isDragged()) {
        down_.setExtent(128.0 * rows.scale(), rows.length());
        const double at = rows.start() * rows.scale();
        if (std::abs(at - down_.position()) > 0.5) downBar_->wake();
        down_.moveTo(at, false);
    }
}

// ------------------------------------------------------------------------------------------- frame
void PianoRoll::tick(double dt) {
    roll_.transport = ui.engine().transport();
    const TransportInfo& transport = roll_.transport;
    if (transport.playing) {
        const LoopRange& loop = roll_.song().loop;
        constexpr double kNear = 2.0 * static_cast<double>(kTicksPerBeat);
        if (!wasPlaying_) roll_.loopPass = 0;
        else if (loop.enabled && transport.tick < heard_ && static_cast<double>(loop.end) - heard_ < kNear && transport.tick - static_cast<double>(loop.start) < kNear) ++roll_.loopPass;
        // After a stall or a jump nothing in between counts as heard.
        const double way = transport.tick - heard_;
        // The first frame comes a little after the start; what was right at the start counts as well.
        constexpr double kStart = 0.25 * static_cast<double>(kTicksPerBeat);
        if (way >= 0.0 && way < (wasPlaying_ ? kNear : kStart)) listen(wasPlaying_ ? heard_ : heard_ - 1.0, transport.tick);
        else listen(transport.tick - std::clamp(dt * transport.bpm * static_cast<double>(kTicksPerBeat) / 60.0, 1.0, kStart), transport.tick);
        follow();
        requestFrame();
    } else {
        roll_.followPaused = false;
    }
    heard_ = transport.tick;
    wasPlaying_ = transport.playing;
    if (compare_.isActive()) {
        compare_.tick();
        if (!compare_.isActive()) proposalChanged();
    }

    if (ui.reducedMotion) {
        roll_.time.finish();
        roll_.rows.finish();
    }
    bool moving = roll_.time.step(dt);
    moving |= roll_.rows.step(dt);
    moving |= roll_.motion.step(dt, ui.reducedMotion);
    moving |= roll_.snapFlash.step(dt);
    roll_.audition.tick(dt);
    roll_.grid.update(ui.editor(), roll_.time.targetScale());
    painter_.tick(dt);
    keys_->follow(transport.playing ? painter_.sounding(transport.tick) : std::bitset<128>());
    syncBars();
    if (moving) requestFrame();
}

// Turns the page when the playhead reaches nine tenths of the view; then it is at the first tenth.
void PianoRoll::follow() {
    if (!ui.editor().followPlayhead || roll_.followPaused || roll_.gripped || roll_.clip() == nullptr) return;
    const double tick = roll_.transport.tick, length = roll_.time.length() / roll_.time.targetScale(), at = (tick - roll_.time.targetStart()) / length;
    if (tick < static_cast<double>(roll_.firstTick()) || tick >= static_cast<double>(roll_.lastTick())) return;
    if (at < 0.0 || at > 0.9) roll_.time.scrollTo(tick - 0.1 * length, !ui.reducedMotion, Axis::kPage);
}

// Notes that have begun to sound since the last frame light up.
void PianoRoll::listen(double from, double to) {
    const Clip* clip = roll_.clip();
    if (clip == nullptr || clip->muted || roll_.track()->mute || (roll_.song().anySolo() && !roll_.track()->solo)) return;
    const double swing = roll_.song().swing;
    int sparks = 8;
    roll_.visit(from - static_cast<double>(kTicks16th), to + 1.0, [&](const Shown& s) {
        const double at = engine::swungTick(s.start, swing);
        if (!s.heard || s.note->muted || at <= from || at > to || !roll_.willSound(s)) return;
        roll_.motion.hit(s.note->id, s.pass);
        const RectF r = painter_.areaOf(s);
        if (ui.particles == nullptr || ui.reducedMotion || sparks-- <= 0 || r.x < 0.0f || r.x > notes_->area().w || r.y < 0.0f || r.y > notes_->area().h) return;
        const auto p = ui.particles->getLocalPoint(notes_.get(), juce::Point<float>(r.x + 2.0f, r.y));
        ui.particles->sparkle(p.x, p.y, theme().track(roll_.colorIndex()).base.lighter(0.35f), 5);
    });
}

void PianoRoll::draw(Canvas& c) { c.box(area(), theme().panel, theme().panelRadius); }

std::optional<RectF> PianoRoll::locate(TrackId, ClipId clip, DeviceId device, bool) {
    if (device || !clip || clip != roll_.clipId() || !isVisible()) return std::nullopt;
    return notes_->areaIn(*this);
}

// ----------------------------------------------------------------------------------------- actions
void PianoRoll::createClip() {
    const Project& song = ui.project();
    // On the selected track if it plays notes, otherwise on the first that does.
    const Track* track = song.findTrack(ui.editor().track);
    if (track == nullptr || track->type != TrackType::instrument) {
        const auto it = std::find_if(song.tracks.begin(), song.tracks.end(), [](const auto& t) { return t->type == TrackType::instrument; });
        track = it != song.tracks.end() ? &**it : nullptr;
    }
    // At the playhead, or in the first gap behind it that is long enough.
    const TempoMap tempo(song);
    int bar = tempo.barIndexAt(static_cast<Tick>(ui.engine().transport().tick));
    if (track != nullptr)
        for (const auto& c : track->clips)
            if (c->end() > tempo.barStart(bar) && c->start < tempo.barStart(bar + kBarsOfNewClip)) bar = tempo.barIndexAt(c->end() - 1) + 1;

    ui.doc().beginGroup(EditInfo(ui.tr("New clip", "新建片段")));
    std::string id = track != nullptr ? track->id.str() : std::string();
    if (id.empty())
        if (const auto added = ui.ask("track_add", {{"type", "instrument"}}); added.ok()) id = added->data.value("track", std::string());
    const CommandResult clip = ui.ask("clip_add", {{"track", id}, {"at", std::to_string(bar + 1)}, {"length", std::to_string(kBarsOfNewClip) + " bars"}});
    ui.doc().endGroup();
    if (clip.ok()) ui.run("ui_select", {{"clip", clip->data.value("clip", std::string())}});
}

void PianoRoll::openMenu() {
    float x = notes_->area().cx(), y = notes_->area().cy();
    const auto selected = roll_.selection();
    if (!selected.empty()) {
        roll_.revealNotes({selected.front()}, false);
        if (const Note* n = roll_.find(selected.front())) {
            const RectF r = painter_.areaOf(roll_.frame().toSong(n->start, roll_.frame().passAt(static_cast<Tick>(roll_.time.targetStart()))), n->length, n->pitch);
            x = std::clamp(r.x + std::min(r.w, 20.0f), 0.0f, notes_->area().w);
            y = std::clamp(r.bottom(), 0.0f, notes_->area().h);
        }
    }
    notes_->onMenu(*notes_, x, y);
}

void PianoRoll::zoomToSelection() {
    const auto now = [this] { return Look{roll_.time.targetStart(), roll_.time.targetScale(), roll_.rows.targetStart(), roll_.rows.targetScale()}; };
    const bool smooth = !ui.reducedMotion;
    if (beforeZoom_ && zoomed_ && std::abs(now().start - zoomed_->start) < 1.0 && now().scale == zoomed_->scale) {
        roll_.time.place(beforeZoom_->start, beforeZoom_->scale, smooth);
        roll_.rows.place(beforeZoom_->top, beforeZoom_->row, smooth);
        beforeZoom_ = zoomed_ = std::nullopt;
        return;
    }
    const SongRange range = selectedRange(roll_);
    if (range.empty()) return;
    beforeZoom_ = now();
    const double extra = static_cast<double>(range.end - range.start) * 0.06;
    roll_.time.show(static_cast<double>(range.start) - extra, static_cast<double>(range.end) + extra, smooth);
    const int low = range.low, high = range.high;
    const double row = std::clamp(roll_.rows.length() / (high - low + 5.0), roll_.rows.smallest(), roll_.rows.largest());
    roll_.rows.place(127.5 - 0.5 * (low + high) - roll_.rows.length() / row * 0.5, row, smooth);
    zoomed_ = now();
    requestFrame();
}

void PianoRoll::setGrid(Tick ticks) {
    ui.editor().grid = ticks;
    ui.editor().notify();
}

void PianoRoll::compare() {
    // From a little before the first note that changes.
    Tick first = roll_.frame().start;
    bool any = false;
    const auto look = [&](const Note& n) {
        const Tick at = roll_.frame().toSong(n.start, 0);
        first = any ? std::min(first, at) : at;
        any = true;
    };
    for (const auto& n : proposed_.added) look(n);
    for (const auto& n : proposed_.removed) look(n);
    for (const auto& n : proposed_.changed) look(n.second);
    cancelGestures();
    compare_.toggle(std::max<Tick>(0, roll_.tempo().barStart(roll_.tempo().barIndexAt(first))));
    proposalChanged();
}

bool PianoRoll::keyPressed(const juce::KeyPress& key) {
    if (key == juce::KeyPress::escapeKey && cancelGestures()) return true;
    return runShortcut(ui, key, scope::roll | (toolbar_->proposal().isVisible() ? static_cast<unsigned>(scope::proposal) : 0u));
}

std::function<void()> PianoRoll::actionFor(const std::string& wanted) {
    using Self = PianoRoll;
    // needs: 0 nothing, 1 a clip, 2 notes, 3 selected notes
    struct Entry { int needs; std::function<void(Self&)> run; };
    const auto tool = [](Tool t) {
        return [t](Self& s) {
            s.roll_.brush = false;
            s.ui.editor().rollTool = t;
            s.ui.editor().notify();
        };
    };
    const auto flip = [](bool EditorState::*what) {
        return [what](Self& s) {
            s.ui.editor().*what = !(s.ui.editor().*what);
            s.ui.editor().notify();
        };
    };
    const auto grid = [](Tick ticks) { return [ticks](Self& s) { s.setGrid(ticks); }; };
    const auto zoom = [](bool time, double factor) {
        return [time, factor](Self& s) {
            Axis& axis = time ? s.roll_.time : s.roll_.rows;
            // Around the playhead when it can be seen, otherwise around the middle.
            const double at = s.roll_.time.toView(s.roll_.transport.tick), middle = axis.length() * 0.5;
            axis.zoomAt(factor, time && at > 0.0 && at < axis.length() ? at : middle, !s.ui.reducedMotion);
            s.requestFrame();
        };
    };
    static const std::unordered_map<std::string, Entry> table = {
        {"edit.cut", {3, [](Self& s) { cutSelected(s.roll_); }}},
        {"edit.copy", {3, [](Self& s) { copyNotes(s.roll_); }}},
        {"edit.paste", {1, [](Self& s) { pasteNotes(s.roll_, false); }}},
        {"edit.paste_in_place", {1, [](Self& s) { pasteNotes(s.roll_, true); }}},
        {"edit.duplicate", {3, [](Self& s) { duplicateNotes(s.roll_); }}},
        {"edit.delete", {3, [](Self& s) { deleteNotes(s.roll_); }}},
        {"edit.select_all", {2, [](Self& s) { selectAll(s.roll_); }}},
        {"edit.select_none", {3, [](Self& s) { s.roll_.select({}); }}},
        {"edit.rename", {1, [](Self& s) { renameClip(s.ui, s.roll_.clipId()); }}},
        {"edit.split", {2, [](Self& s) { splitAtPlayhead(s.roll_); }}},
        {"edit.join", {2, [](Self& s) { joinNotes(s.roll_); }}},
        {"edit.mute", {2, [](Self& s) { s.ui.run("notes_mute", onNotes(s.roll_)); }}},
        {"edit.quantize", {2, [](Self& s) { quantizeNotes(s.roll_); }}},
        {"edit.quantize_options", {2, [](Self& s) { openTransform(s.roll_, quantizeTransform(), *s.notes_, {s.notes_->area().cx() - 146.0f, 8.0f, 292.0f, 1.0f}); }}},
        {"edit.nudge_left", {3, [](Self& s) { nudgeNotes(s.roll_, -1.0); }}},
        {"edit.nudge_right", {3, [](Self& s) { nudgeNotes(s.roll_, 1.0); }}},
        {"edit.nudge_left_fine", {3, [](Self& s) { nudgeNotes(s.roll_, -0.1); }}},
        {"edit.nudge_right_fine", {3, [](Self& s) { nudgeNotes(s.roll_, 0.1); }}},
        {"grid.snap", {0, flip(&EditorState::snap)}},
        {"grid.adaptive", {0, grid(0)}},
        {"grid.triplets", {0, flip(&EditorState::triplets)}},
        {"grid.1", {0, grid(3840)}},
        {"grid.2", {0, grid(1920)}},
        {"grid.4", {0, grid(960)}},
        {"grid.8", {0, grid(480)}},
        {"grid.16", {0, grid(240)}},
        {"grid.32", {0, grid(120)}},
        {"grid.64", {0, grid(60)}},
        {"tool.select", {0, tool(Tool::select)}},
        {"tool.draw", {0, tool(Tool::draw)}},
        {"tool.paint", {0, [](Self& s) {
             s.roll_.brush = true;
             s.ui.editor().rollTool = Tool::draw;
             s.ui.editor().notify();
         }}},
        {"tool.erase", {0, tool(Tool::erase)}},
        {"tool.split", {0, tool(Tool::split)}},
        {"tool.mute", {0, tool(Tool::mute)}},
        {"tool.toggle", {0, [tool](Self& s) { tool(s.ui.editor().rollTool == Tool::draw ? Tool::select : Tool::draw)(s); }}},
        {"view.zoom_in", {1, zoom(true, 1.3)}},
        {"view.zoom_out", {1, zoom(true, 1.0 / 1.3)}},
        {"view.zoom_in_vertical", {1, zoom(false, 1.2)}},
        {"view.zoom_out_vertical", {1, zoom(false, 1.0 / 1.2)}},
        {"view.zoom_selection", {1, [](Self& s) { s.zoomToSelection(); }}},
        {"view.zoom_all", {1, [](Self& s) { s.roll_.showAll(!s.ui.reducedMotion); s.requestFrame(); }}},
        {"note.up", {2, [](Self& s) { transposeNotes(s.roll_, 1); }}},
        {"note.down", {2, [](Self& s) { transposeNotes(s.roll_, -1); }}},
        {"note.octave_up", {2, [](Self& s) { transposeNotes(s.roll_, 12); }}},
        {"note.octave_down", {2, [](Self& s) { transposeNotes(s.roll_, -12); }}},
        {"note.previous", {2, [](Self& s) { stepSelection(s.roll_, -1, false); }}},
        {"note.next", {2, [](Self& s) { stepSelection(s.roll_, 1, false); }}},
        {"select.extend_left", {2, [](Self& s) { stepSelection(s.roll_, -1, true); }}},
        {"select.extend_right", {2, [](Self& s) { stepSelection(s.roll_, 1, true); }}},
        {"note.shorter", {3, [](Self& s) { s.ui.run("notes_shorter"); }}},
        {"note.longer", {3, [](Self& s) { s.ui.run("notes_longer"); }}},
        {"note.louder", {2, [](Self& s) { changeVelocity(s.roll_, 5); }}},
        {"note.softer", {2, [](Self& s) { changeVelocity(s.roll_, -5); }}},
        {"note.legato", {2, [](Self& s) { s.ui.run("notes_legato", onNotes(s.roll_)); }}},
        {"note.strum", {2, [](Self& s) { openTransform(s.roll_, strumTransform(), *s.notes_, {s.notes_->area().cx() - 146.0f, 8.0f, 292.0f, 1.0f}); }}},
        {"note.rotate_left", {2, [](Self& s) { rotateNotes(s.roll_, -1); }}},
        {"note.rotate_right", {2, [](Self& s) { rotateNotes(s.roll_, 1); }}},
        {"roll.ghost_notes", {0, flip(&EditorState::ghostNotes)}},
        {"roll.scale_snap", {0, flip(&EditorState::scaleSnap)}},
        {"transport.follow", {0, flip(&EditorState::followPlayhead)}},
        {"transport.to_selection", {1, [](Self& s) { seekToSelection(s.roll_); }}},
        {"loop.selection", {1, [](Self& s) { loopSelection(s.roll_); }}},
        {"menu.context", {1, [](Self& s) { s.openMenu(); }}},
    };
    // While before and after are compared the proposal is in the song for a while: take it out before deciding.
    if (wanted == "ai.accept" || wanted == "ai.reject") {
        if (!toolbar_->proposal().isVisible()) return {};
        return [this, command = wanted == "ai.accept" ? "proposal_accept" : "proposal_reject"] {
            compare_.end();
            ui.run(command);
        };
    }
    if (wanted == "ai.compare") return toolbar_->proposal().isVisible() ? std::function<void()>([this] { compare(); }) : nullptr;
    const auto it = table.find(wanted);
    if (it == table.end()) return {};
    const int needs = it->second.needs;
    if (needs >= 1 && roll_.clip() == nullptr) return {};
    if (needs >= 2 && roll_.notes().empty() && !roll_.jointSelection() && !(roll_.multiClip() && wanted == "edit.select_all")) return {};
    if (needs >= 3 && !roll_.hasSelection()) return {};
    const juce::Component::SafePointer<PianoRoll> safe(this);
    // Single-clip transformations would act on just one voice, or even its unselected notes
    // when the box only touched the other voices. Consume their shortcut without doing either.
    if (roll_.jointSelection() && needs >= 2 && wanted != "edit.delete" && wanted != "edit.select_all" && wanted != "edit.select_none" &&
        !wanted.starts_with("edit.nudge_") && wanted != "note.up" && wanted != "note.down" && !wanted.starts_with("note.octave_") &&
        wanted != "note.louder" && wanted != "note.softer") {
        return [safe] {
            if (safe != nullptr && safe->ui.overlay != nullptr)
                safe->ui.overlay->toast(safe->ui.tr("Select notes in one clip for this operation.", "这个操作需要先选中单个片段内的音符。"));
        };
    }
    return [safe, run = &it->second.run] {
        if (safe != nullptr) (*run)(*safe);
    };
}

}  // namespace bitlody::ui::roll

namespace bitlody::ui {

std::unique_ptr<View> createPianoRoll(UiContext& ui) { return std::make_unique<roll::PianoRoll>(ui); }

}  // namespace bitlody::ui
