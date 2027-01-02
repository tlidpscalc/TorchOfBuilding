// Enemy debuffs: Infiltrations, Intimidated, Paralysis, Crowd Control, Marks, Frail, First Flake.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"

namespace tob::calc {

// An enemy debuff from the main skill or from another active skill (owner, 2026-11-01: any source counts).
bool CalcContext::enemyGets(std::string_view stat) {
    return flagSet(stat) || build.externalDebuffs.contains(std::string(stat));
}

// Shadow Shot: Eradicate (owner, 2026-12-08): "inflicts a debuff on hit for 4 s" and "+10% additional Erosion Hit Damage taken
// while the debuff is active", on the dummy whichever skill is being worked out: up for its seconds out of each of the
// supported skill's cooldowns (its Empower uptime's), the whole time when it is the main skill with no cooldown known.
// Scaled by the skill's own Empower Effect (its tier's roll, Well-Fought Battle; a player's report, 2027-01-02), as Freezing
// Point's. ASSUMED: each cast hits the dummy.
void CalcContext::eradicateDebuff() {
    for (const Mod& m : db.mods()) {
        if (m.stat != "DebuffHitDamageTaken" || m.value <= 0.0) continue;
        double seconds = 0.0;
        for (const Mod& d : db.mods())
            if (d.stat == "DebuffSeconds" && d.skillScope == m.skillScope) seconds = std::max(seconds, d.value);
        // The skill's cooldown: its Empower uptime's, else its "+N s to the cooldown" lines (Eradicate's +2 s on a skill
        // with none of its own).
        double cooldown = 0.0;
        for (const BuildState::BuffUptime& u : build.buffUptimes)
            if (!u.follower && u.name == m.skillScope && u.cooldown > 0.0) cooldown = u.cooldown;
        if (cooldown <= 0.0)
            for (const Mod& c : db.mods())
                if (c.stat == "SkillCooldownAdd" && c.type == ModType::Base && c.skillScope == m.skillScope) cooldown += c.value;
        const double uptime = cooldown > 0.0 ? std::min(1.0, seconds / cooldown) : 1.0;
        if (uptime <= 0.0) continue;
        Mod taken = builtin("HitDamageTaken", ModType::Additional, m.value * uptime, m.source);
        taken.damageTypes = m.damageTypes;
        taken.effectStat = "EmpowerEffect";
        taken.effectScope = m.skillScope;
        const std::string from = m.skillScope;   // db.add may move the mods `m` points into
        db.add(taken);
        r.breakdown.add("Enemy debuffs", std::format("{} debuff: up {:.0f}% of the fight", from.empty() ? "Skill" : from, uptime * 100.0));
        break;
    }
}

// Enemy debuffs.
void CalcContext::frail() {
    if (enemyGets("InflictFrail")) {
        Mod m = builtin("DamageTaken", ModType::Additional, 15.0, "Frail");
        m.requiredTags = bit(SkillTag::Spell);
        m.effectStat = "FrailEffect";
        db.add(m);
        debuffRow("Frail");
    }
}

void CalcContext::infiltrationTypes() {
    // Grasp of Truth: each Infiltration for a type the skill deals.
    // "if you have dealt Cold Damage recently" (owner, 2026-11-06): on by itself for what the skill deals (Build.cpp has the other active
    // skills), and for Critical Strikes unless they cannot happen. A Config switch set off stays off.
    for (DamageType t : kAllDamageTypeList)
        if (const std::string key = "dealt " + normalizeText(std::string(toString(t))) + " damage recently"; !cfg.flags.contains(key) && skillDeals(t))
            cfg.flags[key] = true;
    // "if you have dealt Fire Hit Damage recently": the same from a skill that hits. ASSUMED: only the skill worked out counts.
    if (s.dotPerSecond <= 0.0)
        for (DamageType t : kAllDamageTypeList)
            if (const std::string key = "dealt " + normalizeText(std::string(toString(t))) + " hit damage recently"; !cfg.flags.contains(key) && skillDeals(t))
                cfg.flags[key] = true;
    if (!cfg.flags.contains("dealt a critical strike recently")) cfg.flags["dealt a critical strike recently"] = !flagSet("CannotCrit");
}

bool CalcContext::dealsInfiltrationType(DamageType type) {
    return enemyGets("InflictDealtInfiltration") && skillDeals(type);
}

// Infiltrations on the enemy, by type, as the share of the time each is up (Vajra Handguards); Config sets the count.
void CalcContext::infiltrationEffects() {
    infiltrationsSet = cfg.var("infiltration effects").has_value();
    if (enemyGets("InflictFireInfiltration") || dealsInfiltrationType(DamageType::Fire))
        inflictInfiltration(DamageType::Fire, 1.0, "Fire Infiltration");
    // Lightning Infiltration (in-game tooltip, owner 2026-10-28): +13% additional Lightning Damage taken (its Attack
    // Speed reduction is the enemy's). On-crit sources need the skill to crit.
    if (enemyGets("InflictLightningInfiltration") || dealsInfiltrationType(DamageType::Lightning) ||
        build.externalDebuffs.contains("InflictLightningInfiltrationOnCrit") ||
        (flagSet("InflictLightningInfiltrationOnCrit") && cfg.varOr("crit chance", 1.0) > 0.0))
        inflictInfiltration(DamageType::Lightning, 1.0, "Lightning Infiltration");
    if (enemyGets("InflictColdInfiltration") || dealsInfiltrationType(DamageType::Cold))
        inflictInfiltration(DamageType::Cold, 1.0, "Cold Infiltration");
    // Intimidated (tlidb): +12% additional damage taken, scaled by Intimidating Effect, only "when at Low Life" (its /cn/ and
    // /ru/ cards too; owner, 2026-12-31). The dummy never is, so Config's "Enemy on Low Life" turns it on. What Wings of
    // Light adds to it needs no Low Life (owner, the same day): it goes by the "intimidated" flag alone.
    if (enemyGets("InflictIntimidated") || cfg.flag("intimidated")) {
        cfg.flags["intimidated"] = true;
        if (cfg.flag("enemy at low life")) {
            Mod m = builtin("DamageTaken", ModType::Additional, 12.0, "Intimidated");
            m.effectStat = "IntimidatingEffect";
            db.add(m);
        }
        debuffRow("Intimidated");
    }
}

// Prism Butterfly Distillate: all three Infiltrations while its Elixir is up, for that share of the time where the build has
// no steadier source. ASSUMED: none outlasts the Elixir.
void CalcContext::allInfiltrations() {
    const double share = std::clamp(base("InflictAllInfiltrations") / 100.0, 0.0, 1.0);
    if (share <= 0.0) return;
    inflictInfiltration(DamageType::Fire, share, "Fire Infiltration");
    inflictInfiltration(DamageType::Cold, share, "Cold Infiltration");
    inflictInfiltration(DamageType::Lightning, share, "Lightning Infiltration");
}

// One source's Infiltration, up for `share` of the time: +13% additional damage of its type taken. An enemy has one
// Infiltration of a type, whatever puts it on (owner, 2026-12-30: copies of a debuff never add up), so only the share no
// earlier source covers is added.
void CalcContext::inflictInfiltration(DamageType type, double share, const std::string& source) {
    const double had = infiltrations.contains(type) ? infiltrations.at(type) : 0.0;
    if (share <= had) return;
    hasInfiltration(type, share);
    const std::string name = std::string(toString(type)) + " Infiltration";
    Mod m = builtin("DamageTaken", ModType::Additional, 13.0 * (share - had), source);
    m.damageTypes = bit(type);
    m.effectStat = std::string(toString(type)) + "InfiltrationEffect";
    db.add(std::move(m));
    if (had <= 0.0) debuffRow(name);
}

void CalcContext::hasInfiltration(DamageType type, double up) {
    infiltrations[type] = std::max(infiltrations[type], up);
    if (infiltrationsSet) return;
    double count = 0.0;
    for (const auto& [t, share] : infiltrations) count += share;
    cfg.vars["infiltration effects"] = count;
}

// Ill Will (tlidb): "-6% Erosion Resistance and +10% Elemental Resistance per stack for 4s. Stacks up to 8 times". The
// follower's Shackles of Malice puts on a stack for each Crowd Control Effect the enemy has, every 1 s at most: at max
// while the enemy has any (owner, 2026-12-10), unless the Config's "ill will stacks" says otherwise.
void CalcContext::illWill() {
    if (!flagSet("IllWillSource")) return;
    constexpr double kMaxStacks = 8.0;
    const double stacks = std::clamp(cfg.varOr("ill will stacks", *cfg.var("crowd control types") > 0.0 ? kMaxStacks : 0.0), 0.0, kMaxStacks);
    cfg.vars["ill will stacks"] = stacks;
    if (stacks <= 0.0) return;
    auto cut = [&](double percent, DamageTypeMask types) {
        Mod m = builtin("Penetration", ModType::Base, percent * stacks, "Ill Will");
        m.group = kEnemyDebuffGroup;
        m.damageTypes = types;
        db.add(std::move(m));
    };
    cut(6.0, bit(DamageType::Erosion));
    cut(-10.0, bit(DamageType::Fire) | bit(DamageType::Cold) | bit(DamageType::Lightning));
    r.breakdown.add("Buffs", std::format("Ill Will: {:g} stacks on the enemy", stacks));
    debuffRow("Ill Will");
}

// What a follower's skills put on the enemy (2026-12-26). "against Traumatized enemies" and its "hits an enemy with Trauma" hold
// with Trauma from any source; Config "traumatized" can switch them off.
void CalcContext::followerDebuffs() {
    if (ailments.contains("Trauma")) cfg.flags.try_emplace("traumatized", true);
    // Fearless Warcry: at its most stacks by default, for the share of the time the Warcry lasts (the line's uptime).
    double warcries = 0.0, broken = base("ArmorBreak"), armorLost = 0.0;
    std::vector<std::pair<double, double>> attackHits;   // the bonus, and the hits a second it covers
    for (const Mod& m : db.mods()) {
        if (m.per && m.per->var == "follower fearless warcry stacks") warcries = std::max(warcries, m.per->maxSteps.value_or(0.0));
        if (!db.applies(m, ctx)) continue;
        if (m.stat == "EnemyArmor" && m.type == ModType::Increased) armorLost += std::max(0.0, -db.effectiveValue(m, ctx));
        if (m.stat == "AttackHitsTaken") attackHits.emplace_back(m.value, std::stod(m.group));
    }
    if (warcries > 0.0) cfg.vars.try_emplace("follower fearless warcry stacks", warcries);
    // Armor Break: parts of 10% count too. ASSUMED: every "-X% Armor" on the enemy is Armor lost, Armor Penetration is not.
    if (armorLost = std::min(100.0, armorLost); broken > 0.0 && armorLost > 0.0) {
        Mod m = builtin("DamageTaken", ModType::Additional, broken * armorLost / 10.0, "Armor Break");
        m.damageTypes = bit(DamageType::Physical);
        db.add(std::move(m));
        debuffRow("Armor Break");
    }
    // Split Firebolt's Elemental Infiltration (tlidb hover): "+50% additional Elemental Damage taken for 5s", renewed by its hits.
    // ASSUMED: "+X% Infiltration Effect" does not raise it, and it is not one of the counted Infiltrations.
    if (flagSet("ElementalInfiltration")) {
        Mod m = builtin("DamageTaken", ModType::Additional, 50.0, "Elemental Infiltration");
        m.damageTypes = kElementalMask;
        db.add(std::move(m));
        debuffRow("Elemental Infiltration");
    }
    // Raging Warcry: each cast's 5 stacks go to the next 5 Attack hits, so that share of a skill's hits has it. ASSUMED: all of
    // them are this skill's; the follower's and Minions' own attacks take none.
    const double hits = cfg.varOr("hits per second", 0.0);
    for (const auto& [bonus, covered] : attackHits) {
        const double share = hits > covered ? covered / hits : 1.0;
        Mod m = builtin("HitDamageTaken", ModType::Additional, bonus * share, "Follower's Raging Warcry");
        m.requiredTags = bit(SkillTag::Attack);
        db.add(std::move(m));
        debuffRow("Raging Warcry");
        r.breakdown.add("Enemy debuffs", std::format("Raging Warcry: {:.0f}% of the Attack hits take +{:g}%", share * 100.0, bonus));
    }
}

// Synergy Shift (tlidb hover): "-2% corresponding Resistance and +1% other Resistances for 4s when inflicting Fire/Cold/
// Lightning/Erosion Damage. Interval: 0.1s. Stacks up to 30 times", from the follower's damage (owner, 2026-12-26). A stack
// of one element raises the other three. ASSUMED: at max, since its stacks refresh together as Shadow Dash's do and outlast
// the 2 s between two Black Holes; "+30% Synergy Shift Effect" scales both parts. Config "synergy shift stacks" sets it.
void CalcContext::synergyShift() {
    constexpr double kMaxStacks = 30.0;
    std::map<DamageType, double> share;
    for (const Mod& m : db.mods())
        if (m.stat == "SynergyShift")
            for (DamageType t : kAllDamageTypeList)
                if (m.damageTypes & bit(t)) share[t] = std::clamp(m.value / 100.0, 0.0, 1.0);
    if (share.empty()) return;
    const double stacks = std::clamp(cfg.varOr("synergy shift stacks", kMaxStacks), 0.0, kMaxStacks);
    cfg.vars["synergy shift stacks"] = stacks;
    if (stacks <= 0.0) return;
    const double effect = 1.0 + db.sum(ModType::Increased, {"SynergyShiftEffect"}, ctx) / 100.0;
    std::string changes;
    for (DamageType t : {DamageType::Fire, DamageType::Cold, DamageType::Lightning, DamageType::Erosion}) {
        const double own = share.contains(t) ? share.at(t) : 0.0;
        const double cut = stacks * effect * (2.0 * own - (1.0 - own));
        Mod m = builtin("Penetration", ModType::Base, cut, "Synergy Shift");
        m.group = kEnemyDebuffGroup;
        m.damageTypes = bit(t);
        db.add(std::move(m));
        changes += std::format("{}{} {:+.0f}%", changes.empty() ? "" : ", ", toString(t), -cut);
    }
    r.breakdown.add("Enemy debuffs", std::format("Synergy Shift, {:g} stacks: enemy Resistance {}", stacks, changes));
    debuffRow("Synergy Shift");
}

// Ymir Wild Barbarian King (tlidb hover): Barbarian Intimidation, +15% additional Critical Strike Damage taken, when a Steep
// Strike hits. ASSUMED: it stays up with any Steep Strike chance (tlidb gives no duration); the skill worked out must be the one
// that Steep Strikes.
void CalcContext::barbarianIntimidation() {
    if (!flagSet("BarbarianIntimidation") || !(s.tags & bit(SkillTag::SlashStrike)) || base("NoSteepStrike") > 0.0 ||
        (base("SteepStrikeChance") <= 0.0 && s.name != "Thunder Slash"))
        return;
    db.add(builtin("CritDamageTaken", ModType::Additional, 15.0, "Barbarian Intimidation"));
    debuffRow("Barbarian Intimidation");
}

// Witch Antelope of Lust: "Inflicts Paralysis or Weaken on enemies within 10m in turn. Cooldown: 4 s": one of the two each
// cooldown, so each comes every second time and lasts its 4 s (tlidb: Paralysis' base 4 s). ASSUMED: Weaken lasts as long, and
// no duration bonus reaches them. Averaged over the cycle; one that another source already keeps up is not counted again.
double CalcContext::controlInTurn() {
    constexpr double kLasts = 4.0;
    const double cooldown = base("ControlInTurn");
    if (cooldown <= 0.0) return 0.0;
    const double share = std::min(1.0, kLasts / (2.0 * cooldown));
    controlTurnShare = share;
    double types = 0.0;
    if (!cfg.flags.contains("paralyzed")) {
        Mod m = builtin("DamageTaken", ModType::Additional, 15.0 * share, "Paralysis");
        m.effectStat = "ParalysisEffect";
        db.add(std::move(m));
        debuffRow("Paralysis");
        types += share;
    }
    if (!cfg.flags.contains("weakened")) {
        debuffRow("Weaken");
        types += share;
    }
    r.breakdown.add("Buffs", std::format("Paralysis and Weaken in turn every {:g} s: each up {:.0f}% of the time", cooldown, share * 100.0));
    return types;
}

// Paralysis (owner, confirmed): +15% damage taken as its own multiplier, scaled by Paralysis Effect and Crowd
// Control Effects (ModDB::effectScale adds the latter).
void CalcContext::crowdControl() {
    if (enemyGets("InflictParalysis")) {
        // "against Paralyzed enemies" lines hold while the build Paralyzes (Config "paralyzed" can switch them off).
        if (!cfg.flags.contains("paralyzed")) cfg.flags["paralyzed"] = true;
        Mod m = builtin("DamageTaken", ModType::Additional, 15.0, "Paralysis");
        m.effectStat = "ParalysisEffect";
        db.add(m);
        debuffRow("Paralysis");
    } else if (const double share = cfg.varOr("paralysis after curse", 0.0);
               share > 0.0 && std::ranges::any_of(db.mods(), [](const Mod& x) {
                   return x.stat == "InflictParalysis" && x.value > 0.0 &&
                          std::ranges::any_of(x.conditions, [](const Condition& c) { return c.flag == "cursed" && !c.negate; });
               })) {
        // Paralysis on Cursed targets (Grudge) outlasts the curse by its 4 s (owner, 2026-12-05; tlidb: base 4 s): the
        // pass without the curse keeps it for that share of the gap (SkillDps.cpp curseUptime).
        if (share >= 1.0 && !cfg.flags.contains("paralyzed")) cfg.flags["paralyzed"] = true;
        Mod m = builtin("DamageTaken", ModType::Additional, 15.0 * share, "Paralysis");
        m.effectStat = "ParalysisEffect";
        db.add(m);
        debuffRow("Paralysis");
    }
    // Weaken (a Crowd Control Effect; it lowers the enemy's damage only): Fallen Starlight, Defense Form's minions.
    // Valerie's Night Stroll: "Weaken Nearby enemies when Blur is removed": Blur ends or is refreshed every cycle.
    if ((enemyGets("InflictWeaken") || (flagSet("WeakenOnBlurEnd") && cfg.flag("blur"))) && !cfg.flags.contains("weakened"))
        cfg.flags["weakened"] = true;
    // "Blinds enemies within 15 m when casting Dazzling Bloom" (a prism). ASSUMED: while the skill is in use, Blind stays up
    // from cast to cast.
    if (!cfg.flags.contains("dazzling bloom cast"))
        cfg.flags["dazzling bloom cast"] =
            std::ranges::any_of(build.buffUptimes, [](const BuildState::BuffUptime& u) { return u.name == "Dazzling Bloom"; });
    // Slow and Blind (Crowd Control Effects with no damage effect of their own; Warlock's chances on hit).
    if (enemyGets("InflictSlow") && !cfg.flags.contains("slowed")) cfg.flags["slowed"] = true;
    if (enemyGets("InflictBlind") && !cfg.flags.contains("blinded")) cfg.flags["blinded"] = true;
    if (enemyGets("InflictTaunt") && !cfg.flags.contains("taunted")) cfg.flags["taunted"] = true;
    // Smokescreen's debuff (no effect of its own): the enemy is Debuffed for "... to debuffed enemies".
    if (enemyGets("InflictDebuff") && !cfg.flags.contains("debuffed")) cfg.flags["debuffed"] = true;
    eradicateDebuff();
    barbarianIntimidation();
    const double inTurn = controlInTurn();
    // Crowd Control types on the enemy (tlidb: Frostbite, Freeze, Paralysis, Knockback, Weaken, Slow, Taunt, Blinding):
    // those the build inflicts, and the rest from the Config.
    if (!cfg.var("crowd control types")) {
        double types = inTurn;
        for (const char* f : {"frostbitten", "frozen", "paralyzed", "knocked back", "weakened", "slowed", "taunted", "blinded",
                              "sacrificial pawn"})
            types += cfg.flag(f) ? 1.0 : 0.0;
        cfg.vars["crowd control types"] = types;
    }
    controlRestores();   // DefenceUses.cpp
    illWill();
    // Thea's Mountain of Sins (owner, 2026-11-10): -20% Erosion Resistance on the Desecrated dummy while it is under any
    // crowd control effect (Sacrificial Pawn among them), taken off its resistance as other cuts.
    if (flagSet("MountainOfSins") && cfg.flag("desecrated") && *cfg.var("crowd control types") > 0.0) {
        Mod m = builtin("Penetration", ModType::Base, 20.0, "Mountain of Sins");
        m.group = kEnemyDebuffGroup;
        m.damageTypes = bit(DamageType::Erosion);
        db.add(std::move(m));
        debuffRow("Mountain of Sins");
    }

    // Dance Step: Eternal Sleep (tlidb): +66% additional damage taken. Crimson Endless Dance picks a random Dance Step,
    // so it is a Config toggle, off by default (owner).
    if (flagSet("DanceStep") && cfg.flag("eternal sleep"))
        db.add(builtin("DamageTaken", ModType::Additional, 66.0, "Eternal Sleep"));
    if (cfg.flag("slowed")) debuffRow("Slow");
    if (cfg.flag("blinded")) debuffRow("Blind");
    if (cfg.flag("weakened")) debuffRow("Weaken");
    // Curses on the dummy (ruling 4: on-hit curses stay up); a Preparation curse's row comes from its recasts instead.
    if (cfg.flag("cursed"))
        for (const std::string& curse : build.curses) debuffRow(curse);

    // Enhanced Mark (tlidb): +15% additional Projectile Damage taken for 3 s; counts as Mark and replaces it.
    // ASSUMED: a Spirit Magus' steady hits keep it up the whole time.
    if (enemyGets("InflictEnhancedMark")) {
        cfg.flags["marked"] = true;
        Mod m = builtin("DamageTaken", ModType::Additional, 15.0, "Enhanced Mark");
        m.requiredTags = bit(SkillTag::Projectile);
        db.add(m);
        debuffRow("Enhanced Mark");
    }
    // Mark (owner, 2026-10-28): "-20% Evasion and +10% additional Critical Strike Damage taken", scaled by Mark Effect,
    // always up with a source (a chance on hit or on Critical Strike, Fixate, Stalker); on-crit sources need the skill
    // to crit (crit chance from the first pass). With Enhanced Mark in the build it does nothing (owner).
    else if (enemyGets("InflictMark") || build.externalDebuffs.contains("InflictMarkOnCrit") ||
             (flagSet("InflictMarkOnCrit") && cfg.varOr("crit chance", 1.0) > 0.0)) {
        cfg.flags["marked"] = true;
        // An enemy debuff: it multiplies Critical Strikes but is not on the sheet's Critical Strike Damage (owner).
        Mod m = builtin("CritDamageTaken", ModType::Additional, kMarkCritDamageTaken, "Mark");
        m.effectStat = "MarkEffect";
        db.add(m);
        debuffRow("Mark");
    }

    for (const BuildState::BuffUptime& u : build.buffUptimes) {
        if (u.untilNoMana)
            r.breakdown.add("Buffs", std::format("{}: lasts until Mana drops to 0 (Mana taken as sustained), cooldown {:.2f} s, "
                                                 "up {:.0f}% of the time", u.name, u.cooldown, u.uptime * 100.0));
        else
            r.breakdown.add("Buffs", std::format("{}: lasts {:.2f} s, cooldown {:.2f} s, up {:.0f}% of the time", u.name,
                                                 u.duration, u.cooldown, u.uptime * 100.0));
        // The Dummy's Buff Timeline (owner, 2026-11-09, ruling 3): up from each cast for its duration, cast again on its
        // cooldown. Config "<skill> uptime" sets it. ASSUMED: the first cast is at the first hit.
        if (u.handCast && u.cooldown > 0.0) r.handCasts.push_back({u.name, u.cooldown, u.castSeconds});
        const std::string var = normalizeText(u.name) + " uptime";
        if (u.cooldown > 0.0 && u.duration > 0.0 && u.uptime < 1.0 && !cfg.var(var))
            addChanceState({var, u.name, "Buffs", "", u.uptime, 0.0, 1.0 / u.cooldown, 1.0, 1.0, u.duration, 0.0, true, ""});
    }
}

// Gemma's Condensed Frost (Glacial Night; tlidb hover, owner 2026-11-10): "+0.35% additional Cold Damage taken for each
// point of Frostbite Rating exceeding 120, up to +28%", on the dummy while it is Frostbitten. Only its actual rating
// counts (not First Flake's deemed rating, so this runs first); Frostbite Effect changes neither; "Condensed Frost
// Effect" scales the value and its cap together. Its own multiplier, on Cold Damage taken only (the final type).
void CalcContext::condensedFrost() {
    constexpr double kCondensedFrostPerPoint = 0.35, kCondensedFrostCap = 28.0;   // tlidb hover
    if (!flagSet("CondensedFrost") || !cfg.flag("frostbitten")) return;
    const double over = std::max(0.0, r.frostbiteRating - kFrostbiteRatingCap);
    if (over <= 0.0) return;
    Mod m = builtin("DamageTaken", ModType::Additional, std::min(kCondensedFrostCap, kCondensedFrostPerPoint * over), "Condensed Frost");
    m.damageTypes = bit(DamageType::Cold);
    m.effectStat = "CondensedFrostEffect";
    db.add(m);
}

// "for every type of Ailment or Crowd Control Effect the enemy has" (and "inflicted recently": what is on the dummy). Frostbite and
// Freeze are both, and count once, as for First Flake below.
void CalcContext::ailmentOrControlTypes() {
    double both = 0.0;
    for (const auto& [flag, name] : {std::pair{"frostbitten", "Frostbite"}, {"frozen", "Freeze"}})
        if (cfg.flag(flag) && ailments.contains(name)) both += 1.0;
    cfg.vars.try_emplace("ailment or crowd control types", cfg.varOr("ailment types", 0.0) + std::max(0.0, cfg.varOr("crowd control types", 0.0) - both));
}

// Gemma's First Flake of Strange Snow (owner, 2026-11-01): "Each type of Crowd Control Effect, Ailment, and Curse
// afflicting an enemy is deemed to have 50 additional Frostbite Rating, up to 350": every ailment, Curse and Crowd
// Control Effect on the dummy, Frostbite (and Freeze) counted once. The bonus is capped at 350 and goes past the
// Frostbite Rating's upper limit. ASSUMED: it adds to the Frostbite bonus only, not to Frozen (decided above).
void CalcContext::firstFlake() {
    double perType = 0.0, bonusCap = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "FrostbiteRatingPerAffliction" && db.applies(m, ctx)) {
            perType += m.value;
            bonusCap = std::max(bonusCap, std::stod(m.group));
        }
    if (perType > 0.0) {
        std::set<std::string> types = ailments;
        for (const auto& [flag, name] : {std::pair{"frostbitten", "Frostbite"}, {"frozen", "Freeze"}, {"paralyzed", "Paralysis"},
                                         {"knocked back", "Knockback"}, {"weakened", "Weaken"}, {"slowed", "Slow"},
                                         {"taunted", "Taunt"}, {"blinded", "Blinding"}})
            if (cfg.flag(flag)) types.insert(name);
        const double curses = cfg.flag("cursed") ? cfg.varOr("curses on enemy", 1.0) : 0.0;
        const double count = static_cast<double>(types.size()) + curses;
        const double bonus = std::min(bonusCap, perType * count);
        const bool ownVar = cfg.var("frostbite rating") == r.frostbiteRating;
        r.frostbiteRating += bonus;
        if (ownVar) cfg.vars["frostbite rating"] = r.frostbiteRating;
        std::string list;
        for (const std::string& t : types) list += (list.empty() ? "" : ", ") + t;
        r.breakdown.add("Ailments", std::format("First Flake of Strange Snow: {} types ({}{}) -> +{:g} Frostbite Rating, "
                                                "rating {:g}", count, list, curses > 0.0 ? std::format(", {:g} Curses", curses) : "",
                                                bonus, r.frostbiteRating));
    }
}

} // namespace tob::calc
