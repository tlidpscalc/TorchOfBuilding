// Netherrealm map lines that change only some of the monsters: a rank's (bosses, Normal and Magic ones) or an activity's
// (Wraiths, Vorax-infected monsters). They stay out of the map's own DPS, which is against a Rare monster, and count in the
// table by monster (owner, 2026-12-26). Activities are named as in netherrealm.json.
#include "NetherrealmMobs.h"

#include <algorithm>
#include <regex>
#include <vector>

namespace tob {

namespace {

const auto kFlags = std::regex::icase | std::regex::optimize;

struct Pattern {
    std::regex wording;   // its first group: the percentage
    unsigned ranks;
    const char* activity;
};

const std::vector<Pattern>& patterns() {
    const std::string n = R"(([+-][\d.]+)% )";
    auto re = [](const std::string& s) { return std::regex("^(?:in netherrealm stages, )?" + s + R"(\.?$)", kFlags); };
    static const std::vector<Pattern> kPatterns = {
        {re("bosses take " + n + "additional damage"), kBossRank, ""},
        {re(n + "additional damage taken by bosses"), kBossRank, ""},
        {re(n + "additional damage taken by stage final bosses affected by trial: goddess of hunting"), kBossRank, "Hunting"},
        {re(n + "additional damage taken by vorax-infected monsters"), kEveryRank, "Vorax"},
        {re(n + "additional damage taken by wraiths"), kEveryRank, "Afterlight"},
        {re(R"(in trial: god of war \(berserk\), )" + n + "additional damage taken by berserkers"), kEveryRank, "War"},
        // ASSUMED: a Chief is the trial's boss.
        {re(R"(in trial: god of war \(berserk\), )" + n + "additional damage taken by berserker chiefs"), kBossRank, "War"},
        {re("monsters spawned by trial: god of might " + n + "additional damage taken"), kEveryRank, "Might"},
        {re(R"(the damage taken of attacking monsters during trial: god of machines additionally ([+-][\d.]+)%)"), kEveryRank, "Mechanical"},
        {re(n + "additional damage taken by cages of original sin and the monsters they release"), kEveryRank, "Cage"},
        {re("monsters in the overrealm take " + n + "additional damage"), kEveryRank, "Overrealm"},
        {re(n + "additional damage taken by all security personnel"), kEveryRank, "Outlaw"},
        {re("creation sentries take " + n + "additional damage"), kEveryRank, "Creation"},
        {re("sand pirates take " + n + "additional damage"), kEveryRank, "Sandlord"},
        {re("monsters take " + n + "additional damage in tartarus in riot"), kEveryRank, "Tartarus"},
        {re(n + R"(additional damage taken for all non-elite enemies within [\d.]+ ?m of a rare monster)"), kNormalRank | kMagicRank, ""},
    };
    return kPatterns;
}

} // namespace

std::optional<MapLine::Mobs> mobsOf(const std::string& text) {
    std::smatch m;
    for (const Pattern& p : patterns())
        if (std::regex_search(text, m, p.wording))
            return MapLine::Mobs{p.ranks, p.activity, std::max(0.0, 1.0 + std::stod(m[1]) / 100.0), {}};
    // Always there, unlike the Rare monsters' that comes and goes: that share of the damage never lands.
    static const std::regex kAvoid(R"(^normal and magic monsters? gain ([\d.]+)% damage avoidance chance(?: and take ([+-][\d.]+)% additional damage over time)?\.?$)", kFlags);
    if (std::regex_search(text, m, kAvoid)) {
        MapLine::Mobs mobs{kNormalRank | kMagicRank, "", std::max(0.0, 1.0 - std::stod(m[1]) / 100.0), {}};
        if (m[2].matched) mobs.lines.push_back(m[2].str() + "% additional Damage Over Time");
        return mobs;
    }
    return std::nullopt;
}

unsigned ranksOf(const std::string& text) {
    static const std::regex kElites(R"(^elites take\b)", kFlags), kMagic(R"(\bmagic and rare monsters?\b)", kFlags), kRare(R"(\brare monsters?\b)", kFlags);
    if (std::regex_search(text, kElites)) return kRareRank | kBossRank;   // tlidb: "Elite monsters include rare monsters and bosses"
    if (std::regex_search(text, kMagic)) return kMagicRank | kRareRank;
    return std::regex_search(text, kRare) ? kRareRank : kEveryRank;
}

} // namespace tob
