#include "ui/ai/AiPanel.h"

#include "ui/Panels.h"
#include "ui/SongWatch.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bitlody::ui::ai {

namespace {
constexpr const char* kLayout = "ai.panel";         // {"activity": 195, "open": true}
}  // namespace

AiPanel::AiPanel(UiContext& context, assistant::AssistantOptions options)
    : View(context), assistant_(context.session, std::move(options)), edits_(context), header_(context, assistant_), transcript_(context, assistant_, edits_), question_(context), proposal_(context), activity_(context, edits_), composer_(context, assistant_),
      setup_(context, assistant_), chinese_(context.chinese) {
    id = "ai_panel";
    const Json layout = ui.session.settings().get<Json>(kLayout, Json::object());
    if (const auto h = layout.find("activity"); h != layout.end() && h->is_number()) activity_.setListHeight(h->get<int>());
    if (const auto o = layout.find("open"); o != layout.end() && o->is_boolean()) activity_.setOpen(o->get<bool>());

    for (View* v : {static_cast<View*>(&transcript_), static_cast<View*>(&setup_), static_cast<View*>(&header_), static_cast<View*>(&activity_), static_cast<View*>(&composer_)}) addAndMakeVisible(*v);
    addChildComponent(question_);                   // these two show themselves
    addChildComponent(proposal_);
    addChildComponent(composer_.mentions());

    header_.onSetup = [this] { showSetup(true); };
    header_.isTyping = [this] { return composer_.isTyping() && !composer_.isEmpty(); };
    transcript_.onAsk = [this](const std::string& text) {
        composer_.put(text);
        composer_.send();
    };
    transcript_.onEdit = [this](const std::string& text) {
        composer_.put(text);
        composer_.startTyping();
    };
    transcript_.onShow = [this](std::uint64_t activity) { activity_.show(activity); };
    transcript_.hasPlace = [this](std::uint64_t activity) { return activity_.hasPlace(activity); };
    transcript_.onSetup = [this] { showSetup(true); };
    question_.onAnswer = [this](assistant::Consent consent) { assistant_.answer(consent); };
    activity_.isInternal = [this](std::uint64_t activity) { return assistant_.isInternal(activity); };
    activity_.onResize = [this] { resized(); };
    activity_.onResizeEnd = [this] { saveLayout(); };
    composer_.onSetup = [this] { showSetup(true); };
    composer_.onSent = [this] { transcript_.toEnd(); };
    composer_.onResize = [this] { resized(); };
    setup_.onDone = [this] {
        showSetup(false);
        composer_.startTyping();
    };
    setup_.onBack = [this] { showSetup(false); };

    // Whoever drags something must not have the song changed under the hand.
    assistant_.userIsBusy = [this] { return ui.pressed != nullptr || (ui.overlay != nullptr && ui.overlay->dragging() != nullptr); };
    ui.askAi = [this](std::vector<std::string> subjects, std::string text) { ask(subjects, text); };

    connections_.push_back(assistant_.changed.connect([this] { changed(); }));
    connections_.push_back(ui.editor().changed.connect([this] { changed(); }));
    connections_.push_back(ui.watch->songChanged.connect([this](const DocumentChange&, const ProjectDiff*) {
        proposal_.refresh();
        changed();
    }));
    connections_.push_back(ui.watch->proposalChanged.connect([this] {
        proposal_.refresh();
        changed();
    }));
    connections_.push_back(ui.session.activity().changed.connect([this](const Activity& a) {
        follow(a);
        changed();
    }));
}

AiPanel::~AiPanel() { ui.askAi = {}; }

void AiPanel::changed() {
    stale_ = true;
    requestFrame();
}

void AiPanel::ask(const std::vector<std::string>& subjects, const std::string& text) {
    if (assistant_.isReady() || !assistant_.conversation().empty()) showSetup(false);
    composer_.attach(subjects, text);
    changed();
}

void AiPanel::showSetup(bool show) {
    chosen_ = true;
    inSetup_ = show;
    if (show) setup_.opened();
    changed();
}

void AiPanel::saveLayout() { ui.session.settings().set(kLayout, {{"activity", activity_.listHeight()}, {"open", activity_.isOpen()}}); }

// "Follow": the panels go where the AI has just changed something, but not faster than the eye.
void AiPanel::follow(const Activity& a) {
    if (!activity_.follows() || a.running || !a.ok || !activity_.hasPlace(a.id)) return;
    const Command* c = ui.session.commands().find(a.command);
    if (c == nullptr || c->kind != CommandKind::edit) return;
    followNext_ = a.id;
    requestFrame();
}

void AiPanel::refresh() {
    // Without anybody to talk to there is only one thing to do here.
    if (!chosen_) {
        const bool lost = !assistant_.isReady() && assistant_.conversation().empty();
        if (lost && !opened_) {
            opened_ = true;
            // Looking for the program starts a shell; pictures and tests do not need that.
            setup_.opened(ui.session.options().settingsDir != juce::File());
        }
        inSetup_ = lost;
    }
    const bool busy = assistant_.isBusy();
    if (wasBusy_ && !busy && !assistant_.conversation().entries.empty() && assistant_.conversation().entries.back().kind != assistant::Entry::Kind::notice) header_.cheer();
    wasBusy_ = busy;
    question_.set(assistant_.question());
    header_.refresh();
    activity_.leaveOutInternal();
    setup_.setBack(assistant_.isReady() || !assistant_.conversation().empty());
    setup_.setVisible(inSetup_);
    transcript_.setVisible(!inSetup_);
    composer_.setVisible(!inSetup_);
    if (inSetup_) {
        setup_.refresh();
        composer_.mentions().show({});
    } else {
        transcript_.refresh();
        composer_.refresh();
    }
    resized();
}

void AiPanel::tick(double) {
    if (chinese_ != ui.chinese) {
        chinese_ = ui.chinese;
        transcript_.languageChanged();
        proposal_.languageChanged();
        activity_.refresh();
        stale_ = true;
    }
    if (std::exchange(stale_, false)) refresh();
    static constexpr double kGlance = 0.8;
    if (followNext_ != 0) {
        if (ui.now - followedAt_ >= kGlance && ui.pressed == nullptr) {
            followedAt_ = ui.now;
            activity_.show(std::exchange(followNext_, 0));
        }
        requestFrame();
    }
}

void AiPanel::resized() {
    const int w = getWidth(), h = getHeight();
    if (w <= 0 || h <= 0) return;
    header_.setBounds(0, 0, w, AiHeader::kHeight);
    int bottom = h;
    if (!inSetup_) {
        const int composer = std::min(composer_.heightFor(w, std::max(110, (h - AiHeader::kHeight) * 45 / 100)), std::max(0, h - AiHeader::kHeight));
        composer_.setBounds(0, h - composer, w, composer);
        bottom -= composer;
        auto& mentions = composer_.mentions();
        const int list = std::min(mentions.idealHeight(), std::max(0, bottom - AiHeader::kHeight));
        mentions.setBounds(10, bottom - list, w - 20, list);
    }

    // The conversation always keeps some room; the list of activities gives way first.
    static constexpr int kLeast = 120;
    int cards = 0;
    for (Card* card : {static_cast<Card*>(&question_), static_cast<Card*>(&proposal_)})
        if (card->isVisible()) {
            juce::ignoreUnused(card->heightFor(w));
            cards += card->shownHeight();
        }
    int activity = 0;
    if (!activity_.isEmpty()) {
        const int room = bottom - AiHeader::kHeight - cards - kLeast - ActivityPanel::kHeader;
        const int list = activity_.isOpen() ? std::clamp(std::min(activity_.listHeight(), activity_.idealListHeight()), 0, std::max(0, room)) : 0;
        activity = ActivityPanel::kHeader + (list < 24 ? 0 : list + 6);
    }
    activity_.setVisible(activity > 0);
    activity_.setBounds(0, bottom - activity, w, activity);
    bottom -= activity;
    for (Card* card : {static_cast<Card*>(&proposal_), static_cast<Card*>(&question_)}) {
        if (!card->isVisible()) continue;
        bottom -= card->shownHeight();
        card->setBounds(0, bottom, w, card->shownHeight());     // while it comes in, only its upper part shows
    }
    const int middle = std::max(0, bottom - AiHeader::kHeight);
    transcript_.setBounds(0, AiHeader::kHeight, w, middle);
    setup_.setBounds(0, AiHeader::kHeight, w, middle);
}

void AiPanel::draw(Canvas& c) { c.box(area(), theme().panel, theme().panelRadius); }

bool AiPanel::keyPressed(const juce::KeyPress& key) {
    if (key == juce::KeyPress('v') || key == juce::KeyPress('V')) {
        if (!proposal_.isWanted()) return false;
        proposal_.compareVersions();
        return true;
    }
    return runShortcut(ui, key, ui.session.proposals().pending() != nullptr ? scope::everywhere | scope::proposal : scope::everywhere);
}

std::function<void()> AiPanel::actionFor(const std::string& wanted) {
    if (wanted == "ai.ask") return [this] { ask(assistant::selectedSubjects(ui.project(), ui.editor()), {}); };
    return {};
}

}  // namespace bitlody::ui::ai

std::unique_ptr<bitlody::ui::View> bitlody::ui::createAiPanel(UiContext& ui) { return std::make_unique<ai::AiPanel>(ui); }
