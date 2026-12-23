#pragma once
// What the open song brings to the browser: its audio files, those that nothing uses any more, and its clips by track.
#include "core/Model.h"
#include "ui/controls/List.h"
#include "ui/UiContext.h"

#include <optional>
#include <set>
#include <string>
#include <vector>

namespace bitlody::ui::browser {

// The audio files that clips and devices of a song use.
std::set<MediaId> usedMedia(const Project& project);

class SongShelf {
public:
    explicit SongShelf(UiContext& context) : ui_(context) {}

    std::vector<TreeItem> children(const std::string& folder);      // for TreeView::childrenOf
    std::vector<MediaId> unused() const;
    bool isEmpty() const;
    std::string summary() const;                                    // "4 个音频 · 1 个未使用"

    std::optional<ListRow> rowOf(MediaId media) const;
    std::optional<ListRow> rowOf(ClipId clip) const;

    // Nothing of what is shown here differs: then the rows need not be made again. Quick: compares identities.
    static bool looksSame(const Project& a, const Project& b);

private:
    const std::set<MediaId>& used() const;
    UiContext& ui_;
    mutable std::set<MediaId> used_;
    mutable ProjectPtr usedOf_;                                     // the state `used_` was worked out for
};

}  // namespace bitlody::ui::browser
