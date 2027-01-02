#pragma once
// What a build keeps of how each thing was made (an item's affixes and tiers, a memory's, a slate's talents, a Pactspirit's
// Fates, a canvas support's tier, a prism's affixes), written again with another season's data: Convert's tick box (owner,
// 2027-01-02: in the game only new drops change, so this is to see what the build would be in the new season).
//
// A roll keeps its place in its range: 45 of (40-50) is 70 of (60-80). Only what the old data gives exactly as the build has
// it is written again; the rest (custom lines, an affix that is gone or worded anew) stays as it is and is named.
#include <QString>

#include <nlohmann/json.hpp>

#include <map>
#include <optional>
#include <string>
#include <vector>

struct CraftData;

namespace itemseason {

// `values` of `was`'s ranges at the same place in `now`'s; a range `was` has none for starts as a new pick does.
std::vector<double> movedRolls(const QString& was, const std::vector<double>& values, const QString& now);

// Which text of the new data a text of the old one became: the same but for its numbers. Of several (an affix's tiers), the
// one at the same place among them.
class TextMap {
public:
    TextMap(const nlohmann::json& was, const nlohmann::json& now);   // every string in them, in order
    std::optional<std::string> find(const std::string& text) const;  // nullopt: none, or no telling which

private:
    std::map<std::string, std::vector<std::string>> was_, now_;
};

struct Data {
    const CraftData& craft;
    const nlohmann::json& skills;
};
struct Changes {
    struct Item {
        std::string kind;   // "gear", "memories", "slates", "pactspirits", "supports", "prisms"
        std::string name;
        std::vector<std::string> removed, added;   // its lines
    };
    std::vector<Item> changed;
    std::vector<std::pair<std::string, std::string>> kept;   // kind and name: as they were
};
// `build` has its new names already (NameIds.h); `before` is the same build with the old ones. In every loadout.
Changes convert(nlohmann::json& build, const nlohmann::json& before, const Data& was, const Data& now);

} // namespace itemseason
