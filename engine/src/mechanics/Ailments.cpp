// Ailments and Deterioration: Ignite, Wilt, Trauma, Frostbite, Freeze, Numbed, Affliction.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <numeric>

namespace tob::calc {

constexpr double kMaxNumbedStacks = 10.0;   // tlidb's Numbed hover

// Frostbite Effect scales the Frostbite bonus (confirmed): its increases add up, "additional" ones (Gemma's First
// Flake of Strange Snow, -50%) multiply.
double CalcContext::frostbiteEffect(const EvalContext& c) {
    return (1.0 + db.sum(ModType::Increased, {"FrostbiteEffect"}, c) / 100.0) * db.more({"FrostbiteEffect"}, c);
}

// Elemental Fusion (owner): the main skill cannot inflict Ignite, Frostbite (so no Freeze) or Numbed. The same
// ailments from other sources still count: the follower's, or set in the Config.
// Hits land evenly, a gap apart, starting anywhere in the first gap.
double notPutBack(double hitsPerSecond, double chance, double every) {
    const double gaps = every * hitsPerSecond, whole = std::floor(gaps + 1e-9), part = std::max(0.0, gaps - whole);
    return std::pow(1.0 - chance, whole) * (1.0 - chance * part);
}

double putBackShare(double hitsPerSecond, double chance, double every) {
    if (hitsPerSecond <= 0.0 || chance <= 0.0 || every <= 0.0) return 0.0;
    const double gaps = every * hitsPerSecond, whole = std::floor(gaps + 1e-9), part = std::max(0.0, gaps - whole);
    const double left = std::pow(1.0 - chance, whole);   // still off after the whole gaps
    const double off = (1.0 - chance / 2.0) * (1.0 - left) / chance + left * (part - chance * part * part / 2.0);   // in gaps
    return std::clamp(1.0 - off / gaps, 0.0, 1.0);
}

void CalcContext::elementalAilments() {
    noElementalAilments = flagSet("CannotInflictElementalAilments");
    if (noElementalAilments)
        r.breakdown.add("Ailments", "The main skill cannot inflict Ignite, Frostbite or Numbed; only other sources apply them");
}

// Frostbite: the max rating is applied at once (confirmed); Frozen at 100 or more. Deepfreeze's "Frostbite Rating
// can exceed its upper limit, up to 200" raises the 120 cap (the highest one counts).
void CalcContext::frostbite() {
    double frostbiteCap = kFrostbiteRatingCap;
    for (const Mod& m : db.mods())
        if (m.stat == "FrostbiteRatingCap" && db.applies(m, ctx)) frostbiteCap = std::max(frostbiteCap, m.value);
    // The Config's own Frostbitten and Frozen switches stay as set, on or off.
    const bool frostbiteOff = cfg.flags.contains("frostbitten") && !cfg.flag("frostbitten");
    const bool frozenSet = cfg.flags.contains("frozen");
    if (flagSet("InflictFrostbite") && !noElementalAilments && !flagSet("CannotInflictFrostbite") && !frostbiteOff) {
        r.frostbiteRating = std::min(frostbiteCap, kBaseFrostbiteRating + base("FrostbiteRating"));
        cfg.flags["frostbitten"] = true;
        if (!frozenSet) cfg.flags["frozen"] = r.frostbiteRating >= kFrozenAt;
    }
    // Another active skill's Frostbite (Build.cpp): the same rating, from the build's Frostbite Rating lines that reach
    // this skill (ASSUMED: that skill's own Frostbite Rating lines are not counted).
    if (!cfg.flags.contains("frostbitten") && std::ranges::find(build.externalAilments, "Frostbite") != build.externalAilments.end()) {
        r.frostbiteRating = std::min(frostbiteCap, kBaseFrostbiteRating + base("FrostbiteRating"));
        cfg.flags["frostbitten"] = true;
        if (!frozenSet) cfg.flags["frozen"] = r.frostbiteRating >= kFrozenAt;
        r.breakdown.add("Ailments", std::format("Frostbite from another skill: rating {:g}", r.frostbiteRating));
    }
    // Frostbite switched on in the Config: the build's Frostbite Rating still counts (it was left at 0, Girth 2026-11-01).
    if (cfg.flag("frostbitten") && r.frostbiteRating <= 0.0)
        r.frostbiteRating = std::min(frostbiteCap, kBaseFrostbiteRating + base("FrostbiteRating"));
    // "When this skill hits an enemy with at least N Frostbite Rating" (Frost Spike); Config "frostbite rating" sets it.
    if (!cfg.var("frostbite rating")) cfg.vars["frostbite rating"] = r.frostbiteRating;
    // The Dummy's Debuff Timeline: the whole rating at the first hit (confirmed: the max rating is applied at once).
    if (cfg.flag("frostbitten") && r.frostbiteRating > 0.0)
        r.coldRamps.push_back({"", "Frostbite", r.frostbiteRating, std::max(frostbiteCap, r.frostbiteRating), 0.0, 1.0, true, "Enemy debuffs"});
}

// Ice Puppet's Ice Cage (owner): the prison lasts 6 s and its 10 s cooldown is fixed (Cooldown Recovery Speed does
// not shorten it); the debuff's 6 s is lengthened by the character's Skill Effect Duration. The prisons on the
// player and the Pactspirit add 2 stacks a second to a Frostbitten target, and each new stack refreshes them all,
// so they sit at the max while the prison is up and for the debuff's duration after: always up on the dummy when
// that covers the cooldown. ASSUMED: the prison lasts as long as the card's base debuff, and the first second's
// ramp is left out.
void CalcContext::iceCage() {
    // Added after the loop: db.add may move the mods the loop reads.
    std::vector<Mod> added;
    for (const Mod& m : db.mods()) {
        if (m.stat != "IceCage" || !db.applies(m, ctx)) continue;
        const double stacks = std::stod(m.group.substr(0, m.group.find('|')));
        const std::string rest = m.group.substr(m.group.find('|') + 1);
        const double prison = std::stod(rest.substr(0, rest.find('|')));
        const double cooldown = std::stod(rest.substr(rest.find('|') + 1));
        const double debuff = characterDuration(prison);
        const double uptime = cooldown > 0.0 ? std::min(1.0, (prison + debuff) / cooldown) : 1.0;
        Mod taken = builtin("DamageTaken", ModType::Additional, m.value * stacks * uptime, m.source);
        taken.damageTypes = bit(DamageType::Cold);
        added.push_back(taken);
        r.breakdown.add("Enemy damage taken",
                        std::format("Ice Cage: {:g} stacks of +{:g}% additional Cold Damage taken for {:.1f} s after the "
                                    "prison, every {:g} s, up {:.0f}% of the time",
                                    stacks, m.value, debuff, cooldown, uptime * 100.0));
    }
    db.add(added);
}

void CalcContext::ignite() {
    // The enemy is Ignited when the main skill can Ignite, another source Ignites it, or the Config says so. ASSUMED
    // (owner, 2026-10-29: Mia's "+2% Fire Penetration against Ignited enemies"): an Igniting build keeps it Ignited, so
    // every "against Ignited enemies" line counts, as True Flame below. A Config switch set off keeps it off. A chance
    // against enemies not Ignited yet is enough (Warlord, issue #72): it Ignites again as soon as the last one ends.
    if (!cfg.flags.contains("ignited") && !noElementalAilments && !flagSet("CannotInflictIgnite") && !hitsDealNothing() &&
        groupSum("AilmentChance", "ignite") + base("IgniteChanceNotIgnited") > 0.0 &&
        groupSum("AilmentBaseMin", "ignite") + groupSum("AilmentBaseMax", "ignite") + groupSum("AilmentFromFlatMin", "ignite") +
                groupSum("AilmentFromFlatMax", "ignite") > 0.0)
        cfg.flags["ignited"] = true;
    for (const std::string& a : build.externalAilments)
        if ((a == "ignite" || a == "Ignite") && !cfg.flags.contains("ignited")) cfg.flags["ignited"] = true;
    // Minions' damaging ailments: on the enemy while the build has minions and the ailment has both a minion chance and
    // base damage; any chance keeps it up on the dummy (owner, 2026-11-02).
    if (cfg.flag("has minions"))
        for (const char* ailment : {"ignite", "wilt", "trauma"})
            if (groupSum("MinionAilmentChance", ailment) > 0.0 && groupSum("MinionAilmentBase", ailment) > 0.0)
                minionAilments.push_back(ailment);
    if (std::ranges::find(minionAilments, "ignite") != minionAilments.end() && !cfg.flags.contains("ignited"))
        cfg.flags["ignited"] = true;
    // Scorch in place of Ignite (owner, 2026-11-03): it is Ignite for every purpose and also lowers the enemy's
    // resistances by 20%. ASSUMED: its Elemental and Erosion Resistance, counted as Penetration (as Elementalist's Dirge),
    // and on top of a Scorch curse.
    if (flagSet("ScorchIgnite") && cfg.flag("ignited")) {
        Mod m = builtin("Penetration", ModType::Base, kScorchResistanceCut, "Scorch (in place of Ignite)");
        m.damageTypes = kElementalMask | bit(DamageType::Erosion);
        m.group = kEnemyDebuffGroup;
        db.add(m);
        r.breakdown.add("Ailments", std::format("Scorch in place of Ignite: -{:g}% enemy resistances", kScorchResistanceCut));
        // Fire's Allure: 10% less Fire Resistance for each stack: the first pass's stacks of your Ignite, one when it is not yours.
        if (const double each = base("ScorchFireResistance"); each > 0.0) {
            const double stacks = std::max(1.0, cfg.varOr("ignite stacks", 1.0));
            Mod fire = builtin("Penetration", ModType::Base, each * stacks, "Fire's Allure");
            fire.damageTypes = bit(DamageType::Fire);
            fire.group = kEnemyDebuffGroup;
            db.add(std::move(fire));
            r.breakdown.add("Ailments", std::format("Fire's Allure: {:.3g} Scorch stacks, -{:.3g}% enemy Fire Resistance", stacks, each * stacks));
        }
    }
    // "for every +1% Ignite Chance above 100%": all of that ailment's chance past 100% (owner, 2026-11-01).
    for (const char* ailment : {"ignite", "wilt", "trauma"})
        cfg.vars[std::string(ailment) + " chance above 100"] = std::max(0.0, groupSum("AilmentChance", ailment) - 100.0);
    // Instant Smash: "for every +2% Critical Strike Damage" counts the main skill's Critical Strike Damage bonuses (the
    // Sheet's row past its 150% base; issue #11, it read 0). Every bonus counts, Spell-only ones too (owner, 2026-12-05).
    // ASSUMED: "additional" crit damage lines are left out.
    cfg.vars.try_emplace("critical strike damage", base("CritDamage"));
    r.igniteChance = hitsDealNothing() ? 0.0 : std::clamp(groupSum("AilmentChance", "ignite") / 100.0, 0.0, 1.0);
}

// Blazing Scorch: enemies the supported skill Ignites gain Ablaze, "+15% additional Fire Damage taken from the supported
// skill" (tlidb hover), scaled by Ablaze Effect. Its lines are scoped to that skill, so no other skill gains from it.
// ASSUMED: its Ignite's own damage is Fire Damage taken from it too; with any chance to Ignite it is up the whole fight.
void CalcContext::ablaze() {
    constexpr double kAblaze = 15.0;
    if (!cfg.flag("ignited") || hitsDealNothing() || (r.igniteChance <= 0.0 && base("IgniteChanceNotIgnited") <= 0.0)) return;
    Mod m = builtin("DamageTaken", ModType::Additional, kAblaze * db.more({"AblazeEffect"}, ctx), "Ablaze");
    m.damageTypes = bit(DamageType::Fire);
    const double value = m.value;
    db.add(std::move(m));
    debuffRow("Ablaze");
    r.breakdown.add("Enemy damage taken", std::format("Ablaze: +{:.4g}% additional Fire Damage taken from this skill", value));
}

// Crossbow: "+12% chance to deal double Trauma Damage": that ailment's damage x(1 + chance), its own roll, capped at
// double. "+12% additional Trauma Damage dealt by Critical Strikes": only the ailment inflicted by critical hits, so
// averaged over the crit chance (owner, 2026-12-04).
double CalcContext::ailmentRollFactor(const std::string& ailment, double hitCritChance) {
    const double doubled = std::clamp(groupSum("AilmentDoubleChance", ailment) / 100.0, 0.0, 1.0);
    const double fromCrits = groupSum("AilmentDamageOnCrit", ailment) / 100.0 * std::clamp(hitCritChance, 0.0, 1.0);
    return (1.0 + doubled) * (1.0 + fromCrits);
}

double CalcContext::groupSum(std::string_view stat, const std::string& group) {
    double total = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == stat && m.group == group && db.applies(m, ctx)) total += db.effectiveValue(m, ctx);
    return total;
}

void CalcContext::ailmentsOnEnemy() {
    ailments = std::set<std::string>(build.externalAilments.begin(), build.externalAilments.end());
    // Switched on in the Config, or given a count there: someone or something the build does not know of Numbs it.
    // Its stacks are looked up without a value for the Config tab, which shows the first one read: numbed() gives it the count held.
    ConfigReadLog::note("numbed stacks");
    const auto counted = cfg.vars.find("numbed stacks");
    const bool stacksSet = counted != cfg.vars.end() && counted->second > 0.0;
    if (cfg.flag("numbed") || stacksSet) ailments.insert("Numbed");
    // Numbed (tlidb) comes from Lightning hits: only when the main skill's damage is Lightning.
    // Chaotic Ending's crits Numb too, while the skill can crit (crit chance from the first pass, owner).
    ownHitNumbs = false;
    if (!noElementalAilments && !flagSet("CannotInflictNumbed") && (flagSet("InflictNumbedOnLightningHit") ||
                                 (flagSet("InflictNumbedOnCrit") && cfg.varOr("crit chance", 1.0) > 0.0))) {
        bool lightning = s.damageType == DamageType::Lightning;
        for (const Conversion& c : conversions) lightning = lightning || c.to == DamageType::Lightning;
        // Any Lightning in the hit Numbs: the weapon's, flat added or gained (a player's report, 2027-01-02: High Voltage on Ice
        // Shot with flat Elemental Damage). A skill that only deals Damage Over Time has no hit.
        const bool hits = (s.tags & bit(SkillTag::Attack)) || s.baseMax > 0.0 || !s.spellParts.empty() || s.dotPerSecond <= 0.0;
        if (hits && !(s.tags & bit(SkillTag::Summon))) lightning = lightning || (saints ? skillDeals(DamageType::Lightning) : hitsLightning);
        // Minions' hits are their own skills', of their summon's type (Thunder Magus: "Converts 100% ... to Lightning Damage").
        lightning = lightning || ((s.tags & bit(SkillTag::Summon)) && (s.tags & bit(SkillTag::Lightning)));
        if (lightning) ailments.insert("Numbed");
        ownHitNumbs = lightning;
    }
    skillNumbs = ailments.contains("Numbed");   // the main skill or another Full DPS skill (Build.cpp)
    dealsLightning = s.damageType == DamageType::Lightning ||
                     std::ranges::any_of(conversions, [](const Conversion& c) { return c.to == DamageType::Lightning; });
    // Other ways of Numbing put Numbed on the dummy by themselves (otherNumbStacks).
    if (base("NumbedOwnStacks") > 0.0 || std::ranges::any_of(db.mods(), [&](const Mod& m) {
            return (m.stat == "ShadowNumbChance" || m.stat == "NumbedPerFocus" ||
                    (m.stat == "NumbedPerInterval" && (dealsLightning || m.source.starts_with("Support: "))) ||
                    (m.stat == "NumbedFromAgility" && dealsLightning)) && db.applies(m, ctx);
        }))
        ailments.insert("Numbed");
    // Another Full DPS skill's own stacks (Thunder Spike's True Body and Thunder Spike: Numb) need no way of Numbing of this
    // skill's (owner, 2026-11-23).
    if (std::ranges::any_of(build.fullDpsNumbed, [](const auto& p) { return p.stacks > 0.0; })) ailments.insert("Numbed");
    // Erika's Feline Figure Numbs on its own but fires once a fight, unless Charging Equation retriggers it every 1 s
    // (off any Numb, its own too: owner, 2026-11-10). Then each firing puts a stack per Electrify stack, plus each
    // "Inflicts N additional stack(s) of Numbed" (Thunder Manipulator, slates, talents: owner), lasting 2 s (4 s with
    // Electroplated Motif): it holds (Electrify + additional) x duration stacks, on top of your skills'. ASSUMED: it
    // fires exactly on its 1 s cooldown.
    felineNumbStacks = 0.0;
    if (flagSet("FelineFigureNumbs") && flagSet("FelineCharging")) {
        ailments.insert("Numbed");
        // 2 s, lengthened by Numbed Duration, Ailment Duration and Skill Effect Duration added together (owner,
        // 2026-11-10); Electroplated Motif doubles it (ASSUMED: after them).
        const double lengthen = 1.0 + db.sum(ModType::Increased, {"NumbedDuration", "AilmentDuration", "SkillEffectDuration"}, ctx) / 100.0;
        const double seconds = 2.0 * std::max(0.0, lengthen) * (flagSet("FelineNumbedDuration") ? 2.0 : 1.0);
        const double perFiring = cfg.varOr("electrify stacks", 0.0) + std::max(0.0, base("NumbedExtraStacks"));
        felineNumbStacks = std::min(kMaxNumbedStacks, perFiring * seconds);
        r.breakdown.add("Ailments", std::format("Feline Figure with Charging Equation: {:g} Numbed stacks", felineNumbStacks));
    }
    // Switched off in the Config: not Numbed, whatever Numbs it, unless a count of stacks is set there too.
    if (cfg.flags.contains("numbed") && !cfg.flag("numbed") && !stacksSet) {
        ailments.erase("Numbed");
        skillNumbs = ownHitNumbs = false;
    }
}

// Each count a Numbed cycle holds, and its share of the time, most stacks first.
std::vector<std::pair<double, double>> numbedShares(const BuildState::NumbedCycle& c) {
    std::map<double, double, std::greater<>> share;
    for (std::size_t i = 0; i < c.steps.size(); ++i) {
        const double to = i + 1 < c.steps.size() ? c.steps[i + 1].first : c.seconds;
        share[c.steps[i].second] += (to - c.steps[i].first) / c.seconds;
    }
    return {share.begin(), share.end()};
}

namespace {
// Reaps a second of a "Reaps ... when inflicting X" line for an ailment that holds one instance (Trauma). A new
// instance replaces the current one only when it rolls higher, or once it has run out, so after each fresh one a few
// higher rolls follow quickly and then none until it runs out (owner's clips 2026-12-05: Trauma's timer resets in
// bursts, 14 resets in 30 s with a 4.96 s Trauma, as this gives). Every replacement is an inflict; the line's Recovery
// Time swallows those too close together. Only the rolls' order matters, so it is the same for any roll range. A
// fixed-seed run of 3000 Traumas: the same answer every time. Damage stays the average roll (the owner's runs).
double singleInstanceReapRate(double inflictsPerSecond, double duration, double recovery) {
    if (inflictsPerSecond <= 0.0 || duration <= 0.0) return 0.0;
    std::uint64_t state = 0x9E3779B97F4A7C15ull;
    auto uniform = [&] {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<double>(state >> 11) * 0x1.0p-53;
    };
    double t = 0.0, expiry = -1.0, best = 0.0, ready = 0.0;
    int traumas = 0, reaps = 0;
    while (traumas < 3000) {
        t += -std::log(1.0 - uniform()) / inflictsPerSecond;
        const double roll = uniform();
        const bool fresh = t >= expiry;
        if (!fresh && roll <= best) continue;
        traumas += fresh ? 1 : 0;
        best = roll;
        expiry = t + duration;
        if (t >= ready) {
            ++reaps;
            ready = t + recovery;
        }
    }
    return reaps / t;
}

// A fixed-seed xorshift for the Blur simulation below.
struct Xorshift {
    std::uint64_t state;
    double operator()() {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<double>(state >> 11) * 0x1.0p-53;
    }
};

// One reap source's timing over `horizon` s: a single-instance ailment's bursts (as singleInstanceReapRate) when
// `inflicts` > 0, else evenly every 1 / rate s from a random start.
struct ReapStream {
    double rate = 0.0, inflicts = 0.0, duration = 0.0, recovery = 0.0;
};
void reapTimes(const ReapStream& s, double horizon, Xorshift& rng, std::vector<double>& out) {
    if (s.inflicts > 0.0) {
        double t = 0.0, expiry = -1.0, best = 0.0, ready = 0.0;
        while (t < horizon) {
            t += -std::log(1.0 - rng()) / s.inflicts;
            const double roll = rng();
            const bool fresh = t >= expiry;
            if (!fresh && roll <= best) continue;
            best = roll;
            expiry = t + s.duration;
            if (t >= ready && t < horizon) {
                out.push_back(t);
                ready = t + s.recovery;
            }
        }
    } else if (s.rate > 0.0) {
        for (double t = rng() / s.rate; t < horizon; t += 1.0 / s.rate) out.push_back(t);
    }
}

// Blur gained on Reaping, run over the reaps' own timing (owner, 2026-12-05: reaps land with the Blur Rating of that
// moment). Each reap gains Blur at the chance, back to 100 if Blur is down or through Valerie's refresh
// (`refresh` > 0) once that interval has passed since the last, then deals its damage with it. ASSUMED (owner unsure,
// 2026-12-05): Blur before the damage; with the damage first the Fire Swordsman-only run read 0.78B, with Blur first
// 0.92B, against the owner's 0.94-1.15B. Blur loses `decay` a second and ends at 0;
// "Blur N s after losing Blur" (`regainAfter` >= 0) brings it back. A fixed seed: the same answer every time.
struct BlurOnReaps {
    double average = 0.0, atReaps = 0.0, cycle = 0.0;
};
BlurOnReaps blurOnReaps(const std::vector<ReapStream>& streams, double chance, double refresh, double decay, double regainAfter) {
    constexpr double kHorizon = 3000.0;
    Xorshift rng{0x2545F4914F6CDD1Dull};
    std::vector<double> reaps;
    for (const ReapStream& s : streams) reapTimes(s, kHorizon, rng, reaps);
    std::ranges::sort(reaps);
    BlurOnReaps out;
    if (reaps.empty() || decay <= 0.0) return out;
    const double lasts = kMaxBlurRating / decay;
    bool up = false;
    double since = 0.0, area = 0.0, atReaps = 0.0;   // since: the last gain or refresh
    int gains = 0;
    auto segment = [&](double from, double to) {   // the Rating's area from a gain at `from` until `to`
        const double t = std::min(to - from, lasts);
        area += kMaxBlurRating * t - decay * t * t / 2.0;
    };
    auto gain = [&](double t) {
        if (up) segment(since, t);
        up = true;
        since = t;
        ++gains;
    };
    for (const double t : reaps) {
        // Blur running out before this reap, and "Blur N s after losing Blur" bringing it back, maybe more than once.
        while (up && t >= since + lasts) {
            segment(since, since + lasts);
            up = false;
            if (regainAfter >= 0.0 && t >= since + lasts + regainAfter) {
                const double back = since + lasts + regainAfter;
                up = true;
                since = back;
                ++gains;
            }
        }
        if (rng() < chance && (!up || (refresh > 0.0 && t - since >= refresh))) gain(t);
        atReaps += up ? kMaxBlurRating - decay * (t - since) : 0.0;
    }
    if (up) segment(since, kHorizon);
    out.average = area / kHorizon;
    out.atReaps = atReaps / static_cast<double>(reaps.size());
    out.cycle = gains > 0 ? kHorizon / gains : 0.0;
    return out;
}

double averageNumbed(const BuildState::NumbedCycle& c) {
    double sum = 0.0;
    for (const auto& [stacks, share] : calc::numbedShares(c)) sum += stacks * share;
    return sum;
}

// The count held the longest; -1 without a cycle.
double mostHeldNumbed(const BuildState::NumbedCycle& c) {
    double count = -1.0, most = 0.0;
    for (const auto& [stacks, share] : numbedShares(c))
        if (share > most) {
            most = share;
            count = stacks;
        }
    return count;
}
} // namespace

// Numbed (tlidb): up to 10 stacks, each +5% additional Lightning Damage taken, all adding into one multiplier. On the
// dummy (owner, 2026-11-10; docs/review/numbed-questions.md): your skills' Numb is one stack, applied again as soon as
// it times out (the dummy never loses Life, so a hit never gives more), plus "Inflicts N additional stack(s) of
// Numbed"; every hit of every skill shares it. Other ways of Numbing (Feline Figure) add on top, up to 10. Config
// "numbed stacks" sets the count. Conductive and Assassin's Dirge change the per-stack value; Numbed Effect scales it
// (owner).
void CalcContext::numbed() {
    const double others = otherNumbStacks();
    countNumbInflicts();
    const double fromSkills = skillNumbs || (felineNumbStacks <= 0.0 && others <= 0.0 && build.fullDpsNumbed.empty())
                                  ? 1.0 + std::max(0.0, base("NumbedExtraStacks"))
                                  : 0.0;
    // Thundercloud: Alarmed Awakening eats a stack whenever the dummy has one (owner): one fewer held. ASSUMED: one less on
    // average (it eats one a second; the skills' stack is put back by the next hit).
    const double eaten = flagSet("ConsumesNumbed") ? 1.0 : 0.0;
    const auto configured = cfg.var("numbed stacks");
    const bool numbConfigured = configured.has_value();
    const double raw = fromSkills + felineNumbStacks + others - eaten;
    double stacks = std::clamp(configured.value_or(raw), 0.0, kMaxNumbedStacks);
    r.ownNumbCycle = numbCycle(ownHitNumbs && !s.name.empty() ? fromSkills : 0.0);
    // Gaps in a triggered skill's Numb: this pass holds the count held the longest, and SkillDps.cpp averages the DPS
    // over the others (numbedDips).
    if (!numbConfigured) r.numbedCycle = numbedOnDummy(raw, fromSkills);
    if (trueBodyHeld > 0.0 && !trueBodyOwn) r.ownNumbCycle = {};   // a line for every skill: not this skill's own stacks
    double ownMost = 0.0;   // this skill's own stacks at the cycle's most
    for (const auto& [from, held] : r.ownNumbCycle.steps) ownMost = std::max(ownMost, held);
    const double longest = mostHeldNumbed(r.numbedCycle);
    if (longest >= 0.0) stacks = longest;
    const double numbHitRate = cfg.varOr("hits per second", 0.0);
    cfg.vars["numbed stacks"] = stacks;   // before the effect: Charging Equation's +5% a stack reads it
    double perStack = 5.0;
    bool lightningOnly = true;
    if (const Mod* o = db.findOverride("NumbedBase", ctx)) {
        perStack = o->value;
        lightningOnly = o->group == "lightning";
    }
    // A skill's own Numbed Effect lines (Thunder Spike: Tremble's buff) raise only the stacks its own lines keep up
    // (owner, 2026-11-11); the rest raise every stack.
    auto ownLine = [&](const Mod& mod) { return !s.name.empty() && mod.skillScope == s.name; };
    double incAll = 0.0, incShared = 0.0;
    for (const auto& c : db.contributions(ModType::Increased, {"NumbedEffect"}, ctx)) {
        incAll += c.value;
        if (!ownLine(*c.mod)) incShared += c.value;
    }
    const double feline = felineCritNumbed(stacks);
    const double shared = perStack * (1.0 + incShared / 100.0) * db.more({"NumbedEffect"}, ctx, [&](const Mod& mod) { return !ownLine(mod); }) * feline;
    const double own = perStack * (1.0 + incAll / 100.0) * db.more({"NumbedEffect"}, ctx) * feline;
    // Config's count keeps the skills' own stacks as theirs (owner, 2026-11-21: Tremble still raises Thunder Spike's
    // own stacks when "numbed stacks" is set); the count is then the total held, the rest shared. A skill's own stacks
    // are all it applies: its hits' Numb (1 + additional stacks) and its own lines' (owner, 2026-11-22: Tremble raises
    // every stack Thunder Spike applies, True Body's with the additional stacks too, up to 10).
    const double ownHit = ownHitNumbs && !s.name.empty() ? std::min(fromSkills, stacks) : 0.0;
    const double ownHeld = std::min(ownMost > 0.0 ? ownMost : ownNumbStacks + ownHit, stacks);
    r.ownNumbStacks = ownMost > 0.0 ? std::min(ownMost, kMaxNumbedStacks) : ownHeld;
    r.ownNumbHitStacks = ownHit;
    r.ownNumbPerStack = own;
    r.ownNumbLightningOnly = lightningOnly;
    // The dummy holds up to 10 (or Config's count), strongest first (ASSUMED: the weakest stacks are the ones the cap
    // leaves out): this skill's and the other Full DPS skills' own stacks, each at its own strength, and the shared ones.
    struct Part { double stacks, each; std::string label; };
    std::vector<Part> parts = {{stacks - ownHeld, shared, "shared"}, {ownHeld, own, "this skill's own"}};
    // Another skill's hits' Numb is the same stack this skill's hits keep up: at its strength in place of the shared one,
    // not on top of it.
    double published = 0.0;
    for (const auto& p : build.fullDpsNumbed) {
        parts.push_back({p.stacks, p.perStack, p.skill + "'s own"});
        published += p.stacks - std::min(p.hitStacks, fromSkills);
    }
    std::ranges::stable_sort(parts, std::greater<>{}, &Part::each);
    const double cap = numbConfigured || longest >= 0.0 ? stacks : std::min(kMaxNumbedStacks, stacks + published);
    double held = 0.0, value = 0.0;
    std::string detail;
    for (const Part& p : parts) {
        const double taken = std::min(p.stacks, cap - held);
        if (taken <= 0.0) continue;
        held += taken;
        value += taken * p.each;
        detail += std::format("{}{:.3g} {} at +{:.3g}%", detail.empty() ? "" : ", ", taken, p.label, p.each);
    }
    Mod m = builtin("DamageTaken", ModType::Additional, value, "Numbed");
    if (lightningOnly) m.damageTypes = bit(DamageType::Lightning);
    db.add(m);
    cfg.vars["numbed stacks"] = held;
    ConfigReadLog::noteValue("numbed stacks", held);
    cfg.flags["numbed"] = true;
    // The Dummy's row: every stack the dummy holds, the other Full DPS skills' too (they were left out of it, so it read 0
    // with Thunder Spike's 10 counted in the damage). Cold Start (ruling 5): from none, a stack a hit. ASSUMED: each hit
    // that can Numb adds one stack; stacks from other skills are there from the first hit, as the damage has them.
    if (!numbConfigured)
        r.coldRamps.push_back({"numbed stacks", "Numbed", held, kMaxNumbedStacks, held > stacks + 1e-9 ? 0.0 : numbHitRate, 1.0,
                               true, "Enemy debuffs"});
    r.breakdown.add("Ailments", std::format("Numbed: {:.3g} stacks ({})", held, detail));
    if (longest >= 0.0) {
        std::string shares;
        for (const auto& [count, share] : numbedShares(r.numbedCycle))
            shares += std::format("{}{:.3g} stacks {:.0f}% of the time", shares.empty() ? "" : ", ", count, share * 100.0);
        r.breakdown.add("Ailments", std::format("Numbed over its {:.2f} s cycle: {}", r.numbedCycle.seconds, shares));
    }
}

// A triggered skill's Numb over time (owner, 2026-11-25: Legolas's Thunder Spike on a 0.8 s Rhythm drops to 5 stacks).
// Its uses come on a fixed beat, and only they Numb: True Body's groups on the first use at least its interval after the
// last, each with its own timer; the hits' Numb cannot be renewed until it runs out (owner, 2026-11-22), so it comes back
// on the first use after it. One cycle of the two, from a use both land on: the skill's own stacks, its other lines'
// (Thunder Spike: Numb) at their average. Empty without gaps (its stacks never change), and for a skill you use yourself.
// ASSUMED: a use on the very moment the Numb runs out renews it; uses you make yourself leave no gaps (the owner's fast
// skill's clip, 2026-11-22, shows none).
BuildState::NumbedCycle CalcContext::numbCycle(double hitStacks) {
    BuildState::NumbedCycle out;
    const double rate = build.config.varOr("triggered casts per second", 0.0);
    const double seconds = numbSeconds();
    const double body = trueBodyEach > 0.0 && trueBodyInterval > 0.0 ? trueBodyEach : 0.0;
    if (rate <= 0.0 || seconds <= 0.0 || (body <= 0.0 && hitStacks <= 0.0)) return out;
    const double period = 1.0 / rate;
    auto beats = [&](double gap) { return std::max(1L, std::lround(std::ceil(gap / period - 1e-6))); };
    const long bodyBeats = body > 0.0 ? beats(trueBodyInterval) : 1, hitBeats = hitStacks > 0.0 ? beats(seconds) : 1;
    const long cycleBeats = std::lcm(bodyBeats, hitBeats);
    if (cycleBeats > 1000) return out;
    const double cycle = static_cast<double>(cycleBeats) * period;
    std::set<double> times{0.0};
    auto edges = [&](double spacing) {   // where its groups come and go
        for (double t = 0.0; t < cycle - 1e-9; t += spacing) {
            times.insert(t);
            times.insert(std::fmod(t + seconds, cycle));
        }
    };
    const double bodyEvery = static_cast<double>(bodyBeats) * period, hitEvery = static_cast<double>(hitBeats) * period;
    if (body > 0.0) edges(bodyEvery);
    if (hitStacks > 0.0) edges(hitEvery);
    auto groups = [&](double t, double spacing) { return std::floor((seconds - std::fmod(t, spacing)) / spacing) + 1.0; };
    const double steady = std::max(0.0, ownNumbStacks - (trueBodyOwn ? trueBodyHeld : 0.0));
    for (auto it = times.begin(); it != times.end(); ++it) {
        const double to = std::next(it) == times.end() ? cycle : *std::next(it);
        if (to - *it < 1e-6) continue;
        const double middle = (*it + to) / 2.0;
        const double held = steady + (body > 0.0 ? body * std::max(0.0, groups(middle, bodyEvery)) : 0.0) +
                            (hitStacks > 0.0 && std::fmod(middle, hitEvery) < seconds ? hitStacks : 0.0);
        if (out.steps.empty() || std::abs(out.steps.back().second - held) > 1e-9) out.steps.emplace_back(*it, held);
    }
    if (out.steps.size() < 2) return {};
    out.seconds = cycle;
    return out;
}

// The Numbed stacks on the dummy over a triggered skill's cycle, its own or another Full DPS skill's: its stacks of the
// moment and everything else's average, up to 10. ASSUMED: this skill's hits do not fill the gaps in the other skill's
// hits' Numb (the same stack, at that skill's strength: numbed), as Legolas's clips show with Gale Slash; with several
// such skills only one's gaps are followed. Empty when the count never changes.
BuildState::NumbedCycle CalcContext::numbedOnDummy(double raw, double fromSkills) {
    BuildState::NumbedCycle out;
    const BuildState::NumbedCycle* cycle = r.ownNumbCycle.steps.empty() ? nullptr : &r.ownNumbCycle;
    double rest = raw;
    if (cycle) rest -= ownNumbStacks + (trueBodyOwn ? 0.0 : trueBodyHeld) + (ownHitNumbs && !s.name.empty() ? fromSkills : 0.0);
    for (const auto& p : build.fullDpsNumbed) {
        rest -= std::min(p.hitStacks, fromSkills);
        if (!cycle && !p.cycle.steps.empty()) cycle = &p.cycle;
        else rest += p.cycle.steps.empty() ? p.stacks : averageNumbed(p.cycle);
    }
    if (!cycle) return out;
    for (const auto& [from, own] : cycle->steps) {
        const double held = std::clamp(rest + own, 0.0, kMaxNumbedStacks);
        if (out.steps.empty() || std::abs(out.steps.back().second - held) > 1e-9) out.steps.emplace_back(from, held);
    }
    if (out.steps.size() < 2) return {};
    out.seconds = cycle->seconds;
    return out;
}

double CalcContext::numbSeconds() const {
    return 2.0 * std::max(0.0, 1.0 + db.sum(ModType::Increased, {"NumbedDuration", "AilmentDuration", "SkillEffectDuration"}, ctx) / 100.0);
}

// Other ways of Numbing (owner, 2026-11-10; docs/review/numbed-questions.md 8-18), each on top of the skills' stack.
// Also: the Assassin slate's K stacks every interval while 3 Agility Blessings are there to spend (at most the gain over
// the cost); Thundercloud: Thunderous Blow's 3 stacks on hit once a second; Voltaic Ripple: Jolt's 3 held (owner, until
// a dummy test); Thunder Focus: Tremor's K stacks for every N Focus consumed, on each Focus strike.
// Thunder Spike's True Body: trueBodyNumbStacks; Thunder Spike: Numb rolls its chance on each Shadow hit, so it holds Shadow
// hits a second x chance x stacks x duration; "Every N time(s) Lightning Damage is dealt, inflicts K stacks ... Interval:
// I s" (hits and Lightning damage over time) holds K x duration / I while you deal Lightning Damage. The duration: 2 s,
// lengthened by Numbed, Ailment and Skill Effect Duration added together. ASSUMED: the gear line's N Lightning
// instances always come within its interval; each Shadow hits once a use.
// Thunder Spike's True Body (owner's dummy clips, 2026-11-22: Rhythm every 0.5, 0.8 and 1 s): each application is its own
// stack group with its own timer, 1 stack and the "additional stacks" (owner, 2026-11-22). It comes only on a use, and at
// most once an interval, so it lands on the first use at least an interval after the last: every 1 s with uses every 0.5
// or 1 s, every 1.6 s with uses every 0.8 s (the clips held 2 groups, 2 and 1.25 on average). Held: duration / spacing.
// Before the second pass knows the uses a second, every interval.
double CalcContext::trueBodyNumbStacks(double stacks, double interval, double seconds) {
    const double each = std::max(0.0, stacks + std::max(0.0, base("NumbedExtraStacks")));
    trueBodyEach = each;
    trueBodyInterval = interval;
    double spacing = std::max(interval, 1e-3);
    if (const double rate = cfg.varOr("casts per second", 0.0); rate > 0.0) {
        const double period = 1.0 / rate;
        spacing = std::max(period, period * std::ceil(interval / period - 1e-6));
    }
    return trueBodyHeld = each * seconds / spacing;
}

// "For each time you inflict Numbed recently" (owner, 2026-12-29): the hits' Numb counts only when it is new, on the first hit after it
// runs out; the other ways of Numbing (Thunder Spike: Numb and True Body, special effects) refresh, so each of theirs counts
// (otherNumbStacks). ASSUMED: one time whatever its stacks. The next pass reads the rate (primeCounts, Counts.cpp).
void CalcContext::countNumbInflicts() {
    if (const double seconds = numbSeconds(); skillNumbs && seconds > 0.0) {
        double hits = cfg.varOr("hits per second", 0.0);
        if (!flagSet("InflictNumbedOnLightningHit") && flagSet("InflictNumbedOnCrit")) hits *= cfg.varOr("crit chance", 1.0);
        r.numbInflictsPerSecond += hits > 0.0 ? hits / std::ceil(seconds * hits - 1e-6) : 0.0;
    }
    if (felineNumbStacks > 0.0) r.numbInflictsPerSecond += 1.0;   // Charging Equation's firing
    for (const auto& p : build.fullDpsNumbed) r.numbInflictsPerSecond += p.inflictsPerSecond;
}

double CalcContext::otherNumbStacks() {
    const double seconds = numbSeconds();
    double out = 0.0;
    trueBodyOwn = false;
    ownNumbStacks = trueBodyEach = trueBodyInterval = trueBodyHeld = 0.0;
    r.numbInflictsPerSecond = r.ownNumbInflictsPerSecond = 0.0;
    for (const Mod& m : db.mods()) {
        if (!db.applies(m, ctx)) continue;
        const double before = out;
        double times = 0.0;   // inflicted a second, however many stacks each brings (countNumbInflicts)
        if (m.stat == "NumbedOwnStacks" && m.group.starts_with("true body|")) {
            trueBodyOwn = !s.name.empty() && m.skillScope == s.name;
            out += trueBodyNumbStacks(db.effectiveValue(m, ctx), std::stod(m.group.substr(10)), seconds);
            if (trueBodyEach > 0.0 && seconds > 0.0) times = trueBodyHeld / (trueBodyEach * seconds);
        } else if (m.stat == "NumbedOwnStacks") {
            out += std::max(0.0, db.effectiveValue(m, ctx));
            times = cfg.varOr("reaps per second", 0.0);   // Voltaic Ripple: Jolt, on Reaping
        } else if (m.stat == "ShadowNumbChance") {
            times = cfg.varOr("shadow hits per second", 0.0) * m.value / 100.0;
            out += times * std::stod(m.group) * seconds;
        } else if (m.stat == "NumbedPerInterval" && (dealsLightning || m.source.starts_with("Support: ")) && std::stod(m.group) > 0.0) {
            times = 1.0 / std::stod(m.group);
            out += m.value * seconds / std::stod(m.group);
        } else if (m.stat == "NumbedFromAgility" && dealsLightning && hasSource("Agility")) {
            // Every interval while 3 Agility Blessings are there to spend: at most the gain a second over the cost.
            const auto bar = m.group.find('|');
            const double cost = std::stod(m.group.substr(0, bar)), interval = std::stod(m.group.substr(bar + 1));
            const double fires = std::min(1.0 / interval, generation("Agility") / cost);
            out += m.value * seconds * fires;
            times = fires;
        } else if (m.stat == "NumbedPerFocus" && std::stod(m.group) > 0.0) {
            // On the hits that consume Focus: (Focus consumed / N) x K stacks each, at the strikes' rate.
            const double consumed = cfg.varOr("focus pts consumed", 0.0);
            const double strikes = cfg.varOr("triggered casts per second", 0.0);
            out += std::floor(consumed / std::stod(m.group)) * m.value * seconds * strikes;
            if (consumed >= std::stod(m.group)) times = strikes;
        }
        r.numbInflictsPerSecond += times;
        if (!s.name.empty() && m.skillScope == s.name) {   // this skill's own lines
            ownNumbStacks += out - before;
            r.ownNumbInflictsPerSecond += times;
        }
    }
    if (out > 0.0) r.breakdown.add("Ailments", std::format("Other ways of Numbing: {:.3g} stacks", out));
    return out;
}

// Erika's Charging Tail (owner, 2026-11-10): Feline Figure crits at its own chance (a Spell, Lightning skill: 5% base,
// your Spell crit lines); after a crit, the Numbed it inflicts for N s is X% more effective, its own stacks only. With
// Charging Equation it fires every 1 s, so a crit has landed in the last N s for 1 - (1 - c)^N of the time. Its share
// of the dummy's stacks: its own held stacks ((Electrify + additional) x duration) over all of them (with your skills'
// Numb on top, the cap cuts its own last: ASSUMED). ASSUMED: it fires exactly every 1 s.
// The factor on the Numbed value: 1 + X% x uptime x share.
double CalcContext::felineCritNumbed(double stacks) {
    if (stacks <= 0.0 || !flagSet("FelineCanCrit") || !flagSet("FelineCharging") || !flagSet("FelineFigureNumbs")) return 1.0;
    double bonus = 0.0, window = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "FelineCritNumbed" && db.applies(m, ctx)) {
            bonus = std::max(bonus, m.value);
            window = std::max(window, std::stod(m.group));
        }
    if (bonus <= 0.0) return 1.0;
    EvalContext feline = ctx;
    feline.skillTags = bit(SkillTag::Spell) | bit(SkillTag::Lightning);
    feline.skillName = "Feline Figure";
    const double rating = (kBaseSpellCritRating + db.sum(ModType::Base, {"CritRating"}, feline)) *
                          (1.0 + db.sum(ModType::Increased, {"CritRating"}, feline) / 100.0) * db.more({"CritRating"}, feline);
    const double crit = std::clamp(rating * constants::kCritChancePerRating, 0.0, constants::kMaxCritChance);
    const double uptime = 1.0 - std::pow(1.0 - crit, std::floor(window));
    const double own = std::min(stacks, felineNumbStacks);
    const double share = own / stacks;
    r.breakdown.add("Ailments", std::format("Charging Tail: Feline Figure crits {:.1f}%, its +{:g}% up {:.0f}% of the time on {:g} of {:g} stacks",
                                            crit * 100.0, bonus, uptime * 100.0, own, stacks));
    return 1.0 + bonus / 100.0 * uptime * share;
}

void CalcContext::ailmentTypeCounts() {
    if (cfg.flag("frostbitten")) ailments.insert("Frostbite");
    if (cfg.flag("frozen")) ailments.insert("Freeze");
    // The damaging ailments the main skill inflicts (a chance and base damage, as worked out below) are on the enemy
    // too: "for every type of Ailment the enemy has" (Dirty Tricks) counts them (tlidb Help: Trauma, Ignite, Frostbite,
    // Freeze, Wilt and Numbed are Ailments; Paralysis is Crowd Control).
    if (cfg.flag("ignited")) ailments.insert("Ignite");
    // Wilt and Trauma switched on in the Config; their stacks stay the build's.
    if (cfg.flag("wilted")) ailments.insert("Wilt");
    if (cfg.flag("traumatized")) ailments.insert("Trauma");
    for (const auto& [name, label] : {std::pair{"wilt", "Wilt"}, {"trauma", "Trauma"}})
        if (!hitsDealNothing() && groupSum("AilmentChance", name) > 0.0 &&
            groupSum("AilmentBaseMin", name) + groupSum("AilmentBaseMax", name) + groupSum("AilmentFromFlatMin", name) +
                    groupSum("AilmentFromFlatMax", name) > 0.0)
            ailments.insert(label);
    for (const std::string& a : minionAilments) ailments.insert(a);
    std::set<std::string> named;   // external sources write them lower case
    for (std::string a : ailments) {
        if (!a.empty()) a[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(a[0])));
        named.insert(a);
    }
    ailments = named;
    if (!ailments.empty()) {
        std::string list;
        for (const std::string& a : ailments) list += (list.empty() ? "" : ", ") + a;
        r.breakdown.add("Ailments", std::format("{} ailment types on the enemy: {}", ailments.size(), list));
    }
    // Flickering Shadow's bonus on Wilted enemies, which takes a stack a hit. ASSUMED: a Wilt from you, another skill or your
    // Minions' chance to inflict it comes back as fast; Sin of the Fallen's own (a stack for about one hit in ten) is left out.
    if (ailments.contains("Wilt")) cfg.flags.try_emplace("wilted", true);
    cfg.vars["ailment types"] = static_cast<double>(ailments.size());
    r.enemyAilments.assign(ailments.begin(), ailments.end());
    // The Config tab's switches show what is on the enemy: they are read before it is worked out (owner, 2026-12-30: "Enemy is
    // Numbed" showed Off with a Magus' High Voltage).
    for (const auto& [flag, ailment] : {std::pair{"numbed", "Numbed"}, {"ignited", "Ignite"}, {"wilted", "Wilt"}, {"traumatized", "Trauma"},
                                        {"frostbitten", "Frostbite"}, {"frozen", "Freeze"}})
        if (ailments.contains(ailment)) ConfigReadLog::noteFlag(flag, true);
    // Ailment Termination leaves Freeze out (owner's dummy runs, 2026-11-08; see ModParser canonicalVar).
    cfg.vars["ailment types without freeze"] = static_cast<double>(ailments.size() - ailments.count("Freeze"));
    // Elemental ailments: those of Fire, Cold and Lightning Damage (Trauma is physical, Wilt erosion).
    cfg.vars["elemental ailment types"] = static_cast<double>(
        std::count_if(ailments.begin(), ailments.end(), [](const std::string& a) {
            return a == "Ignite" || a == "Frostbite" || a == "Freeze" || a == "Numbed";
        }));
    cfg.flags["affected by ailments"] = !ailments.empty();
}

// --- Ailments: damage over time from Ignite, Wilt and Trauma ------------------------------------
// tlidb: base damage comes from "Adds X - Y Base <Ailment> Damage" and from a share of the added
// flat damage; it ignores the skill damage multiplier. Owner (confirmed): ailments cannot crit or
// deal Double Damage; resistance applies, armor does not; damage-taken debuffs of the matching
// type apply; chance above 100% does nothing; Ignite/Trauma refresh a single stack (by default)
// while Wilt stacks independently up to 30, limited by hit rate; Affliction sits at max.
// "+1 Ignite limit" lets Ignite hold more stacks, and "Inflicts 2 additional stack(s) of Ignite" applies more at
// once (owner); with a limit above 1 the stacks run independently, like Wilt's.
void CalcContext::ailmentDefs() {
    // Optional fight length (config "fight duration", seconds). Unset = steady state. When set, effects
    // that ramp up are averaged over the fight: something that grows linearly from 0 to full over `rampTime`
    // averages to this fraction of its full value.
    fight = cfg.varOr("fight duration", 0.0);

    // Burning Shot's explosion (tlidb): on hitting an Ignited enemy, True Damage equal to a share of the Ignite DPS
    // on it, once per cooldown per enemy. ASSUMED (needs a dummy test): nothing scales it but the explosion's own
    // "additional damage for the explosion" lines, like Reaping, and Cooldown Recovery Speed does not shorten it.
    auto findExplosion = [&]() -> std::optional<Mod> {
        if (flagSet("NoExplosion")) return std::nullopt;
        for (const Mod& m : db.mods())
            if (m.stat == "IgniteExplosion" && db.applies(m, ctx)) return m;
        return std::nullopt;
    };
    explosion = findExplosion();
    // "per stack of Wilt inflicted": each hit's chance and stacks, for the next pass (Counts.cpp).
    if (!flagSet("CannotInflictWilt"))
        r.wiltPerHit = hitsDealNothing() ? 0.0 : std::clamp(groupSum("AilmentChance", "wilt") / 100.0, 0.0, 1.0) * (1.0 + groupSum("AilmentExtraStacks", "wilt"));
}

double CalcContext::rampAverage(double rampTime) {
    if (fight <= 0.0 || rampTime <= 0.0) return 1.0;
    return fight >= rampTime ? 1.0 - rampTime / (2.0 * fight) : fight / (2.0 * rampTime);
}

// Burning Shot: Ignition's debuff after each explosion: up for its duration out of every cooldown.
void CalcContext::burningShot() {
    if (explosion) {
        const double cooldown = std::stod(explosion->group);
        std::vector<Mod> debuffs;
        for (const Mod& m : db.mods())
            if (m.stat == "ExplosionIgniteDamageTaken" && db.applies(m, ctx)) {
                const double uptime = cooldown > 0.0 ? std::min(1.0, std::stod(m.group) / cooldown) : 1.0;
                debuffs.push_back(builtin("IgniteDamage", ModType::Additional, db.effectiveValue(m, ctx) * uptime,
                                          std::format("{} (up {:.0f}%)", m.source, uptime * 100.0)));
            }
        for (Mod& d : debuffs) db.add(std::move(d));
    }
}

// Magmaskull (owner, 2026-10-28): "Affliction gains an additional effect: +29% additional Hit Fire Damage taken, up
// to +160%": a flat debuff while the enemy has Affliction, scaled by Affliction Effect, capped at +160%.
void CalcContext::afflictionEffect() {
    const double effect = (1.0 + db.sum(ModType::Increased, {"AfflictionEffect"}, ctx) / 100.0) *
                          db.more({"AfflictionEffect"}, ctx);
    std::vector<Mod> extra;
    for (const Mod& m : db.mods()) {
        EvalContext own = ctx;   // its damage type is checked where the debuff applies, not here
        if (m.damageTypes) own.damageTypes = m.damageTypes;
        if (m.stat == "AfflictionExtraTaken" && db.applies(m, own)) {
            Mod taken = builtin(m.group.starts_with("hit") ? "HitDamageTaken" : "DamageTaken", ModType::Additional,
                                std::min(std::stod(m.group.substr(m.group.find('|') + 1)), m.value * effect), m.source);
            taken.damageTypes = m.damageTypes;
            extra.push_back(taken);
        }
    }
    for (Mod& m : extra) db.add(std::move(m));
}

// Magmaskull (owner, 2026-11-05): "+12% additional Hit Fire Damage to enemies with Max Affliction". The dummy is at max
// unless Affliction per second is 0 or less; Config "affliction" sets its stacks. ASSUMED: over a timed fight it counts
// once Affliction has built up, for that share of the fight.
void CalcContext::maxAffliction() {
    const double rate = base("AfflictionPerSecond");
    double atMax = cfg.varOr("affliction", rate > 0.0 ? 100.0 : 0.0) >= 100.0 ? 1.0 : 0.0;
    double held = std::clamp(cfg.varOr("affliction", rate > 0.0 ? 100.0 : 0.0), 0.0, 100.0);
    if (atMax > 0.0 && fight > 0.0 && !cfg.var("affliction") && base("AfflictionInitial") < 100.0) {
        atMax = std::max(0.0, 1.0 - 100.0 / rate / fight);
        held *= rampAverage(100.0 / rate);
    }
    cfg.vars["affliction on the enemy"] = held;   // "for every 10 Affliction they have" (Black Hole)
    std::vector<Mod> extra;
    for (const Mod& m : db.mods()) {
        EvalContext own = ctx;   // its damage type is checked where the bonus applies, not here
        if (m.damageTypes) own.damageTypes = m.damageTypes;
        if (m.stat == "MaxAfflictionHitDamage" && atMax > 0.0 && db.applies(m, own)) {
            Mod hit = builtin("HitDamage", ModType::Additional, m.value * atMax, m.source);
            hit.damageTypes = m.damageTypes;
            extra.push_back(hit);
        }
        // Pain Amplification (owner, 2026-12-04): "+30% additional Damage Over Time against enemies with Max Affliction".
        if (m.stat == "MaxAfflictionDotDamage" && atMax > 0.0 && db.applies(m, own))
            extra.push_back(builtin("DotDamage", ModType::Additional, m.value * atMax, m.source));
        // Psychic (owner, 2026-12-05): "-8% All Resistance when the enemy has max Affliction" lowers the dummy's
        // Elemental and Erosion Resistance, as Scorch does.
        if (m.stat == "MaxAfflictionResistanceCut" && atMax > 0.0 && db.applies(m, own)) {
            Mod cut = builtin("Penetration", ModType::Base, m.value * atMax, m.source);
            cut.damageTypes = kElementalMask | bit(DamageType::Erosion);
            cut.group = kEnemyDebuffGroup;
            extra.push_back(cut);
        }
    }
    for (Mod& m : extra) db.add(std::move(m));
}

// The additional Damage Over Time a point of Affliction gives, in %: 1, or Escalating Affliction's "0.1% - +3% ... Refreshes every 1s
// and is affected by Lucky Damage bonuses": a new roll each second, so its average over the fight.
double CalcContext::afflictionPerPoint() {
    const Mod* m = db.findOverride("AfflictionPoint", ctx);
    if (!m) return 1.0;
    const double low = std::stod(m->group);
    return low + (m->value - low) * rollShare(ctx, false);
}

// True Flame (core talent, 2026-10-28): "When an enemy is Ignited, 65% of the additional bonus to Damage Over Time
// taken from Affliction is also applied to your Fire Hit Damage". Affliction's bonus is +1% per point (100 held)
// times Affliction Effect; 65% of it is a separate additional Fire Hit Damage multiplier (owner). The enemy is Ignited
// as set above.
void CalcContext::trueFlame() {
    if (const double share = base("AfflictionToFireHit"); share > 0.0) [&]() TOB_NOINLINE {
        double affliction = 0.0;
        if (base("AfflictionPerSecond") > 0 || cfg.var("affliction"))
            affliction = std::clamp(cfg.varOr("affliction", 100.0), 0.0, 100.0);
        if (fight > 0.0 && !cfg.var("affliction") && base("AfflictionPerSecond") > 0 && base("AfflictionInitial") < affliction)
            affliction *= rampAverage(affliction / base("AfflictionPerSecond"));
        const double bonus = affliction * afflictionPerPoint() * (1.0 + db.sum(ModType::Increased, {"AfflictionEffect"}, ctx) / 100.0) *
                             db.more({"AfflictionEffect"}, ctx);
        if (cfg.flag("ignited") && bonus > 0.0) {
            Mod m = builtin("HitDamage", ModType::Additional, share / 100.0 * bonus, "True Flame");
            m.damageTypes = bit(DamageType::Fire);
            db.add(m);
            r.breakdown.add("Additional damage", std::format("True Flame: {:g}% of Affliction's +{:.1f}% Damage Over Time "
                                                             "taken: +{:.1f}% additional Fire Hit Damage",
                                                             share, bonus, share / 100.0 * bonus));
        }
    }();
}

// shotgunShare: the average damage of a landing hit after the Shotgun falloff (in-game tooltip: it applies to ailment
// damage too). Only Wilt's independent stacks keep each hit's own value; Ignite and Trauma keep their strongest
// instance, the first full-damage one (owner).
constexpr double kBurningTerraSeconds = 3.0;   // Hammer of Ash: Quickfire

TOB_NOINLINE void CalcContext::addAilments(double hitsPerSec, double flatAddedAvg, double shotgunShare) {
    // Affliction: +1% additional damage over time taken per point, max 100, scaled by Affliction Effect.
    double affliction = 0.0;
    if (base("AfflictionPerSecond") > 0 || cfg.var("affliction"))
        affliction = std::clamp(cfg.varOr("affliction", 100.0), 0.0, 100.0);
    // Over a timed fight Affliction builds from 0 at its per-second rate, unless a value is set.
    // "Changes the initially inflicted Affliction to 100" (Magmaskull) starts it there.
    if (fight > 0.0 && !cfg.var("affliction") && base("AfflictionPerSecond") > 0 && base("AfflictionInitial") < affliction)
        affliction *= rampAverage(affliction / base("AfflictionPerSecond"));
    // Torturer's Touch (owner, 2026-11-06): each Reap takes Affliction away and "full Affliction" Reaps wait for it to build up
    // again, so a low Affliction per second loses both. ASSUMED: Reaps as often as the shortest Recovery Time allows (another
    // source's Reap in between does not delay the next), the Affliction rising evenly back to 100; Affliction's other lines keep
    // their value. A set "affliction" stays as set.
    const double reapRemoves = std::min(100.0, base("ReapRemovesAffliction"));
    const double afflictionRate = base("AfflictionPerSecond");
    double reapRefill = 0.0;
    if (reapRemoves > 0.0 && afflictionRate > 0.0 && !cfg.var("affliction") && !flagSet("CannotReap")) {
        const double speed = base("ReapingRecoveryFixed") > 0.0 ? base("ReapingRecoveryFixed") / 100.0
                                                                : (1.0 + db.sum(ModType::Increased, {"ReapingRecoverySpeed"}, ctx) / 100.0) *
                                                                      db.more({"ReapingRecoverySpeed"}, ctx);
        double recovery = std::numeric_limits<double>::infinity();
        for (const Mod& m : db.mods()) {
            if (m.stat != "ReapSource" || !db.applies(m, ctx)) continue;
            std::string rec = m.group.substr(m.group.find('|') + 1);
            rec.resize(std::min(rec.size(), rec.find('|')));
            if (rec.starts_with('=')) recovery = std::min(recovery, std::stod(rec.substr(1)));   // a fixed interval
            else if (!rec.empty()) recovery = std::min(recovery, std::stod(rec) / speed);
        }
        if (std::isfinite(recovery)) {
            reapRefill = reapRemoves / afflictionRate;
            const double cycle = std::max(recovery, reapRefill);
            const double mean = 100.0 - reapRemoves / 2.0 * reapRefill / cycle;
            affliction *= mean / 100.0;
            r.breakdown.add("Damage over time", std::format("Reaping removes {:g}% Affliction: {:.2f} s to build up again, {:.1f} on average",
                                                            reapRemoves, reapRefill, mean));
        }
    }
    const double perAffliction = afflictionPerPoint() / 100.0 * (1.0 + db.sum(ModType::Increased, {"AfflictionEffect"}, ctx) / 100.0) *
                                 db.more({"AfflictionEffect"}, ctx);
    const double afflictionFactor = 1.0 + affliction * perAffliction;
    // A "full Affliction" Reap that waits for it lands with all 100 (the card's own condition), not the average the damage
    // over time runs at. ASSUMED: it deals its damage before it takes the Affliction away.
    const double fullAffliction = reapRefill > 0.0 ? (1.0 + 100.0 * perAffliction) / afflictionFactor : 1.0;
    // Main stats and the levels above 20 scale ailments like hits (owner, 2026-10-23; to be measured at level 25+). The card's
    // effectiveness of added damage and its growth up to level 20 do not: Berserking Blade's Ignite was the same on the dummy at
    // levels 1 and 16 (owner's clips, 2027-01-02).
    const double mainStatSum = mainStatPoints(s.mainStats);
    const double skillFactor =
        skillLevelDamage(s) * (1.0 + mainStatPerPoint * mainStatSum / 100.0);

    std::map<std::string, double> inflictRate;   // ailment -> applications a second, for "Reaps ... when inflicting X"
    std::map<std::string, double> singleInstance;   // one-instance ailment -> its duration
    for (const AilmentDef& a : kAilments) {
        if (hitsDealNothing()) break;
        if ((noElementalAilments || flagSet("CannotInflictIgnite")) && std::string_view(a.name) == "ignite") continue;
        if (flagSet("CannotInflictWilt") && std::string_view(a.name) == "wilt") continue;
        if (flagSet("CannotInflictTrauma") && std::string_view(a.name) == "trauma") continue;
        const double ailmentBaseAvg = (groupSum("AilmentBaseMin", a.name) + groupSum("AilmentBaseMax", a.name)) / 2.0 * db.more({"AilmentBaseMore"}, ctx) +
                               flatAddedAvg * (groupSum("AilmentFromFlatMin", a.name) +
                                               groupSum("AilmentFromFlatMax", a.name)) / 200.0;   // average of the A%-B% range (confirmed)
        const bool isIgnite = std::string_view(a.name) == "ignite";
        double chance = std::clamp(groupSum("AilmentChance", a.name) / 100.0, 0.0, 1.0);
        const double freshChance = isIgnite ? std::clamp(chance + base("IgniteChanceNotIgnited") / 100.0, 0.0, 1.0) : chance;
        if (ailmentBaseAvg <= 0.0 || freshChance <= 0.0) continue;

        // Ailment Duration, plus that ailment's own ("+50% Ignite Duration", owner); additional ones multiply.
        double durationInc = 1.0, durationMore = 1.0;
        for (const Mod& m : db.mods()) {
            if (m.stat != "AilmentDuration" || (!m.group.empty() && m.group != a.name) || !db.applies(m, ctx)) continue;
            if (m.type == ModType::Additional) durationMore *= 1.0 + db.effectiveValue(m, ctx) / 100.0;
            else durationInc += db.effectiveValue(m, ctx) / 100.0;
        }
        durationInc *= durationMore * db.more({"EnemyDotDuration"}, ctx);   // a Netherrealm map's Rare monsters
        // Hammer of Ash: Quickfire: the Embers' explosions (the uses with a Demolisher Charge) leave a burning Terra for 3 s
        // (owner, 2026-12-23), on which Ignite takes effect faster (tlidb's Chinese card). ASSUMED: its damage comes that much
        // quicker over that much less time, and one Terra counts.
        double quicker = 1.0;
        if (const double faster = base("IgniteSpeedOnTerra"); faster > 0.0 && std::string_view(a.name) == "ignite" && chargedUseEvery > 0.0) {
            quicker += faster / 100.0 * std::min(1.0, kBurningTerraSeconds / chargedUseEvery);
            durationInc /= quicker;
        }
        const double maxStacks = a.maxStacks + groupSum("AilmentLimit", a.name);
        const double perApplication = 1.0 + groupSum("AilmentExtraStacks", a.name);
        // A higher chance while the enemy is not Ignited: one Ignite for each duration and the wait for the hit that brings
        // the next, or as many as the plain chance gives when that is more.
        double anew = 0.0;   // of the time Ignited by those alone
        if (freshChance > chance && hitsPerSec > 0.0) {
            const double lasts = a.duration * durationInc, wait = 1.0 / (hitsPerSec * freshChance);
            anew = lasts / (lasts + wait);
            chance = std::max(chance, wait / (lasts + wait) * freshChance);
        }
        const double applied = hitsPerSec * chance * perApplication * a.duration * durationInc;
        inflictRate[a.name] = hitsPerSec * chance;
        if (std::string_view(a.name) == "ignite") r.igniteInflictsPerSecond = hitsPerSec * chance;
        // One instance at a time (Trauma): only a higher roll or a fresh one after it runs out is inflicted
        // (singleInstanceReapRate).
        if (maxStacks <= 1.0) singleInstance[a.name] = a.duration * durationInc;
        double stacks = std::min(maxStacks, applied);
        // "+150% additional Wilt Duration if enemies' Wilt stacks are less than 30" (owner, 2026-11-03: a longer Wilt
        // holds more stacks): the longer duration builds the stacks up to that count and no further.
        if (std::string_view(a.name) == "wilt") {
            double below = 1.0, threshold = 0.0;
            for (const Mod& m : db.mods())
                if (m.stat == "WiltDurationBelow" && db.applies(m, ctx)) {
                    below *= 1.0 + db.effectiveValue(m, ctx) / 100.0;
                    threshold = std::max(threshold, std::stod(m.group));
                }
            if (below > 1.0 && applied < threshold) stacks = std::min({maxStacks, threshold, applied * below});
        }
        // Independent stacks build up linearly until steady: one duration, or sooner at the cap.
        if (maxStacks > 1.0 && applied > 0.0)
            stacks *= rampAverage(a.duration * durationInc * std::min(1.0, maxStacks / applied));
        stacks = std::max(stacks, anew * std::min(maxStacks, perApplication));
        // Burning Shot: Through Fire's trail Ignites every 0.06 s: Ignite stays at its cap on the dummy (owner, 2026-12-31). ASSUMED:
        // its Ignites are not counted for "when inflicting Ignite" lines, which keep the hits' own.
        const double trail = isIgnite ? base("IgniteTrail") : 0.0;
        if (trail > 0.0) stacks = maxStacks;
        // Taken off by each shockwave of Origin Tartarus: Safeguard Ring, its stacks build up again from none (owner, 2027-01-02).
        if (const double every = build.ailmentsClearedEvery; every > 0.0 && std::string_view(a.name) != "trauma") {
            const double full = trail > 0.0 ? trail * maxStacks : a.duration * durationInc * std::min(1.0, maxStacks / std::max(applied, 1e-9));
            if (maxStacks <= 1.0 && trail <= 0.0) stacks = std::min(stacks, putBackShare(hitsPerSec, freshChance, every));
            else stacks *= full <= every ? 1.0 - full / (2.0 * every) : every / (2.0 * full);
        }
        // For "for each stack of Ignite an enemy has" and "for each stack of Ignite additionally inflicted".
        cfg.vars[std::string(a.name) + " stacks"] = stacks;
        cfg.vars["additional " + std::string(a.name) + " stacks"] = perApplication - 1.0;

        EvalContext dotCtx = ctx;
        dotCtx.damageTypes = bit(a.type);
        // Spell damage mods (increased and additional) do not apply to ailments (confirmed by testing). The skill's other
        // tags stay: Sing with the Tide's "-20% additional Channeled Skill Damage" reaches them (owner, 2026-12-05).
        dotCtx.skillTags &= ~bit(SkillTag::Spell);
        // Hit-only mods ("HitDamage") are left out; generic, type, DoT, ailment and per-ailment mods apply.
        // Warlock: "For every +2% Ignite, Wilt, and Trauma Chance, +1% Ignite, Wilt, and Trauma Damage respectively"
        // (owner, 2026-12-04): all the chance, past 100% too, in fractional steps. Value = damage % per chance %.
        // "Area Damage" lines (not "Ailment Damage dealt by Area Skills") miss ailments (owner, 2026-12-05; ModParser.cpp).
        cfg.flags["ailment damage"] = true;
        const double ailmentIncreased = db.sum(ModType::Increased, {"Damage", "DotDamage", "AilmentDamage", a.damageStat}, dotCtx) +
                                        base("AilmentDamagePerChance") * groupSum("AilmentChance", a.name);
        const double more = db.more({"Damage", "DotDamage", "AilmentDamage", a.damageStat}, dotCtx);
        cfg.flags.erase("ailment damage");
        const double enemyTakes = db.more({"DamageTaken", "DotDamageTaken"}, dotCtx) * afflictionFactor *
                                  (a.type != DamageType::Physical ? 1.0 - enemyRes(db, dotCtx) / 100.0 : 1.0);
        double v = ailmentBaseAvg * stacks * skillFactor * bonusFactor(ailmentIncreased) * more * db.more({"DamageTaken", "DotDamageTaken"}, dotCtx) *
                   afflictionFactor * (std::string_view(a.name) == "wilt" ? shotgunShare : 1.0) * ailmentRollFactor(a.name, r.critChance) * quicker;
        if (a.type != DamageType::Physical)
            v *= 1.0 - (enemyRes(db, dotCtx)) / 100.0;
        double toSteady = maxStacks > 1.0 && applied > 0.0 ? a.duration * durationInc * std::min(1.0, maxStacks / applied) : 0.0;
        if (trail > 0.0) toSteady = std::min(toSteady, trail * maxStacks);
        r.ailments.push_back({a.name, v, stacks, ailmentBaseAvg, toSteady});
        r.ailments.back().oneStack = ailmentBaseAvg * skillFactor * bonusFactor(ailmentIncreased) * more;
        if (flagSet("AilmentsReflected") && enemyTakes > 0.0 && !keptOff(a.name)) r.ailments.back().onYou = 1.0 / enemyTakes;
        r.breakdown.add("Ailments", std::format("{}: base {:.4g}/s, {:.2f} stacks, +{:.0f}% inc, x{:.3f} additional, "
                                                "affliction x{:.2f} -> {:.4g} DPS",
                                                a.name, ailmentBaseAvg, stacks, ailmentIncreased, more, afflictionFactor, v));
        r.dps += v;
    }

    // --- The skill's own damage over time ---------------------------------------------------------
    // "Deals 981 Spell Erosion Damage every second" (owner, 2026-10-27): one instance, refreshed while the skill
    // keeps it up, so constant on the dummy (Wilting Beam, Path of Flames, Mind Control's one link). Scaled like a
    // hit by skill level, main stats and generic, type, Spell and tag bonuses, plus Damage Over Time ones; not by
    // Hit-only or Ailment-only ones. No crit, Double Damage or armor (tlidb); Affliction and resistance apply.
    if (s.dotPerSecond > 0.0) {
        EvalContext dotCtx = ctx;
        dotCtx.damageTypes = bit(s.damageType);
        const double dotIncreased = db.sum(ModType::Increased, {"Damage", "DotDamage"}, dotCtx);
        // "SkillDotDamage": the skill's own damage over time only, not its ailments' (Shadow Swamp's move bonus).
        const double more = db.more({"Damage", "DotDamage", "SkillDotDamage"}, dotCtx);
        double v = s.dotPerSecond * skillFactor * bonusFactor(dotIncreased) * more * db.more({"DamageTaken", "DotDamageTaken"}, dotCtx) *
                   afflictionFactor;
        // Voltaic Ripple rolls 50%-150%: 100% on average, 116.7% Lucky (the better of two rolls, owner). Turmoil: 30%-300%
        // instead (owner, 2026-12-08: 165% on average, 210% Lucky).
        if (s.dotRandomRoll || base("DotRollMax") > 0.0) {
            const double lo = base("DotRollMax") > 0.0 ? base("DotRollMin") / 100.0 : 0.5;
            const double hi = base("DotRollMax") > 0.0 ? base("DotRollMax") / 100.0 : 1.5;
            v *= lo + (hi - lo) * rollShare(ctx);
        }
        // Damage over time that lasts a while after each cast (Melting Strike's 1 s): up that share of the time.
        // A Black Hole lasts by Skill Effect Duration. ASSUMED: two at once deal no more than one.
        if (s.dotDuration > 0.0) {
            const double longer = s.is("Black Hole") ? (1.0 + db.sum(ModType::Increased, {"SkillEffectDuration"}, ctx) / 100.0) * db.more({"SkillEffectDuration"}, ctx)
                                                     : db.more({"EnemyDotDuration"}, ctx);
            v *= std::min(1.0, r.castsPerSecond * s.dotDuration * longer);
        }
        // Flame Focus: Blast: a Critical Strike's damage over time is additionally increased by 40% of Critical Strike Damage.
        // ASSUMED: all of it (150% base gives +60%), each strike's crit for its own second.
        if (const double share = base("SkillDotFromCrit") / 100.0; share > 0.0) {
            const double boost = 1.0 + r.critChance * share * r.critMultiplier;
            v *= boost;
            r.breakdown.add("Damage over time", std::format("Blast: {:.0f}% crits at +{:.0f}%: x{:.3f}", r.critChance * 100.0, share * r.critMultiplier * 100.0, boost));
        }
        // Voltaic Ripple: Afterwave (owner, 2026-12-08): a cast consuming N+ Terra Charges makes a second ring, whose
        // Voltage is a stack of its own with its own duration. It overlaps the first only as far as the ring's movement
        // lets it: the owner's clips (2026-12-08_2244 plain, _2254 Afterwave) read ~1.1x with the card's -34%, so the
        // second stack is worth ~70% of a Voltage; Config "afterwave second voltage share" sets it. ASSUMED: by the
        // average charges consumed a cast.
        if (const double ringAt = base("SecondRingAtCharges");
            ringAt > 0.0 && cfg.varOr("terra charges consumed", 0.0) >= ringAt - 1e-9) {
            const double share = std::clamp(cfg.varOr("afterwave second voltage share", 0.7), 0.0, 1.0);
            v *= 1.0 + share;
            r.breakdown.add("Damage over time", std::format("Afterwave: a second ring at {:g}+ Terra Charges, its Voltage "
                                                            "worth {:.0f}% of one: x{:.2f}", ringAt, share * 100.0, 1.0 + share));
        }
        if (s.damageType != DamageType::Physical)
            v *= 1.0 - (enemyRes(db, dotCtx)) / 100.0;
        // Frostbite: "+1% additional Cold Damage taken" a point (tlidb hover), damage over time too (a player's report, 2027-01-02).
        if (s.damageType == DamageType::Cold && r.frostbiteRating > 0.0) {
            const double frost = 1.0 + r.frostbiteRating / 100.0 * frostbiteEffect(dotCtx);
            v *= frost;
            r.breakdown.add("Damage over time", std::format("Frostbite ({:.0f} rating): x{:.3f}", r.frostbiteRating, frost));
        }
        r.ailments.push_back({s.name, v, 1.0, s.dotPerSecond});
        r.breakdown.add("Damage over time", std::format("{}: {:.4g}/s, +{:.0f}% inc, x{:.3f} additional, affliction "
                                                        "x{:.2f} -> {:.4g} DPS",
                                                        s.name, s.dotPerSecond, dotIncreased, more, afflictionFactor, v));
        r.dps += v;
    }

    // --- Burning Shot's explosion ----------------------------------------------------------------
    if (explosion && hitsPerSec > 0.0) {
        double igniteDps = 0.0;
        for (const AilmentDps& a : r.ailments)
            if (a.name == "ignite") igniteDps = a.dps;
        const double cooldown = std::stod(explosion->group);
        const double rate = cooldown > 0.0 ? std::min(hitsPerSec, 1.0 / cooldown) : hitsPerSec;
        const double more = db.more({"ExplosionDamage"}, ctx);
        const double v = explosion->value / 100.0 * igniteDps * more * rate;
        if (v > 0.0) {
            r.explosionDps += v;
            r.dps += v;
            r.breakdown.add("Explosion", std::format("{:.0f}% of {:.4g} Ignite DPS, x{:.3f} additional, {:.3f} explosions/s "
                                                     "-> {:.4g} DPS", explosion->value, igniteDps, more, rate, v));
        }
    }

    // --- Reaping: True Damage equal to N seconds of the DoT currently on the target -------------
    // Confirmed: uses the DoT's final DPS (after resistance, Affliction and every multiplier); only
    // Reaping Duration (seconds reaped) and Reaping Recovery Speed (cooldown) scale it; each source
    // has its own cooldown per target.
    double dotDps = 0.0;
    for (const AilmentDps& a : r.ailments) dotDps += a.dps;
    if (dotDps <= 0.0 || flagSet("CannotReap")) return;
    // Reaping Duration: the generic lines lengthen every reap, "+16% Trauma Reaping Duration" only the Trauma part
    // of it (owner); "+10% additional Reaping Duration for each type of Damaging Ailment the enemy has" counts the
    // ailments with damage on the target.
    int ailmentTypes = 0;
    for (const AilmentDps& a : r.ailments)
        if (a.dps > 0.0 && (a.name == "ignite" || a.name == "wilt" || a.name == "trauma")) ++ailmentTypes;
    const double perTypeMore = 1.0 + base("ReapingDurationPerAilmentType") / 100.0 * ailmentTypes;
    auto durationScale = [&](const std::string& dot) {
        double inc = 1.0, more = perTypeMore;
        for (const Mod& m : db.mods()) {
            if (m.stat != "ReapingDuration" || (!m.group.empty() && m.group != dot) || !db.applies(m, ctx)) continue;
            if (m.type == ModType::Additional) more *= 1.0 + db.effectiveValue(m, ctx) / 100.0;
            else inc += db.effectiveValue(m, ctx) / 100.0;
        }
        return inc * more;
    };
    // Recovery Times are not snapped to frames (owner, 2026-12-05: ruled out; the Selena 2 Test base run, 11.2 frames,
    // matched within 1% unsnapped, where 12 frames would read ~5% low).
    // "Reaping Recovery Speed is fixed at 375% of the default value" replaces every Recovery Speed bonus.
    const double recoveryScale = base("ReapingRecoveryFixed") > 0.0
                                     ? base("ReapingRecoveryFixed") / 100.0
                                     : (1.0 + db.sum(ModType::Increased, {"ReapingRecoverySpeed"}, ctx) / 100.0) *
                                           db.more({"ReapingRecoverySpeed"}, ctx);
    // Each source's reaps a second, then what it deals: the rates come first, since "for each recent Reaping" and "for
    // each Reap dealt" lengthen every reap by how many there were.
    std::vector<std::pair<const Mod*, double>> sources;   // source, reaps a second
    std::vector<ReapStream> streams;                       // their timing, for Blur gained on Reaping
    // "When Reaping, +10% chance to Reap 2 times" (Sage's Ingredient): 1.1 reaps each time on average; Elixir Skill
    // Effect scales the chance (owner, 2026-12-25). ASSUMED: the chances
    // of two Elixirs add up, the second reap is as big as the first and counts as a recent one, and gains no Blur of its own.
    const double reapsEach = 1.0 + std::clamp(base("ReapTwiceChance") / 100.0, 0.0, 1.0);
    if (reapsEach > 1.0) r.breakdown.add("Reaping", std::format("{:.1f}% chance to Reap 2 times", (reapsEach - 1.0) * 100.0));
    for (const Mod& m : db.mods()) {
        if (m.stat != "ReapSource" || !db.applies(m, ctx)) continue;
        const std::string trigger = m.group.substr(0, m.group.find('|'));
        std::string rec = m.group.substr(m.group.find('|') + 1);
        rec.resize(std::min(rec.size(), rec.find('|')));
        // How often the trigger happens on its own (per target).
        double triggerRate = 0.0;
        // A source without a stated recovery time reaps every time it triggers (owner). "=2": a fixed interval that
        // Reaping Recovery Speed does not shorten (Twisted Spacetime's reap, owner 2026-12-06).
        const bool fixedInterval = rec.starts_with('=');
        const double cooldownRate = rec.empty()     ? std::numeric_limits<double>::infinity()
                                    : fixedInterval ? 1.0 / std::stod(rec.substr(1))
                                                    : recoveryScale / std::stod(rec);
        double burstRate = -1.0;   // set when a one-instance ailment triggers it: already within the Recovery Time
        ReapStream burst;
        if (trigger == "hit") triggerRate = hitsPerSec;
        // "when inflicting Ignite": each hit that inflicts it; "an Ailment": any damaging one (ASSUMED: Frostbite,
        // Numbed and the like are left out, and the most frequent one stands for all).
        else if (trigger.starts_with("inflict:")) {
            const std::string what = trigger.substr(8);
            for (const auto& [name, rate] : inflictRate) {
                if (what != "any" && what != name) continue;
                if (const auto one = singleInstance.find(name); one != singleInstance.end()) {
                    const double reaps = singleInstanceReapRate(rate, one->second, 1.0 / cooldownRate);
                    if (reaps > burstRate) burst = {reaps, rate, one->second, 1.0 / cooldownRate};
                    burstRate = std::max(burstRate, reaps);
                } else {
                    triggerRate = std::max(triggerRate, rate);
                }
            }
        }
        else if (trigger == "dot") triggerRate = std::numeric_limits<double>::infinity();   // DoT ticks continuously
        else if (trigger == "affliction")
            triggerRate = reapRefill > 0.0 ? 1.0 / reapRefill : affliction >= 100.0 ? std::numeric_limits<double>::infinity() : 0.0;
        else if (trigger == "terracast") triggerRate = terraCastRate;
        // Beam reaps happen once per channel cycle: at max channeled stacks the stacks reset (confirmed), so
        // the rate is how fast cast speed rebuilds them, capped by any stated cooldown (owner: Wilting Beam).
        // Once per cycle of max - Min rounds at cast speed; Config var "beam reaps per second" overrides it.
        else if (trigger == "channel")
            triggerRate = cfg.var("beam reaps per second")
                              .value_or(spendsChannel ? r.castsPerSecond / channelRounds : 0.0);
        const double rate = std::max(std::min(triggerRate, cooldownRate), burstRate);
        if (!std::isfinite(rate) || rate <= 0.0) continue;
        sources.emplace_back(&m, rate * reapsEach);
        streams.push_back(rate == burstRate ? burst : ReapStream{rate});
    }
    constexpr double kScorchingPulseReap = 1.25;   // seconds, its card
    Mod pulse;
    if (const double rate = reapPulse(sources); rate > 0.0) {
        pulse = builtin("ReapSource", ModType::Base, kScorchingPulseReap, "Scorching Pulse");
        sources.emplace_back(&pulse, rate * reapsEach);
    }
    // Reaps of the last 4 s, from every source (issue #11: Fire Swordsman's "+4% Reaping Duration for each recent
    // Reaping" and "+7% Reaping Duration for each Reap dealt" read none before). ASSUMED: "each Reap dealt" counts the
    // same 4 s; the lines' caps (4 stacks) are reached at any rate past one reap a second either way.
    double reapsPerSecond = 0.0;
    for (const auto& src : sources) reapsPerSecond += src.second;
    r.reapsPerSecond = reapsPerSecond;
    r.reapMomentsPerSecond = reapsPerSecond / reapsEach;
    if (cfg.flag("blur from reaps")) {   // set by blur() (Buffs.cpp); SkillDps.cpp runs the passes that use it
        const BlurOnReaps b = blurOnReaps(streams, cfg.varOr("blur gain chance", 0.0), cfg.varOr("blur refresh interval", 0.0),
                                          cfg.varOr("blur decay", kBlurDecayPerSecond), cfg.varOr("blur regain after", -1.0));
        r.blurReapAverage = b.average;
        r.blurAtReaps = b.atReaps;
        r.blurReapCycle = b.cycle;
    }
    // Path of Flames' own damage over time counts twice in each Reap while you stay on the enemy, though it deals its damage once
    // (owner's clips, 2027-01-02: 57 of 58 Reaps on top of the dummy read 821, two of its 411; about half in wide circles; Frost
    // Terra never). Why is not known. Config "path of flames reaped twice".
    const bool twice = s.is("Path of Flames") && s.dotPerSecond > 0.0 && cfg.flag("path of flames reaped twice");
    if (twice) r.breakdown.add("Reaping", "Path of Flames: each Reap counts its damage over time twice");
    cfg.vars.try_emplace("recent reaping", reapsPerSecond * kRecentlySeconds);
    cfg.vars.try_emplace("reap dealt", reapsPerSecond * kRecentlySeconds);
    for (const auto& [mp, rate] : sources) {
        const Mod& m = *mp;
        const std::string trigger = m.group.substr(0, m.group.find('|'));
        // "Only Reaps Trauma Damage" (Cutthroat): a third field names the one ailment reaped.
        std::string only;
        if (const auto rest = m.group.substr(m.group.find('|') + 1); rest.find('|') != std::string::npos)
            only = rest.substr(rest.find('|') + 1);
        // The DoT reaped, each part lengthened by its own Reaping Duration (the skill's own DoT by the generic one).
        double reaped = 0.0;
        for (const AilmentDps& a : r.ailments)
            if (only.empty() || a.name == only)   // "reaped dot <name>": its DPS at the Blur reaps land with (SkillDps.cpp)
                reaped += cfg.varOr("reaped dot " + a.name, a.dps) * durationScale(a.name) * (twice && a.name == s.name ? 2.0 : 1.0);
        if (trigger == "affliction") reaped *= fullAffliction;
        const double v = m.value * reaped * rate;
        r.reapingDps += v;
        r.dps += v;
        r.breakdown.add("Reaping", std::format("{}: {:.2f} s of {:.4g} DoT/s (after Reaping Duration), {:.3f} reaps/s "
                                               "-> {:.4g} DPS",
                                               m.source.empty() ? trigger : m.source, m.value, reaped, rate, v));
    }
    followerReaps(dotDps);
}

// The Nether King's "20% chance to trigger Lv. 1 Scorching Pulse when Reaping. Interval: 2 s": the pulse Reaps 1.25 s of Damage
// Over Time (its card, at every level). Its Reaps a second: it waits its own 5 s cooldown (shortened by Cooldown Recovery Speed)
// or the interval, whichever is longer, then for a Reap of yours that rolls it. A Flame Core in reach pulses it again 1 s later
// (Speed.cpp). ASSUMED: its own Reaps do not roll it; a Lv. 1 pulse's hit (15-27) is not counted.
double CalcContext::reapPulse(const std::vector<std::pair<const Mod*, double>>& sources) {
    constexpr double kPulseCooldown = 5.0;
    double reaps = 0.0, best = 0.0;
    for (const auto& source : sources) reaps += source.second;
    if (reaps <= 0.0) return 0.0;
    for (const Mod& m : db.mods()) {
        if (m.stat != "PulseOnReap" || !db.applies(m, ctx)) continue;
        const double recovery = (1.0 + db.sum(ModType::Increased, {"CooldownRecoverySpeed"}, ctx) / 100.0) * db.more({"CooldownRecoverySpeed"}, ctx);
        const double wait = std::max(recovery > 0.0 ? kPulseCooldown / recovery : kPulseCooldown, std::stod(m.group));
        const double chance = std::min(1.0, m.value / 100.0);
        if (chance > 0.0) best = std::max(best, 1.0 / (wait + 1.0 / (reaps * chance)));
    }
    if (best <= 0.0) return 0.0;
    const bool core = cfg.flags.try_emplace("flame core nearby", std::ranges::find(build.slotNames, "Flame Core") != build.slotNames.end()).first->second;
    r.breakdown.add("Reaping", core ? std::format("Scorching Pulse on Reaping: once every {:.2f} s, twice with a Flame Core in reach", 1.0 / best)
                                    : std::format("Scorching Pulse on Reaping: once every {:.2f} s", 1.0 / best));
    return core ? best * 2.0 : best;
}

// A follower's Reaping Agony (owner, 2026-12-05, issue #11): "Reaps 0.1s of Damage Over Time when dealing Damage Over Time.
// The effect has a 1s Recovery Time against the same target", one per follower skill, each on its own Recovery Time. Its
// skills keep dealing Damage Over Time, so each reaps once a Recovery Time. ASSUMED: it reaps the DoT on the dummy (the
// player's ailments), and the player's Reaping Duration and Recovery Speed (the follower's are its own) do not reach it.
void CalcContext::followerReaps(double dotDps) {
    for (const Mod& m : db.mods()) {
        if (m.stat != "FollowerReapSource" || !db.applies(m, ctx)) continue;
        const double recovery = m.group.empty() ? 0.0 : std::stod(m.group);
        if (recovery <= 0.0) continue;
        const double v = m.value * dotDps / recovery;
        r.reapingDps += v;
        r.dps += v;
        r.breakdown.add("Reaping", std::format("{} (follower): {:.2f} s of {:.4g} DoT/s, {:.3f} reaps/s -> {:.4g} DPS",
                                               m.source, m.value, dotDps, 1.0 / recovery, v));
    }
}

// --- Deterioration: True Damage equal to 60% of each hit's erosion damage, 1 s later -----------
// Confirmed: base chance 0%; uses the hit's erosion damage after mitigation and all multipliers;
// only Deterioration-specific mods scale it; each stack (up to 99) is independent.
TOB_NOINLINE void CalcContext::addDeterioration(double erosionHitDps, double hitRate, const FinisherDeterioration& finisher) {
    const double chance = std::clamp(base("DeteriorationChance") / 100.0, 0.0, 1.0);
    if (erosionHitDps <= 0.0 || (chance <= 0.0 && finisher.extraStacks <= 0.0)) return;
    // Ruinous Star: "Skills not enhanced by Obliterate cannot inflict Deterioration". This pass is blended by the share of
    // casts enhanced, so the stacks on the enemy come from that share of the hits.
    if (flagSet("DeteriorationNeedsObliterate") && !cfg.flag("enhanced by obliterate")) return;
    const double enhanced = cfg.varOr("obliterate share", 1.0);
    // "For every stack of Wilt inflicted recently" (Evanescence): the Wilt stacks of the last 4 s, from the hits'
    // Wilt chance and extra stacks (owner).
    const double wiltChance = std::clamp(groupSum("AilmentChance", "wilt") / 100.0, 0.0, 1.0);
    const double wiltStacks = 1.0 + groupSum("AilmentExtraStacks", "wilt");
    if (!cfg.var("wilt stacks recently")) {
        cfg.vars["wilt stacks recently"] = hitRate * wiltChance * wiltStacks * kRecentlySeconds;
        // The Dummy rolls them (owner, 2026-11-10): each hit's chance, the stacks of the last 4 s.
        if (wiltChance > 0.0 && wiltChance < 1.0 && hitRate > 0.0)
            addChanceState({"wilt stacks recently", "Wilt inflicted recently", "Enemy debuffs", "",
                            *cfg.var("wilt stacks recently"), 0.0, hitRate, wiltChance, wiltStacks, kRecentlySeconds, 0.0, false, "hit"});
    }
    const double stacksPerHit = chance * (1.0 + base("DeteriorationExtraStacks"));
    // A Combo Finisher's own stacks and Deterioration Damage (Crescent Slash: Rising): by its share of the hits for the
    // stacks on the enemy, by its share of the damage for what they pay out.
    const double stacksAHit = stacksPerHit + finisher.hitShare * finisher.extraStacks;
    const double paidStacks = stacksPerHit * (1.0 + finisher.damageShare * (finisher.damageScale - 1.0)) +
                              finisher.damageShare * finisher.extraStacks * finisher.damageScale;
    r.deteriorationStacksPerSecond = hitRate * stacksAHit;
    // "Additional" Deterioration Duration lines add into one multiplier (owner's Rosa2 clips, 2026-12-05: Ruinous Star's
    // 16% and the tree's 5% read 74-75 frames, with a +28% ring 90-91, i.e. 1 + 0.16 + 0.05 + 0.28 = 1.49 s, not
    // 1.16 x 1.05 x 1.28 = 1.56 s).
    const double duration = 1.0 * (1.0 + db.sum(ModType::Increased, {"DeteriorationDuration"}, ctx) / 100.0) *
                            std::max(0.0, 1.0 + db.sum(ModType::Additional, {"DeteriorationDuration"}, ctx) / 100.0);
    const double active = hitRate * stacksAHit * duration * enhanced;
    // Ruinous Star (owner, 2026-11-05): instead of paying out at the end, a stack deals its 60% once per tick while it lasts,
    // each tick's increment adding: 1, 1.3, 1.6, 1.9 and 2.2 times at +30%. 1 s is 3 ticks; Duration lines reach the rest.
    // It keeps ticking until it expires; the increment grows 5 times, then holds (owner, 2026-12-05: +45%, +90%, +135%,
    // +180%, +225%, +225% ... at 45%), so ticks of x1, 1.45, 1.9, 2.35, 2.8, 3.25, 3.25 ...
    double ticks = 1.0;
    int tickCount = 0;
    for (const Mod& m : db.mods())
        if (m.stat == "DeteriorationTicks" && db.applies(m, ctx)) {
            const auto bar = m.group.find('|');
            const int count = static_cast<int>(std::floor(duration / std::stod(m.group.substr(0, bar)) + 1e-9));
            const int growing = std::stoi(m.group.substr(bar + 1));
            ticks = 0.0;
            tickCount = count;
            for (int k = 0; k < count; ++k) ticks += 1.0 + m.value / 100.0 * std::min(k, growing);
        }
    const double capFactor = active > 99.0 ? 99.0 / active : 1.0;   // stacks beyond 99 are not applied
    // "+10% additional Deterioration Damage taken per stack of Deterioration the enemy has": the stacks on it.
    if (!cfg.var("deterioration stacks")) {
        cfg.vars["deterioration stacks"] = std::min(active, 99.0);
        // The Dummy rolls them (owner, 2026-11-10): each hit's chance for its stacks, each lasting the duration, at most 99.
        // The damage they pay out stays averaged; the count reaches lines "per stack of Deterioration".
        if (hitRate * enhanced > 0.0)
            addChanceState({"deterioration stacks", "Deterioration", "Enemy debuffs", "", std::min(active, 99.0), 99.0,
                            hitRate, chance * enhanced, 1.0 + base("DeteriorationExtraStacks"), duration, 0.0, false, "hit"});
    }
    const double scale = (1.0 + db.sum(ModType::Increased, {"DeteriorationDamage"}, ctx) / 100.0) *
                         db.more({"DeteriorationDamage"}, ctx);
    // Each stack pays out when it expires, so a timed fight loses its first `duration` seconds.
    const double delayFactor = fight > 0.0 ? std::max(0.0, fight - duration) / fight : 1.0;
    r.deteriorationDps = erosionHitDps * paidStacks * capFactor * 0.6 * scale * delayFactor * ticks;
    r.dps += r.deteriorationDps;
    r.breakdown.add("Deterioration", std::format("{:.4g} erosion hit DPS x {:.3f} stacks/hit x 60% x {:.3f} = {:.4g} DPS ({:.1f} active stacks)",
                                                 erosionHitDps, paidStacks * capFactor, scale, r.deteriorationDps,
                                                 std::min(active, 99.0)));
    r.breakdown.add("Deterioration", std::format("each stack lasts {:.3f} s, {:.0f}% chance and {:.3g} stacks a hit, {:.3g} hits a second{}",
                                                 duration, chance * 100.0, stacksAHit, hitRate,
                                                 tickCount > 0 ? std::format(", {} ticks worth x{:.3g}", tickCount, ticks) : std::string()));
}

} // namespace tob::calc
