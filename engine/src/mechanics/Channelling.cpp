// Channelled skills: stacks, Barrage waves, channelled spells.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"
#include "tob/Dummy.h"

#include <numeric>

namespace tob::calc {

namespace {
constexpr double kImmolateRounds = 3.0;   // Scorching Beam: Immolate, "1 explosion for every 3 channeled stack(s)"
constexpr double kBarrageWaveStacks = 5.0;   // Inexhaustible Barrage: its card's 5 stacks are the most that add waves (owner)
}

// Channelling (tlidb manual, owner): channelled without a break on the dummy; one cast (at the skill's cast or attack
// speed) is one round, +1 stack. Skills that keep their stacks sit at max. Skills that spend them at max (Beams, and
// Whirlwind: owner) start again from the first round's 1 + Min stacks, so they hold (first + max) / 2 on average and reach max once
// every max - Min rounds. Config var "channeled stacks" sets the current stacks.
void CalcContext::channelling() {
    channelled = s.tags & bit(SkillTag::Channeled);
    // Path of Flames' card has no "Channels up to" line; its base is 5 (owner), taken for any such card.
    const double baseMaxChannel = base("BaseMaxChanneledStacks") > 0.0 ? base("BaseMaxChanneledStacks") : 5.0;
    maxChannel = channelled ? baseMaxChannel + base("MaxChanneledStacks") : 0.0;
    // Min is capped at Max - 1; the rest is excess (owner: +5 Min with Max 5 is 1 excess), read by "excess stack" lines.
    // Charged Pummel: Connected: the Max bonus is the Min bonus too, and the skill takes no other.
    const double rawMinChannel = channelled ? std::max(0.0, base(flagSet("MaxChannelBonusToMin") ? "MaxChanneledStacks" : "MinChanneledStacks")) : 0.0;
    const double minChannel = std::min(rawMinChannel, std::max(0.0, maxChannel - 1.0));
    cfg.vars["excess min channeled stacks"] = rawMinChannel - minChannel;
    // Immolate (owner, 2026-12-05): a Beam that keeps its stacks at max, like any kept-stack skill.
    // Marked Rain of Arrows: Rainfall (owner, 2026-12-07): "at max channeled stacks, it loses all channeled stacks" and
    // casts the skill around you.
    spendsChannel = channelled && ((s.tags & bit(SkillTag::Beam)) || s.is("Whirlwind") || flagSet("RainfallRelease")) &&
                    !flagSet("ChannelHeldAtMax");
    channelRounds = std::max(1.0, maxChannel - minChannel);   // rounds per cycle, when spent at max
    // The at-max part comes once a trip to max; with Immolate (owner's test, 2026-12-05) the stacks stay at max and it
    // still comes every 3 rounds (the card's "1 explosion for every 3 channeled stacks").
    atMaxPartRounds = spendsChannel ? channelRounds : channelled && flagSet("ChannelHeldAtMax") ? kImmolateRounds : 0.0;
    // Barrage waves (owner, 2026-11-01): Inexhaustible Barrage drops 1 wave plus one per channeled stack on release, and
    // "+1 to Barrage Skill Total Waves" at its chance; "damage increase per wave" by the Barrage rule (barrageWaveBonus).
    if (channelled && s.is("Inexhaustible Barrage")) {
        // Stacks past the card's 5 add no waves (owner, 2026-12-08).
        barrageWaveBonus(1.0 + std::min(kBarrageWaveStacks, cfg.varOr("channeled stacks", maxChannel)));
        r.breakdown.add("DPS", std::format("{:.3g} Barrage waves per release", barrageWaves));
    }
    // Fallen Star (owner, 2026-11-01): each wave of Comets is a fresh wave, so the per-wave increase does not build up;
    // the Comets' hits take the card's 80% of it as increased Hit Damage, a flat bonus on every wave (owner: the card).
    if (s.terra.barrageWaveToHit > 0.0) {
        const double perWave = flagSet("NoBarrageWaveBonus") ? 0.0 : db.sum(ModType::Increased, {"BarrageWaveDamage"}, ctx);
        if (perWave != 0.0) {
            db.add(builtin("HitDamage", ModType::Increased, s.terra.barrageWaveToHit * perWave, "Damage increase per wave on Comets"));
            r.breakdown.add("DPS", std::format("Comets: +{:g}% Hit Damage ({:g}% of +{:g}% damage increase per wave)",
                                               s.terra.barrageWaveToHit * perWave, s.terra.barrageWaveToHit * 100.0, perWave));
        }
    }
    cfg.vars["additional max channeled stacks"] = channelled ? base("MaxChanneledStacks") : 0.0;
    cfg.vars["seconds channeling"] = channelled ? std::numeric_limits<double>::max() / 4.0 : 0.0;
    if (!cfg.var("channeled stacks")) {
        const double first = std::min(maxChannel, 1.0 + minChannel);
        cfg.vars["channeled stacks"] = spendsChannel ? (first + maxChannel) / 2.0 : maxChannel;
    }
    // Mind Control's card: 3 maximum links and one more a channeled stack; one of them on the dummy.
    constexpr double kMindControlLinks = 3.0;
    if (s.is("Mind Control")) cfg.vars.try_emplace("links under the maximum", kMindControlLinks + *cfg.var("channeled stacks") - 1.0);
    if (channelled)
        r.breakdown.add("Channelling", std::format("Max {:g}, Min {:g} channeled stacks; {}, {:.2f} on average", maxChannel,
                                                   minChannel,
                                                   spendsChannel ? std::format("spent at max every {:g} rounds", channelRounds)
                                                                 : std::string("held at max"),
                                                   *cfg.var("channeled stacks")));
}

// The Barrage rule (owner, 2026-12-02, from the Blizzard clips; every Barrage skill): a use drops `fixed` waves, plus
// each "+1 to Barrage Skill Total Waves" line's waves on its chance's share of the uses (+102% gave a 4th wave every
// cast; a chance past 100% adds no more). "Damage increase per wave": the Nth wave deals x(1 + bonus x (N - 1)), a
// multiplier of its own (not added to increased damage, not compounding); Freezing Point fixes the bonus at 0.
// Avalanche (owner's clips, 2026-12-02): "all waves are considered the last wave" gives every wave the last one's
// x(1 + bonus x (N - 1)); "released at the same time", they land together, spread over the area: all 4 hit the dummy
// with a small area, 1 with a large one. Config "barrage waves hitting the dummy" (all by default) sets how many land;
// the bonus still counts every wave dropped. Sets barrageWaves (the waves landing, on average) and adds the average
// wave's multiplier over every combination of chance waves.
// Inexhaustible Barrage: Landslide (owner, 2026-12-08): each wave dropped has the chance of one more right after it (not
// repeating), so a use's waves are n plus a binomial count of extra ones, all later waves that take the per-wave bonus.
// Bombard with a gun (owner, 2026-12-08): "+1 Projectile Quantity for every Barrage wave" grows like the damage
// increase, the Nth wave firing N - 1 more; the damage increase is then averaged over the projectiles, not the waves
// (barrageProjectiles, read by attackParts).
void CalcContext::barrageWaveBonus(double fixed) {
    std::vector<std::pair<double, double>> chances;   // (chance, waves)
    for (const Mod& m : db.mods())
        if (m.stat == "BarrageExtraWaves" && db.applies(m, ctx))
            chances.emplace_back(std::clamp(m.value / 100.0, 0.0, 1.0), std::stod(m.group));
    if (chances.size() > 12) chances.resize(12);
    const double perWave = flagSet("NoBarrageWaveBonus") ? 0.0 : db.sum(ModType::Increased, {"BarrageWaveDamage"}, ctx);
    const double b = perWave / 100.0;
    const bool lastWave = flagSet("BarrageAllLastWave");
    const auto cap = cfg.var("barrage waves hitting the dummy");
    double meanLanding = 0.0, meanSize = 0.0, meanDropped = 0.0;   // waves landing, their sizes' total, waves dropped
    const double step = std::max(0.0, base("ProjectilesPerBarrageWave"));   // more projectiles each later wave
    const double perWaveShots = 1.0 + std::max(0.0, base("ProjectileQuantity"));
    double meanShots = 0.0, meanShotSize = 0.0;   // projectiles landing, their sizes' total
    for (std::size_t mask = 0; mask < (std::size_t{1} << chances.size()); ++mask) {
        double weight = 1.0, n = fixed;
        for (std::size_t i = 0; i < chances.size(); ++i) {
            const bool on = (mask >> i) & 1U;
            weight *= on ? chances[i].first : 1.0 - chances[i].first;
            if (on) n += chances[i].second;
        }
        // Landslide's extra waves: j of the floor(n) waves' chances come up, with the binomial chance.
        const double replenish = std::clamp(base("BarrageReplenishChance") / 100.0, 0.0, 1.0);
        const int tries = replenish > 0.0 ? static_cast<int>(std::floor(n + 1e-9)) : 0;
        double choose = 1.0;   // C(tries, j)
        for (int j = 0; j <= tries; ++j) {
            if (j > 0) choose = choose * (tries - j + 1) / j;
            const double w = weight * (replenish > 0.0 ? choose * std::pow(replenish, j) * std::pow(1.0 - replenish, tries - j) : 1.0);
            const double all = n + j;
            const double k = cap ? std::clamp(std::floor(*cap), 0.0, all) : all;
            meanLanding += w * k;
            meanDropped += w * all;
            meanSize += w * (lastWave ? k * (1.0 + b * (all - 1.0)) : k + b * k * (k - 1.0) / 2.0);
            // Waves 1..k with perWaveShots + step (N - 1) projectiles at x(1 + b (N - 1)): sums of m and m^2 for m < k.
            const double shots = k * perWaveShots + step * k * (k - 1.0) / 2.0;
            meanShots += w * shots;
            meanShotSize += w * (lastWave ? shots * (1.0 + b * (all - 1.0))
                                          : shots + perWaveShots * b * k * (k - 1.0) / 2.0 +
                                                step * b * (k - 1.0) * k * (2.0 * k - 1.0) / 6.0);
        }
    }
    barrageWaves = meanLanding;
    // Numbing Cold (owner's clips, 2026-12-02, 1 star): "+6% Cold Penetration for every Barrage wave" counts every wave
    // the use drops, on all of them alike (3 waves: 18% on each; later waves were no bigger than without it).
    if (!cfg.var("barrage wave")) cfg.vars["barrage wave"] = meanDropped;
    r.barrageWaves.fixed = fixed;
    r.barrageWaves.bonus = b;
    r.barrageWaves.chances = chances;
    r.barrageWaves.lastWave = lastWave;
    r.barrageWaves.landing = cap ? std::max(0.0, std::floor(*cap)) : 0.0;
    barrageProjectiles = step > 0.0 ? meanShots : 0.0;
    if (step > 0.0)
        r.breakdown.add("DPS", std::format("Bombard: +{:g} projectiles each later wave, {:.3g} projectiles per release", step, meanShots));
    const double average = step > 0.0   ? (meanShots > 0.0 ? (meanShotSize / meanShots - 1.0) * 100.0 : 0.0)
                           : meanLanding > 0.0 ? (meanSize / meanLanding - 1.0) * 100.0
                                               : 0.0;   // % on an average wave (projectile)
    if (cap) r.breakdown.add("DPS", std::format("{:g} of the Barrage waves hit the dummy (Config)", r.barrageWaves.landing));
    if (std::abs(average) < 1e-9) return;
    db.add(builtin("Damage", ModType::Additional, average, "Damage increase per wave"));
    r.breakdown.add("DPS", std::format("+{:g}% damage per Barrage wave after the first{}: x{:.3f} on an average wave", perWave,
                                       lastWave ? ", every wave as the last" : "", 1.0 + average / 100.0));
}

// Blizzard (owner, 2026-12-02): every cast drops its base waves ("Drops 1 wave of Blizzard in its base state") plus
// "+N total waves" (the card's +2, Hail's +1), each wave a hit at full damage on the dummy, its damage rolled on its own
// but one crit roll for the whole cast (owner's clip, confirmed 2026-12-02): r.projectiles stays the cast's, so the Dummy
// tab lands the waves as one use with one roll. Drop Speed only times them. Chance waves and the per-wave bonus by the
// Barrage rule (barrageWaveBonus). ASSUMED: Projectile Quantity adds no waves (tlidb: "Waves are affected by Quantity
// bonuses", which ones is open).
void CalcContext::castWaves() {
    // A Barrage spell whose card names no waves (Rockfall's one volley) drops 1 (ASSUMED), so "+1 to Barrage Skill
    // Total Waves" and the per-wave bonus reach it too. Fallen Star's waves are its eruptions (Terra.cpp).
    double baseWaves = base("BarrageBaseWaves");
    if (baseWaves <= 0.0 && (s.tags & bit(SkillTag::Barrage)) && (s.tags & bit(SkillTag::Spell)) && !(s.tags & bit(SkillTag::Terra)))
        baseWaves = 1.0;
    if (baseWaves <= 0.0 || channelled) return;
    barrageWaveBonus(std::max(1.0, baseWaves + base("BarrageTotalWaves")));
    r.hitsPerCast *= barrageWaves;
    projectiles *= barrageWaves;   // hits landing per cast, for ailments and on-hit effects
    r.barrageWaves.gap = flagSet("BarrageWavesTogether") ? 0.0 : waveGap();
    std::string sizes;
    const double most = r.barrageWaves.fixed + std::accumulate(r.barrageWaves.chances.begin(), r.barrageWaves.chances.end(), 0.0,
                                                               [](double a, const auto& c) { return a + (c.first > 0.0 ? c.second : 0.0); });
    for (int n = 1; n <= static_cast<int>(std::lround(most)); ++n)
        sizes += std::format("{}wave {}: x{:.3g}", n > 1 ? ", " : "", n,
                             1.0 + r.barrageWaves.bonus * (r.barrageWaves.lastWave ? most - 1.0 : n - 1.0));
    r.breakdown.add("Speed", std::format("{:.3g} Barrage waves a cast, each a hit, {:.3g} s apart ({})", barrageWaves,
                                         r.barrageWaves.gap, sizes));
}

// The time between a Barrage skill's waves (owner's Blizzard clips, 2026-12-02): 0.40-0.43 s with Drop Speed at its
// +100% cap, 8 frames with -40% Barrage Skill Wave Interval as well. ASSUMED: a base of 0.8 s, over Drop Speed (Cast
// Speed bonuses, from +0% to +100%, only for a card that says so: Blizzard), times (1 + Wave Interval bonuses), rounded up
// to whole frames (0.24 s -> 8 frames, as the clip). ASSUMED for the other Barrage skills (Rockfall, Inexhaustible
// Barrage): the same 0.8 s base. Times the Dummy only: it changes no average DPS.
double CalcContext::waveGap() {
    constexpr double kBaseWaveGap = 0.8;
    const double drop = flagSet("DropSpeedFromCastSpeed") ? std::clamp((1.0 + castInc / 100.0) * castMore, 1.0, 2.0) : 1.0;
    const double interval = std::max(0.0, 1.0 + db.sum(ModType::Increased, {"BarrageWaveInterval"}, ctx) / 100.0);
    return std::ceil(kBaseWaveGap / drop * interval * kDummyFramesPerSecond - 1e-9) / kDummyFramesPerSecond;
}

// Howling Gale: Rapid Sweep (its card): "+4.3% additional damage for every 1s the Gale of the skill lasts. Stacks up to 10",
// lost only with channeled stacks. A Gale held at max channeled stacks on the dummy never ends, so the stacks are at their
// most; a Cold Start builds them up. Config "gale seconds" sets the seconds.
void CalcContext::galeSeconds() {
    double most = 0.0;
    for (const Mod& m : db.mods())
        if (m.per && m.per->var == "gale seconds" && (m.skillScope.empty() || m.skillScope == s.name)) most = std::max(most, m.per->maxSteps.value_or(0.0));
    if (most <= 0.0) return;
    const double held = std::clamp(cfg.vars.try_emplace("gale seconds", most).first->second, 0.0, most);
    r.coldRamps.push_back({"gale seconds", "Rapid Sweep", held, most, 1.0, 1.0});
    r.breakdown.add("Channelling", std::format("Rapid Sweep: {:g} of {:g} stacks", held, most));
}

// --- Channelled spells (owner, 2026-10-27) ----------------------------------------------------------
// Rounds come at cast speed and still count as casts; some skills hit at their own rate instead:
// - Thundercloud: one cloud, one hit per second per stack, at most 9 (owner; dummy tests: 5 hits/s at 5 stacks, 8 at
//   8, still 8 at 4.67 casts/s instead of 3: cast speed does not change it). Heavy Cloud's 2 more clouds all strike the
//   dummy at the full rate (owner's clip, 2027-01-01: 15 hits/s at 5 stacks). ASSUMED: each has the 9 of its own.
// - Ring of Blades: one blade per round, up to 5; each blade passed the dummy about once a second (owner's dummy
//   test). Skill Area widens the orbit, Projectile Speed moves the blades faster (owner's clips, 2027-01-01, ring size seen
//   with no change by Projectile Speed): 60 frames a turn with neither, 77.9 at +108% Skill Area, 69.05 with +20% Projectile
//   Speed too. ASSUMED fit: 0.25 + 0.75 x Projectile Speed / radius turns a second (60, 77.9, 68.6). Config var "ring of
//   blades hits per blade" overrides it, at most once per 0.25 s. Strength in Numbers: a Minion's ring of up to 3 blades hits at the same
//   rate when the ring reaches the dummy (owner's clips, 2027-01-01: of 1, 2 and 3 Machine Guards out, 0, 1 and 2 rings hit,
//   the last with +108% Skill Area; the one right at the dummy has its blades pass outside it). So by default all the Minions
//   in the map but one, Config "minions with blades hitting" up to the card's 6. ASSUMED: other Minions stand as the Guards do.
// - Howling Gale: one Gale while channelling, Base Attack Frequency 1.5 scaled by Cast Speed bonuses (card).
// Beams spend their stacks at max: the first part (Fire Beam, Cold Beam) hits every round and an at-max part
// (Fire Explosion, Icy Blade) once per trip. Icebound Beam's projectiles are its Icy Blades, not its beam.
void CalcContext::channelledParts() {
    firstHits = r.hitsPerCast;   // hits of the first part per landing cast
}

double CalcContext::ringTurnsPerSecond() const {
    const double area = (1.0 + db.sum(ModType::Increased, {"SkillArea"}, ctx) / 100.0) * db.more({"SkillArea"}, ctx);
    const double speed = (1.0 + db.sum(ModType::Increased, {"ProjectileSpeed"}, ctx) / 100.0) * db.more({"ProjectileSpeed"}, ctx);
    return area > 0.0 ? 0.25 + 0.75 * std::max(0.0, speed) / radiusForArea(1.0, area) : 1.0;
}

void CalcContext::channelledSpell() {
    const double stacks = cfg.varOr("channeled stacks", maxChannel);
    double rate = -1.0;
    if (s.is("Thundercloud")) {
        const double clouds = 1.0 + std::max(0.0, base("ExtraThunderclouds"));
        rate = clouds * std::min(stacks, kThundercloudMaxFrequencyStacks);
        r.breakdown.add("Channelling", std::format("Thundercloud: {:.2f} hits/s at {:.2f} stacks (1 per stack, "
                                                   "max at 9)", rate, stacks));
        if (clouds > 1.0) r.breakdown.add("Channelling", std::format("Heavy Cloud: {:g} Thunderclouds", clouds));
    } else if (s.is("Ring of Blades")) {
        // Blade Formation (owner, 2026-12-06): all the blades at once, 5 + 1 per +1 Projectile Quantity (up to +7).
        const double formationExtra = std::clamp(base("MaxBladesPerQuantity") * std::floor(std::max(0.0, base("ProjectileQuantity"))),
                                                 0.0, base("MaxBladesFromQuantity"));
        double blades = flagSet("BladesAtOnce") ? kRingOfBladesMaxBlades + formationExtra
                                                : std::min(stacks, kRingOfBladesMaxBlades + formationExtra);
        if (const double upTo = base("MinionBladesUpTo"); upTo > 0.0) {
            double out = cfg.varOr("synthetic troops in map", 0.0);
            for (const auto& [name, count] : build.magi.inMap) out += count;
            const double hitting = cfg.vars.try_emplace("minions with blades hitting", std::clamp(out - 1.0, 0.0, upTo)).first->second;
            blades += std::clamp(hitting, 0.0, upTo) * std::min(stacks, base("MinionBladesEach"));
        }
        const double perBlade = std::clamp(cfg.varOr("ring of blades hits per blade", ringTurnsPerSecond()), 0.0, 4.0);
        rate = blades * perBlade;
        r.breakdown.add("Channelling", std::format("Ring of Blades: {:.2f} blades x {:.2f} hits/s", blades, perBlade));
    } else if (s.is("Howling Gale")) {
        // Furious Sweep: "+8% additional Attack Frequency ... for each channeled stack", the stacks added up.
        const double perStack = 1.0 + base("GaleFrequencyPerStack") / 100.0 * stacks;
        rate = kHowlingGaleFrequency * (s.baseCastSpeed > 0.0 ? r.castsPerSecond / s.baseCastSpeed : 1.0) * perStack;
        r.breakdown.add("Channelling", std::format("Howling Gale: {:.2f} attacks/s (1.5 x Cast Speed bonuses)", rate));
    }
    if (rate >= 0.0) {
        castsLanding = castDamage = rate;
        firstHits = 1.0;
    }
    if (atMaxPartRounds > 0.0 && s.spellParts.size() >= 2) {
        const bool projectileParts = s.tags & bit(SkillTag::Projectile);
        double trips = castsLanding / atMaxPartRounds;
        // Ring Blade (owner, 2026-12-08): a Beam hit on a Frozen enemy fires the same volley again, once per cooldown:
        // the first Beam hit (one a round) at least the cooldown after the last.
        const double frozenCd = base("FrozenVolleyCooldown");
        if (frozenCd > 0.0 && cfg.flag("frozen") && castsLanding > 0.0) {
            const double volleys = castsLanding / std::max(1.0, std::ceil(frozenCd * castsLanding - 1e-9));
            trips += volleys;
            r.breakdown.add("Channelling", std::format("Ring Blade: {:.2f} more volleys/s on the Frozen enemy", volleys));
        }
        // Icebound Beam: 1 Icy Blade plus Projectile Quantity ("+1" on the card); blades after the first hit the
        // same target at the card's shotgun falloff.
        const double blades = projectileParts ? 1.0 + std::max(0.0, base("ProjectileQuantity")) : 1.0;
        // Chilling Spike: N large blades at X% of the Icy Blade's hit, all after the first blade, so at the falloff
        // (ASSUMED from the owner's ruling on the normal blades, 2026-12-08). They spread out: 2 of the 4 hit a single
        // dummy (owner, 2026-12-08), Config "chilling spike large blades hitting" sets it (0 to 4). ASSUMED: Projectile
        // Quantity adds none.
        const double generated = projectileParts ? std::max(0.0, base("AtMaxExtraBlades")) : 0.0;
        const double large = generated > 0.0
                                 ? std::clamp(cfg.varOr("chilling spike large blades hitting", std::min(2.0, generated)), 0.0, generated)
                                 : 0.0;
        // Their "110% of Base Icy Blade Projectile Damage": the whole hit 10% higher, added damage included (owner,
        // 2026-12-08).
        const double largeShare = std::max(0.0, base("AtMaxExtraBladeDamage")) / 100.0;
        const double bladeHits = 1.0 + (blades - 1.0) * laterHit + large * largeShare * laterHit;
        for (std::size_t i = 1; i < s.spellParts.size(); ++i) {
            const auto& p = s.spellParts[i];
            const double ratio = overBase(rollAverage(p.min + addedMin, p.max + addedMax, hitCtx));
            const double hits = projectileParts ? bladeHits : 1.0;
            extraDamage += trips * ratio * hits;
            extraHits += trips * (blades + large);
            extraAilmentHits += trips * hits;
            r.atMaxPartHitsPerSecond += trips * (blades + large);
            if (large > 0.0)
                r.breakdown.add("Channelling", std::format("Chilling Spike: {:.0f} large blades at {:.0f}% each trip",
                                                           large, largeShare * 100.0));
            r.breakdown.add("Channelling", std::format("{}: {:.3f} per s at max, {:.3g}x the {} hit, {:.2f} hits each",
                                                       p.name, trips, ratio, s.spellParts[0].name, hits));
        }
        if (projectileParts) firstHits = 1.0;
    }
}

} // namespace tob::calc
