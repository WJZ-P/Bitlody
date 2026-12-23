#include "ui/topbar/History.h"

#include "ui/SongWatch.h"
#include "ui/controls/Choice.h"
#include "ui/controls/List.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace bitlody::ui::topbar {

namespace fonts = gfx::fonts;

namespace {

constexpr int kWidth = 340, kHeader = 36, kFooter = 24, kMostRows = 12;
constexpr float kRow = 25.0f;

// What a command has done is kept under the English title of the command; gestures use the language of the window.
std::string stepText(UiContext& ui, const std::string& label) {
    if (ui.chinese)
        for (const auto& command : ui.session.commands().all())
            if (command->title == label && !command->titleZh.empty()) return command->titleZh;
    return label;
}

class HistoryView final : public View {
public:
    explicit HistoryView(UiContext& context)
        : View(context), who_(context, {{"all", "", {"All", "全部"}, {"Every step", "所有步骤"}}, {"user", "", {"Me", "我"}, {"Only what I did", "只看我做的"}}, {"ai", "", {"AI", "AI"}, {"Only what an AI did", "只看 AI 做的"}}}), list_(context) {
        id = "history";
        who_.id = "history.who";
        who_.tint = &Theme::ai;
        who_.onChange = [this](int) { refresh(); };
        list_.id = "history.steps";
        list_.rowHeight = kRow;
        list_.typeToFind = false;
        list_.edge = Tint(&Theme::popup);
        list_.emptyText = {"Nothing here yet", "这里还没有步骤"};
        list_.paintRow = [this](Canvas& c, const ListView::RowPaint& row) { drawStep(c, row); };
        list_.onSelect = [this] { jump(); };
        list_.onActivate = [this](int) { if (ui.overlay != nullptr) ui.overlay->close(); };
        addAndMakeVisible(who_);
        addAndMakeVisible(list_);
        changed_ = ui.watch->songChanged.connect([this](const DocumentChange&, const ProjectDiff*) { refresh(); });
        refresh();
        const int rows = std::clamp(static_cast<int>(steps_.size()), 3, kMostRows);
        setSize(kWidth, kHeader + rows * static_cast<int>(kRow) + 8 + kFooter);
    }

    void resized() override {
        who_.setBounds(getWidth() - 6 - who_.idealWidth(), 6, who_.idealWidth(), 24);
        list_.setBounds(2, kHeader, getWidth() - 4, getHeight() - kHeader - kFooter);
    }
    void tick(double) override {
        if (focused_) return;
        focused_ = true;
        list_.enterFocus();                                 // the arrow keys walk through the history
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        c.textIn(fonts::title, {10.0f, 0.0f, 150.0f, static_cast<float>(kHeader)}, ui.tr("History", "历史"), t.text);
        c.rect({6.0f, static_cast<float>(getHeight() - kFooter), area().w - 12.0f, c.hairline()}, t.lineSoft);
        c.textIn(fonts::tiny, {10.0f, static_cast<float>(getHeight() - kFooter), area().w - 20.0f, static_cast<float>(kFooter)},
                 ui.tr("Click a step to go there. Nothing is lost until the next edit.", "点一步就回到那时；在下一次编辑之前，后面的步骤都还在。"), t.textFaint);
    }

private:
    struct Step { std::uint64_t id = 0; std::size_t place = 0; };     // place in history(); id 0: before everything

    void refresh() {
        const auto& history = ui.doc().history();
        const int who = who_.index();
        steps_.clear();
        for (std::size_t i = history.size(); i-- > 0;)
            if (who == 0 || history[i].actor.isAi() == (who == 2)) steps_.push_back({history[i].id, i});
        if (who == 0) steps_.push_back({0, 0});
        list_.setRowCount(static_cast<int>(steps_.size()));
        const std::size_t position = ui.doc().historyPosition();
        const std::uint64_t now = position > 0 ? history[position - 1].id : 0;
        const auto at = std::find_if(steps_.begin(), steps_.end(), [&](const Step& s) { return s.id == now; });
        list_.setCurrent(at == steps_.end() ? -1 : static_cast<int>(at - steps_.begin()));
    }

    void jump() {
        const int row = list_.current();
        if (row >= 0 && row < static_cast<int>(steps_.size())) ui.doc().jumpTo(steps_[static_cast<std::size_t>(row)].id);
    }

    void drawStep(Canvas& c, const ListView::RowPaint& paint) const {
        const Theme& t = theme();
        const Step step = steps_[static_cast<std::size_t>(paint.row)];
        const auto& history = ui.doc().history();
        ListRow row;
        if (step.id == 0) {
            row.text = history.empty() || history.front().before == nullptr ? ui.tr("The beginning", "最初的样子") : ui.tr("Before all of this", "这些步骤之前");
            row.icon = "flag";
            list_.drawRow(c, paint, row);
            return;
        }
        if (step.place >= history.size()) return;
        const HistoryEntry& entry = history[step.place];
        const bool undone = step.place >= ui.doc().historyPosition(), ai = entry.actor.isAi();
        row.text = stepText(ui, entry.label);
        row.icon = undone ? "arrow-clockwise" : ai ? "sparkle" : entry.actor.kind == Actor::Kind::system ? "gear-six" : "user";
        if (ai) row.iconTint = Tint(&Theme::ai);
        row.dim = undone;
        row.detail = (ai ? entry.actor.name + " · " : std::string()) + whenText(ui, entry.time, static_cast<double>(juce::Time::currentTimeMillis()) / 1000.0);
        list_.drawRow(c, paint, row);
        // Neighbouring steps of an AI belong together: undo takes them back in one go.
        if (ai) c.rect({paint.area.x, paint.area.y, 2.0f, paint.area.h}, t.ai.fade(undone ? 0.35f : 0.85f));
    }

    Segmented who_;
    ListView list_;
    std::vector<Step> steps_;
    Connection changed_;
    bool focused_ = false;
};

}  // namespace

void showHistory(UiContext& ui, View& owner, RectF anchor) {
    if (ui.overlay != nullptr) ui.overlay->showPopup(std::make_unique<HistoryView>(ui), owner, anchor);
}

std::string undoLabel(UiContext& ui) {
    const Document& d = ui.doc();
    return d.canUndo() ? stepText(ui, d.history()[d.historyPosition() - 1].label) : std::string();
}

std::string redoLabel(UiContext& ui) {
    const Document& d = ui.doc();
    return d.canRedo() ? stepText(ui, d.history()[d.historyPosition()].label) : std::string();
}

std::string whenText(const UiContext& ui, double time, double now) {
    const double ago = now - time;
    if (ago < 60.0) return ui.tr("just now", "刚刚");
    if (ago < 3600.0) return std::to_string(static_cast<int>(ago / 60.0)) + ui.tr(" min ago", " 分钟前");
    const juce::Time then(static_cast<juce::int64>(time * 1000.0)), today(static_cast<juce::int64>(now * 1000.0));
    const bool sameDay = then.getYear() == today.getYear() && then.getDayOfYear() == today.getDayOfYear();
    return fromJuce(then.formatted(sameDay ? "%H:%M" : "%m-%d %H:%M"));
}

}  // namespace bitlody::ui::topbar
