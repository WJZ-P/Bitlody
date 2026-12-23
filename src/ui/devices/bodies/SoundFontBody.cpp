// The SoundFont player: the file, its sounds as a list to search, and the knobs.
#include "core/Result.h"
#include "devices/analog/SoundFont.h"
#include "ui/Overlay.h"
#include "ui/controls/Button.h"
#include "ui/controls/List.h"
#include "ui/controls/TextField.h"
#include "ui/devices/bodies/Bodies.h"
#include "ui/devices/bodies/Common.h"
#include "ui/devices/bodies/Samples.h"
#include "ui/devices/bodies/Sequence.h"
#include "ui/devices/bodies/VoiceSections.h"
#include "ui/overlay/Search.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace bitlody::ui::bodies {

namespace {

namespace fonts = gfx::fonts;

constexpr int kDrumBank = 128;

class SoundList final : public View, public DropTarget {
public:
    explicit SoundList(DeviceLink& link) : View(link.ui), link_(link), file_(link.ui, {"Choose a SoundFont…", "选择 SoundFont…"}, "folder-open"), search_(link.ui, {"Search sounds", "搜索音色"}), list_(link.ui) {
        setInterceptsMouseClicks(true, true);
        id = "device." + link.id.str() + ".soundfont";
        file_.id = id + ".file";
        file_.align = Align::left;
        file_.font = fonts::small;
        file_.setTip({"The file with the sounds\nClick to choose another .sf2 file, or drop one here", "音色文件\n点击选择其他 .sf2 文件，也可以拖到这里"});
        file_.onClick = [this] {
            const juce::Component::SafePointer<SoundList> safe(this);
            question_ = chooseFile(ui, "SoundFont", "*.sf2", [safe](std::string path) { if (safe != nullptr) safe->load(path); });
        };
        search_.id = id + ".search";
        search_.onChange = [this](const std::string&) { filter(); };
        list_.id = id + ".list";
        list_.sunken = true;
        list_.rowHeight = 20.0f;
        list_.emptyIcon = "piano-keys";
        list_.rowAt = [this](int row) {
            const auto& s = sounds_[static_cast<std::size_t>(shown_[static_cast<std::size_t>(row)])];
            ListRow r;
            r.text = s.name;
            r.detail = s.bank == kDrumBank ? ui.tr("Drums ", "鼓 ") + std::to_string(s.program) : (s.bank > 0 ? std::to_string(s.bank) + ":" : std::string()) + std::to_string(s.program);
            r.strong = s.bank == bank_ && s.program == program_;
            return r;
        };
        list_.onSelect = [this] {
            if (list_.current() < 0) return;
            const auto& s = sounds_[static_cast<std::size_t>(shown_[static_cast<std::size_t>(list_.current())])];
            if (s.bank == bank_ && s.program == program_) return;
            link_.setState(s.name, [&](Json& state) {
                state["bank"] = s.bank;
                state["program"] = s.program;
            });
        };
        for (View* v : {static_cast<View*>(&file_), static_cast<View*>(&search_), static_cast<View*>(&list_)}) addAndMakeVisible(*v);
        update();
    }
    void tick(double dt) override {
        if (std::exchange(seen_, link_.revision()) != link_.revision()) update();
        drop_.set(dropping_ ? 1.0f : 0.0f);
        if (drop_.step(dt)) requestFrame();
    }
    void resized() override {
        const int w = getWidth(), h = getHeight(), search = w > 230 ? w * 2 / 5 : 0;
        file_.setBounds(0, 0, w - (search > 0 ? search + 4 : 0), 24);
        search_.setVisible(search > 0);
        search_.setBounds(w - search, 0, search, 24);
        list_.setBounds(0, 28, w, std::max(20, h - 28));
    }
    void drawOver(Canvas& c) override {
        if (drop_ > 0.01f) c.outline(area(), theme().accent.withAlpha(drop_), theme().controlRadius, 2.0f);
    }
    bool canDrop(const DragItem& item, float, float) override {
        dropping_ = !soundFont(item).empty();
        requestFrame();
        return dropping_;
    }
    void dragLeft() override {
        dropping_ = false;
        requestFrame();
    }
    void drop(const DragItem& item, float, float) override {
        dragLeft();
        load(soundFont(item));
    }

private:
    static std::string soundFont(const DragItem& item) {
        for (const auto& path : droppedFiles(item))
            if (juce::File(toJuce(path)).hasFileExtension("sf2")) return path;
        return {};
    }
    void load(const std::string& path) {
        link_.setState(ui.tr("Load SoundFont", "载入 SoundFont"), [&](Json& state) {
            state["file"] = path;
            state["bank"] = 0;
            state["program"] = 0;
        });
    }
    void update() {
        const Json& state = link_.state();
        const std::string path = state.is_object() && state.contains("file") && state["file"].is_string() ? state["file"].get<std::string>() : std::string();
        bank_ = static_cast<int>(numberIn(state, "bank", 0.0));
        program_ = static_cast<int>(numberIn(state, "program", 0.0));
        if (path != path_ || !asked_) {
            path_ = path;
            asked_ = true;
            sounds_.clear();
            filter();
            const std::string name = fromJuce(juce::File::createFileWithoutCheckingPath(toJuce(path)).getFileName());
            file_.setText(path.empty() ? Caption{"Choose a SoundFont…", "选择 SoundFont…"} : Caption{name, name});
            file_.look = path.empty() ? Button::Look::primary : Button::Look::normal;
            list_.emptyText = path.empty() ? Caption{"An .sf2 file holds many sampled instruments", ".sf2 文件里有许多采样乐器"} : Caption{"Reading the file…", "正在读取…"};
            if (!path.empty()) readFile(path);
        }
        chooseCurrent();
        requestFrame();
    }
    void readFile(const std::string& path) {
        const auto found = std::make_shared<Result<std::vector<SoundFontPreset>>>(std::vector<SoundFontPreset>{});
        const juce::Component::SafePointer<SoundList> safe(this);
        ui.inBackground([found, path] { *found = listSoundFontPresets(path); }, [safe, found, path] {
            if (safe == nullptr || safe->path_ != path) return;
            if (*found) safe->sounds_ = **found;
            else safe->list_.emptyText = {(*found).error().message, "无法读取这个文件"};
            safe->filter();
            safe->chooseCurrent();
        });
    }
    void filter() {
        shown_.clear();
        const auto terms = searchTerms(search_.text());
        for (std::size_t i = 0; i < sounds_.size(); ++i) {
            const SearchText name(sounds_[i].name);
            if (std::all_of(terms.begin(), terms.end(), [&](const std::u32string& term) { return name.match(term) > 0.0f; })) shown_.push_back(static_cast<int>(i));
        }
        list_.setRowCount(static_cast<int>(shown_.size()));
        chooseCurrent();
    }
    void chooseCurrent() {
        for (std::size_t row = 0; row < shown_.size(); ++row) {
            const auto& s = sounds_[static_cast<std::size_t>(shown_[row])];
            if (s.bank == bank_ && s.program == program_) {
                if (list_.current() != static_cast<int>(row)) list_.setCurrent(static_cast<int>(row));
                return;
            }
        }
        list_.setSelection({});
    }

    DeviceLink& link_;
    Button file_;
    SearchField search_;
    ListView list_;
    std::vector<SoundFontPreset> sounds_;
    std::vector<int> shown_;                                // into sounds_
    std::string path_;
    FileQuestion question_;
    int bank_ = 0, program_ = 0;
    bool asked_ = false, dropping_ = false;
    std::uint64_t seen_ = 0;
    Spring drop_{0.0f, 0.1f};
};

}  // namespace

Body soundFont(DeviceLink& link) {
    auto body = std::make_unique<DeviceBody>(link);
    auto& s = body->section({"Sounds", "音色"}, 13);
    s.picture(std::make_unique<SoundList>(link), {110.0f, 250.0f, 320.0f});
    for (const char* p : {"transpose", "fine", "velocity", "attack", "release", "cutoff"}) s.knob(p);
    addVoiceSection(link, *body, 8, true);
    return body;
}

}  // namespace bitlody::ui::bodies
