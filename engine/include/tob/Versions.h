#pragma once

#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

namespace tob {

// Build versions (owner, 2027-01-01): a creator releases the build as it is under a name, plays on, releases it again, and
// one share code carries them all. Each is a frozen copy of the whole build, its loadouts and inventories too (loadouts
// share those, so a loadout cannot be one).
//
// In a build file or share code they are "versions", oldest first, beside the build as it is now:
//   [{"name": "Day 1", "note": "...", "date": "2027-01-01", "level": 62, "dps": 1.2e9, "build": {...}},
//    {"name": "Day 3", ..., "patch": [...]}]
// The first holds its build whole, each later one what it changed of the one before it (RFC 6902, only "add", "remove" and
// "replace"), so a code grows by the changes alone. The engine reads none of it.
//
// The app takes them out of a build as it opens and puts them back as it saves (takeVersions, withVersions): neither
// Undo, nor a DPS calculation, nor a search carries them.
struct VersionInfo {
    std::string name, note;
    std::string date;           // "2027-01-01", empty when not known
    int level = 0;              // 0: not known
    std::optional<double> dps;  // its Full DPS as the app showed it then
};

// "versions" out of a build (an array; empty without any). An older app keeps a field it does not know with each
// loadout, so they may be in one of those.
nlohmann::json takeVersions(nlohmann::json& build);
nlohmann::json withVersions(nlohmann::json build, const nlohmann::json& versions);

std::vector<VersionInfo> versionList(const nlohmann::json& versions);
// Version `index` as it was released; nullopt when it cannot be read (a file changed by hand, a patch that is not ours).
std::optional<nlohmann::json> versionBuild(const nlohmann::json& versions, int index);
// The versions with `build` released as the newest. The name is made unique (" (2)").
nlohmann::json addVersion(const nlohmann::json& versions, nlohmann::json build, const VersionInfo& info);
nlohmann::json editVersion(const nlohmann::json& versions, int index, const std::string& name, const std::string& note);
nlohmann::json removeVersion(const nlohmann::json& versions, int index);   // the others stay as they were released

// One thing that is not the same in two builds: what the version history shows, as what was there -> what is there now.
// Names and lines are the build's own (English). An empty `before` or `after` means nothing was there, and its place (`at...`,
// the index in the build's own list: "items", "hero_memories", "slates", "talents", ...) is -1.
struct VersionChange {
    enum class Part { Level, Hero, Trait, Memory, Talents, Prism, Slate, SlatesMoved, Pactspirit, Follower, FollowerSkill, MainSkill, ActiveSkill,
                      PassiveSkill, Gear, Config, CustomLines, Loadout, Notes };
    struct Pick {   // a support of a skill, a core talent of a page, a Fate of a Pactspirit; the same name twice: its level or rolls
        std::string before, after;
        int atBefore = -1, atAfter = -1;      // in "supports" or "core"; a Fate's node; kApart and on: its Undetermined slot,
    };                                        // or a follower skill's Tempered mod
    static constexpr int kApart = 100;
    Part part;
    std::string where;                        // the gear or memory slot; "prism" or "inverse"
    std::string before, after;
    int atBefore = -1, atAfter = -1;          // follower skills: 0 the innate one, then "skills"
    int countBefore = 0, countAfter = 0;      // levels; a talent page's points; how many slates moved (countAfter)
    std::vector<std::string> removed, added;  // lines; loadouts
    std::vector<std::string> changed;         // Config names
    std::vector<Pick> picks;                  // SlatesMoved: each slate that only moved, its places in "slates"
    bool settings = false;                    // something else set on it (a skill cast by hand, other nodes on a page)
};
// From `before` to `after`: the loadout active in `after`, against the one of that name in `before` (else its active one),
// which is what `compared` is given: the places in `before` are that build's.
std::vector<VersionChange> versionChanges(const nlohmann::json& before, const nlohmann::json& after, nlohmann::json* compared = nullptr);

} // namespace tob
