#include "ui/browser/Finder.h"

#include "core/TempoMap.h"
#include "ui/View.h"
#include "ui/browser/Format.h"
#include "ui/browser/Letters.h"

#include <algorithm>
#include <utility>

namespace bitlody::ui::browser {

namespace {

constexpr int kFew = 24, kMany = 400;               // rows of a group before and after somebody asks for all
// How well a term must fit (see SearchText::match). Two letters are in nearly every name somewhere, and why a row was
// found by its name in the other language, or by what kind of thing it is, has to be obvious.
constexpr float kShortFits = 6.5f, kOtherFits = 7.0f, kWordFits = 5.0f;
constexpr std::size_t kShort = 2;

const char* nameOf(const UiContext& ui, Finder::Group g) {
    switch (g) {
        case Finder::Group::sounds: return ui.tr("Instruments and presets", "乐器和音色");
        case Finder::Group::effects: return ui.tr("Effects", "效果器");
        case Finder::Group::plugins: return ui.tr("Plug-ins", "插件");
        case Finder::Group::samples: return ui.tr("Samples", "采样");
        case Finder::Group::instruments: return ui.tr("Instrument files", "乐器音色文件");
        case Finder::Group::song: return ui.tr("In this song", "工程里");
    }
    return "";
}

}  // namespace

Finder::Finder(UiContext& context, Catalogue& catalogue, SampleIndex& samples, const Favourites& favourites) : ui_(context), catalogue_(catalogue), samples_(samples), favourites_(favourites) {}

void Finder::add(std::string key, ListRow row, const std::string& other, const std::string& words, Group group, float bonus) {
    Candidate c;
    c.letters = lettersOf(row.text) | lettersOf(other) | lettersOf(words);
    c.title = SearchText(row.text);
    c.other = SearchText(other);
    c.words = SearchText(words);
    c.alias = other;
    c.key = std::move(key);
    c.row = std::move(row);
    c.group = group;
    c.bonus = bonus;
    candidates_.push_back(std::move(c));
}

void Finder::collect() {
    stale_ = false;
    candidates_.clear();
    for (auto& item : catalogue_.everything()) {
        const bool plugin = item.entry.kind == Entry::Kind::plugin;
        const Group group = plugin ? Group::plugins : item.kind == DeviceKind::instrument ? Group::sounds : Group::effects;
        add(item.entry.key(), std::move(item.row), item.other, item.words, group, item.entry.kind == Entry::Kind::device ? 1.0f : 0.0f);
    }
    const Project& p = ui_.project();
    for (const auto& m : p.media) {
        ListRow row;
        row.text = m.name.empty() ? m.file : m.name;
        row.icon = "file-audio";
        row.iconTint = Tint::track(6);
        row.detail = durationText(ui_, m.seconds());
        add(Entry{Entry::Kind::media, m.id.str(), {}}.key(), std::move(row), {}, ui_.tr("audio file", "音频文件"), Group::song, 0.5f);
    }
    const TempoMap map(p);
    for (const auto& t : p.tracks)
        for (const auto& c : t->clips) {
            ListRow row;
            row.text = c->name.empty() ? t->name : c->name;
            row.icon = c->type == ClipType::midi ? "music-notes-simple" : "waveform";
            row.iconTint = Tint::track(c->color >= 0 ? c->color : t->color);
            const auto bar = std::to_string(map.barIndexAt(c->start) + 1);
            row.detail = ui_.chinese ? "第 " + bar + " 小节" : "bar " + bar;
            add(Entry{Entry::Kind::clip, c->id.str(), {}}.key(), std::move(row), {}, t->name, Group::song, 0.0f);
        }
}

void Finder::clear() {
    samples_.cancelSearch();
    instrumentRequest_.reset();
    terms_.clear();
    typed_.clear();
    found_ = {};
    waiting_ = false;
}

void Finder::search(const std::string& typed, Group first) {
    if (stale_) collect();
    first_ = first;
    typed_ = typed;
    terms_ = searchTerms(typed);
    if (terms_.empty()) {
        clear();
        return;
    }
    for (auto& f : found_) f.open = false;
    for (const Group g : {Group::sounds, Group::effects, Group::plugins, Group::song}) of(g) = {};

    std::uint64_t needed = 0;
    for (const auto& term : terms_)
        for (const char32_t c : term)
            if (c < 128) {
                const char one = static_cast<char>(c);
                needed |= lettersNeeded({&one, 1});
            }
    for (const auto& c : candidates_) {
        if ((c.letters & needed) != needed) continue;
        float score = c.bonus + (favourites_.contains(c.key) ? 1.5f : 0.0f);
        bool fits = true, byAlias = false;
        for (const auto& term : terms_) {
            float title = c.title.match(term), other = c.other.match(term);
            if (term.size() <= kShort && title < kShortFits) title = 0.0f;
            if (other < kOtherFits) other = 0.0f;
            const float best = std::max({title, other * 0.95f, title <= 0.0f && other <= 0.0f && c.words.beginsWith(term) ? kWordFits : 0.0f});
            fits = best > 0.0f;
            if (!fits) break;
            byAlias = byAlias || (title <= 0.0f && other > 0.0f);
            score += best;
        }
        if (!fits) continue;
        Hit hit{c.key, c.row, {}, score};
        if (byAlias) hit.row.detail = c.alias;
        for (const auto& term : terms_) {
            std::vector<bool> used;
            if (c.title.match(term, &used) <= (term.size() <= kShort ? kShortFits : 0.0f)) continue;
            hit.used.resize(used.size(), false);
            for (std::size_t i = 0; i < used.size(); ++i)
                if (used[i]) hit.used[i] = true;
        }
        of(c.group).hits.push_back(std::move(hit));
    }
    for (auto& f : found_) {
        if (&f == &of(Group::samples)) continue;
        std::stable_sort(f.hits.begin(), f.hits.end(), [](const Hit& a, const Hit& b) { return a.score > b.score; });
        f.total = static_cast<int>(f.hits.size());
    }
    askSamples();
    askInstruments();
}

void Finder::askInstruments() {
    instrumentRequest_.reset();
    auto& group = of(Group::instruments);
    group.hits.clear();
    group.total = 0;
    if (!samples_.set().hasInstruments || samples_.isReading()) return;
    instrumentRequest_ = std::make_shared<int>(0);
    CommandContext context{ui_.session, ui_.doc(), Actor::user()};
    ui_.session.commands().execute(context, "library_search", {{"kind", "instrument_file"}, {"query", typed_}, {"limit", 100}, {"refresh", std::exchange(rescan_, false)}},
        [this, request = std::weak_ptr<int>(instrumentRequest_)](CommandResult result) {
            if (request.expired()) return;
            instrumentRequest_.reset();
            if (result) {
                auto& found = of(Group::instruments);
                found.total = result->data.at("total").get<int>();
                for (const auto& file : result->data.at("results")) {
                    const juce::File path(toJuce(file.at("use").get<std::string>()));
                    Hit hit{Entry{Entry::Kind::file, fromJuce(path.getFullPathName()), {}}.key(), {}, {}, 0.0f};
                    hit.row.text = fromJuce(path.getFileName());
                    hit.row.icon = "piano-keys";
                    hit.row.iconTint = Tint::track(Catalogue::kPluginColor);
                    found.hits.push_back(std::move(hit));
                }
            }
            if (onSamples) onSamples();
        });
}

void Finder::askSamples() {
    waiting_ = true;            // what was found for the text before stays until the answer is there, so that nothing flickers
    samples_.search(typed_, of(Group::samples).open ? kMany : kFew + 1, [this](std::vector<SampleHit> hits, int total) {
        waiting_ = false;
        Found& found = of(Group::samples);
        found.hits.clear();
        found.total = total;
        for (auto& h : hits) {
            Hit hit{Entry{Entry::Kind::file, h.path, {}}.key(), {}, std::move(h.used), h.score};
            hit.row.text = std::move(h.name);
            hit.row.icon = isMidiFile(h.path) ? "music-notes" : "file-audio";
            hit.row.iconTint = Tint::track(6);
            hit.row.detail = std::move(h.folder);
            found.hits.push_back(std::move(hit));
        }
        if (onSamples) onSamples();
    });
}

void Finder::showAll(const std::string& key) {
    for (std::size_t g = 0; g < kGroups; ++g) {
        if (key != kMore + std::to_string(g)) continue;
        found_[g].open = true;
        if (static_cast<Group>(g) == Group::samples) askSamples();
    }
}

std::array<Finder::Group, Finder::kGroups> Finder::order() const {
    std::array<Group, kGroups> out{Group::sounds, Group::instruments, Group::effects, Group::plugins, Group::samples, Group::song};
    std::stable_partition(out.begin(), out.end(), [this](Group g) { return g == first_; });
    return out;
}

std::vector<TreeItem> Finder::rows() const {
    std::vector<TreeItem> out;
    for (const Group g : order()) {
        const Found& found = of(g);
        if (found.hits.empty()) continue;
        const auto number = std::to_string(static_cast<int>(g));
        TreeItem heading;
        heading.key = "group:found:" + number;
        heading.row.header = true;
        heading.row.text = std::string(nameOf(ui_, g)) + "  " + grouped(static_cast<std::size_t>(found.total));
        out.push_back(std::move(heading));
        const std::size_t shown = std::min(found.hits.size(), static_cast<std::size_t>(found.open ? kMany : kFew));
        for (std::size_t i = 0; i < shown; ++i) out.push_back({found.hits[i].key, found.hits[i].row, false});
        if (found.total <= static_cast<int>(shown)) continue;
        TreeItem more;
        more.key = kMore + number;
        const std::string rest = grouped(static_cast<std::size_t>(found.total) - shown);
        more.row.text = found.open ? rest + ui_.tr(" more: type a little more", " 个没显示，多输入几个字") : ui_.tr("Show ", "再显示 ") + rest + ui_.tr(" more", " 个");
        more.row.icon = "dots-three";
        more.row.dim = true;
        out.push_back(std::move(more));
    }
    return out;
}

std::unordered_map<std::string, std::vector<bool>> Finder::matches() const {
    std::unordered_map<std::string, std::vector<bool>> out;
    for (const auto& found : found_)
        for (const auto& hit : found.hits)
            if (!hit.used.empty()) out.emplace(hit.key, hit.used);
    return out;
}

int Finder::count() const noexcept {
    int n = 0;
    for (const auto& f : found_) n += f.total;
    return n;
}

std::string Finder::first() const {
    for (const Group g : order())
        if (!of(g).hits.empty()) return of(g).hits.front().key;
    return {};
}

}  // namespace bitlody::ui::browser
