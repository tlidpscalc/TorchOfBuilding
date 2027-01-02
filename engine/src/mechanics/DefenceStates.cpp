// What a fight adds to the defences: Fortitude's stacks, and what starts and protects the Energy Shield Charge.
// A step of CalcContext::run (SkillDps.cpp) after the Blessings; CalcContext.h holds what the steps share.

#include "CalcContext.h"
#include "SkillUse.h"
#include "tob/Defence.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <set>
#include <string>

namespace tob::calc {

namespace {
constexpr double kFortitudePerStack = 5.0, kBaseMaxFortitude = 3.0;   // tlidb Fortitude
constexpr double kMaxFortify = 10.0, kFortifySeconds = 8.0;            // tlidb Fortify

// Fortify held on average: `gain` stacks every `every` s, `loss` gone with each of `casts` a second (the follower's), all 8 s after a gain.
double fortifyHeld(double gain, double every, double loss, double casts) {
    if (loss <= 0.0 || casts <= 0.0) return std::min(kMaxFortify, gain) * std::min(1.0, kFortifySeconds / every);
    const double lasts = std::min(every, kFortifySeconds);
    double left = 0.0, held = 0.0;
    for (int cycle = 0; cycle < 10; ++cycle) {   // settles within a few
        left = std::min(kMaxFortify, left + gain);
        held = 0.0;
        double at = 0.0;
        for (; at < lasts && left > 0.0; at += 1.0 / casts) {
            held += left * std::min(1.0 / casts, lasts - at);
            if (at + 1.0 / casts <= lasts + 1e-9) left = std::max(0.0, left - loss);
        }
        if (every > kFortifySeconds) left = 0.0;
    }
    return held / every;
}
}

// Fortitude (tlidb): each stack 5% less Hit Damage taken for 10 s, 3 stacks at most plus "+N Max Fortitude Stacks". The
// stacks add up to one reduction (owner, 2026-12-25: a single source, and its text has no "multiplies"). A Melee Skill
// (or a Projectile Skill, Impending Doom) gives one each use, so they are held at max when the main skill or another one
// ticked for Full DPS is one (owner, 2026-12-25) and is used, not triggered (owner, 2026-12-26). ASSUMED: a gain refreshes them all, and "Owns 1 additional stack" is on
// top of the max, both as for the Blessings. Config "fortitude stacks" sets the count.
void CalcContext::fortitude() {
    const TagMask used = (skillUsed(s) ? s.tags : TagMask{0}) | build.otherUsedTags;
    const bool source = std::ranges::any_of(db.mods(), [&](const Mod& m) {
        return m.stat == "FortitudeSource" && db.applies(m, ctx) &&
               (used & bit(m.group == "Melee" ? SkillTag::Melee : SkillTag::Projectile));
    });
    const double held = (source ? kBaseMaxFortitude + base("MaxFortitude") : 0.0) + base("AdditionalFortitude");
    const double stacks = std::max(0.0, cfg.varOr("fortitude stacks", held));
    cfg.vars.try_emplace("stack of fortitude", stacks);   // "+4% additional damage per 1 stack(s) of Fortitude"
    if (stacks <= 0.0) return;
    const double less = std::min(100.0, kFortitudePerStack * stacks);
    defenceMods.push_back(builtin("IncomingHitDamage", ModType::Additional, -less, "Fortitude"));
    r.breakdown.add("Defences", std::format("Fortitude: {:g} stacks, {:g}% less Hit Damage taken", stacks, less));
}

// Fortify (tlidb): "+5% Physique and +1% Max Elemental Resistance per stack for 8s. Stacks up to 10 times"; Physique is size
// only. Focused Slash (follower): 8 stacks for you on its Steep Strike, 3 gone whenever the follower casts a skill, any of
// its skills (owner, 2026-12-26). United Front adds +2%
// Attack and Cast Speed to each stack (owner, 2026-12-26), Atavistic Colossus keeps them. ASSUMED: gains
// and casts come evenly spaced; "cannot lose" also keeps them past 8 s, so at the most;
// Transmutation's 2 stacks are yours too. Config "fortify stacks" sets the count.
void CalcContext::fortify() {
    double gain = 0.0, every = 0.0, loss = 0.0, casts = 0.0;
    for (const Mod& m : db.mods()) {
        if (m.stat == "FortifyLoss" && db.applies(m, character)) {
            loss = std::max(loss, m.value);
            casts = std::max(casts, 1.0 / std::max(0.01, std::stod(m.group)));
        }
        if (m.stat != "FortifyGain" || !db.applies(m, character)) continue;
        const double seconds = std::max(0.1, std::stod(m.group));
        gain += m.value;   // one Steep Strike gives them all
        every = every > 0.0 ? std::min(every, seconds) : seconds;
    }
    double held = 0.0;
    if (gain > 0.0) held = flagSet("FortifyKept") ? kMaxFortify : fortifyHeld(gain, every, loss, casts);
    const double stacks = std::clamp(cfg.varOr("fortify stacks", held), 0.0, kMaxFortify);
    if (gain > 0.0) cfg.vars.try_emplace("fortify stacks", stacks);
    if (stacks <= 0.0) return;
    const double speed = base("FortifySpeed") * stacks;
    if (speed > 0.0)
        for (const char* stat : {"AttackSpeed", "CastSpeed"}) db.add(builtin(stat, ModType::Increased, speed, "Fortify"));
    for (const char* stat : {"MaxFireResistance", "MaxColdResistance", "MaxLightningResistance"})
        defenceMods.push_back(builtin(stat, ModType::Base, stacks, "Fortify"));
    r.breakdown.add("Buffs", std::format("Fortify: {:.3g} stacks, +{:.3g}% Attack and Cast Speed", stacks, speed));
}

// The defences again with the Blessings' and Fortitude's reductions, then the charge with the max Blessing stacks known
// ("for each stack of Max Focus Blessing"); laterDefences keeps the charge from here on.
void CalcContext::defenceStates() {
    fortitude();
    fortify();
    chargeKnown = true;
    // Defences that follow the Blessings: "+4% additional Armor per stack of Tenacity Blessing owned" and the like.
    static const std::set<std::string> kDefences = {"Armor", "Evasion", "FireResistance", "ColdResistance", "LightningResistance", "ErosionResistance",
                                                    "LifeRegainInterval", "TakenConversion", "MaxLife", "MaxEnergyShield", "IncomingDamage"};
    defenceStacks = tenacity > 0.0 && std::ranges::any_of(db.mods(), [&](const Mod& m) {
        auto stacks = [](const std::string& var) { return var == "tenacity blessing"; };
        return kDefences.contains(m.stat) && ((m.per && stacks(m.per->var)) || std::ranges::any_of(m.conditions, [&](const Condition& c) { return stacks(c.var); }));
    });
    defenceStacks = defenceStacks || std::ranges::any_of(db.mods(), [](const Mod& m) { 
        return m.per && ((m.stat == "TakenConversion" && m.per->var == "max focus blessing") || (m.stat == "ArmorNonPhysicalRate" && m.per->var == "sentries") ||
                         ((m.stat == "IncomingDamage" || m.stat == "TemporaryLife") && m.per->var == "enemies affected by warcry"));
    });
    if (defenceMods.empty() && !defenceStacks) shieldCharge();
    else laterDefences();   // Context.cpp
}

// Elixir of Immortality: 2 Temporary Mana for every 3 Mana restored too much in 4 s, up to its share of Max Mana. ASSUMED: Mana
// stays full while more comes back than your skills spend (the first pass's), and what is over is the excess; Regeneration counts
// as restored, as for its Temporary Life. What your hits and uses restore counts (owner, 2026-12-30: Spring Resurrection's lines, "on
// hit"), at the first pass's rates, and so does a Tonic that cannot be removed. Temporary Mana is part of
// current and Max Mana (owner, 2026-12-30; tlidb Life says so of Temporary Life), so what comes back or is spent as a share of
// either follows it, and it is worked out with itself.
double CalcContext::temporaryMana() {
    double held = 0.0;
    for (const Mod& m : db.mods()) {
        if (m.stat != "ExcessToTemporaryMana" || !db.applies(m, character)) continue;
        const auto spent = cfg.var("mana consumed per second");
        if (!spent || flagSet("MysticMercurySource")) return 0.0;
        Defences d = r.defences;
        firstPassRates(d, cfg);
        ManaRates back = manaRates(d, cfg.varOr("first pass mana restore uses", 0.0), cfg.varOr("first pass mana restore hits", 0.0));
        back.restorePct += db.sum(ModType::Base, {"TonicExcessMana"}, character);
        back.restoreFlat += db.sum(ModType::Base, {"TonicExcessManaFlat"}, character);
        const double baseMana = d.maxMana, baseUnsealed = d.unsealedMana;
        const double share = build.config.var("mana consumed recently") ? 0.0 : currentManaSpentPerSecond(cfg.varOr("casts per second", 0.0));
        auto excess = [&](double temporary) {
            d.maxMana = baseMana + temporary;
            d.unsealedMana = baseUnsealed + temporary;
            return back.regenFlat + back.restoreFlat + (back.regenPct + back.restorePct) / 100.0 * d.maxMana - *spent -
                   share * (temporary - cfg.varOr("first pass temporary mana", 0.0)) - d.manaLoss();
        };
        // Straight in the Mana held: held = gain x (alone + slope x held), at the most once each point brings more than itself.
        const double gain = kRecentlySeconds * m.value / 100.0, most = baseMana * std::stod(m.group) / 100.0;
        const double alone = excess(0.0), slope = gain * (excess(1.0) - alone);
        if (alone > 0.0) held += slope < 1.0 ? std::min(most, gain * alone / (1.0 - slope)) : most;
    }
    return held;
}

// Before the steps that read Max Mana (Mind Focus, "for every 75 Max Mana"); the Config's own Max Mana wins.
void CalcContext::holdTemporaryMana() {
    const double held = temporaryMana();
    if (held > 0.0) {
        defenceMods.push_back(builtin("TemporaryMana", ModType::Base, held, "Elixir of Immortality"));
        laterDefences();   // Context.cpp
    }
    if (held <= 0.0 && r.defences.temporaryLife <= 0.0) return;
    for (const auto& [var, value] : {std::pair{"max life", r.defences.maxLife}, {"max mana", r.defences.maxMana}, {"max energy shield", r.defences.maxEnergyShield}})
        if (!build.config.var(var)) cfg.vars[var] = value;
}

// Damage from the defences (owner, 2026-12-25): Witch's Cauldron's for its share of the time, and Elixir of Immortality's for the
// Temporary Life and Mana held. "Per X%" steps count fractions (owner, 2026-10-31).
void CalcContext::defenceDamage() {
    const Defences& d = r.defences;
    std::vector<Mod> added;   // db.add may move the mods the loop reads
    for (const Mod& m : db.mods()) {
        if ((m.stat != "FullShieldSpellDamage" && m.stat != "DamagePerTemporaryLife") || !db.applies(m, ctx)) continue;
        if (m.stat == "FullShieldSpellDamage" && d.shieldFullEvery > 0.0) {
            const double up = std::min(1.0, std::stod(m.group) / d.shieldFullEvery);
            added.push_back(builtin("Damage", ModType::Additional, m.value * up, m.source));
            added.back().requiredTags = bit(SkillTag::Spell);
            r.breakdown.add("Buffs", std::format("Energy Shield full every {:.2f} s, then gone: its buff is up {:.0f}% of the time", d.shieldFullEvery, up * 100.0));
        }
        if (m.stat == "DamagePerTemporaryLife" && d.temporaryLife + d.temporaryMana > 0.0 && d.maxLife > 0.0 && d.maxMana > 0.0) {
            const auto bar = m.group.find('|');
            const double steps = (d.temporaryLife / (d.maxLife - d.temporaryLife) + d.temporaryMana / (d.maxMana - d.temporaryMana)) * 100.0 / std::stod(m.group.substr(0, bar));
            added.push_back(builtin("Damage", ModType::Additional, std::min(std::stod(m.group.substr(bar + 1)), m.value * steps), m.source));
        }
    }
    db.add(added);
}

// The seconds between two starts of the Energy Shield Charge; 0: it never starts (full, with nothing to take it). It starts after
// each time a line takes it at full, and after each enemy hit (Config "seconds between enemy hits") that leaves it time to.
double CalcContext::shieldChargeStartsEvery() {
    const Defences& d = r.defences;
    if (d.maxEnergyShield <= 0.0 || d.shieldCharge.speed <= 0.0) return 0.0;
    double every = d.shieldFullEvery;
    constexpr double kDelay = 2.0;   // tlidb Shield, as HitSurvival.cpp plays it
    if (d.enemyHitEvery > 0.0 && (d.shieldCharge.startEvery > 0.0 || d.enemyHitEvery > kDelay * d.energyShieldChargeIntervalMultiplier))
        every = every > 0.0 ? std::min(every, d.enemyHitEvery) : d.enemyHitEvery;
    return every;
}

// Over-Shield Module: "-50% additional damage taken when casting Ingenuity Overload for 1s", for its share of the time.
void CalcContext::overShield() {
    const double casts = overloadsPerSecond;
    bool given = false;
    for (const Mod& m : db.mods())
        if (m.stat == "TakenAfterOverload" && db.applies(m, ctx) && casts > 0.0) {
            defenceMods.push_back(builtin("IncomingDamage", ModType::Additional, m.value * std::min(1.0, casts * std::stod(m.group)), "Over-Shield Module"));
            given = true;
        }
    if (given) laterDefences();   // Context.cpp
}

void CalcContext::shieldCharge() {
    setShieldCharge(r.defences, db, character);
    setRestores(r.defences, db, character);
    setLosses(r.defences, db, character);
    setAilmentAvoidance(r.defences, db, character);   // "when Focus Blessing reaches max stacks"
}

// The calculated skill's own Life costs (skillCosts: its cost turned into Life, "Consumes 5% of current Life on skill use" and "per
// second") and God's Fall's share of both pools, as losses. Minions' skills cost you nothing each time they act.
static void ownCosts(SkillDpsResult& r, TagMask tags) {
    using Loss = Defences::Loss;
    auto add = [&](Loss::Pool pool, Loss::Of of, double amount, const char* need, double interval) {
        if (amount > 0.0) r.defences.losses.push_back({pool, of, amount, need, interval, 0.0});
    };
    if (!(tags & bit(SkillTag::Minion))) {
        add(Loss::Pool::Life, Loss::Of::Flat, r.lifeCostPerCast, "Cast", 0.0);
        add(Loss::Pool::Life, Loss::Of::Current, r.lifeConsumedPerCast, "Cast", 0.0);
        for (const Loss::Pool pool : {Loss::Pool::Life, Loss::Pool::Shield}) add(pool, Loss::Of::Current, r.defences.currentPoolsLossOnCast, "Cast", 0.0);
    }
    add(Loss::Pool::Life, Loss::Of::Current, r.lifeConsumedPerSecond, "Time", 1.0);
}

// What starts the charge and brings restores, at the rates of the finished result. ASSUMED: the calculated skill's alone;
// with an enemy left Numbed, every hit Numbs it (as the Life swing's, SkillDps.cpp numbedRestore).
void chargeStartRates(SkillDpsResult& r, const BuildState& build) {
    const TagMask tags = build.main.tags;
    ownCosts(r, tags);
    for (const AilmentDps& a : r.ailments) {   // reflected onto you (Reflected.cpp), in ticks of 0.1 s as your own lines' (Defence.cpp addOwnDamage)
        if (a.onYou <= 0.0 || a.dps <= 0.0) continue;
        constexpr double kTick = 0.1;
        const Defences& d = r.defences;
        double lasts = (a.name == "ignite" ? d.fireEhp : a.name == "wilt" ? d.erosionEhp : d.physicalEhp).dotEhp;
        for (const auto& [name, ehp] : d.ailmentEhp)
            if (normalizeText(name) == a.name) lasts = ehp;
        if (lasts > 0.0) r.defences.losses.push_back({Defences::Loss::Pool::Damage, Defences::Loss::Of::Flat, a.dps * a.onYou * kTick * d.ehpPool / lasts, "Time", kTick, 0.0});
    }
    if (r.defences.shieldCharge.starts.empty() && r.defences.restores.empty() && r.defences.losses.empty()) return;
    const double hits = r.castsPerSecond * r.hitsPerCast;
    const double restored = r.defences.manaRestored(), lost = r.defences.manaLoss();   // those already in the Mana rows (Sheet.cpp)
    setFightRates(r.defences, [&](std::string_view need) {
        if (need == "Hit") return hits;
        if (need == "Cast") return r.castsPerSecond;
        if (need == "Use") return r.castsPerSecond * r.usedShare;
        if (need == "MinionAttack") return r.minionAttacksPerSecond;
        if (need == "Summon") return r.summonUsesPerSecond;
        if (need == "Whimsy") return r.whimsyExplosionsPerSecond;
        if (need == "Wilt") return std::ranges::find(r.enemyAilments, "Wilt") != r.enemyAilments.end() ? hits : 0.0;
        if (need == "Spell") return tags & bit(SkillTag::Spell) ? r.castsPerSecond : 0.0;
        if (need == "Crit") return tags & bit(SkillTag::Attack) ? hits * r.critChance : 0.0;
        if (need == "OwnTrauma") {   // Defence.cpp addOwnDamage: a tick every 0.1 s while up, 4 s from each Critical Strike
            constexpr double kTick = 0.1, kTraumaSeconds = 4.0;
            const double up = std::min(1.0, kTraumaSeconds * hits * r.critChance);
            return up >= 1.0 ? std::numeric_limits<double>::infinity() : up <= 0.0 ? 0.0 : 1.0 / (kTick / up - kTick);
        }
        if (need == "SentryCrit") return tags & bit(SkillTag::Sentry) ? hits * r.critChance : 0.0;
        if (need == "Bomb") return r.bombThrowsPerSecond;
        if (need == "Torment") {   // Spacetime Cutting's comes with every tick of Damage Over Time (as its stacks, Buffs.cpp)
            const EvalContext you{0, 0, &build.config, "", nullptr};
            return build.mods.flag("TormentSource", you) ? 1e9 : build.mods.flag("TormentOnReap", you) ? r.reapsPerSecond : 0.0;
        }
        if (need == "Reaping") return r.reapsPerSecond;
        if (need == "Defeat") return build.config.varOr("enemies defeated per second", 0.0);
        if (need == "SpellBurst") return r.spellBurstsPerSecond;
        if (need == "Tangle") return build.main.clockworkCore || build.main.spellTangle ? r.castsPerSecond : 0.0;
        if (need == "Numbed") return std::ranges::find(r.enemyAilments, "Numbed") != r.enemyAilments.end() ? hits : 0.0;
        return 0.0;   // what an enemy does to you
    });
    r.defences.manaRecovery += r.defences.manaRestored() - restored;
    r.defences.manaSpent += r.defences.manaLoss() - lost;
}

} // namespace tob::calc
