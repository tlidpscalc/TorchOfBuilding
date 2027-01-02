// What your own build inflicts, reflected back onto you: "Crowd Control Effects inflicted are reflected back onto you" (Self-Delusion)
// and "Ailments inflicted are reflected back onto you" (owner, 2027-01-02): always on you while your build keeps them on the enemy, your
// damage and speeds included, and none that you are immune to. tlidb (Reflect): the enemy still has them too.
// ASSUMED: at tlidb's own sizes, your bonuses to an effect left out, times what your "Effect received" lines leave; everything on the
// enemy is yours; Slow at its 5 stacks; Frozen, Taunt and Knockback do nothing to the numbers.
// Ignite's, Trauma's and Wilt's damage: the ailment as it is before the enemy's own resistance, damage taken and Affliction
// (AilmentDps::onYou), then your defences, each tick (DefenceStates.cpp chargeStartRates). Your Minions' ailments are not counted.
#include "../CalcContext.h"
#include "tob/Defence.h"

#include <algorithm>
#include <cctype>
#include <format>
#include <string>

namespace tob::calc {

// Whether an ailment ("Numbed", "ignite") or its damage never reaches you.
bool CalcContext::keptOff(const char* ailment) const {
    std::string name = ailment;
    name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    const bool elemental = name == "Ignite" || name == "Frostbite" || name == "Numbed";
    return db.flag("ImmuneTo" + name, character) || db.flag("ImmuneTo" + name + "Damage", character) ||
           (elemental && db.flag("ImmuneToElementalAilments", character)) || r.defences.received(name) <= 0.0;
}

void CalcContext::reflectedOnYou() {
    const bool control = flagSet("ControlReflected"), ailment = flagSet("AilmentsReflected");
    const bool controlOff = db.flag("ImmuneToCrowdControl", character);
    // How much of an effect you get (0: none), `also`: a line for two effects at once.
    auto received = [&](const char* name, const char* also = nullptr) {
        return keptOff(name) || (also && db.flag(also, character)) ? 0.0 : r.defences.received(name);
    };
    const std::string from = "Reflected onto you: ";
    std::vector<Mod> yours;
    auto slower = [&](double percent, const std::string& name) {
        for (const char* stat : {"AttackSpeed", "CastSpeed", "MovementSpeed"}) yours.push_back(builtin(stat, ModType::Additional, -percent, from + name));
        defenceMods.push_back(builtin("MovementSpeed", ModType::Additional, -percent, from + name));
    };
    auto note = [&](const std::string& what) { r.breakdown.add("Defences", from + what); };
    if (control && !controlOff) {
        const double inTurn = controlTurnShare;
        if (const double p = 15.0 * received("Paralysis", "ImmuneToParalysisAndSlow") * (cfg.flag("paralyzed") ? 1.0 : inTurn); p > 0.0) {
            defenceMods.push_back(builtin("IncomingDamage", ModType::Additional, p, from + "Paralysis"));
            note(std::format("Paralysis, {:g}% additional damage taken", p));
        }
        if (const double p = 10.0 * received("Weaken", "ImmuneToBlindingAndWeaken") * (cfg.flag("weakened") ? 1.0 : inTurn); p > 0.0) {
            yours.push_back(builtin("Damage", ModType::Additional, -p, from + "Weaken"));
            note(std::format("Weaken, {:g}% less damage", p));
        }
        if (const double p = cfg.flag("blinded") ? std::min(100.0, 20.0 * received("Blinding", "ImmuneToBlindingAndWeaken")) : 0.0; p > 0.0) {
            yours.push_back(builtin("Damage", ModType::Additional, -p, from + "Blinding"));
            note(std::format("Blinding, {:g}% of your damage misses", p));
        }
        if (const double p = cfg.flag("slowed") ? std::min(100.0, 6.0 * 5.0 * received("Slow", "ImmuneToParalysisAndSlow")) : 0.0; p > 0.0) {
            slower(p, "Slow");
            note(std::format("Slow, {:g}% less Attack, Cast and Movement Speed", p));
        }
    }
    // Both an ailment and a crowd control effect (tlidb).
    if (const double share = cfg.flag("frostbitten") && (ailment || control) && !controlOff ? received("Frostbite") : 0.0; share > 0.0) {
        slower(10.0 * share, "Frostbite");
        const double cold = r.frostbiteRating * share;
        if (cold > 0.0) {
            defenceMods.push_back(builtin("IncomingDamage", ModType::Additional, cold, from + "Frostbite"));
            defenceMods.back().damageTypes = bit(DamageType::Cold);
        }
        note(std::format("Frostbite, {:g}% less Attack, Cast and Movement Speed, {:.3g}% additional Cold Damage taken", 10.0 * share, cold));
    }
    if (ailment && ailments.contains("Numbed")) {
        if (const double p = 5.0 * cfg.varOr("numbed stacks", 0.0) * received("Numbed"); p > 0.0) {
            defenceMods.push_back(builtin("IncomingDamage", ModType::Additional, p, from + "Numbed"));
            defenceMods.back().damageTypes = bit(DamageType::Lightning);
            note(std::format("Numbed, {:.3g}% additional Lightning Damage taken", p));
        }
    }
    if (ailment && !cfg.flags.contains("you are ignited")) cfg.flags["you are ignited"] = ailments.contains("Ignite") && !keptOff("Ignite");
    db.add(yours);
    laterDefences();   // Context.cpp
}

} // namespace tob::calc
