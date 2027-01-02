// What "recently" and "for each" lines count that the build itself settles (coverage, 2026-12-29), so Config need not say it. Config still
// overrides each count.
// Steps of CalcContext::run (SkillDps.cpp), called from the families they belong to; CalcContext.h holds what they share.

#include "CalcContext.h"
#include "tob/Defence.h"

#include <format>

namespace tob::calc {

// "+5 Spell Critical Strike Rating ... for every +1 to Spell Skill Level". ASSUMED: the lines that name Spell Skill Level only, not those
// for every skill or for one element.
// Goddess of Deception: "if you have landed a Critical Strike or Reaped in the last 8s": yes, unless crits cannot happen. Your Minions'
// crits are not yours.
void CalcContext::levelAndCritCounts() {
    if (readsVar("spell skill level bonus") && !cfg.var("spell skill level bonus")) {
        const EvalContext spell{bit(SkillTag::Spell), 0, &cfg, "", nullptr};
        double levels = 0.0;
        for (const Mod& m : db.mods())
            if (m.stat == "SkillLevel" && m.type == ModType::Base && (m.requiredTags | m.anyTags) == bit(SkillTag::Spell) && db.applies(m, spell))
                levels += db.effectiveValue(m, spell);
        cfg.vars["spell skill level bonus"] = std::max(0.0, levels);
    }
    // What raises Solar Ring to +60% (addSolarRingRules). ASSUMED: the lines for every skill only, not those for one kind ("+1 Area Skill Level").
    if (readsVar("all skills level bonus") && !cfg.var("all skills level bonus"))
        cfg.vars["all skills level bonus"] = std::max(0.0, db.sum(ModType::Base, {"SkillLevel"}, EvalContext{0, 0, &cfg, "", nullptr}));
    const bool minions = (s.tags & (bit(SkillTag::SyntheticTroop) | bit(SkillTag::SpiritMagus))) && !s.minions.skills.empty();
    const bool reaps = std::ranges::any_of(db.mods(), [](const Mod& m) { return m.stat == "ReapSource"; });
    cfg.flags.try_emplace("landed a critical strike or reaped in the last 8s", reaps || (!minions && !flagSet("CannotCrit")));
}

// "+50% additional Projectile Damage while having Deflection" (Born in the Breeze). The dummy never hits you (owner), so Deflection once
// gained stays: held with any source of it that works here; a source that needs a hit or an evade gives none. With Config "seconds between
// enemy hits", ASSUMED: held when a hit finds a stack or more on average.
void CalcContext::havingDeflection() {
    if (cfg.flags.contains("having deflection")) return;
    bool held = r.defences.enemyHitEvery > 0.0 && r.defences.deflectionHeld >= 1.0;
    if (r.defences.enemyHitEvery <= 0.0)
        held = std::ranges::any_of(db.mods(), [&](const Mod& m) {
            if (!m.stat.starts_with("Deflection") || !db.applies(m, ctx)) return false;
            return m.stat == "DeflectionWhenCalm" || (m.stat == "DeflectionOnReap" && cfg.varOr("reaps per second", 0.0) > 0.0) ||
                   (m.stat == "DeflectionPerMove" && !cfg.flag("standing still while attacking")) ||
                   (m.stat == "DeflectionForAgility" && cfg.varOr("agility blessing", 0.0) >= m.value) ||
                   (m.stat == "DeflectionForDevoured" && devourPeriod() > 0.0);
        });
    cfg.flags["having deflection"] = held;
}

// "For every 1 Evasion(s) in the last 10s" (Rat King's Escape Show) and 60 s (an Illusory Chimera): the dummy never hits you; with Config
// "seconds between enemy hits", the hits you evade. ASSUMED: at the lower of the Attack and Spell chances, as Obscure's Blur.
void CalcContext::evasionsRecently() {
    const Defences& d = r.defences;
    const double perSecond = d.enemyHitEvery > 0.0 ? std::min(d.evadeChance, d.spellEvadeChance) / d.enemyHitEvery : 0.0;
    for (const double seconds : {10.0, 60.0}) cfg.vars.try_emplace(std::format("evasions in the last {:g} s", seconds), perSecond * seconds);
}

// "At max stacks, this skill is guaranteed to deal Double Damage after every 6 cast(s) of the Main Attack Skill (except Sentry and
// Channeled Skills)": every 6th cast, the other five at your own chance.
void CalcContext::everyNthDouble() {
    if (!isMain || !(s.tags & bit(SkillTag::Attack)) || (s.tags & (bit(SkillTag::Sentry) | bit(SkillTag::Channeled)))) return;
    double share = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "DoubleDamageEveryCasts" && m.value > 0.0 && db.applies(m, ctx) &&
            cfg.varOr("main attack skill casts recently", 0.0) >= std::stod(m.group))
            share = std::max(share, 1.0 / m.value);
    const double left = 100.0 - base("DoubleDamageChance");
    if (share <= 0.0 || left <= 0.0) return;
    db.add(builtin("DoubleDamageChance", ModType::Base, left * share, "Every Nth cast"));
    r.breakdown.add("Hit", std::format("Double Damage guaranteed on {:.0f}% of casts", share * 100.0));
}

// On the Sublime: "for each Spell Projectile generated recently": the projectiles of the last 4 s, Spell Burst's casts included.
// ASSUMED: this skill's only, and not the ones they fork into.
void CalcContext::spellProjectilesRecently() {
    constexpr TagMask kSpellProjectile = bit(SkillTag::Spell) | bit(SkillTag::Projectile);
    if ((s.tags & kSpellProjectile) != kSpellProjectile || cfg.var("spell projectiles generated recently") || !readsVar("spell projectiles generated recently")) return;
    const double casts = r.castsPerSecond + r.spellBurstsPerSecond * std::max(0.0, r.spellBurstCasts - 1.0);
    cfg.vars["spell projectiles generated recently"] = firedProjectiles * casts * constants::kRecentlySeconds;
}

// What the Modules count of you and of their own Minions. Tyrant: your Steep Strike chance (ASSUMED: your lines for Slash-Strike Skills).
// Punisher: the Minions' Skill Area. Mechanical Modification's "+40% additional Skill Area" gives it nothing (owner's clip,
// 2027-01-01, Self-Destruct), so ASSUMED: additional lines never count.
void CalcContext::summonerCounts() {
    if (readsVar("steep strike chance")) {
        const EvalContext you{bit(SkillTag::Attack) | bit(SkillTag::SlashStrike), 0, &cfg, "", nullptr};
        cfg.vars.try_emplace("steep strike chance", std::max(0.0, db.sum(ModType::Base, {"SteepStrikeChance"}, you)));
    }
    if (readsVar("minion skill area")) {
        const EvalContext minion{troopTags, 0, &cfg, s.name, nullptr};
        cfg.vars.try_emplace("minion skill area", std::max(0.0, troopDb.sum(ModType::Increased, {"SkillArea"}, minion)));
    }
}

// Whether a line counts something primeCounts fills in, so a second pass is needed.
bool readsPrimedCount(const Mod& m) {
    static constexpr std::string_view kCounts[] = {"main spell skill casts recently", "main attack skill casts recently", "minion critical strikes recently",
                                                   "numbed inflicted recently", "non-critical strikes recently", "wilt inflicted recently",
                                                   "ignite inflicted recently", "spell bursts triggered recently", kCombosRecently};
    auto primed = [](const std::string& var) { return std::ranges::find(kCounts, var) != std::end(kCounts); };
    return (m.per && primed(m.per->var)) ||
           std::ranges::any_of(m.conditions, [&](const Condition& c) { return primed(c.var) || c.flag == "inflicted numbed recently" || c.flag == "caused reaping recently"; });
}

// The next pass's counts from this one's rates: the main skill's casts of the last 4 s (Spell Burst's too) and its Minions' crits.
void primeCounts(BuildState& again, const SkillDpsResult& prev) {
    const TagMask tags = again.main.tags;
    const double casts = prev.castsPerSecond + prev.spellBurstsPerSecond * std::max(0.0, prev.spellBurstCasts - 1.0);
    if (tags & bit(SkillTag::Main))
        again.config.vars.try_emplace((tags & bit(SkillTag::Attack)) ? "main attack skill casts recently" : "main spell skill casts recently",
                                      casts * constants::kRecentlySeconds);
    again.config.vars.try_emplace("spell bursts triggered recently", prev.spellBurstsPerSecond * constants::kRecentlySeconds);
    again.config.vars.try_emplace(kCombosRecently, prev.comboFinishersPerSecond * constants::kRecentlySeconds);
    const double hits = prev.castsPerSecond * prev.hitsPerCast * constants::kRecentlySeconds;
    again.config.vars.try_emplace("non-critical strikes recently", hits * (1.0 - std::clamp(prev.critChance, 0.0, 1.0)));
    again.config.vars.try_emplace("wilt inflicted recently", hits * prev.wiltPerHit + again.otherWiltPerSecond * constants::kRecentlySeconds);
    again.config.vars.try_emplace("numbed inflicted recently", prev.numbInflictsPerSecond * constants::kRecentlySeconds);
    again.config.flags.try_emplace("inflicted numbed recently", prev.numbInflictsPerSecond > 0.0);
    again.config.vars.try_emplace("ignite inflicted recently", prev.igniteInflictsPerSecond * constants::kRecentlySeconds);
    again.config.flags.try_emplace("caused reaping recently", prev.reapsPerSecond * constants::kRecentlySeconds >= 1.0 - 1e-9);   // one in the last 4 s
    again.config.vars.try_emplace("minion critical strikes recently", prev.minionCritsPerSecond * constants::kRecentlySeconds);
}

} // namespace tob::calc
