#pragma once

#include <atomic>
#include <functional>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json_fwd.hpp>

#include "tob/Tags.h"

namespace tob {

struct GameData;
struct Defences;

// Upgrade finder: what a modifier line would add to the build's DPS, and what each part of the build is
// worth (DPS with it against DPS without it). Both re-run the normal calculation on a changed copy of the
// build, so they use only mechanics the calculator already has.

struct StatWeight {
    std::string line;
    double dps = 0.0;    // DPS with the line added
    double gain = 0.0;   // dps / base - 1
    bool used = true;    // false when the calculator does not read the line (unsupported or no DPS effect)
};

struct Contribution {
    std::string group;   // Item, Skill, Support, Pactspirit, Follower, Hero Memory, Talent page, Slate
    std::string name;
    double dpsWithout = 0.0;
    double worth = 1.0;  // base / dpsWithout: the multiplier this part gives (0 when DPS without it is 0)
};

// Full DPS of a build file: the main skill and the skills marked "full_dps" (0 when it has no main skill).
double buildDps(const GameData& data, const nlohmann::json& build);
// A build file's defences as the Main tab shows them: with what its main skill's calculation finds (Blessing stacks,
// Fortitude, buffs), which calculateDefences alone does not know.
Defences buildDefences(const GameData& data, const nlohmann::json& build);
// The DPS, for a caller that needs those defences too: `look` gets them once the main skill is worked out, and the other
// Full DPS skills are left out (the DPS is NaN) when it returns false.
double buildDps(const GameData& data, const nlohmann::json& build, const std::function<bool(const Defences&)>& look);
// From now on this thread works builds out on its own: Full DPS starts no helper threads for it. For the workers of a pass
// that already runs a build on every core.
void useOneThread();

// A set of common modifier lines to compare (flat damage, additional damage, speed, crit, levels, ...).
std::vector<std::string> defaultUpgradeLines();

// DPS with each line added to the build's extra modifiers, best first.
// `cancel` set: stops, with the lines worked out so far.
std::vector<StatWeight> statWeights(const GameData& data, const nlohmann::json& build, const std::vector<std::string>& lines,
                                    const std::atomic<bool>* cancel = nullptr);

// Whether a support can support a skill. The rule in support_rules.json decides first (from tli-dps-calc's
// CC0 tables: the skill's tags against the support's needs and excludes; owner 2026-12-03: these rules win over the
// card's text). A summon's supports act on its minions' skills too, so for a Synthetic Troop or Spirit Magus the rule reads the
// summon's tags with each of those skills'. Any skill or support with no rule falls back on the support card's text: "Supports Spell
// Skills.", "Supports Empower, Defensive, ... and Elixir Skills.", "Supports Focused Shot.", "Cannot support
// Channeled Skills or Attack Skills." Unknown when the card says something the reader does not understand
// ("Supports skills that hit enemies"), so callers only refuse on DoesNotFit.
enum class SupportFit { Fits, DoesNotFit, Unknown };
// `alongside`: the skill's other supports. One that gives or takes a tag ("The supported skill now has the Projectile
// tag", "Removes the Area tag from the supported skill") changes what the rest can support (owner, 2026-12-04:
// Whirlwind takes Wind Projectiles only with Whirling Blade on).
SupportFit supportFits(const nlohmann::json& skillData, const std::string& skill, const std::string& support,
                       std::string* reason = nullptr, const std::vector<std::string>& alongside = {});

// Which of a skill's supports (its "supports" list) can support it, entry by entry; an empty slot counts as fitting. One that
// cannot is greyed out in game: it stays in its slot, whose Energy it costs, and does nothing (owner, 2027-01-01). One that
// changes the skill's tags is judged before those that may need the change, so a greyed one changes none. What a trait or an
// item placed is never judged.
std::vector<bool> fittingSupports(const nlohmann::json& skillData, const std::string& skill, const nlohmann::json& supports);

// Whether weapons of the types in `held` ("One-Handed Sword", "Tin Staff"; WeaponFit.cpp) can use a skill, by its card's
// "restriction" ("Limited to swords, axes, and hammers"); nothing when the card names a kind of weapon not known here.
std::optional<bool> weaponFits(const nlohmann::json& skillCard, const std::vector<std::string>& held);
// The types of the weapons a build holds, main hand first; a Shield is "Shield" or "STR Shield", a weapon of no known type "".
std::vector<std::string> heldTypes(const GameData& data, const nlohmann::json& build);

// The Skill Slot a picked trait gives for the hero's Trait Skill ("Gains a Skill Slot, in which a Support Skill or
// Activation Medium Support Skill can be installed to support Trait Skill Charge Calling"; owner, 2026-12-31): the trait
// and the Trait Skill, or nothing when no picked trait opens one. `tree` is the hero's trait tree, `traits` the build's
// "traits"; what is in the slot is `traits.skill_slots.<Trait Skill>`, an entry like a skill's support.
struct TraitSkillSlot {
    std::string trait;
    std::string skill;
};
std::optional<TraitSkillSlot> traitSkillSlot(const nlohmann::json& tree, const nlohmann::json& traits);

// The tags a support card gives its skill and takes from it: "The supported skill now has / has / gains the X tag",
// "... becomes an Empower / a Channeled Skill", "Removes the X tag from the supported skill". Tags the engine has no
// name for (Hit, Damage Over Time) are left out.
struct TagChange {
    TagMask add = 0;
    TagMask remove = 0;
};
TagChange supportTagChange(const nlohmann::json& supportCard);

// A skill and its Precise version are one skill for what can be on together (owner, 2026-11-22: Precise: Focus Buff and
// Focus Buff, Precise: Cruelty and Cruelty): the looseKey of the name without its "Precise: " ("Precise " when the rest
// is a card, Precise Restrain; Precise Projectiles is itself the plain card of Precise: Precise Projectiles).
std::string skillFamily(const nlohmann::json& skillData, const std::string& name);

// DPS without each item, non-main skill, main-skill support, Pactspirit, follower, Hero Memory, talent page and
// slate, most valuable first.
std::vector<Contribution> contributions(const GameData& data, const nlohmann::json& build, const std::atomic<bool>* cancel = nullptr);

} // namespace tob
