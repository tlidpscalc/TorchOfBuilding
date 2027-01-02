#pragma once

#include <nlohmann/json.hpp>

#include <map>
#include <string>
#include <utility>
#include <vector>

// A build names its skills, traits, boards and items; a season may rename one, and then the build no longer finds it. So a
// saved or shared build also carries the game's id of each name it uses, and opening it gives a name the data no longer
// has the one its id has now (owner, 2026-12-31). The build itself keeps names only:
//
//   "name_ids": {"skills": {"Thunder Spike": 7054, ...}, "traits": {...}, ...}     docs/build-format.md
//
// A table by name rather than an id beside each name: every edit that swaps a name would have to swap its id too.
// Kinds: "skills" (supports too), "trees" (hero trait trees, by slug), "traits", "boards" (by slug), "cores",
// "pactspirits", "fates", "legendaries", "bases" (these two share some id numbers). A name the data still has is never changed.
//
// Beside it, "season": "SS14", the season of the data the build was last saved or shared with, for other tools that keep
// each season's data (TLI Compendium's developer asked, 2027-01-02). Written and taken out with the ids; the app does not read it.
namespace nameids {

using Table = std::map<std::string, std::map<std::string, long long>>;   // kind -> name -> the game's id

class Names {
public:
    // `known`: earlier names with their ids (data/json/known_names.json, shaped as "name_ids"), for a build saved
    // before builds carried ids.
    explicit Names(Table current, const nlohmann::json& known = nlohmann::json(), std::string season = {});

    // The build with the ids of the names it uses, in every loadout, and the data's season, as it is saved and shared.
    nlohmann::json withIds(const nlohmann::json& build) const;
    // Gives each name the data no longer has its name now, in every loadout, and takes "name_ids" out but for names no
    // id settled (a build from a newer version keeps them), and "season" too. The names changed, old and new.
    std::vector<std::pair<std::string, std::string>> update(nlohmann::json& build) const;

    const Table& current() const { return current_; }

private:
    long long idOf(const std::string& kind, const std::string& name) const;   // 0 when the data has no such name
    const std::string* nameOf(const std::string& kind, long long id) const;   // null when no one name has the id

    Table current_, known_;
    std::string season_;
    std::map<std::string, std::map<long long, std::string>> byId_;   // ids with one name
};

// "name_ids" read: whole numbers, or text of digits; anything else is left out.
Table readTable(const nlohmann::json& ids);

// The newest season the skill cards (skills.json) name, as "SS14"; empty when none does.
std::string seasonOf(const nlohmann::json& skills);
// The same build, whatever season either was saved in (a snapshot made before builds carried one has none).
bool sameButSeason(nlohmann::json a, nlohmann::json b);

} // namespace nameids
