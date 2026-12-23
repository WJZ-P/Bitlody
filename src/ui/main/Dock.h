#pragma once
// The editors below the arrangement, one at a time, with a tab for each. Closed, only the tabs are left, so that
// everything stays one click away. Panels are created when they are first shown and keep their state afterwards.
//
// A panel may put its tools into the tab bar (DockTools in Panels.h). While an AI proposal is waiting, the right end of
// the bar has the buttons that decide about it.
#include "ui/Panels.h"
#include "ui/controls/Controls.h"
#include "ui/main/ProposalBar.h"

#include <array>
#include <functional>
#include <memory>
#include <vector>

namespace bitlody::ui {

class Dock final : public View {
public:
    explicit Dock(UiContext& context);

    void show(DockTab tab);                         // creates it if necessary; none: just the tabs
    DockTab shown() const noexcept { return shown_; }
    View* panel() const;                            // the one that is showing, null while closed
    View* panel(DockTab tab) const { return panels_[static_cast<std::size_t>(tab)].get(); }     // null: never needed yet
    View* need(DockTab tab);                        // the same, but creates it, without showing it
    bool isTool(const juce::Component& c) const { return tools_ != nullptr && (&c == tools_ || tools_->isParentOf(&c)); }     // in the bar, but part of the panel
    void setFull(bool full);                        // what the button at the end of the bar says
    void refresh();                                 // the numbers on the tabs; after changes of the song or the selection

    // ---- What the user asks for. The window decides.
    std::function<void(DockTab tab)> onSelect;
    std::function<void()> onToggleFull, onToggleOpen;

    void draw(Canvas& c) override;
    void drawOver(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseDoubleClick(const juce::MouseEvent& e) override;

private:
    struct Entry { DockTab tab; const char* icon; Caption name, tip; const char* shortcut; };
    static const std::vector<Entry>& entries();
    std::vector<Tabs::Item> items() const;
    std::string badgeOf(DockTab tab) const;
    void layOutBar();
    void menu(float x, float y);
    RectF content() const;

    std::array<std::unique_ptr<View>, 6> panels_;   // by DockTab
    DockTab shown_ = DockTab::none, marked_ = DockTab::pianoRoll;
    juce::Component::SafePointer<View> tools_;      // of the panel that is showing; belongs to it
    std::unique_ptr<Tabs> tabs_;
    IconButton full_, open_;
    Tabs probe_;                                    // never shown: says how wide tabs would be
    ProposalBar proposal_;
    Progress wipe_{0.16f};
    std::array<std::string, 6> badges_;
    bool isFull_ = false, chinese_;
};

}  // namespace bitlody::ui
