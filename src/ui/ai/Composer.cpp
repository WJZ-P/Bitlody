#include "ui/ai/Composer.h"

#include "ui/ai/Texts.h"
#include "ui/controls/Paint.h"
#include "ui/overlay/Shortcuts.h"
#include "ui/song/SongMenus.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::ai {

namespace fonts = gfx::fonts;
using assistant::Mode;
using assistant::Service;
using assistant::Subject;

namespace {

constexpr int kChip = 22, kButton = 28, kFoot = 34;

struct ModeText { const char *icon, *en, *zh, *noteEn, *noteZh; };
constexpr ModeText kModes[] = {
    {"lightning", "Edit directly", "直接修改", "applies at once, one undo takes it back", "马上生效，可以一步撤销"},
    {"git-branch", "Suggest", "先给建议", "nothing changes until you accept", "你接受后才会生效"},
    {"hand", "Ask me", "每次都问", "you allow every edit", "每次修改前先征求同意"},
};
const ModeText& textOf(Mode m) { return kModes[static_cast<std::size_t>(m)]; }

struct Choice { const char *id, *en, *zh; };
constexpr Choice kEfforts[] = {{"low", "Quick", "快速"}, {"medium", "Balanced", "均衡"}, {"high", "Thorough", "深入"}};
constexpr Choice kCodeModels[] = {{"", "As set in Claude Code", "按 Claude Code 的设置"}, {"opus", "Opus", "Opus"}, {"sonnet", "Sonnet", "Sonnet"}, {"haiku", "Haiku", "Haiku"}};

}  // namespace

std::string subjectIcon(UiContext& ui, const Subject& s) {
    const Project& song = ui.project();
    switch (s.kind) {
        case Subject::Kind::track:
            if (const auto id = TrackId::parse(s.id))
                if (const Track* t = song.findTrack(*id)) return trackIcon(*t);
            break;
        case Subject::Kind::clip:
            if (const auto id = ClipId::parse(s.id))
                if (const Clip* c = song.findClip(*id)) return c->type == ClipType::audio ? "waveform" : "piano-roll";
            break;
        case Subject::Kind::device:
            if (const auto id = DeviceId::parse(s.id))
                if (const Device* d = song.findDevice(*id)) return deviceIcon(*d);
            break;
        case Subject::Kind::bars: return "arrows-out-line-horizontal";
        case Subject::Kind::notes: return "music-notes";
    }
    return "tag";
}

Tint subjectTint(UiContext& ui, const Subject& s) {
    const Project& song = ui.project();
    const Track* owner = nullptr;
    if (const auto track = TrackId::parse(s.id)) owner = song.findTrack(*track);
    else if (const auto clip = ClipId::parse(s.kind == Subject::Kind::notes ? s.id.substr(6) : s.id)) {
        const Clip* c = song.findClip(*clip, &owner);
        if (c != nullptr && c->color >= 0) return Tint::track(c->color);
    } else if (const auto device = DeviceId::parse(s.id)) song.findDevice(*device, &owner);
    return owner != nullptr ? Tint::track(owner->color) : Tint(&Theme::accent);
}

// ------------------------------------------------------------------------------------ MentionList
MentionList::MentionList(UiContext& context) : View(context) {
    id = "ai.mentions";
    setVisible(false);
}

void MentionList::show(std::vector<Subject> found) {
    const bool wasOpen = isOpen();
    found_ = std::move(found);
    at_ = 0;
    place_.set(0.0f);
    if (!wasOpen) place_.snap(0.0f);
    setVisible(isOpen());
    requestFrame();
}

void MentionList::move(int by) {
    if (!isOpen()) return;
    const int n = static_cast<int>(found_.size());
    at_ = (at_ + by + n) % n;
    place_.set(static_cast<float>(at_));
    requestFrame();
}

void MentionList::choose() {
    if (!isOpen()) return;
    const Subject chosen = found_[static_cast<std::size_t>(at_)];
    show({});
    if (const auto tell = onChoose) tell(chosen);
}

void MentionList::tick(double dt) {
    if (ui.reducedMotion) place_.snap(place_.target());
    else if (place_.step(dt)) requestFrame();
}

int MentionList::rowAt(float y) const noexcept { return std::max(0, std::min(static_cast<int>((y - 5.0f) / static_cast<float>(kRow)), static_cast<int>(found_.size()) - 1)); }

void MentionList::draw(Canvas& c) {
    const Theme& t = theme();
    gfx::BoxStyle s;
    s.fill = t.popup;
    s.radius = t.popupRadius;
    s.border = t.line;
    s.shadow = t.shadow;
    s.shadowBlur = 12.0f;
    s.shadowY = 4.0f;
    {
        const Overdraw room(c, area());
        c.box(area(), s);
    }
    const float row = static_cast<float>(kRow);
    c.setSnap(false);
    c.box({4.0f, 5.0f + place_ * row, area().w - 8.0f, row}, t.accentSoft, 5.0f);
    c.setSnap(true);
    for (std::size_t i = 0; i < found_.size(); ++i) {
        const Subject& f = found_[i];
        const float y = 5.0f + static_cast<float>(i) * row;
        c.icon(subjectIcon(ui, f), 12.0f, y + 6.0f, 13.0f, subjectTint(ui, f).in(t));
        std::string detail;
        if (f.kind == Subject::Kind::clip) detail = barsText(ui, f.first, f.last);
        else if (f.kind == Subject::Kind::device) detail = ui.tr("device", "设备");
        else if (f.kind == Subject::Kind::track) detail = ui.tr("track", "轨道");
        const float tail = c.measure(fonts::small, detail);
        c.textIn(fonts::body, {32.0f, y, area().w - 32.0f - tail - 20.0f, row}, f.label(ui.chinese), t.text);
        c.textIn(fonts::small, {area().w - tail - 12.0f, y, tail + 2.0f, row}, detail, t.textFaint);
    }
}

void MentionList::mouseMove(const juce::MouseEvent& e) {
    if (!isOpen()) return;
    if (const int row = rowAt(mouseY(e)); row != at_) move(row - at_);
}

void MentionList::mouseUp(const juce::MouseEvent& e) {
    View::mouseUp(e);
    if (!isOpen() || !area().contains(mouseX(e), mouseY(e))) return;
    move(rowAt(mouseY(e)) - at_);
    choose();
}

// ------------------------------------------------------------------------------------------ field
// The box around the whole composer is its face.
class Composer::Field final : public TextArea {
public:
    using TextArea::TextArea;
    void draw(Canvas& c) override {
        const gfx::ScopedAlpha dim(c, fade());
        drawText(c);
    }

protected:
    RectF textArea() const override { return {6.0f, 5.0f, std::max(0.0f, area().w - 16.0f), std::max(0.0f, area().h - 10.0f)}; }
    std::string describe() const override { return tooltip; }
    // For the status bar only: `hint` would also come up as a tooltip and cover what the text is about.
    std::string hintText() override { return ui.tr("Enter sends · Shift+Enter starts a line · @ mentions a track or clip", "回车发送 · Shift+回车换行 · @ 提到轨道或片段"); }
};

// --------------------------------------------------------------------------------------- composer
Composer::Composer(UiContext& context, assistant::Assistant& assistant)
    : View(context), assistant_(assistant), field_(std::make_unique<Field>(context, Caption{"What should this song become?", "想让这首歌变成什么样？"})), mentions_(context),
      add_(context, "plus", {"Mention something in the song\t@", "提到歌曲里的内容\t@"}, Button::Look::flat), mode_(context, {}), model_(context, {}), send_(context, Caption(), "paper-plane-tilt.fill", Button::Look::primary) {
    id = "ai.composer";
    field_->id = "ai.input";
    field_->returnCommits = true;
    field_->commitsOnLeave = false;
    field_->onKey = [this](const juce::KeyPress& k) { return key(k); };
    field_->onChange = [this](const std::string&) { typed(); };
    field_->onCommit = [this](const std::string&) { send(); };
    add_.id = "ai.mention";
    add_.iconSize = 13.0f;
    add_.onClick = [this] {
        const std::string text = field_->text();
        const bool apart = field_->caret() > 0 && !text.empty() && text.back() != ' ' && text.back() != '\n';
        startTyping();
        field_->insertTextAtCaret(apart ? " @" : "@");
    };
    mode_.id = "ai.mode";
    mode_.flat = true;
    mode_.makeMenu = [this] { return modeMenu(); };
    model_.id = "ai.model";
    model_.flat = true;
    model_.makeMenu = [this] { return modelMenu(); };
    model_.setTip({"Who answers", "由谁回答"});
    send_.id = "ai.send";
    send_.round = true;
    send_.tint = &Theme::ai;
    send_.iconSize = 14.0f;
    send_.onClick = [this] { press(); };
    for (Control* b : {static_cast<Control*>(&add_), static_cast<Control*>(&mode_), static_cast<Control*>(&model_), static_cast<Control*>(&send_)}) b->focusable = false;
    for (View* v : {static_cast<View*>(field_.get()), static_cast<View*>(&add_), static_cast<View*>(&mode_), static_cast<View*>(&model_), static_cast<View*>(&send_)}) addAndMakeVisible(*v);
    mentions_.onChoose = [this](const Subject& s) { mention(s); };
    refresh();
}

Composer::~Composer() = default;

void Composer::refresh() {
    const Project& song = ui.project();
    if (!chosen_) subjects_ = assistant::selectedSubjects(song, ui.editor());
    showTags();

    const ModeText& m = textOf(assistant_.mode());
    mode_.icon = m.icon;
    mode_.setText({m.en, m.zh});
    mode_.setTip({std::string(m.en) + ": " + m.noteEn, std::string(m.zh) + "：" + m.noteZh});
    const auto& setup = assistant_.setup();
    std::string model = assistant::modelName(setup.model());
    if (setup.service == Service::claudeCode && setup.codeModel.empty()) model = "Claude Code";
    else if (setup.service == Service::claudeCode) model = ui.tr("Claude Code · ", "Claude Code · ") + setup.codeModel;
    model_.setText(Caption(model));
    field_->placeholder = assistant_.isBusy() ? Caption{"Add something, it is read after this step", "可以继续补充，做完这一步就看"} : Caption{"What should this song become?", "想让这首歌变成什么样？"};
    if (stopping_ != stops()) {
        stopping_ = !stopping_;
        send_.setIcon(stopping_ ? "stop.fill" : "paper-plane-tilt.fill");
    }
    send_.setTip(stopping_ ? Caption{"Stop\tEsc", "停止\tEsc"} : Caption{"Send\tEnter", "发送\tEnter"});
    send_.setEnabled(stopping_ || !field_->isEmpty());
    resized();
    requestFrame();
}

// ---- Tags
void Composer::showTags() {
    std::vector<Subject> things;
    for (auto it = subjects_.begin(); it != subjects_.end();) {
        auto s = assistant::subjectOf(ui.project(), ui.editor(), *it);
        if (s) {
            things.push_back(std::move(*s));
            ++it;
        } else {
            it = subjects_.erase(it);               // deleted in the meantime
        }
    }
    const bool same = things.size() == tags_.size() && std::equal(things.begin(), things.end(), tags_.begin(), [&](const Subject& s, const Tag& t) { return s.id == t.id && s.label(ui.chinese) == t.label; });
    if (same) return;
    const std::size_t before = tags_.size();
    tags_.clear();
    for (const auto& s : things) {
        Tag tag{s.id, s.label(ui.chinese), nullptr};
        tag.chip = std::make_unique<Chip>(ui, Caption(tag.label), subjectIcon(ui, s));
        tag.chip->id = "ai.tag." + s.id;
        tag.chip->tint = subjectTint(ui, s);
        tag.chip->focusable = false;
        tag.chip->hint = ui.tr("The AI looks at this first · × removes it", "AI 会先看这里 · 点 × 移除");
        tag.chip->onRemove = [this, id = s.id] { juce::MessageManager::callAsync([self = juce::Component::SafePointer<Composer>(this), id] { if (self != nullptr) self->removeTag(id); }); };
        if (s.kind != Subject::Kind::bars) tag.chip->onClick = [this, id = s.kind == Subject::Kind::notes ? s.id.substr(6) : s.id] {
            if (ui.session.ui.reveal) ui.session.ui.reveal(TrackId::parse(id).value_or(TrackId{}), ClipId::parse(id).value_or(ClipId{}), DeviceId::parse(id).value_or(DeviceId{}));
        };
        addAndMakeVisible(*tag.chip);
        tags_.push_back(std::move(tag));
    }
    if ((before == 0) != tags_.empty() || tags_.size() > 1 || before > 1)
        if (onResize) onResize();
    resized();
}

void Composer::removeTag(const std::string& id) {
    chosen_ = true;
    subjects_.erase(std::remove(subjects_.begin(), subjects_.end(), id), subjects_.end());
    showTags();
    requestFrame();
}

void Composer::attach(const std::vector<std::string>& subjects, const std::string& text) {
    if (!subjects.empty()) {
        subjects_ = subjects;
        chosen_ = true;
    } else if (!text.empty()) {                     // a question of its own
        subjects_.clear();
        chosen_ = true;
    } else {
        chosen_ = false;
    }
    if (!text.empty()) put(text);
    refresh();
    startTyping();
}

void Composer::put(const std::string& text) {
    field_->replaceAll(text);
    field_->select(field_->getTotalNumChars(), field_->getTotalNumChars());
    if (onResize) onResize();
}

void Composer::startTyping() { field_->startTyping(false); }
bool Composer::isTyping() const { return field_->hasFocus(); }
bool Composer::isEmpty() const { return field_->isEmpty(); }

// ---- Sending
bool Composer::stops() const { return assistant_.isBusy() && field_->isEmpty(); }

void Composer::press() {
    if (stops()) assistant_.stop();
    else send();
}

void Composer::send() {
    const std::string text = field_->text();
    if (assistant::trimmed(text).empty()) return;
    if (!assistant_.isReady()) {
        if (onSetup) onSetup();
        return;
    }
    std::vector<Subject> about;
    for (const auto& id : subjects_)
        if (auto s = assistant::subjectOf(ui.project(), ui.editor(), id)) about.push_back(std::move(*s));
    mentions_.show({});
    field_->clear();
    chosen_ = false;
    assistant_.send(text, std::move(about));
    refresh();
    if (onSent) onSent();
}

// ---- Keys. The field sees them first, and only when no input method is in the middle of a word.
bool Composer::key(const juce::KeyPress& k) {
    if (field_->isComposing()) return false;
    const auto mods = k.getModifiers();
    const bool plain = !mods.isAnyModifierKeyDown();
    if (mentions_.isOpen() && plain) {
        if (k.isKeyCode(juce::KeyPress::upKey) || k.isKeyCode(juce::KeyPress::downKey)) {
            mentions_.move(k.isKeyCode(juce::KeyPress::upKey) ? -1 : 1);
            return true;
        }
        if (k.isKeyCode(juce::KeyPress::returnKey) || k.isKeyCode(juce::KeyPress::tabKey)) {
            mentions_.choose();
            return true;
        }
        if (k.isKeyCode(juce::KeyPress::escapeKey)) {
            mentions_.show({});
            mentionFrom_ = -1;
            return true;
        }
    }
    const bool proposal = ui.session.proposals().pending() != nullptr;
    if (k.isKeyCode(juce::KeyPress::escapeKey) && plain) {
        // The text stays: Esc in a chat does not mean "forget what I wrote".
        if (assistant_.isBusy()) assistant_.stop();
        else if (!proposal || !runShortcut(ui, "ai.reject")) field_->leaveFocus();
        return true;
    }
    if (proposal && plain && k.isKeyCode(juce::KeyPress::tabKey)) return runShortcut(ui, "ai.accept");
    if (proposal && mods.isCommandDown() && field_->isEmpty()) {
        if (k.isKeyCode(juce::KeyPress::returnKey)) return runShortcut(ui, "ai.accept");
        if (k.isKeyCode(juce::KeyPress::backspaceKey)) return runShortcut(ui, "ai.reject");
    }
    if (plain && k.isKeyCode(juce::KeyPress::upKey) && field_->isEmpty()) {
        const auto& all = assistant_.conversation().entries;
        const auto last = std::find_if(all.rbegin(), all.rend(), [](const assistant::Entry& e) { return e.kind == assistant::Entry::Kind::user; });
        if (last == all.rend()) return false;
        put(last->text);
        return true;
    }
    return false;
}

// "@ba|" -> looks for "ba".
void Composer::typed() {
    const std::string before = fromJuce(field_->getTextInRange({0, field_->caret()}));
    std::vector<Subject> found;
    mentionFrom_ = -1;
    if (const auto at = before.rfind('@'); at != std::string::npos && before.size() - at <= 40 && before.find('\n', at) == std::string::npos) {
        // In "me@example" it is not meant; behind a Chinese character it is.
        const bool starts = at == 0 || before[at - 1] == ' ' || before[at - 1] == '\n' || (static_cast<unsigned char>(before[at - 1]) & 0x80u) != 0;
        const std::string wanted = before.substr(at + 1);
        if (starts && (wanted.empty() || wanted.back() != ' ')) {
            found = assistant::findSubjects(ui.project(), ui.editor(), wanted, 7);
            if (!found.empty()) mentionFrom_ = toJuce(before.substr(0, at)).length();
        }
    }
    const bool changes = found.size() != mentions_.count();
    mentions_.show(std::move(found));
    if (stopping_ != stops() || send_.isEnabled() != (stopping_ || !field_->isEmpty())) refresh();
    if ((changes || field_->idealHeight(1, 8) != fieldHeight_) && onResize) onResize();
}

void Composer::mention(const Subject& s) {
    if (mentionFrom_ >= 0) {
        field_->select(mentionFrom_, field_->caret());
        field_->insertTextAtCaret(toJuce("@" + s.label(ui.chinese) + " "));
        mentionFrom_ = -1;
    }
    mentions_.show({});
    if (!chosen_) subjects_.clear();                // now it is about this, not about what happens to be selected
    chosen_ = true;
    if (std::find(subjects_.begin(), subjects_.end(), s.id) == subjects_.end()) subjects_.push_back(s.id);
    showTags();
    startTyping();
}

void Composer::insert(const std::string& text) {
    startTyping();
    const std::string now = field_->text();
    field_->insertTextAtCaret(toJuce((now.empty() || now.back() == ' ' ? "" : " ") + text + " "));
}

// ---- Menus
std::vector<MenuItem> Composer::modeMenu() {
    std::vector<MenuItem> items;
    for (const Mode m : {Mode::direct, Mode::propose, Mode::ask}) {
        const ModeText& text = textOf(m);
        MenuItem i = item(ui.tr(std::string(text.en) + " · " + text.noteEn, std::string(text.zh) + " · " + text.noteZh), text.icon, [this, m] { assistant_.setMode(m); });
        i.checked = m == assistant_.mode();
        items.push_back(std::move(i));
    }
    return items;
}

void Composer::setModel(const std::string& model) {
    auto s = assistant_.setup();
    (s.service == Service::claudeCode ? s.codeModel : s.service == Service::claudeKey ? s.claudeModel : s.otherModel) = model;
    assistant_.configure(std::move(s));
}

void Composer::setEffort(const std::string& effort) {
    auto s = assistant_.setup();
    s.effort = effort;
    assistant_.configure(std::move(s));
}

std::vector<MenuItem> Composer::modelMenu() {
    const auto& setup = assistant_.setup();
    std::vector<MenuItem> items;
    const auto add = [&](const std::string& id, const std::string& text, bool now) {
        MenuItem i = item(text, {}, [this, id] { setModel(id); });
        i.checked = now;
        items.push_back(std::move(i));
    };
    if (setup.service == Service::claudeKey) {
        for (const auto& m : assistant::claudeModels()) add(m.id, m.name + " · " + say(ui, m.note), m.id == setup.claudeModel);
        if (assistant::findModel(setup.claudeModel) == nullptr) add(setup.claudeModel, setup.claudeModel, true);
    } else if (setup.service == Service::claudeCode) {
        for (const auto& m : kCodeModels) add(m.id, ui.tr(m.en, m.zh), setup.codeModel == m.id);
    }
    if (setup.service == Service::claudeKey || setup.service == Service::claudeCode) {
        std::vector<MenuItem> efforts;
        for (const auto& e : kEfforts) {
            MenuItem i = item(ui.tr(e.en, e.zh), {}, [this, id = std::string(e.id)] { setEffort(id); });
            i.checked = setup.effort == e.id;
            efforts.push_back(std::move(i));
        }
        items.push_back(MenuItem::line());
        items.push_back(submenu(ui.tr("How long it thinks", "思考深度"), "brain", std::move(efforts)));
        items.push_back(MenuItem::line());
    }
    items.push_back(item(setup.service == Service::other ? ui.tr("Choose another model...", "换一个模型…") : ui.tr("Use another service...", "换一项服务…"), "plugs", [this] { if (onSetup) onSetup(); }));
    return items;
}

// ---- Things that are dropped here
bool Composer::canDrop(const DragItem& item, float, float) {
    if (item.label.empty() && item.kind != "file") return false;
    drop_.set(1.0f);
    requestFrame();
    return true;
}

void Composer::dragLeft() {
    drop_.set(0.0f);
    requestFrame();
}

void Composer::drop(const DragItem& item, float, float) {
    dragLeft();
    if (item.kind == "chain") {
        if (!chosen_) subjects_.clear();
        chosen_ = true;
        for (const auto& d : item.data.value("devices", Json::array()))
            if (d.is_string() && std::find(subjects_.begin(), subjects_.end(), d.get<std::string>()) == subjects_.end()) subjects_.push_back(d.get<std::string>());
        refresh();
        startTyping();
        return;
    }
    if (item.kind == "file") {
        std::string text;
        for (const auto& p : item.data.value("paths", Json::array()))
            if (p.is_string()) text += (text.empty() ? "" : ", ") + ("\"" + p.get<std::string>() + "\"");
        if (text.empty()) text = "\"" + item.data.value("path", item.label) + "\"";
        insert(text);
        return;
    }
    insert("\"" + item.label + "\"");
}

// ---- Layout and looks
int Composer::heightFor(int width, int most) {
    const int inner = width - 20 - 16;
    int chips = 0, x = 0;
    for (const auto& tag : tags_) {
        const int w = std::min(tag.chip->idealWidth(), inner);
        if (x == 0 || x + w > inner) {              // the first one of a line
            x = 0;
            chips += kChip + 3;
        }
        x += w + 5;
    }
    field_->setSize(inner + 6, std::max(1, field_->getHeight()));       // the rows depend on the width
    const int rest = 2 + 8 + chips + kFoot + 12;
    fieldHeight_ = field_->idealHeight(1, 8);
    const int rows = std::max(1, (most - rest - 12) / 18);
    return rest + field_->idealHeight(1, std::min(8, rows));
}

void Composer::resized() {
    const RectF b = box();
    if (b.empty()) return;
    const int left = static_cast<int>(b.x) + 8, right = static_cast<int>(b.right()) - 8;
    int x = left, y = static_cast<int>(b.y) + 8;
    for (const auto& tag : tags_) {
        const int w = std::min(tag.chip->idealWidth(), right - left);
        if (x > left && x + w > right) {
            x = left;
            y += kChip + 3;
        }
        tag.chip->setBounds(x, y, w, kChip);
        x += w + 5;
    }
    if (!tags_.empty()) y += kChip + 3;
    const int foot = static_cast<int>(b.bottom()) - kFoot;
    field_->setBounds(left - 4, y - 1, right - left + 6, std::max(20, foot - y + 1));
    send_.setBounds(right - kButton + 2, static_cast<int>(b.bottom()) - kButton - 5, kButton, kButton);
    const int row = static_cast<int>(b.bottom()) - 30;
    add_.setBounds(left - 2, row, 24, 24);
    const int room = std::max(0, send_.getX() - 6 - (add_.getRight() + 2));
    // Where there is no room for both texts, the icon of the mode has to be enough.
    static constexpr int kJustIcon = 44;
    const int modeWidth = std::min(room, mode_.idealWidth() + 2 + model_.idealWidth() <= room ? mode_.idealWidth() : kJustIcon);
    mode_.setBounds(add_.getRight() + 2, row, modeWidth, 24);
    model_.setBounds(mode_.getRight() + 2, row, std::max(0, std::min(model_.idealWidth(), room - modeWidth - 2)), 24);
}

void Composer::tick(double dt) {
    focus_.set(field_->hasFocus() ? 1.0f : 0.0f);
    for (Spring* s : {&focus_, &drop_}) {
        if (ui.reducedMotion) s->snap(s->target());
        else if (s->step(dt)) requestFrame();
    }
}

void Composer::draw(Canvas& c) {
    const Theme& t = theme();
    const RectF b = box();
    c.box(b, t.inset, 10.0f);
    const float lit = std::max(focus_.value(), drop_.value());
    if (drop_ > 0.01f) c.box(b, t.ai.fade(0.12f * drop_), 10.0f);
    c.outline(b, t.line.fade(0.6f).mix(t.ai, std::clamp(lit, 0.0f, 1.0f)), 10.0f);
}

void Composer::mouseDown(const juce::MouseEvent& e) {
    View::mouseDown(e);
    if (box().contains(mouseX(e), mouseY(e)) && !e.mods.isPopupMenu()) startTyping();
}

}  // namespace bitlody::ui::ai
