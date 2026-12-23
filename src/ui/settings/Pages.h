#pragma once
// The pages of the settings. Each changes what it shows at once, through the commands an AI would use as well.
#include "ui/settings/Form.h"

#include <memory>
#include <string>
#include <vector>

namespace bitlody::ui {

struct PageInfo {
    std::string id;                                 // "audio"
    std::string icon;
    Caption title;
    std::unique_ptr<Page> (*create)(UiContext&);
};
const std::vector<PageInfo>& settingsPages();       // in the order of the list

std::unique_ptr<Page> createAudioPage(UiContext&);
std::unique_ptr<Page> createMidiPage(UiContext&);
std::unique_ptr<Page> createPluginsPage(UiContext&);
std::unique_ptr<Page> createAppearancePage(UiContext&);
std::unique_ptr<Page> createAiPage(UiContext&);
std::unique_ptr<Page> createShortcutsPage(UiContext&);
std::unique_ptr<Page> createAboutPage(UiContext&);

// ---- Shared by the settings and the welcome page
void applyTheme(UiContext& ui, const std::string& id);
void applyLanguage(UiContext& ui, const std::string& id);       // one of languages()
std::vector<Segmented::Item> languageItems();
int languageIndex(const UiContext& ui);

// A little picture of the program in the colours of a theme. Click: the whole program takes them.
class ThemeCard final : public Control {
public:
    ThemeCard(UiContext& context, const Theme& theme);
    void setChosen(bool chosen);
    void draw(Canvas& c) override;
    void tick(double dt) override;
    void mouseDown(const juce::MouseEvent& e) override;
    void mouseUp(const juce::MouseEvent& e) override;
    bool keyPressed(const juce::KeyPress& key) override;

private:
    void drawPicture(Canvas& c, RectF r) const;
    const Theme& shows_;
    Spring chosen_{0.0f, 0.14f};
    bool on_ = false;
};

// All themes side by side, as many in a row as there is room for.
class ThemeChooser final : public View {
public:
    explicit ThemeChooser(UiContext& context);
    int heightFor(int width) const;
    void resized() override;
    void tick(double dt) override;

private:
    int columnsFor(int width) const;
    std::vector<std::unique_ptr<ThemeCard>> cards_;
    const Theme* shown_ = nullptr;
};

// A command or a piece of a configuration file, and a button that copies it.
class CopyBox final : public View {
public:
    CopyBox(UiContext& context, std::string text);
    void setText(std::string text);
    int heightFor(int width) const;
    void draw(Canvas& c) override;
    void resized() override;

private:
    std::vector<std::string> lines(int width) const;
    std::string text_;
    Button copy_;
};

// Texts of ClientSetup.h for one AI program, with the path of bitlody-cli on this computer.
struct ClientHelp { std::string id, title, command, file, text, note, icon; };
std::vector<ClientHelp> clientHelp(UiContext& ui);

}  // namespace bitlody::ui
