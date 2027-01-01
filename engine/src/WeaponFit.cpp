// Which weapons a skill works with: the types a build holds (heldTypes, load/Gear.cpp) against its card's "restriction".
// Declared in tob/Upgrades.h.
#include "tob/Upgrades.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>

namespace tob {

namespace {

// The gear types (gear_types.json) each word of a "Limited to ..." line stands for.
const std::map<std::string, std::vector<std::string>>& weaponWords() {
    static const std::map<std::string, std::vector<std::string>> k = {
        {"swords", {"One-Handed Sword", "Two-Handed Sword"}},
        {"axes", {"One-Handed Axe", "Two-Handed Axe"}},
        {"hammers", {"One-Handed Hammer", "Two-Handed Hammer"}},
        {"one-handed swords", {"One-Handed Sword"}},
        {"one-handed axes", {"One-Handed Axe"}},
        {"one-handed hammers", {"One-Handed Hammer"}},
        {"two-handed axes", {"Two-Handed Axe"}},
        {"two-handed hammers", {"Two-Handed Hammer"}},
        {"claws", {"Claw"}},
        {"daggers", {"Dagger"}},
        {"cudgels", {"Cudgel"}},
        {"tin staffs", {"Tin Staff"}},
        {"wands", {"Wand"}},
        {"rods", {"Rod"}},
        {"canes", {"Cane"}},
        {"scepters", {"Scepter"}},
        {"bows", {"Bow"}},
        {"crossbows", {"Crossbow"}},
        // ASSUMED: Pistols and Muskets are the guns (as for Inexhaustible Barrage's "when using a gun").
        {"guns", {"Pistol", "Musket"}},
        {"firearms", {"Pistol", "Musket"}},
        {"cannons", {"Fire Cannon"}},
        {"ranged weapons", {"Bow", "Crossbow", "Pistol", "Musket", "Fire Cannon"}},
        {"unarmed", {}},
    };
    return k;
}

}   // namespace

// With no weapon, or one of no known type, a skill is not judged: a build is often planned skills first. ASSUMED: with two
// weapons one of the right type is enough (the owner's Gale Slash builds cast Thunder Spike with an axe and a sword), unless
// the card asks for Dual Wielding, when both must be.
std::optional<bool> weaponFits(const nlohmann::json& skillCard, const std::vector<std::string>& held) {
    std::string text = skillCard.is_object() ? skillCard.value("restriction", "") : std::string();
    if (text.empty()) return true;
    for (char& c : text) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::vector<std::string> weapons;
    for (const std::string& type : held) {
        if (type.empty()) return std::nullopt;
        if (!type.ends_with("Shield")) weapons.push_back(type);
    }
    if (weapons.empty()) return std::nullopt;
    if (!text.starts_with("limited to ")) return std::nullopt;
    text.erase(0, 11);
    bool dual = false;
    for (const std::string word : {"duel wielding ", "dual-wielding ", "dual wielding "})   // "duel": tlidb's Double Thrusts
        if (text.starts_with(word)) {
            text.erase(0, word.size());
            dual = true;
        }
    for (const std::string joiner : {", and ", " and ", ", "})
        for (std::size_t at; (at = text.find(joiner)) != std::string::npos;) text.replace(at, joiner.size(), "|");
    while (!text.empty() && (text.back() == '.' || text.back() == ' ')) text.pop_back();
    std::vector<std::string> allowed;
    bool known = true;
    for (std::size_t start = 0; start <= text.size();) {
        const std::size_t end = std::min(text.find('|', start), text.size());
        const auto types = weaponWords().find(text.substr(start, end - start));
        if (types == weaponWords().end()) known = false;   // "Staffs" (Moon's Dawn): which type is not known
        else allowed.insert(allowed.end(), types->second.begin(), types->second.end());
        start = end + 1;
    }
    const auto right = std::ranges::count_if(weapons, [&](const std::string& w) { return std::ranges::find(allowed, w) != allowed.end(); });
    if (dual ? right >= 2 : right >= 1) return true;
    if (dual && weapons.size() < 2) return false;
    return known ? std::optional<bool>(false) : std::nullopt;
}

}   // namespace tob
