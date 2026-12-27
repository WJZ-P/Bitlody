#include "gfx/Image.h"

#include "gfx/Geometry.h"

#include <juce_graphics/juce_graphics.h>

namespace bitlody::gfx {

Image Image::cropped(int x, int y, int w, int h) const {
    x = std::clamp(x, 0, width);
    y = std::clamp(y, 0, height);
    w = std::clamp(w, 0, width - x);
    h = std::clamp(h, 0, height - y);
    Image out(w, h);
    for (int j = 0; j < h; ++j)
        for (int i = 0; i < w; ++i) out.at(i, j) = at(x + i, y + j);
    return out;
}

Image Image::scaledDown(int f) const {
    if (f <= 1) return *this;
    Image out(width / f, height / f);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            int s[4] = {};
            for (int j = 0; j < f; ++j)
                for (int i = 0; i < f; ++i) {
                    const auto c = Color::unpack(at(x * f + i, y * f + j));
                    s[0] += c.r; s[1] += c.g; s[2] += c.b; s[3] += c.a;
                }
            const int n = f * f;
            out.at(x, y) = Color((s[0] + n / 2) / n, (s[1] + n / 2) / n, (s[2] + n / 2) / n, (s[3] + n / 2) / n).packed();
        }
    return out;
}

Image Image::scaledUp(int f) const {
    if (f <= 1) return *this;
    Image out(width * f, height * f);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) out.at(x, y) = at(x / f, y / f);
    return out;
}

namespace {
juce::Image toJuce(const Image& image) {
    juce::Image out(juce::Image::ARGB, std::max(1, image.width), std::max(1, image.height), true, juce::SoftwareImageType());
    const juce::Image::BitmapData data(out, juce::Image::BitmapData::writeOnly);
    for (int y = 0; y < image.height; ++y)
        for (int x = 0; x < image.width; ++x) {
            const auto c = Color::unpack(image.at(x, y));
            data.setPixelColour(x, y, juce::Colour(c.r, c.g, c.b, c.a));
        }
    return out;
}
}  // namespace

std::vector<std::uint8_t> encodePng(const Image& image) {
    juce::MemoryOutputStream stream;
    juce::PNGImageFormat().writeImageToStream(toJuce(image), stream);
    const auto* d = static_cast<const std::uint8_t*>(stream.getData());
    return {d, d + stream.getDataSize()};
}

bool savePng(const Image& image, const std::string& path) {
    const auto bytes = encodePng(image);
    const juce::File file = juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(path.c_str()));
    file.getParentDirectory().createDirectory();
    return file.replaceWithData(bytes.data(), bytes.size());
}

namespace {
Image fromJuceImage(const juce::Image& loaded) {
    if (!loaded.isValid()) return {};
    Image out(loaded.getWidth(), loaded.getHeight());
    const juce::Image::BitmapData data(loaded, juce::Image::BitmapData::readOnly);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            const auto c = data.getPixelColour(x, y);
            out.at(x, y) = Color(c.getRed(), c.getGreen(), c.getBlue(), c.getAlpha()).packed();
        }
    return out;
}
}  // namespace

Image loadPng(const std::string& path) {
    return fromJuceImage(juce::ImageFileFormat::loadFrom(juce::File::getCurrentWorkingDirectory().getChildFile(juce::String::fromUTF8(path.c_str()))));
}

Image decodePng(std::string_view bytes) {
    if (bytes.empty()) return {};
    return fromJuceImage(juce::ImageFileFormat::loadFrom(bytes.data(), bytes.size()));
}

}  // namespace bitlody::gfx
