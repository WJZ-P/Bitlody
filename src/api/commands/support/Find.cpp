#include "api/commands/support/Find.h"

#include "core/Edit.h"

#include <algorithm>
#include <utility>

namespace bitlody::cmd {

namespace {

// "t4 Bass", copied from a listing, counts as "t4".
template <class AnyId>
std::optional<AnyId> leadingId(std::string_view text) {
    return AnyId::parse(text.substr(0, text.find(' ')));
}

std::string named(const std::string& id, const std::string& name) { return name.empty() ? id : id + " " + name; }

// Picks the one object with this name out of `items` (id text, name), or explains why that is impossible.
Result<std::size_t> pickByName(const std::string& text, const std::vector<std::pair<std::string, std::string>>& items, const std::string& kind, const std::string& where) {
    std::vector<std::size_t> hits;
    for (std::size_t i = 0; i < items.size(); ++i)
        if (sameName(items[i].second, text)) hits.push_back(i);
    if (hits.size() == 1) return hits.front();
    if (hits.size() > 1) {
        std::vector<std::string> ids;
        for (const auto i : hits) ids.push_back(items[i].first);
        return makeError("ambiguous", std::to_string(hits.size()) + " " + kind + "s" + where + " are called \"" + text + "\": " + joined(ids) + ".", "Use the id.");
    }
    if (items.empty()) return makeError("not_found", "There is no " + kind + " \"" + text + "\"" + where + ", because there are no " + kind + "s.");
    std::vector<std::string> names, labels;
    for (const auto& [id, name] : items) {
        names.push_back(name);
        labels.push_back(named(id, name));
    }
    // Suggest with the id, so that the next call works whatever the name is.
    const auto nearby = closest(text, names);
    std::vector<std::string> nearLabels;
    for (const auto& n : nearby)
        for (std::size_t i = 0; i < names.size(); ++i)
            if (names[i] == n && std::find(nearLabels.begin(), nearLabels.end(), labels[i]) == nearLabels.end() && nearLabels.size() < 5) nearLabels.push_back(labels[i]);
    std::string hint;
    if (!nearLabels.empty()) {
        hint = "Nearest: " + joined(nearLabels) + ".";
    } else {
        const std::size_t shown = std::min<std::size_t>(labels.size(), 20);
        hint = "There are: " + joined({labels.begin(), labels.begin() + static_cast<std::ptrdiff_t>(shown)}) + (labels.size() > shown ? " and " + std::to_string(labels.size() - shown) + " more" : "") + ".";
    }
    return makeError("not_found", "There is no " + kind + " \"" + text + "\"" + where + ".", hint);
}

std::string onTrack(const Project& p, TrackId id) {
    const Track* t = p.findTrack(id);
    return t ? " on " + named(id.str(), t->name) : std::string();
}

template <class Fn>
void forEachTrack(const Project& p, TrackId only, Fn&& fn) {
    for (const auto& t : p.tracks)
        if (!only || t->id == only) fn(*t);
    if (!only || p.master->id == only) fn(*p.master);
}

}  // namespace

bool sameName(std::string_view a, std::string_view b) { return lowerCase(trimmed(a)) == lowerCase(trimmed(b)); }

std::vector<std::string> closest(std::string_view wanted, const std::vector<std::string>& names, std::size_t count) {
    const std::string w = lowerCase(trimmed(wanted));
    std::vector<std::pair<int, std::string>> ranked;
    for (const auto& name : names) {
        const std::string n = lowerCase(name);
        if (n.empty() || w.empty()) continue;
        int score = textDistance(w, n);
        const bool contains = n.find(w) != std::string::npos || w.find(n) != std::string::npos;
        const int limit = std::max(1, static_cast<int>(std::max(w.size(), n.size())) / 3);
        if (!contains && score > limit) continue;
        if (contains) score = std::min(score, 1);
        if (std::none_of(ranked.begin(), ranked.end(), [&](const auto& r) { return r.second == name; })) ranked.emplace_back(score, name);
    }
    std::stable_sort(ranked.begin(), ranked.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    std::vector<std::string> out;
    for (std::size_t i = 0; i < ranked.size() && i < count; ++i) out.push_back(ranked[i].second);
    return out;
}

std::string suggestion(std::string_view wanted, const std::vector<std::string>& names, const std::string& label) {
    const auto nearby = closest(wanted, names);
    if (nearby.size() == 1) return "Did you mean \"" + nearby.front() + "\"?";
    if (!nearby.empty()) return "Nearest: " + joined(nearby) + ".";
    if (names.empty()) return {};
    const std::size_t shown = std::min<std::size_t>(names.size(), 20);
    return label + ": " + joined({names.begin(), names.begin() + static_cast<std::ptrdiff_t>(shown)}) + (names.size() > shown ? " and " + std::to_string(names.size() - shown) + " more" : "") + ".";
}

Result<TrackId> findTrack(const Project& p, const std::string& text) {
    if (const auto id = leadingId<TrackId>(trimmed(text))) {
        const auto t = edit::requireTrack(p, *id);
        return t ? Result<TrackId>(*id) : Result<TrackId>(t.error());
    }
    std::vector<std::pair<std::string, std::string>> items;
    std::vector<TrackId> ids;
    for (const auto& t : p.tracks) {
        items.emplace_back(t->id.str(), t->name);
        ids.push_back(t->id);
    }
    if (sameName(text, "master") || (sameName(text, p.master->name) && std::none_of(items.begin(), items.end(), [&](const auto& i) { return sameName(i.second, text); }))) return p.master->id;
    const auto i = pickByName(text, items, "track", "");
    if (i) return ids[*i];
    if (!ids.empty()) return i.error();
    return makeError("not_found", "There is no track \"" + text + "\", because there are no tracks.", "Add it with track_edit: {\"op\":\"add\",\"name\":\"" + text + "\",\"sound\":\"chip\"}.");
}

Result<ClipId> findClip(const Project& p, const std::string& text, TrackId within) {
    if (const auto id = leadingId<ClipId>(trimmed(text))) {
        const Track* owner = nullptr;
        const auto c = edit::requireClip(p, *id, &owner);
        if (!c) return c.error();
        if (within && owner->id != within) return makeError("not_found", id->str() + " is on " + named(owner->id.str(), owner->name) + ", not" + onTrack(p, within) + ".");
        return *id;
    }
    std::vector<std::pair<std::string, std::string>> items;
    std::vector<ClipId> ids;
    forEachTrack(p, within, [&](const Track& t) {
        for (const auto& c : t.clips) {
            items.emplace_back(c->id.str(), c->name);
            ids.push_back(c->id);
        }
    });
    const auto i = pickByName(text, items, "clip", onTrack(p, within));
    if (i) return ids[*i];
    // Clips often have no name of their own, and callers say what track they mean.
    if (const auto t = within ? Result<TrackId>(i.error()) : findTrack(p, text)) {
        const Track& track = *p.findTrack(*t);
        if (track.clips.size() == 1) return track.clips.front()->id;
        std::vector<std::string> own;
        for (const auto& c : track.clips) own.push_back(named(c->id.str(), c->name));
        return makeError("not_found", "\"" + text + "\" is a track, not a clip.", own.empty() ? "It has no clips." : "Its clips: " + joined({own.begin(), own.begin() + static_cast<std::ptrdiff_t>(std::min<std::size_t>(own.size(), 20))}) + (own.size() > 20 ? " and more." : "."));
    }
    return i.error();
}

Result<DeviceId> findDevice(const Project& p, const std::string& text, TrackId within) {
    const std::string_view name = trimmed(text);
    if (const auto id = leadingId<DeviceId>(name)) {
        const Track* owner = nullptr;
        const auto d = edit::requireDevice(p, *id, &owner);
        if (!d) return d.error();
        if (within && owner->id != within) return makeError("not_found", id->str() + " is on " + named(owner->id.str(), owner->name) + ", not" + onTrack(p, within) + ".");
        return *id;
    }
    std::vector<std::pair<std::string, std::string>> items, types;
    std::vector<DeviceId> ids;
    forEachTrack(p, within, [&](const Track& t) {
        for (const auto& d : t.devices) {
            items.emplace_back(d->id.str(), d->name);
            types.emplace_back(d->id.str(), d->type);
            ids.push_back(d->id);
        }
    });
    if (const Track* t = within ? p.findTrack(within) : nullptr; t && t->type == TrackType::instrument && sameName(name, "instrument"))
        for (const auto& d : t->devices) {
            const auto* spec = findDeviceSpec(d->type);
            if (d->isPlugin() || (spec && spec->kind == DeviceKind::instrument)) return d->id;
            if (spec && spec->kind == DeviceKind::audioEffect) break;       // the instrument comes before the effects
        }
    const auto i = pickByName(std::string(name), items, "device", onTrack(p, within));
    if (i) return ids[*i];
    // "eq" also finds the equaliser that was renamed to "Low cut".
    if (const auto byType = pickByName(std::string(name), types, "device", {}); byType) return ids[*byType];
    // "Bass/EQ": the last slash, because names may contain some.
    if (const auto slash = name.rfind('/'); !within && slash != std::string_view::npos && slash > 0)
        if (const auto track = findTrack(p, std::string(name.substr(0, slash)))) return findDevice(p, std::string(name.substr(slash + 1)), *track);
    return i.error();
}

Result<MarkerId> findMarker(const Project& p, const std::string& text) {
    std::vector<std::pair<std::string, std::string>> items;
    for (const auto& m : p.markers) {
        if (leadingId<MarkerId>(trimmed(text)) == std::optional<MarkerId>(m.id)) return m.id;
        items.emplace_back(m.id.str(), m.name);
    }
    const auto i = pickByName(text, items, "section or marker", "");
    return i ? Result<MarkerId>(p.markers[*i].id) : Result<MarkerId>(i.error());
}

Result<int> findParam(const std::vector<ParamSpec>& params, const std::string& text, const std::string& owner) {
    std::string id = lowerCase(trimmed(text));
    std::replace(id.begin(), id.end(), ' ', '_');
    std::replace(id.begin(), id.end(), '-', '_');
    std::vector<int> byName;
    std::vector<std::string> ids;
    for (std::size_t i = 0; i < params.size(); ++i) {
        if (lowerCase(params[i].id) == id || params[i].id == text) return static_cast<int>(i);
        if (sameName(params[i].name, text) || (!params[i].nameZh.empty() && params[i].nameZh == trimmed(text))) byName.push_back(static_cast<int>(i));
        ids.push_back(params[i].id);
    }
    if (byName.size() == 1) return byName.front();
    if (byName.size() > 1) {
        std::vector<std::string> same;
        for (const int i : byName) same.push_back(params[static_cast<std::size_t>(i)].id);
        return makeError("ambiguous", "Several parameters of " + owner + " are called \"" + text + "\": " + joined(same) + ".", "Use the id.");
    }
    return makeError("not_found", owner + " has no parameter \"" + text + "\".", suggestion(id, ids, "Parameters"));
}

Result<std::vector<TrackId>> findTracks(const Project& p, const Json& value, const std::string& name) {
    std::vector<TrackId> out;
    const auto add = [&](const std::string& text) -> Result<void> {
        const auto id = findTrack(p, text);
        if (!id) return id.error();
        if (std::find(out.begin(), out.end(), *id) == out.end()) out.push_back(*id);
        return {};
    };
    if (value.is_string()) {
        // A name may contain a comma, so try the whole text first.
        const std::string whole = value.get<std::string>();
        if (add(whole)) return out;
        std::string_view rest = whole;
        while (true) {
            const auto comma = rest.find(',');
            if (const auto part = trimmed(rest.substr(0, comma)); !part.empty())
                if (auto r = add(std::string(part)); !r) return r.error();
            if (comma == std::string_view::npos) break;
            rest.remove_prefix(comma + 1);
        }
    } else if (value.is_array()) {
        for (const auto& e : value) {
            if (!e.is_string()) return makeError("invalid_params", name + ": expected track ids or names, got " + e.dump() + ".");
            if (auto r = add(e.get<std::string>()); !r) return r.error();
        }
    } else {
        return makeError("invalid_params", name + ": expected track ids or names, e.g. [\"t3\", \"Bass\"].");
    }
    if (out.empty()) return makeError("invalid_params", name + ": no track was given.");
    return out;
}

}  // namespace bitlody::cmd
