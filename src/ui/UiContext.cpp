#include "ui/UiContext.h"

#include "engine/Background.h"
#include "gfx/Words.h"
#include "ui/SongWatch.h"

#include <utility>

namespace bitlody::ui {

struct UiContext::Jobs {
    std::shared_ptr<bool> alive = std::make_shared<bool>(true);
    engine::Background threads{"Bitlody interface", 2};
};

UiContext::UiContext(Session& s, gfx::Resources& g) : session(s), gfx(g), theme(&allThemes().front()), watch(std::make_unique<SongWatch>(*this)), jobs_(std::make_unique<Jobs>()) {}
UiContext::~UiContext() = default;

const std::vector<Language>& languages() {
    static const std::vector<Language> all = {{"zh", "简体中文"}, {"zh-Hant", "繁體中文"}, {"en", "English"}};
    return all;
}

void UiContext::setLanguage(const std::string& id) {
    chinese = id == "zh" || id == "zh-Hant" || id == "zh-Hans";
    traditional_ = id == "zh-Hant";
    gfx.text.setWords(traditional_ ? &gfx::WordTable::traditional() : nullptr);
    requestFrame();
}

void UiContext::inBackground(std::function<void()> job, std::function<void()> done) {
    jobs_->threads.add([job = std::move(job), done = std::move(done), alive = std::weak_ptr<bool>(jobs_->alive)]() mutable {
        job();
        // What `job` and `done` hold is given back on the message thread, where it came from.
        juce::MessageManager::callAsync([job = std::move(job), done = std::move(done), alive = std::move(alive)] {
            if (!alive.expired()) done();
        });
    });
}

}  // namespace bitlody::ui
