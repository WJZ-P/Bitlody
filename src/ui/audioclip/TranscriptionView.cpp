#include "ui/audioclip/TranscriptionView.h"

#include "api/ErrorText.h"
#include "core/Music.h"
#include "ui/Overlay.h"
#include "ui/controls/Button.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::audioclip {
namespace {

constexpr int kRows = 8, kTop = 58, kHeight = 24;
struct Review {
    Json data;
    bool busy = false;
};

// A page of events. Changes produce another cached result, never a project edit.
class Candidates final : public View {
public:
    Candidates(UiContext& ctx, std::shared_ptr<Review> state) : View(ctx), state_(std::move(state)) {
        id = "transcription.preview";
        const auto add = [&](const std::string& key, Caption label, int width, auto fn) {
            auto b = std::make_unique<Button>(ui, std::move(label));
            b->id = "transcription." + key;
            b->setBounds(left_, kTop + kHeight * kRows + 8, width, 26);
            left_ += width + 5;
            b->onClick = std::move(fn);
            addAndMakeVisible(*b);
            buttons_.push_back(std::move(b));
        };
        add("previous", {"Prev", "上页"}, 52, [this] { page(-kRows); });
        add("next", {"Next", "下页"}, 52, [this] { page(kRows); });
        add("lower", {"Pitch −", "降半音"}, 64, [this] { revise("pitch", -1); });
        add("raise", {"Pitch +", "升半音"}, 64, [this] { revise("pitch", 1); });
        add("softer", {"Vel −", "力度 −"}, 58, [this] { revise("velocity", -5); });
        add("louder", {"Vel +", "力度 +"}, 58, [this] { revise("velocity", 5); });
        add("remove", {"Remove", "移除"}, 74, [this] { revise("remove", 0); });
        setSize(left_, kTop + kHeight * kRows + 36);
        update();
    }

    void mouseDown(const juce::MouseEvent& e) override {
        const int row = static_cast<int>(std::floor((mouseY(e) - kTop) / kHeight));
        if (row >= 0 && row < count()) selected_ = row;
        requestFrame();
    }

    void draw(Canvas& c) override {
        const auto& t = theme();
        const auto& data = state_->data;
        const auto width = area().w;
        const std::string method = data.at("model") == "none" ? ui.tr("Melody", "单旋律") : ui.tr("Piano", "钢琴");
        const auto position = std::to_string(cursor_ + 1) + "–" + std::to_string(cursor_ + count()) + " / " + std::to_string(data.at("total").get<int>());
        c.textIn(gfx::fonts::strong, {6, 0, width - 12, 26}, method + "    " + position, t.ai);
        c.textIn(gfx::fonts::small, {6, 0, width - 12, 26}, std::to_string(data.at("onset_total").get<int>()) + ui.tr(" onsets", " 个起音"), t.textDim, Align::right);
        c.textIn(gfx::fonts::small, {10, 30, 76, 24}, ui.label("transcribe.note"), t.textDim);
        c.textIn(gfx::fonts::small, {95, 30, 166, 24}, ui.label("transcribe.time"), t.textDim);
        c.textIn(gfx::fonts::small, {268, 30, 94, 24}, ui.label("transcribe.velocity"), t.textDim);
        c.textIn(gfx::fonts::small, {372, 30, 84, 24}, ui.label("transcribe.evidence"), t.textDim);
        for (int i = 0; i < count(); ++i) {
            const auto& event = data.at("events").at(static_cast<std::size_t>(i));
            const float y = static_cast<float>(kTop + i * kHeight);
            c.box({0, y, width - 4, kHeight - 1}, i == selected_ ? t.aiSoft : i % 2 ? t.laneB : t.laneA, t.controlRadius);
            const auto number = [&](const char* field) { return juce::String(event.at(field).get<double>(), 3).toStdString(); };
            c.textIn(gfx::fonts::strong, {10, y, 80, kHeight}, noteName(event.at("pitch").get<int>()), t.text);
            c.textIn(gfx::fonts::body, {95, y, 165, kHeight}, number("start_s") + " – " + number("end_s"), t.text);
            const int v = event.at("velocity").get<int>();
            c.textIn(gfx::fonts::body, {268, y, 32, kHeight}, std::to_string(v), t.text);
            c.box({302, y + 10, 54.0f * v / 127.0f, 4}, t.ai, t.controlRadius);
            c.textIn(gfx::fonts::small, {372, y, 83, kHeight}, event.at("revised").get<bool>() ? ui.tr("Edited", "已修订") : number("score"), t.textDim);
        }
    }

private:
    int count() const { return static_cast<int>(state_->data.at("events").size()); }
    void update() {
        selected_ = std::clamp(selected_, 0, std::max(0, count() - 1));
        for (auto& button : buttons_) button->setEnabled(!state_->busy);
        buttons_[0]->setEnabled(!state_->busy && cursor_ > 0);
        buttons_[1]->setEnabled(!state_->busy && state_->data.contains("next_cursor"));
        buttons_.back()->setEnabled(!state_->busy && state_->data.at("total") > 1);
        requestFrame();
    }
    void page(int delta) { read({{"op", "read"}}, cursor_ + delta); }
    void revise(const std::string& field, int delta) {
        const auto& event = state_->data.at("events").at(static_cast<std::size_t>(selected_));
        Json change = {{"id", event.at("id")}};
        if (field == "remove") change["remove"] = true;
        else change[field] = std::clamp(event.at(field).get<int>() + delta, field == "pitch" ? 0 : 1, 127);
        read({{"op", "revise"}, {"changes", Json::array({change})}}, field == "remove" && count() == 1 ? std::max(0, cursor_ - kRows) : cursor_);
    }
    void read(Json args, int cursor) {
        if (state_->busy) return;
        args["cursor"] = cursor;
        args["limit"] = kRows;
        args["result_id"] = state_->data.at("result_id");
        state_->busy = true;
        update();
        CommandContext ctx{ui.session, ui.doc(), Actor::user()};
        ui.session.commands().execute(ctx, "transcribe", std::move(args), [self = juce::Component::SafePointer<Candidates>(this), cursor](CommandResult r) {
            if (!self) return;
            self->state_->busy = false;
            if (r) {
                self->state_->data = std::move(r->data);
                self->cursor_ = cursor;
            } else if (self->ui.overlay) self->ui.overlay->toast(errorText(r.error(), self->ui.chinese), Overlay::Tone::error);
            self->update();
        });
    }

    std::shared_ptr<Review> state_;
    int left_ = 0, selected_ = 0, cursor_ = 0;
    std::vector<std::unique_ptr<Button>> buttons_;
};

}  // namespace

void previewNotes(View& owner, ClipId clip, Tick first, Tick last, bool pianoModel) {
    auto& ui = owner.ui;
    if (!ui.overlay) return;
    ui.overlay->toast(ui.label("transcribe.busy"));
    CommandContext ctx{ui.session, ui.doc(), Actor::user()};
    Json args = {{"op", "run"}, {"clip", clip.str()}, {"models", pianoModel ? "piano.kong.fp32" : "none"},
                 {"from", ticksToBeats(first)}, {"to", ticksToBeats(last)}, {"limit", kRows}};
    ui.session.commands().execute(ctx, "transcribe", std::move(args), [safe = juce::Component::SafePointer<View>(&owner), clip](CommandResult r) {
        if (!safe || !safe->ui.overlay || safe->ui.editor().clip != clip) return;
        auto& ctx = safe->ui;
        if (!r) return ctx.overlay->toast(errorText(r.error(), ctx.chinese), Overlay::Tone::error);
        if (r->data.at("events").empty()) return ctx.overlay->toast(ctx.label("transcribe.none"));
        auto state = std::make_shared<Review>();
        state->data = std::move(r->data);
        using Role = DialogButton::Role;
        ctx.overlay->showDialog(ctx.label("transcribe.title"), std::make_unique<Candidates>(ctx, state),
            {{ctx.label("common.cancel"), Role::cancel, {}},
             {ctx.label("transcribe.apply"), Role::primary, [safe, state] {
                 if (safe && !state->busy) safe->ui.run("transcription_apply", {{"result_id", state->data.at("result_id")}});
             }}});
    });
}

}  // namespace bitlody::ui::audioclip
