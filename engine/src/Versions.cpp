#include "tob/Versions.h"

#include "tob/Loadouts.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>

// Build versions: see tob/Versions.h for the format.

namespace tob {
namespace {

using json = nlohmann::json;
using Part = VersionChange::Part;
using Texts = std::vector<std::string>;

constexpr const char* kField = "versions";

// Files and codes come from other players: every member is read only as the kind it should be.
const json& member(const json& j, const char* key) {
    static const json none;
    if (!j.is_object()) return none;
    const auto it = j.find(key);
    return it == j.end() ? none : *it;
}
std::string textOf(const json& j, const char* key) {
    const json& v = member(j, key);
    return v.is_string() ? v.get<std::string>() : std::string();
}
int intOf(const json& j, const char* key) {
    const json& v = member(j, key);
    return v.is_number() ? static_cast<int>(std::clamp(v.get<double>(), -1e6, 1e6)) : 0;
}
const json& listOf(const json& j, const char* key) {
    static const json none = json::array();
    const json& v = member(j, key);
    return v.is_array() ? v : none;
}

bool inRange(const json& versions, int index) { return versions.is_array() && index >= 0 && index < static_cast<int>(versions.size()); }

// Only what json::diff writes: a "copy" in a code from elsewhere could double a build over and over.
bool ownPatch(const json& patch) {
    return patch.is_array() && std::ranges::all_of(patch, [](const json& step) {
        const std::string op = textOf(step, "op");
        return op == "add" || op == "remove" || op == "replace";
    });
}

// The next version's build from the one before it (null for the first).
std::optional<json> following(const json& before, const json& entry) {
    if (const json& whole = member(entry, "build"); whole.is_object()) return whole;
    const json& patch = member(entry, "patch");
    if (!before.is_object() || !ownPatch(patch)) return std::nullopt;
    try {
        json build = before.patch(patch);
        if (build.is_object()) return build;
    } catch (const json::exception&) {
    }
    return std::nullopt;
}

void store(json& entry, const json& before, const json& build) {
    entry.erase("build");
    entry.erase("patch");
    if (before.is_object()) entry["patch"] = json::diff(before, build);
    else entry["build"] = build;
}

std::string uniqueName(const json& versions, const std::string& wanted, int skip = -1) {
    const std::string name = wanted.empty() ? "Version " + std::to_string(versions.size() + (skip < 0 ? 1 : 0)) : wanted;
    auto taken = [&](const std::string& n) {
        for (int i = 0; i < static_cast<int>(versions.size()); ++i)
            if (i != skip && textOf(versions[i], "name") == n) return true;
        return false;
    };
    if (!taken(name)) return name;
    for (int k = 2;; ++k)
        if (const std::string n = name + " (" + std::to_string(k) + ")"; !taken(n)) return n;
}

// --- What changed ---

// Lines, as texts or as {"text": ...} (the follower's).
Texts linesOf(const json& list) {
    Texts out;
    if (list.is_array())
        for (const json& l : list) {
            if (l.is_string()) out.push_back(l.get<std::string>());
            else if (const std::string text = textOf(l, "text"); !text.empty()) out.push_back(text);
        }
    return out;
}

// What only one of the two has, each as often as it has it more, in its own order.
void differences(const Texts& before, const Texts& after, Texts& removed, Texts& added) {
    auto only = [](const Texts& these, const Texts& those, Texts& out) {
        std::map<std::string, int> left;
        for (const auto& t : those) ++left[t];
        for (const auto& t : these)
            if (--left[t] < 0) out.push_back(t);
    };
    only(before, after, removed);
    only(after, before, added);
}

// Worn gear or memories, slot by slot, in the order the builds list them.
void bySlot(const json& a, const json& b, const char* list, Part part, std::vector<VersionChange>& out) {
    Texts slots;
    std::map<std::string, int> before, after;
    auto read = [&](const json& build, std::map<std::string, int>& into) {
        const json& items = listOf(build, list);
        for (int i = 0; i < static_cast<int>(items.size()); ++i) {
            const std::string slot = textOf(items[i], "slot");
            if (slot.empty() || (linesOf(member(items[i], "lines")).empty() && textOf(items[i], "name").empty())) continue;
            into[slot] = i;
            if (std::ranges::find(slots, slot) == slots.end()) slots.push_back(slot);
        }
    };
    read(b, after);
    read(a, before);
    static const json none;
    for (const std::string& slot : slots) {
        VersionChange c{.part = part, .where = slot};
        if (before.contains(slot)) c.atBefore = before[slot];
        if (after.contains(slot)) c.atAfter = after[slot];
        const json& x = c.atBefore < 0 ? none : listOf(a, list)[c.atBefore];
        const json& y = c.atAfter < 0 ? none : listOf(b, list)[c.atAfter];
        c.before = textOf(x, "name");
        c.after = textOf(y, "name");
        differences(linesOf(member(x, "lines")), linesOf(member(y, "lines")), c.removed, c.added);
        if (c.before != c.after || (c.atBefore < 0) != (c.atAfter < 0) || !c.removed.empty() || !c.added.empty()) out.push_back(std::move(c));
    }
}

// An entry of a list, where it is there, and what it is the same as or not.
struct Entry {
    int at = -1;
    std::string name;
    const json* value = nullptr;
};
using Same = std::function<bool(const Entry&, const Entry&)>;

// Which entry became which: the same ones left out wherever they are, then the same name (changed), then the same place (one
// for the other), then the rest alone. In the order of the places.
std::vector<std::pair<Entry, Entry>> matched(std::vector<Entry> before, std::vector<Entry> after, const Same& same, const Same& samePlace) {
    std::vector<std::pair<Entry, Entry>> out;
    auto take = [&](const Same& match, bool keep) {
        std::erase_if(after, [&](const Entry& y) {
            const auto x = std::ranges::find_if(before, [&](const Entry& e) { return match(e, y); });
            if (x == before.end()) return false;
            if (keep) out.emplace_back(*x, y);
            before.erase(x);
            return true;
        });
    };
    take(same, false);
    take([](const Entry& x, const Entry& y) { return x.name == y.name; }, true);
    take(samePlace, true);
    for (const Entry& y : after) out.emplace_back(Entry{}, y);
    for (const Entry& x : before) out.emplace_back(x, Entry{});
    std::ranges::stable_sort(out, {}, [](const auto& p) { return p.second.at >= 0 ? p.second.at : p.first.at; });
    return out;
}
std::vector<std::pair<Entry, Entry>> matched(const std::vector<Entry>& before, const std::vector<Entry>& after) {
    return matched(before, after, [](const Entry& x, const Entry& y) { return *x.value == *y.value; }, [](const Entry& x, const Entry& y) { return x.at == y.at; });
}

// A list's entries with a name, each an object or the name itself.
std::vector<Entry> named(const json& list) {
    std::vector<Entry> out;
    if (!list.is_array()) return out;
    for (int i = 0; i < static_cast<int>(list.size()); ++i)
        if (const std::string name = list[i].is_string() ? list[i].get<std::string>() : textOf(list[i], "name"); !name.empty()) out.push_back({i, name, &list[i]});
    return out;
}

std::vector<VersionChange::Pick> picksOf(const std::vector<Entry>& before, const std::vector<Entry>& after) {
    std::vector<VersionChange::Pick> out;
    for (const auto& [x, y] : matched(before, after)) out.push_back({x.name, y.name, x.at, y.at});
    return out;
}

void slates(const json& a, const json& b, std::vector<VersionChange>& out) {
    const json &before = listOf(a, "slates"), &after = listOf(b, "slates");
    auto placed = [](const json& list) {
        std::vector<Entry> on;
        for (int i = 0; i < static_cast<int>(list.size()); ++i)
            if (!member(list[i], "cell").is_null()) on.push_back({i, textOf(list[i], "name"), &list[i]});
        return on;
    };
    const Same same = [](const Entry& x, const Entry& y) { return x.name == y.name && linesOf(member(*x.value, "lines")) == linesOf(member(*y.value, "lines")); };
    const Same inPlace = [](const Entry& x, const Entry& y) {
        for (const char* key : {"cell", "rotation", "flip"})
            if (member(*x.value, key) != member(*y.value, key)) return false;
        return true;
    };
    std::vector<Entry> was = placed(before), now = placed(after);
    // The same slates where they lay go first: only then is one that is left a slate that moved.
    std::erase_if(now, [&](const Entry& y) {
        const auto x = std::ranges::find_if(was, [&](const Entry& e) { return same(e, y) && inPlace(e, y); });
        if (x == was.end()) return false;
        was.erase(x);
        return true;
    });
    // Slates have no places of their own, as gear has: another slate where one lay did not become it. So only the same kind of
    // slate that kept its cell or half its lines changed (or one that copies its neighbours, whose lines follow theirs); the
    // rest were taken off and put on (owner, 2027-01-01).
    VersionChange moved{.part = Part::SlatesMoved};
    auto add = [&](const Entry& x, const Entry& y) {
        static const json none;
        VersionChange c{.part = Part::Slate, .before = x.name, .after = y.name, .atBefore = x.at, .atAfter = y.at};
        differences(linesOf(member(x.value ? *x.value : none, "lines")), linesOf(member(y.value ? *y.value : none, "lines")), c.removed, c.added);
        out.push_back(std::move(c));
    };
    auto take = [&](const Same& match, const std::function<void(const Entry&, const Entry&)>& found) {
        std::erase_if(now, [&](const Entry& y) {
            const auto x = std::ranges::find_if(was, [&](const Entry& e) { return e.name == y.name && match(e, y); });
            if (x == was.end()) return false;
            found(*x, y);
            was.erase(x);
            return true;
        });
    };
    take(same, [&](const Entry& x, const Entry& y) { moved.picks.push_back({x.name, y.name, x.at, y.at}); });
    take([](const Entry& x, const Entry& y) { return member(*x.value, "cell") == member(*y.value, "cell"); }, add);
    take([](const Entry& x, const Entry& y) {
        const auto had = linesOf(member(*x.value, "lines")), has = linesOf(member(*y.value, "lines"));
        std::vector<std::string> gone, come;
        differences(had, has, gone, come);
        return !had.empty() && gone.size() * 2 <= had.size() && come.size() * 2 <= has.size();
    }, add);
    take([](const Entry& x, const Entry& y) { return textOf(*x.value, "kind") == "sparks" && textOf(*y.value, "kind") == "sparks"; }, add);
    for (const Entry& x : was) add(x, {});
    for (const Entry& y : now) add({}, y);
    moved.countAfter = static_cast<int>(moved.picks.size());
    if (moved.countAfter) out.push_back(std::move(moved));
}

int points(const json& page) {
    int n = 0;
    for (const json& node : listOf(page, "nodes"))
        if (node.is_array() && node.size() > 2 && node[2].is_number()) n += node[2].get<int>();
    return n;
}

void talents(const json& a, const json& b, std::vector<VersionChange>& out) {
    const json &before = listOf(a, "talents"), &after = listOf(b, "talents");
    static const json none;
    for (int i = 0; i < static_cast<int>(std::max(before.size(), after.size())); ++i) {
        const json &x = i < static_cast<int>(before.size()) ? before[i] : none, &y = i < static_cast<int>(after.size()) ? after[i] : none;
        VersionChange c{.part = Part::Talents, .before = textOf(x, "board"), .after = textOf(y, "board"), .countBefore = points(x), .countAfter = points(y)};
        if (!c.before.empty()) c.atBefore = i;
        if (!c.after.empty()) c.atAfter = i;
        c.picks = picksOf(named(member(x, "core")), named(member(y, "core")));
        auto nodes = [](const json& page) { return std::set<json>(listOf(page, "nodes").begin(), listOf(page, "nodes").end()); };
        c.settings = nodes(x) != nodes(y);
        if (c.before != c.after || !c.picks.empty() || c.settings) out.push_back(std::move(c));
        for (const char* kind : {"prism", "inverse"}) {
            const json &p = member(x, kind), &q = member(y, kind);
            VersionChange d{.part = Part::Prism, .where = kind, .before = textOf(p, "name"), .after = textOf(q, "name"), .atBefore = p.is_object() ? i : -1, .atAfter = q.is_object() ? i : -1};
            differences(linesOf(member(p, "lines")), linesOf(member(q, "lines")), d.removed, d.added);
            d.settings = p != q;
            if (d.settings) out.push_back(std::move(d));
        }
    }
}

// A list's entries with what is inside each: a skill in another slot is the same skill.
using Inside = std::function<std::vector<VersionChange::Pick>(const json&, const json&)>;
void listed(const std::vector<Entry>& before, const std::vector<Entry>& after, Part part, const Inside& inside, std::vector<VersionChange>& out) {
    static const json none;
    for (const auto& [x, y] : matched(before, after)) {
        const json &was = x.value ? *x.value : none, &now = y.value ? *y.value : none;
        VersionChange c{.part = part, .before = x.name, .after = y.name, .atBefore = x.at, .atAfter = y.at, .countBefore = intOf(was, "level"), .countAfter = intOf(now, "level")};
        c.picks = inside(was, now);
        // Something else of the same one: an empty support slot more or less is nothing.
        if (x.value && y.value && x.name == y.name) {
            auto rest = [](json e) {
                for (const char* shown : {"supports", "tempered", "level", "fates", "lines"})
                    if (e.is_object()) e.erase(shown);
                return e;
            };
            c.settings = rest(was) != rest(now);
            if (!c.settings && c.picks.empty() && c.countBefore == c.countAfter) continue;
        }
        out.push_back(std::move(c));
    }
}

std::vector<VersionChange::Pick> supports(const json& x, const json& y) { return picksOf(named(member(x, "supports")), named(member(y, "supports"))); }

std::vector<VersionChange::Pick> fates(const json& x, const json& y) {
    auto all = [](const json& pact) {
        std::vector<Entry> out;
        if (const json& nodes = member(pact, "fates"); nodes.is_object())
            for (const auto& [node, fate] : nodes.items())
                if (!textOf(fate, "name").empty()) out.push_back({std::atoi(node.c_str()), textOf(fate, "name"), &fate});
        for (Entry e : named(member(member(pact, "undetermined"), "slots"))) {
            e.at += VersionChange::kApart;
            out.push_back(std::move(e));
        }
        return out;
    };
    // Slot by slot: the same Fate often sits in several, so by name one put in the first would read as all of them moved
    // (owner, 2027-01-01).
    std::map<int, std::pair<Entry, Entry>> bySlot;
    for (const Entry& e : all(x)) bySlot[e.at].first = e;
    for (const Entry& e : all(y)) bySlot[e.at].second = e;
    std::vector<VersionChange::Pick> out;
    for (const auto& [slot, fate] : bySlot) {
        const auto& [was, now] = fate;
        if (!was.value || !now.value || *was.value != *now.value) out.push_back({was.name, now.name, was.value ? slot : -1, now.value ? slot : -1});
    }
    return out;
}

void follower(const json& a, const json& b, std::vector<VersionChange>& out) {
    const json &x = member(a, "follower"), &y = member(b, "follower");
    if (textOf(x, "name") != textOf(y, "name")) {
        VersionChange c{.part = Part::Follower, .before = textOf(x, "name"), .after = textOf(y, "name")};
        c.atBefore = c.before.empty() ? -1 : 0;
        c.atAfter = c.after.empty() ? -1 : 0;
        differences(linesOf(member(x, "player_lines")), linesOf(member(y, "player_lines")), c.removed, c.added);
        out.push_back(std::move(c));
    }
    auto skills = [](const json& f) {
        std::vector<Entry> all;
        if (const json& innate = member(f, "innate"); !textOf(innate, "name").empty()) all.push_back({0, textOf(innate, "name"), &innate});
        for (Entry e : named(member(f, "skills"))) {
            ++e.at;
            all.push_back(std::move(e));
        }
        return all;
    };
    const Inside mods = [](const json& before, const json& after) {
        auto of = [](const json& skill) {
            std::vector<Entry> all = named(member(skill, "supports"));
            if (const std::string tempered = textOf(skill, "tempered"); !tempered.empty()) all.push_back({VersionChange::kApart, tempered, &member(skill, "tempered")});
            return all;
        };
        return picksOf(of(before), of(after));
    };
    listed(skills(x), skills(y), Part::FollowerSkill, mods, out);
}

void config(const json& a, const json& b, std::vector<VersionChange>& out) {
    const json &x = member(a, "config"), &y = member(b, "config");
    VersionChange c{.part = Part::Config};
    std::set<std::string> names;
    for (const char* flags : {"flags", "flags_off"}) {
        Texts gone, come;
        differences(linesOf(member(x, flags)), linesOf(member(y, flags)), gone, come);
        names.insert(gone.begin(), gone.end());
        names.insert(come.begin(), come.end());
    }
    for (const char* values : {"vars", "enemy"}) {
        const json &p = member(x, values), &q = member(y, values);
        for (const json* one : {&p, &q})
            if (one->is_object())
                for (const auto& [name, value] : one->items())
                    if (member(p, name.c_str()) != member(q, name.c_str())) names.insert(name);
    }
    c.changed.assign(names.begin(), names.end());
    if (!c.changed.empty()) out.push_back(std::move(c));
    VersionChange own{.part = Part::CustomLines};
    differences(linesOf(member(a, "extra_lines")), linesOf(member(b, "extra_lines")), own.removed, own.added);
    if (!own.removed.empty() || !own.added.empty()) out.push_back(std::move(own));
}

} // namespace

json takeVersions(json& build) {
    json found = json::array();
    if (!build.is_object()) return found;
    auto take = [&found](json& from) {
        const auto it = from.find(kField);
        if (it == from.end()) return;
        if (found.empty() && it->is_array()) found = std::move(*it);
        from.erase(it);
    };
    take(build);
    if (const auto loadouts = build.find("loadouts"); loadouts != build.end() && loadouts->is_object())
        if (const auto list = loadouts->find("list"); list != loadouts->end() && list->is_array())
            for (json& l : *list)
                if (l.is_object())
                    if (const auto parts = l.find("parts"); parts != l.end() && parts->is_object()) take(*parts);
    return found;
}

json withVersions(json build, const json& versions) {
    if (!build.is_object()) return build;
    build.erase(kField);
    if (versions.is_array() && !versions.empty()) build[kField] = versions;
    return build;
}

std::vector<VersionInfo> versionList(const json& versions) {
    std::vector<VersionInfo> out;
    if (!versions.is_array()) return out;
    for (const json& v : versions) {
        VersionInfo i{.name = textOf(v, "name"), .note = textOf(v, "note"), .date = textOf(v, "date"), .level = intOf(v, "level"), .dps = {}};
        if (const json& dps = member(v, "dps"); dps.is_number() && std::isfinite(dps.get<double>())) i.dps = dps.get<double>();
        out.push_back(std::move(i));
    }
    return out;
}

std::optional<json> versionBuild(const json& versions, int index) {
    if (!inRange(versions, index)) return std::nullopt;
    json build;
    for (int i = 0; i <= index; ++i) {
        auto next = following(build, versions[i]);
        build = next ? std::move(*next) : json();   // a later one may be whole again
    }
    if (!build.is_object()) return std::nullopt;
    return build;
}

json addVersion(const json& versions, json build, const VersionInfo& info) {
    json out = versions.is_array() ? versions : json::array();
    build.erase(kField);
    build.erase("reported");
    json entry = {{"name", uniqueName(out, info.name)}};
    if (!info.note.empty()) entry["note"] = info.note;
    if (!info.date.empty()) entry["date"] = info.date;
    if (info.level > 0) entry["level"] = info.level;
    if (info.dps && std::isfinite(*info.dps)) entry["dps"] = std::round(*info.dps);
    store(entry, versionBuild(out, static_cast<int>(out.size()) - 1).value_or(json()), build);
    out.push_back(std::move(entry));
    return out;
}

json editVersion(const json& versions, int index, const std::string& name, const std::string& note) {
    if (!inRange(versions, index) || !versions[index].is_object()) return versions;
    json out = versions;
    if (!name.empty()) out[index]["name"] = uniqueName(out, name, index);
    if (note.empty()) out[index].erase("note");
    else out[index]["note"] = note;
    return out;
}

json removeVersion(const json& versions, int index) {
    if (!inRange(versions, index)) return versions;
    json out = versions;
    // The one after it was kept as what it changed of this one: now of the one before.
    if (const auto next = versionBuild(versions, index + 1); next && out[index + 1].is_object())
        store(out[index + 1], versionBuild(versions, index - 1).value_or(json()), *next);
    out.erase(out.begin() + index);
    return out;
}

std::vector<VersionChange> versionChanges(const json& before, const json& after, json* compared) {
    std::vector<VersionChange> out;
    const Texts was = loadoutNames(before), now = loadoutNames(after);
    const auto same = std::ranges::find(was, now[activeLoadout(after)]);
    const json a = same == was.end() ? before : loadoutBuild(before, static_cast<int>(same - was.begin())), &b = after;
    const Inside nothing = [](const json&, const json&) { return std::vector<VersionChange::Pick>(); };
    if (intOf(a, "character_level") != intOf(b, "character_level"))
        out.push_back({.part = Part::Level, .countBefore = intOf(a, "character_level"), .countAfter = intOf(b, "character_level")});
    const json &ta = member(a, "traits"), &tb = member(b, "traits");
    if (textOf(ta, "tree") != textOf(tb, "tree")) out.push_back({.part = Part::Hero, .before = textOf(ta, "tree"), .after = textOf(tb, "tree")});
    listed(named(member(ta, "nodes")), named(member(tb, "nodes")), Part::Trait, nothing, out);
    bySlot(a, b, "hero_memories", Part::Memory, out);
    const json &sa = member(a, "skills"), &sb = member(b, "skills");
    if (textOf(sa, "main") != textOf(sb, "main")) out.push_back({.part = Part::MainSkill, .before = textOf(sa, "main"), .after = textOf(sb, "main")});
    listed(named(member(sa, "active")), named(member(sb, "active")), Part::ActiveSkill, supports, out);
    listed(named(member(sa, "passive")), named(member(sb, "passive")), Part::PassiveSkill, supports, out);
    follower(a, b, out);
    bySlot(a, b, "items", Part::Gear, out);
    slates(a, b, out);
    talents(a, b, out);
    listed(named(member(a, "pactspirits")), named(member(b, "pactspirits")), Part::Pactspirit, fates, out);
    config(a, b, out);
    VersionChange loadouts{.part = Part::Loadout};
    differences(was, now, loadouts.removed, loadouts.added);
    if (!loadouts.removed.empty() || !loadouts.added.empty()) out.push_back(std::move(loadouts));
    if (member(a, "notes") != member(b, "notes")) out.push_back({.part = Part::Notes});
    if (compared) *compared = a;
    return out;
}

} // namespace tob
