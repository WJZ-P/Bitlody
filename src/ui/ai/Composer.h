#pragma once
// Where the user writes: the text, tags for what it is about, who answers and what may happen with edits, and the round
// button that sends or stops. The tags follow the selection until the user changes them. "@" looks for something in the
// song by its name; things dragged here from other panels are mentioned as well.
#include "assistant/Assistant.h"
#include "ui/controls/Controls.h"
#include "ui/View.h"

#include <cstddef>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui::ai {

// What "@" finds, above the field. The keyboard stays in the field, which tells the list where to go.
class MentionList final : public View {
public:
    explicit MentionList(UiContext& context);
    std::function<void(const assistant::Subject&)> onChoose;
    void show(std::vector<assistant::Subject> found);           // none: goes away
    bool isOpen() const noexcept { return !found_.empty(); }
    std::size_t count() const noexcept { return found_.size(); }
    void move(int by);
    void choose();
    int idealHeight() const noexcept { return static_cast<int>(found_.size()) * kRow + 10; }

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseMove(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;

private:
    static constexpr int kRow = 25;
    int rowAt(float y) const noexcept;
    std::vector<assistant::Subject> found_;
    int at_ = 0;
    Spring place_{0.0f, 0.1f};
};

class Composer final : public View, public DropTarget {
public:
    Composer(UiContext& context, assistant::Assistant& assistant);
    ~Composer() override;

    std::function<void()> onSetup;                              // the user wants to choose who answers
    std::function<void()> onSent;
    std::function<void()> onResize;                             // it needs another height, or the list has opened

    MentionList& mentions() noexcept { return mentions_; }      // a view of the panel, above everything else in it
    int heightFor(int width, int most);
    void refresh();                                             // the song, the selection or the assistant has changed
    void attach(const std::vector<std::string>& subjects, const std::string& text);
    void put(const std::string& text);                          // into the field, instead of what is there
    void startTyping();
    bool isTyping() const;
    bool isEmpty() const;
    void send();

    void draw(Canvas& c) override;
    void tick(double dt) override;
    void resized() override;
    void mouseDown(const juce::MouseEvent& e) override;

    bool canDrop(const DragItem& item, float x, float y) override;
    void dragLeft() override;
    void drop(const DragItem& item, float x, float y) override;

private:
    class Field;
    struct Tag { std::string id; std::string label; std::unique_ptr<Chip> chip; };
    RectF box() const noexcept { return {10.0f, 2.0f, area().w - 20.0f, area().h - 12.0f}; }
    bool key(const juce::KeyPress& key);
    void typed();                                               // looks for "@"
    void mention(const assistant::Subject& subject);
    void showTags();
    void removeTag(const std::string& id);
    void insert(const std::string& text);
    void press();                                               // the round button
    bool stops() const;                                         // what that does
    std::vector<MenuItem> modeMenu();
    std::vector<MenuItem> modelMenu();
    void setModel(const std::string& model);
    void setEffort(const std::string& effort);

    assistant::Assistant& assistant_;
    std::unique_ptr<Field> field_;
    MentionList mentions_;
    IconButton add_;
    Dropdown mode_, model_;
    Button send_;
    std::vector<Tag> tags_;
    std::vector<std::string> subjects_;                         // ids of the tags
    bool chosen_ = false;                                       // by the user: they do not follow the selection any more
    int mentionFrom_ = -1;                                      // where the "@" is in the text
    int fieldHeight_ = 0;
    bool stopping_ = false;                                     // what the button shows
    Spring focus_{0.0f, 0.12f}, drop_{0.0f, 0.12f};
};

// Icon and colour of something in the song.
std::string subjectIcon(UiContext& ui, const assistant::Subject& subject);
Tint subjectTint(UiContext& ui, const assistant::Subject& subject);

}  // namespace bitlody::ui::ai
