#include "app/MainWindow.h"

#include "api/ErrorText.h"
#include "app/Autosave.h"
#include "app/NativeWindow.h"
#include "gfx/GLRenderer.h"
#include "gfx/SoftRenderer.h"
#include "ui/Frame.h"
#include "ui/Input.h"
#include "ui/Overlay.h"
#include "ui/Panels.h"
#include "ui/main/MainView.h"

namespace bitlody {

using ui::toJuce;

// Fills the window. Its child is the view tree, scaled by the interface zoom.
class MainWindow::Content final : public juce::Component, public juce::FileDragAndDropTarget {
public:
    Content(Session& session, const std::string& panel) : session_(session), context_(session, resources_), renderer_(resources_.atlas) {
        for (const auto& e : resources_.errors) juce::Logger::writeToLog("Bitlody: asset problem: " + toJuce(e));
        readSettings();
        view_ = ui::createPanel(panel, context_);
        if (!view_) view_ = ui::createPanel("main", context_);
        frames_ = std::make_unique<ui::FrameMaker>(context_, *view_);
        input_ = std::make_unique<ui::InputSimulator>(context_, *view_);
        addAndMakeVisible(*view_);
        setOpaque(true);
        settingsConnection_ = session.settings().changed.connect([this](const std::string& key) {
            if (key.rfind("ui.", 0) != 0) return;
            readSettings();
            layout();
        });

        gl_.setRenderer(&renderer_);
        gl_.setComponentPaintingEnabled(false);
        gl_.setContinuousRepainting(false);
        gl_.setPreferredVersion({3, 2});
        gl_.setPreferredProfile(juce::OpenGLContext::Profile::core);
        if (!session.settings().get("ui.softwareRendering", false)) gl_.attachTo(*this);
        else software_ = true;

        vblank_ = juce::VBlankAttachment(this, [this](double now) { frame(now); });
        installHooks();
    }

    ~Content() override {
        const auto quitHook = session_.ui.requestQuit;
        session_.ui = {};
        session_.ui.requestQuit = quitHook;
        vblank_ = {};
        gl_.detach();
    }

    void resized() override { layout(); }
    void parentHierarchyChanged() override {
        layout();
        if (auto* peer = getPeer(); peer && peer != knownPeer_) {
            knownPeer_ = peer;
            releaseInputMethod(*peer);
            colourBar(*peer);
        }
    }

    void paint(juce::Graphics& g) override {
        if (!software_ || fallback_.isNull()) return;
        g.setImageResamplingQuality(juce::Graphics::lowResamplingQuality);
        g.drawImage(fallback_, getLocalBounds().toFloat());
    }

    // ---- Files dragged in from the desktop take the same path as drags inside the window.
    bool isInterestedInFileDrag(const juce::StringArray&) override { return context_.overlay != nullptr; }
    void fileDragEnter(const juce::StringArray& files, int x, int y) override {
        ui::DragItem item;
        item.kind = "file";
        item.data = {{"path", ui::fromJuce(files[0])}, {"paths", Json::array()}};
        for (const auto& f : files) item.data["paths"].push_back(ui::fromJuce(f));
        item.label = files.size() == 1 ? ui::fromJuce(juce::File(files[0]).getFileName()) : std::to_string(files.size()) + context_.tr(" files", " 个文件");
        item.icon = "file-audio";
        item.color = context_.theme->accent;
        context_.overlay->startDrag(std::move(item), *view_);
        fileDragMove(files, x, y);
    }
    void fileDragMove(const juce::StringArray&, int x, int y) override {
        const auto p = view_->getLocalPoint(this, juce::Point<int>(x, y).toFloat());
        context_.overlay->dragMoved(p.x, p.y);
    }
    void fileDragExit(const juce::StringArray&) override { context_.overlay->dragEnded(false); }
    void filesDropped(const juce::StringArray& files, int x, int y) override {
        fileDragMove(files, x, y);
        context_.overlay->dragEnded(true);
    }

    ui::UiContext& context() noexcept { return context_; }
    ui::MainView* mainView() noexcept { return dynamic_cast<ui::MainView*>(view_.get()); }      // null while a single panel is shown

    void check(const juce::File& folder, int attempt = 0) {
        if (renderer_.state() == gfx::GLRenderer::State::waiting && attempt < 50) {
            context_.requestFrame();
            const juce::Component::SafePointer<Content> self(this);
            juce::Timer::callAfterDelay(100, [self, folder, attempt] { if (self != nullptr) self->check(folder, attempt + 1); });
            return;
        }
        folder.createDirectory();
        const auto report = [folder](const juce::String& text, int code) {
            folder.getChildFile("report.txt").replaceWithText(text + "\n");
            juce::Logger::writeToLog(text);
            juce::JUCEApplication::getInstance()->setApplicationReturnValue(code);
            juce::JUCEApplication::getInstance()->quit();
        };
        if (renderer_.state() != gfx::GLRenderer::State::running) {
            report("OpenGL is not available: " + toJuce(renderer_.error()), 2);
            return;
        }
        frozen_ = true;     // keep the compared frame on screen
        gfx::DrawList list;
        const double ds = displayScale();
        frames_->make(1000.0, juce::roundToInt(getWidth() * ds), juce::roundToInt(getHeight() * ds), scale_, list, true);
        const auto soft = std::make_shared<gfx::Image>(gfx::renderToImage(list, resources_.atlas));
        const auto quads = list.quads.size();
        renderer_.capture([this, soft, quads, folder, report](gfx::Image gl) {
            int visible = 0, slight = 0, worst = 0;
            for (std::size_t i = 0; i < std::min(gl.pixels.size(), soft->pixels.size()); ++i) {
                const auto a = gfx::Color::unpack(gl.pixels[i]), b = gfx::Color::unpack(soft->pixels[i]);
                const int d = std::max({std::abs(a.r - b.r), std::abs(a.g - b.g), std::abs(a.b - b.b)});
                worst = std::max(worst, d);
                slight += d > 0 ? 1 : 0;
                visible += d > 6 ? 1 : 0;
            }
            // A few pixels may differ where a shape edge falls exactly between two rounding results.
            const bool same = gl.pixels.size() == soft->pixels.size() && visible < static_cast<int>(soft->pixels.size() / 20000);
            juce::MessageManager::callAsync([=, gl = std::move(gl), ms = renderer_.lastFrameMs()] {
                gfx::savePng(gl, ui::fromJuce(folder.getChildFile("opengl.png").getFullPathName()));
                gfx::savePng(*soft, ui::fromJuce(folder.getChildFile("software.png").getFullPathName()));
                report("size " + juce::String(gl.width) + "x" + juce::String(gl.height) + ", " + juce::String(static_cast<int>(quads)) + " quads, visibly different pixels: " + juce::String(visible)
                           + ", rounding differences: " + juce::String(slight) + ", largest: " + juce::String(worst) + ", OpenGL thread: " + juce::String(ms, 2) + " ms per frame", same ? 0 : 1);
            });
        });
        renderer_.submit(list);
        gl_.triggerRepaint();
    }

private:
    void readSettings() {
        const auto& s = session_.settings();
        context_.theme = &ui::findTheme(s.get("ui.theme", std::string("slate")));
        context_.setLanguage(session_.language());
        context_.reducedMotion = s.get("ui.reducedMotion", false);
        zoom_ = juce::jlimit(0.5f, 3.0f, s.get("ui.zoom", 1.0f));
        context_.requestFrame();
        if (auto* peer = getPeer()) colourBar(*peer);
    }

    void colourBar(juce::ComponentPeer& peer) {
        const auto& t = *context_.theme;
        // The top bar starts with a slightly lighter panel colour; the title bar continues it.
        const auto c = t.panel.lighter(0.05f);
        colourTitleBar(peer, juce::Colour(c.r, c.g, c.b), juce::Colour(t.text.r, t.text.g, t.text.b), t.dark);
    }

    // Physical pixels per component unit of this window.
    double displayScale() const {
       #if JUCE_MAC
        // Components are measured in points; the peer always reports 1 here.
        if (const auto* display = juce::Desktop::getInstance().getDisplays().getDisplayForRect(getScreenBounds())) return display->scale;
       #else
        if (const auto* peer = getPeer()) return peer->getPlatformScaleFactor() * juce::Desktop::getInstance().getGlobalScaleFactor();
       #endif
        return 1.0;
    }

    void layout() {
        scale_ = static_cast<float>(displayScale()) * zoom_;
        if (view_) {
            view_->setTransform(juce::AffineTransform::scale(zoom_));
            view_->setBounds(0, 0, static_cast<int>(std::ceil(static_cast<float>(getWidth()) / zoom_)), static_cast<int>(std::ceil(static_cast<float>(getHeight()) / zoom_)));
        }
        context_.requestFrame();
    }

    // Virtual machines, remote desktops and old graphics cards. Some drivers do not even get as far as an error.
    bool isWithoutOpenGL(double now) {
        if (renderer_.state() == gfx::GLRenderer::State::failed) return true;
        if (renderer_.state() == gfx::GLRenderer::State::running) firstFrame_ = 0.0;
        else if (firstFrame_ == 0.0) firstFrame_ = now;
        if (firstFrame_ == 0.0 || now - firstFrame_ < 5.0) return false;
        juce::Logger::writeToLog("Bitlody: OpenGL does not start, drawing without it");
        return true;
    }

    void frame(double now) {
        auto* peer = getPeer();
        if (frozen_ || !peer || !isShowing() || peer->isMinimised()) return;      // vblanks keep coming while hidden
        const double ds = displayScale();
        if (ds != lastDisplayScale_) {
            lastDisplayScale_ = ds;
            layout();
        }
        if (leavesOpenGL_) return;
        if (!software_ && isWithoutOpenGL(now)) {
            // Its own surface would stay on top of what paint() draws, and black. On Windows that surface is a window which
            // listens to the screen as well: it must not go while JUCE calls one listener after the other, as it does now.
            leavesOpenGL_ = true;
            juce::MessageManager::callAsync([self = juce::Component::SafePointer<Content>(this)] {
                if (self == nullptr) return;
                self->gl_.detach();
                self->software_ = true;
                self->leavesOpenGL_ = false;
                self->context_.requestFrame();
            });
            return;
        }
        const int w = juce::roundToInt(getWidth() * ds), h = juce::roundToInt(getHeight() * ds);
        if (w <= 0 || h <= 0 || !frames_->make(now, w, h, scale_, list_)) return;
        if (!software_) {
            renderer_.submit(list_);
            gl_.triggerRepaint();
            return;
        }
        const auto image = gfx::renderToImage(list_, resources_.atlas);
        if (fallback_.getWidth() != w || fallback_.getHeight() != h) fallback_ = juce::Image(juce::Image::RGB, w, h, false, juce::SoftwareImageType());
        const juce::Image::BitmapData data(fallback_, juce::Image::BitmapData::writeOnly);
        for (int y = 0; y < h; ++y) {
            auto* pixel = data.getLinePointer(y);
            for (int x = 0; x < w; ++x, pixel += data.pixelStride) {
                const auto c = gfx::Color::unpack(image.at(x, y));
                reinterpret_cast<juce::PixelRGB*>(pixel)->setARGB(255, c.r, c.g, c.b);
            }
        }
        repaint();
    }

    Json describe(ui::View& v) const {
        Json out = Json::array();
        const auto r = v.areaIn(*view_);
        if (!v.id.empty()) {
            Json j = {{"id", v.id}, {"x", juce::roundToInt(r.x)}, {"y", juce::roundToInt(r.y)}, {"w", juce::roundToInt(r.w)}, {"h", juce::roundToInt(r.h)}};
            if (const auto text = v.tooltip.empty() ? v.hint : v.tooltip; !text.empty()) j["text"] = text;
            out.push_back(std::move(j));
        }
        for (auto* c : v.getChildren())
            if (auto* child = dynamic_cast<ui::View*>(c); child && child->isVisible())
                for (auto& e : describe(*child)) out.push_back(std::move(e));
        return out;
    }

    void installHooks() {
        session_.ui.screenshot = [this](const std::string& panel, int scale) -> Result<CommandImage> {
            ui::View* v = panel.empty() ? view_.get() : input_->findById(panel);
            if (!v) return makeError("not_found", "There is no visible panel \"" + panel + "\".", "ui_layout lists the ids.");
            CommandImage image;
            image.bytes = gfx::encodePng(ui::renderView(context_, *v, static_cast<float>(juce::jlimit(1, 4, scale))));
            return image;
        };
        session_.ui.layout = [this] { return Json{{"width", view_->getWidth()}, {"height", view_->getHeight()}, {"controls", describe(*view_)}}; };
        session_.ui.input = [this](const Json& event) { return input_->run(event); };
        session_.ui.toast = [this](const std::string& text, const std::string& kind) {
            using Tone = ui::Overlay::Tone;
            if (context_.overlay) context_.overlay->toast(text, kind == "error" ? Tone::error : kind == "warning" ? Tone::warning : kind == "success" ? Tone::success : Tone::info);
        };
    }

    Session& session_;
    gfx::Resources resources_;
    ui::UiContext context_;
    gfx::GLRenderer renderer_;
    juce::OpenGLContext gl_;
    std::unique_ptr<ui::View> view_;
    std::unique_ptr<ui::FrameMaker> frames_;
    std::unique_ptr<ui::InputSimulator> input_;
    Connection settingsConnection_;
    gfx::DrawList list_;
    juce::Image fallback_;
    bool software_ = false, leavesOpenGL_ = false, frozen_ = false;
    float scale_ = 2.0f, zoom_ = 1.0f;
    double lastDisplayScale_ = 0.0, firstFrame_ = 0.0;
    juce::ComponentPeer* knownPeer_ = nullptr;      // only compared
    juce::VBlankAttachment vblank_;
};

MainWindow::MainWindow(Session& session, const std::string& panel) : DocumentWindow("Bitlody", juce::Colours::black, DocumentWindow::allButtons), session_(session) {
    setUsingNativeTitleBar(true);
    setContentOwned(new Content(session, panel), false);
    setResizable(true, false);
    setResizeLimits(960, 600, 32000, 32000);
    const auto state = session.settings().get("ui.window", std::string());
    if (state.empty() || !restoreWindowStateFromString(state)) {
        const auto* display = juce::Desktop::getInstance().getDisplays().getPrimaryDisplay();
        const auto area = display ? display->userBounds.toNearestInt() : juce::Rectangle<int>(0, 0, 1440, 900);
        centreWithSize(juce::jmin(1720, area.getWidth() * 9 / 10), juce::jmin(1000, area.getHeight() * 9 / 10));
    }
    connections_.push_back(session.songFileChanged.connect([this] { updateTitle(); }));
    connections_.push_back(session.document().changed.connect([this](const DocumentChange&) { updateTitle(); }));
    updateTitle();
    setVisible(true);
}

MainWindow::~MainWindow() {
    session_.settings().set("ui.window", ui::fromJuce(getWindowStateAsString()));
    clearContentComponent();
}

MainWindow::Content& MainWindow::content() noexcept { return *static_cast<Content*>(getContentComponent()); }

void MainWindow::updateTitle() {
    const auto& ctx = content().context();
    const auto file = session_.songFile();
    juce::String title = file == juce::File() ? toJuce(ctx.tr("Untitled song", "未命名歌曲")) : file.getFileNameWithoutExtension();
    if (session_.document().isModified()) title << toJuce(ctx.tr(" (edited)", "（未保存）"));
    title << " - Bitlody";
    title = toJuce(ctx.shown(ui::fromJuce(title)));
    if (getName() != title) setName(title);
}

void MainWindow::confirmDiscard(std::function<void()> then) {
    if (auto* main = content().mainView()) main->files().confirmDiscard(std::move(then));
    else then();
}

void MainWindow::offerRecovery(const juce::File& copy) {
    auto& ctx = content().context();
    if (!ctx.overlay) return;
    using Role = ui::DialogButton::Role;
    const auto time = copy.getLastModificationTime().formatted("%m-%d %H:%M");
    ctx.overlay->showDialog(ctx.tr("Unsaved work found", "找到没保存的工作"),
                            ui::fromJuce(toJuce(ctx.tr("Bitlody did not close normally last time. A copy from ", "上次 Bitlody 没有正常关闭，这里有一份 ")) + time + toJuce(ctx.tr(" is available.", " 的副本。"))),
                            {{ctx.tr("Restore", "恢复"), Role::primary, [this, copy] { if (const auto r = Autosave::recover(session_, copy); !r) session_.ui.toast(errorText(r.error(), session_.chinese()), "error"); }},
                             {ctx.tr("Discard", "丢弃"), Role::danger, [copy] { copy.deleteFile(); }}});
}

void MainWindow::checkRenderer(const juce::File& folder) { content().check(folder); }

void MainWindow::closeButtonPressed() { juce::JUCEApplication::getInstance()->systemRequestedQuit(); }

}  // namespace bitlody
