#include "ui/settings/Hardware.h"
#include "ui/settings/Pages.h"

namespace bitlody::ui {

namespace fonts = gfx::fonts;

namespace {

class Head final : public View {
public:
    explicit Head(UiContext& context) : View(context) {}
    static constexpr int kHeight = 96;
    void tick(double dt) override {
        lift_.set(isHovered() ? 2.0f : 0.0f);
        if (ui.reducedMotion) lift_.snap(0.0f);
        else if (lift_.step(dt)) requestFrame();
    }
    void draw(Canvas& c) override {
        const Theme& t = theme();
        c.brand(2.0f, 6.0f - lift_, 80.0f);
        c.textIn(fonts::display, {104.0f, 14.0f, area().w - 104.0f, 28.0f}, "Bitlody", t.text);
        c.textIn(fonts::body, {104.0f, 42.0f, area().w - 104.0f, 18.0f}, std::string(ui.tr("Version ", "版本 ")) + BITLODY_VERSION, t.textDim);
        c.textIn(fonts::body, {104.0f, 60.0f, area().w - 104.0f, 18.0f}, ui.tr("A music studio that people and AIs use together", "人和 AI 一起使用的音乐工作室"), t.textDim);
    }

private:
    Spring lift_{0.0f, 0.16f};
};

class AboutPage final : public Page {
public:
    explicit AboutPage(UiContext& context) : Page(context) {
        form.block(std::make_unique<Head>(ui), [](int) { return Head::kHeight; }, true);
        auto& own = form.row({"Free software", "自由软件"}, {"Use, change and share it under the GNU AGPLv3. The music you make is entirely yours", "按 GNU AGPLv3 自由使用、修改和分享。你做的音乐完全属于你"});
        own.setIcon("heart", &Theme::accent);
        auto& source = own.put(std::make_unique<Button>(ui, Caption{"Source code", "源代码"}, "arrow-square-out"), 124, 28);
        source.id = "settings.about.source";
        source.onClick = [] { hardware().openPage("https://github.com/WJZ-P/Bitlody"); };
        form.group({"Made with", "使用的开源项目"}, {"Thank you to everybody who works on these.", "感谢这些项目的所有作者。"});
        // From third_party/README.md and the licence files next to the assets.
        struct Part { const char *name, *licence, *en, *zh; };
        for (const Part& p : {Part{"JUCE 9.0.7", "AGPLv3", "Windows, sound devices, MIDI and plug-ins", "窗口、音频设备、MIDI 和插件"}, Part{"VST3 SDK", "MIT", "Plug-in format by Steinberg. VST is a trademark of Steinberg Media Technologies GmbH", "Steinberg 的插件格式。VST 是 Steinberg Media Technologies GmbH 的商标"},
#if JUCE_WINDOWS
                              Part{"ASIO SDK", "GPLv3", "Fast sound devices. ASIO is a trademark of Steinberg Media Technologies GmbH", "低延迟声卡接口。ASIO 是 Steinberg Media Technologies GmbH 的商标"},
#endif
                              Part{"Signalsmith Stretch", "MIT", "Changes tempo and pitch of recordings", "改变录音的速度和音高"}, Part{"TinySoundFont", "MIT", "Plays SoundFont instruments", "播放 SoundFont 乐器"}, Part{"cpp-httplib", "MIT", "The connection for AIs", "供 AI 连接的服务"},
                              Part{"JSON for Modern C++", "MIT", "Song files and commands", "歌曲文件和命令"}, Part{"Resource Han Rounded", "OFL 1.1", "The font you are reading", "你正在看的字体"}, Part{"Phosphor Icons", "MIT", "The icons", "图标"}}) {
            auto& licence = form.row(Caption(p.name), {p.en, p.zh}).put(std::make_unique<Fact>(ui), 70);
            licence.setText(p.licence);
            licence.setTint(&Theme::textDim);
        }
    }
};

}  // namespace

std::unique_ptr<Page> createAboutPage(UiContext& ui) { return std::make_unique<AboutPage>(ui); }

}  // namespace bitlody::ui
