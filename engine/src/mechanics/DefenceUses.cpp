// Defences that grow with what the calculated skill does: its channelled stacks, Mobility Skills, Combo Finishers, Movement Speed.
// Steps of CalcContext::runSteps (SkillDps.cpp); CalcContext.h holds what they share.

#include "../CalcContext.h"
#include "tob/Defence.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>

namespace tob::calc {

// Whirlwind: Wind Barrier: a chance to avoid damage for every channeled stack, up to 8 of them; Whirlwind spends its stacks at
// max, so those it holds on average.
void CalcContext::windBarrier() {
    if (!channelled) return;
    const double stacks = cfg.varOr("channeled stacks", 0.0);
    double chance = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "AvoidPerChanneledStack" && db.applies(m, ctx)) chance += db.effectiveValue(m, ctx) * std::min(stacks, std::stod(m.group));
    if (chance <= 0.0) return;
    defenceMods.push_back(builtin("AvoidDamage", ModType::Base, chance, "Wind Barrier"));
    r.breakdown.add("Defences", std::format("Wind Barrier: +{:.3g}% chance to avoid damage at {:.3g} channeled stacks", chance, stacks));
    laterDefences();   // Context.cpp
}

// Emergency Avoidance: Evasion for each use of the Mobility Skill it supports, 4 s a stack, 4 at most. One cast every so often for
// its effects holds the uses of 4 s. ASSUMED: a Mobility main skill is used at least once a second, so it holds all 4.
void CalcContext::emergencyAvoidance() {
    constexpr double kSeconds = 4.0, kStacks = 4.0;
    const bool own = s.tags & bit(SkillTag::Mobility);
    if (!own && (!build.mobility || !cfg.flag("used mobility skill recently") || mobilityInterval <= 0.0)) return;
    const EvalContext mctx = own ? ctx : EvalContext{build.mobility->tags, 0, &cfg, build.mobility->name, nullptr};
    const double each = db.sum(ModType::Base, {"EvasionPerMobilityUse"}, mctx);
    if (each <= 0.0) return;
    const double stacks = own ? kStacks : std::min(kStacks, kSeconds / mobilityInterval);
    defenceMods.push_back(builtin("Evasion", ModType::Increased, each * stacks, "Emergency Avoidance"));
    r.breakdown.add("Defences", std::format("Emergency Avoidance: +{:.3g}% Evasion at {:.3g} stacks", each * stacks, stacks));
    laterDefences();
}

// Vajra Handguards: Regain "for Combo Finishers". ASSUMED: a Regain comes from a Finisher as often as an attack is one.
void CalcContext::finisherRegain(double share) {
    const double regain = base("FinisherRegain") * share;
    if (regain <= 0.0) return;
    for (const char* stat : {"LifeRegain", "ShieldRegain"}) defenceMods.push_back(builtin(stat, ModType::Base, regain, "Combo Finishers"));
    r.breakdown.add("Defences", std::format("Combo Finishers: +{:.3g}% Life Regain and Energy Shield Regain, {:.0f}% of the attacks", regain, share * 100.0));
    laterDefences();
}

// Red Shoes of Cruelty (Selena, Dance of the Deep): "While Main Terra Skill is active, takes True Damage equal to a percentage of Max
// Life and Energy Shield", 8% of the Movement Speed bonus, and 38% of it as additional damage the enemies in the Terra take. The
// Main Terra Skill follows you, so the dummy is inside (owner, 2026-10-28). ASSUMED: the damage comes every second, as Thornfield's,
// and is of the two pools together.
void CalcContext::redShoes() {
    if (!isMain || !(s.tags & bit(SkillTag::Terra))) return;
    const double speed = std::max(0.0, ((1.0 + db.sum(ModType::Increased, {"MovementSpeed"}, ctx) / 100.0) * db.more({"MovementSpeed"}, ctx) - 1.0) * 100.0);
    double taken = 0.0, enemy = 0.0;
    for (const Mod& m : db.mods()) {
        const bool yours = m.stat == "TerraTrueDamagePerSpeed";
        if ((!yours && m.stat != "TerraDamageTakenPerSpeed") || !db.applies(m, ctx)) continue;
        (yours ? taken : enemy) += std::min(std::stod(m.group), m.value / 100.0 * speed);
    }
    if (enemy > 0.0) {
        db.add(builtin("DamageTaken", ModType::Additional, enemy, "Red Shoes of Cruelty"));
        r.breakdown.add("Enemy", std::format("Red Shoes of Cruelty: +{:.3g}% additional damage taken at +{:.3g}% Movement Speed", enemy, speed));
    }
    if (taken <= 0.0) return;
    Mod loss = builtin("PoolLoss", ModType::Base, taken, "Red Shoes of Cruelty");
    loss.group = "damage|pools|Time|1";
    db.add(loss);
    shieldCharge();   // DefenceStates.cpp: the losses again (and "taken damage recently": Legendaries.cpp)
}

// Deflection gained on Reaping and by moving, and the hits that do not use it up (Defence.cpp Deflection), a second. Only with
// Config "seconds between enemy hits". ASSUMED: the 10 stacks of Agility Blessing one line consumes come back within its interval.
void CalcContext::deflectionSources() {
    deflectionGains();
    // "+8% Evasion for every 1 stack of Deflection": the stacks a hit finds on average. ASSUMED: that Evasion's own part in them is left out.
    double evasion = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "Evasion" && m.type == ModType::Increased && m.per && m.per->var == "stack of deflection" && !cfg.var(m.per->var))
            evasion += m.value * r.defences.deflectionHeld;
    if (evasion <= 0.0) return;
    defenceMods.push_back(builtin("Evasion", ModType::Increased, evasion, "Deflection"));
    laterDefences();
}

void CalcContext::deflectionGains() {
    constexpr double kBaseMovementSpeed = 6.5;   // m a second (owner, 2026-11-11), as BonusShares.cpp rhythmMovement's
    if (r.defences.enemyHitEvery <= 0.0) return;
    double gain = 0.0, kept = 0.0;
    for (const Mod& m : db.mods()) {
        if (!m.stat.starts_with("Deflection") || !db.applies(m, ctx)) continue;
        if (const double reaps = cfg.varOr("reaps per second", 0.0); m.stat == "DeflectionOnReap" && reaps > 0.0)
            gain += m.value / (std::stod(m.group) + 1.0 / reaps);
        if (m.stat == "DeflectionPerMove" && !cfg.flag("standing still while attacking"))
            gain += m.value * kBaseMovementSpeed * (1.0 + db.sum(ModType::Increased, {"MovementSpeed"}, ctx) / 100.0) * db.more({"MovementSpeed"}, ctx) / std::stod(m.group);
        if (m.stat == "DeflectionForAgility" && cfg.varOr("agility blessing", 0.0) >= m.value) kept += 1.0 / std::stod(m.group);
        if (const double period = devourPeriod(); m.stat == "DeflectionForDevoured" && period > 0.0) kept += m.value * agilityDevoured / period;
    }
    if (gain > 0.0) defenceMods.push_back(builtin("DeflectionGain", ModType::Base, gain, "Deflection"));
    if (kept > 0.0) defenceMods.push_back(builtin("DeflectionKept", ModType::Base, kept, "Deflection"));
    if (gain > 0.0 || kept > 0.0) laterDefences();
}

// "Restores 3% Max Life every second for 4s upon hitting an enemy under at least 3 control effects": all fight, as you keep hitting.
// "... upon defeating": its seconds after each enemy defeated (Config). ASSUMED: evenly spread defeats, each enemy under them.
void CalcContext::controlRestores() {
    if (cfg.varOr("crowd control types", 0.0) < 3.0) return;
    std::vector<Mod> given;
    for (const Mod& m : db.mods()) {
        if (m.stat != "RestoreUnderControl" || !db.applies(m, ctx)) continue;
        const auto bar = m.group.find('|');
        const double lasts = std::stod(m.group.substr(bar + 1));
        const double up = lasts > 0.0 ? std::min(1.0, lasts * cfg.varOr("enemies defeated per second", 0.0)) : 1.0;
        if (up <= 0.0) continue;
        for (const char* pool : {"life", "mana"}) {
            if (pool == std::string_view("mana") && !m.group.starts_with("both")) continue;
            Mod restore = builtin("Restore", ModType::Base, m.value * up, m.source);
            restore.group = pool + std::string("|max|Time|1");
            given.push_back(restore);
        }
    }
    if (given.empty()) return;
    for (const Mod& m : given) db.add(m);
    shieldCharge();   // DefenceStates.cpp: the restores again
}

// Guild Guard Boots: "+20% chance to gain a 4 s Thrill Barrier upon inflicting Elemental Ailments": +20% additional Elemental Damage
// for the share of the time that one of the last 4 s' hits gave it. ASSUMED: every hit inflicts the ailment.
void CalcContext::thrillBarrier() {
    constexpr double kThrillDamage = 20.0;
    if (std::ranges::none_of(ailments, [](const std::string& a) { return a == "Ignite" || a == "Frostbite" || a == "Freeze" || a == "Numbed"; })) return;
    double missed = 1.0;
    for (const Mod& m : db.mods())
        if (m.stat == "ThrillOnAilment" && db.applies(m, ctx))
            missed *= std::pow(1.0 - std::clamp(m.value / 100.0, 0.0, 1.0), cfg.varOr("hits per second", 0.0) * std::stod(m.group));
    if (missed >= 1.0) return;
    Mod damage = builtin("Damage", ModType::Additional, kThrillDamage * (1.0 - missed), "Thrill Barrier");
    damage.damageTypes = bit(DamageType::Fire) | bit(DamageType::Cold) | bit(DamageType::Lightning);
    db.add(damage);
    r.breakdown.add("Buffs", std::format("Thrill Barrier: up {:.0f}% of the time, +{:.3g}% additional Elemental Damage", (1.0 - missed) * 100.0, kThrillDamage * (1.0 - missed)));
}

} // namespace tob::calc
