#pragma once
// The tools of the step grid: which pattern is shown, how long it is and how finely it is cut, the swing of the song,
// ready-made drum grooves, and what else is on show. The dock puts them next to its tabs, see DockTools.
#include "ui/View.h"
#include "ui/controls/Button.h"
#include "ui/controls/Choice.h"
#include "ui/controls/Value.h"
#include "ui/stepgrid/StepModel.h"

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::stepgrid {

struct DrumStyle {
    const char *id, *name, *nameZh;                     // id: "style" of the generate command
};
const std::vector<DrumStyle>& drumStyles();

class StepTools final : public View {
public:
    StepTools(UiContext& context, StepModel& model);
    ~StepTools() override;

    bool showsLane = true;
    std::function<void()> onLane;                       // showsLane was switched
    void refresh();                                     // the song or the pattern changed

    // Changes the length of the pattern; tells when that covered the clips behind it.
    static void setLength(UiContext& ui, const StepModel& model, Tick length, bool withContent);
    static void newPattern(UiContext& ui, TrackId track);
    // Fills the pattern with a groove. The same style again gives another take.
    void applyStyle(const DrumStyle& style);

    void draw(Canvas& c) override;
    void resized() override;

private:
    class Swing;
    std::vector<MenuItem> patternMenu();
    std::vector<MenuItem> lengthMenu();
    std::vector<MenuItem> sizeMenu();
    std::vector<MenuItem> styleMenu();
    StepModel& model_;
    Dropdown pattern_, length_, size_;
    std::unique_ptr<Swing> swing_;
    IconButton styles_, used_, lane_;
    std::string lastStyle_;
    std::uint32_t seed_ = 0;
};

}  // namespace bitlody::ui::stepgrid
