#pragma once
// One line between the list and the preview: how much there is, what is going on, and the buttons that belong to the
// tab, such as adding a folder. Shows a bar while something is being read or scanned.
#include "ui/controls/Button.h"
#include "ui/controls/Indicators.h"

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace bitlody::ui::browser {

class Footer final : public View {
public:
    static constexpr int kHeight = 28;

    struct Action {
        std::string id, icon;
        Caption tip;
        std::function<void()> run;
    };
    explicit Footer(UiContext& context);

    void setActions(std::vector<Action> actions);
    void setEnabled(const std::string& id, bool enabled);
    void setText(std::string text, bool warns = false);
    struct Work { std::optional<float> done; };         // nothing: nobody knows how much there is to do
    void setWork(std::optional<Work> work);
    std::function<void()> onClick;                      // on the text

    void draw(Canvas& c) override;
    void resized() override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    float textRight() const noexcept { return area().w - 12.0f - 24.0f * static_cast<float>(buttons_.size()); }
    std::vector<std::unique_ptr<IconButton>> buttons_;
    ProgressBar bar_;
    std::string text_;
    bool warns_ = false;
};

}  // namespace bitlody::ui::browser
