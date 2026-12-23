#include "app/Splash.h"

#include "api/Session.h"
#include "gfx/SoftRenderer.h"
#include "gfx/Words.h"
#include "ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace bitlody {

namespace {

constexpr const char* kStartTime = "app.startMs";
constexpr double kSlow = 700.0;         // milliseconds
constexpr int kWidth = 440, kHeight = 218, kRadius = 12;
constexpr int kBlocks = 24;

std::string languageOf(const Json& settings) {
    const auto language = settings.is_object() ? settings.value("ui.language", Json()) : Json();
    return language.is_string() ? language.get<std::string>() : Session::systemLanguage();
}

}  // namespace

bool Splash::isWanted(const Json& settings) {
    const auto last = settings.is_object() ? settings.value(kStartTime, Json()) : Json();
    return !last.is_number() || last.get<double>() > kSlow;
}

void Splash::remember(double milliseconds, Session& session) { session.settings().set(kStartTime, std::round(milliseconds)); }

Splash::Splash(const Json& settings) : settings_(settings), language_(languageOf(settings)) {
    if (language_ == "zh-Hant") resources_.text.setWords(&gfx::WordTable::traditional());
    setOpaque(false);
    setInterceptsMouseClicks(false, false);
    setSize(kWidth, kHeight);
    const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
    if (display != nullptr) setCentrePosition(display->userBounds.toNearestInt().getCentre());
}

void Splash::show(const std::string& text, int done, int all) {
    text_ = text;
    done_ = done;
    all_ = std::max(1, all);
    if (!isOnDesktop()) {
        addToDesktop(juce::ComponentPeer::windowIsTemporary);
        setVisible(true);
        toFront(false);
    }
    repaint();
    if (auto* peer = getPeer()) peer->performAnyPendingRepaintsNow();       // what follows blocks the thread
}

void Splash::leave() {
    const bool still = settings_.is_object() && settings_.value("ui.reducedMotion", Json()) == Json(true);
    if (still) setVisible(false);
    else juce::Desktop::getInstance().getAnimator().fadeOut(this, 160);
}

juce::Image Splash::picture(float scale) {
    const auto id = settings_.is_object() ? settings_.value("ui.theme", Json()) : Json();
    const ui::Theme& t = ui::findTheme(id.is_string() ? id.get<std::string>() : "slate");
    const float w = static_cast<float>(kWidth), h = static_cast<float>(kHeight);
    gfx::DrawList list;
    list.reset(juce::roundToInt(w * scale), juce::roundToInt(h * scale), scale, t.panel);
    gfx::Canvas c(list, resources_);

    // The cat sits on the edge of the lower part, at its machine.
    const float floor = 148.0f;
    c.rect({0.0f, floor, w, h - floor}, t.panelHeader);
    c.rect({0.0f, floor - c.hairline(), w, c.hairline()}, t.line);
    c.sprite("cat24_working", 40.0f, floor - 96.0f, 4.0f, gfx::Color(255, 255, 255), done_ % 3);

    c.text({gfx::Face::bold, 40.0f}, 164.0f, 94.0f, "Bitlody", t.text);
    c.text(gfx::fonts::title, 166.0f, 120.0f, chinese() ? "能和 AI 一起动手的编曲软件" : "A music studio you share with an AI", t.textDim);

    c.text(gfx::fonts::body, 24.0f, floor + 27.0f, text_, t.textDim);
    c.text(gfx::fonts::small, w - 24.0f, floor + 27.0f, BITLODY_VERSION, t.textFaint, gfx::Align::right);
    // Steps of a sequencer that light up from left to right
    const float gap = 3.0f, width = (w - 48.0f - gap * static_cast<float>(kBlocks - 1)) / static_cast<float>(kBlocks);
    const int lit = std::max(1, kBlocks * (done_ + 1) / (all_ + 1));
    for (int i = 0; i < kBlocks; ++i) c.box({24.0f + static_cast<float>(i) * (width + gap), floor + 42.0f, width, 9.0f}, i < lit ? t.accent : t.inset, 2.0f);

    const auto drawn = gfx::renderToImage(list, resources_.atlas);
    juce::Image image(juce::Image::RGB, drawn.width, drawn.height, false);
    const juce::Image::BitmapData pixels(image, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < drawn.height; ++y)
        for (int x = 0; x < drawn.width; ++x) {
            const auto p = gfx::Color::unpack(drawn.at(x, y));
            pixels.setPixelColour(x, y, juce::Colour(p.r, p.g, p.b));
        }
    return image;
}

void Splash::paint(juce::Graphics& g) {
    const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds());
    const auto image = picture(display != nullptr ? static_cast<float>(display->scale) : 1.0f);
    juce::Path shape;
    shape.addRoundedRectangle(getLocalBounds().toFloat(), static_cast<float>(kRadius));
    g.setFillType(juce::FillType(image, juce::AffineTransform::scale(static_cast<float>(getWidth()) / static_cast<float>(image.getWidth()))));
    g.fillPath(shape);
}

}  // namespace bitlody
