// Projectiles: quantity, Shotgun, returning, forks.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"

#include <cmath>

namespace tob::calc {

// Projectiles fired (owner, 2026-10-27): the card's base, +1 per +1 Projectile Quantity unless the card rules it
// out; Homing Frost Bolt adds a bolt per 2 Quantity (its card). Of those, the dummy takes them all only with a
// Shotgun Effect (the card's falloff, or a support's), later ones at (100 - falloff)% (confirmed); otherwise one.
// Config var "projectiles hitting the dummy" caps it (spread, angles).
// A Parabolic skill's Splits (Grenade caps them), set before any damage is read: Grenade's "for every +1 Split
// Quantity" reads them.
void CalcContext::splitCount() {
    if (!(s.tags & bit(SkillTag::Parabolic))) return;
    if (flagSet("CannotSplit")) {
        cfg.vars.try_emplace("split quantity", 0.0);
        throwJumpsSoFar();
        return;
    }
    splitQuantity = splitsLucky = std::max(0.0, base("SplitQuantity"));
    // Projectile Split: a chance for a cast to have more, below the same max (owner's clip, 2026-12-30: with 2 Splits and "50%
    // chance to +2", 6 of 12 Thunderbolt Overload casts had 3 and the rest 2).
    for (const Mod& m : db.mods())
        if (m.stat == "SplitQuantityChance" && db.applies(m, ctx)) {
            splitsLucky += std::stod(m.group);
            splitLuck = std::clamp(db.effectiveValue(m, ctx) / 100.0, 0.0, 1.0);
        }
    // Thunderbolt Overload: +30% additional damage for each Split past its max, those of its supports left out. ASSUMED: the
    // Splits' shares add up (3 past it: +90%).
    if (const double each = base("SplitExcessDamage"); each > 0.0 && splitQuantity > 0.0) {
        double allowed = 0.0, own = 0.0;
        for (const Mod& m : db.mods())
            if (m.stat == "SplitExcessDamage" && db.applies(m, ctx)) allowed = std::max(allowed, std::stod(m.group));
        for (const auto& c : db.contributions(ModType::Base, {"SplitQuantity"}, ctx))
            if (!c.mod->source.starts_with("Support:")) own += c.value;
        if (own > allowed)
            db.add(builtin("Damage", ModType::Additional, each * (own - allowed), std::format("{:g} Splits past {:g}", own - allowed, allowed)));
    }
    if (const double cap = base("SplitQuantityMax"); cap > 0.0) {
        splitQuantity = std::min(splitQuantity, cap);
        splitsLucky = std::min(splitsLucky, cap);
    }
    splitsUsual = splitQuantity;
    splitQuantity += splitLuck * (splitsLucky - splitsUsual);   // what the average cast has
    cfg.vars.try_emplace("split quantity", splitQuantity);
    throwJumpsSoFar();
}

// Thunderbolt Overload (owner's clips, 2026-12-30; docs/mechanics/needs-dummy-testing.md): an explosion hits up to 3.8 m from the
// dummy's centre, 4.65 m with +54% Skill Area, so its area grows by the bonus and its radius by the square root: 3.5 m, and 0.3 m
// of dummy. A Split's piece first lands 4.13 m away.
constexpr double kDummySize = 0.3, kSplitLanding = 4.13;

// The share of the Jumps of a bolt with no other target that land within `metres` of the dummy. They land at random: of the 27
// in the owner's clips 45% came down 3.6 to 4.05 m away and the rest up to about 6.2 m, so 1 in 5 hits with no Skill Area
// (5 of 27 did). ASSUMED: evenly spread within each group.
double jumpsLandingWithin(double metres) {
    constexpr double kNearest = 3.6, kNear = 4.05, kFarthest = 6.2, kNearShare = 0.45;
    if (metres <= kNear) return kNearShare * std::max(0.0, metres - kNearest) / (kNear - kNearest);
    return std::min(1.0, kNearShare + (1.0 - kNearShare) * (metres - kNear) / (kFarthest - kNear));
}

double CalcContext::thunderboltRadius() {
    const double area = (1.0 + db.sum(ModType::Increased, {"SkillArea"}, ctx) / 100.0) * db.more({"SkillArea"}, ctx);
    return radiusForArea(kThunderboltRadius, area);
}

// A cast's hits on the dummy and the Jumps behind them, summed. The throw is one of the card's 2 Jumps, and its landing Splits
// the bolt: one bolt per Split goes on (one with no Split too). With Retribution (+2 Jumps) every later round is back on the
// dummy: 4 hits, 1 + 2 + 2 + 2 with 2 Splits. Without it a bolt on the dummy Jumps off beside it, where only its reach decides,
// and one beside it Jumps back; the pieces of a Split start beside it (1 + 2). With enough Skill Area their own landing hits too.
// With Leap it goes on so, off and back (owner's clip, 2026-12-30: 2.57 hits a cast at +54% Skill Area).
CalcContext::ThrownHits CalcContext::thrownHits(double splits) {
    auto reach = [&](double jumped) {
        cfg.vars["time the supported skill jumps"] = jumped;   // Augmentation's Skill Area a Jump
        return thunderboltRadius() + kDummySize;
    };
    const bool always = flagSet("JumpsAtRarest");
    ThrownHits out{1.0, 0.0};
    if (splits > 0.0 && reach(0.0) >= kSplitLanding) out.hits += splits;
    const double bolts = std::max(1.0, splits);
    bool beside = splits > 0.0;
    for (int round = 1; round < static_cast<int>(s.projectiles.throwJumps + jumps); ++round) {
        const double hits = bolts * (always || beside ? 1.0 : jumpsLandingWithin(reach(round)));
        out.hits += hits;
        out.jumps += hits * round;
        beside = !beside;
    }
    return out;
}

// The average cast's, with Projectile Split's chance for more Splits.
CalcContext::ThrownHits CalcContext::thrownHits() {
    const ThrownHits usual = thrownHits(splitsUsual);
    if (splitLuck <= 0.0) return usual;
    const ThrownHits lucky = thrownHits(splitsLucky);
    return {usual.hits + splitLuck * (lucky.hits - usual.hits), usual.jumps + splitLuck * (lucky.jumps - usual.jumps)};
}

void CalcContext::throwHits() {
    const ThrownHits thrown = thrownHits();
    throwJumpsSoFar();
    if (thrown.hits <= 1.0) return;
    projectiles *= thrown.hits;
    r.breakdown.add("Speed", std::format("Jumps and Splits: {:.3g} explosions a cast hit the dummy", thrown.hits));
}

// Augmentation's "for every time the supported skill Jumps", averaged over the explosions that hit the dummy. The throw's
// own landing has none yet (its pieces' neither) and each later round has one more, adding up (owner's clips, 2026-12-30, +25%).
void CalcContext::throwJumpsSoFar() {
    if (s.projectiles.throwJumps <= 0.0) return;
    const ThrownHits thrown = thrownHits();
    cfg.vars["time the supported skill jumps"] = thrown.jumps / thrown.hits;
}

// "Projectile Quantity is fixed at 1" over `fired`, what the skill fires without it. A buff's that is up part of the time
// (Archery Bond; its share is the mod's group, addLine in Build.cpp) counts for that share. ASSUMED: averaged over time.
double CalcContext::fixedProjectiles(double fired) {
    double fixedCount = 0.0, share = 0.0;
    for (const Mod& m : db.mods()) {
        if (m.stat != "BaseProjectilesFixed" || m.value <= 0.0 || !db.applies(m, ctx)) continue;
        fixedCount = std::max(fixedCount, m.value);
        share = std::max(share, m.group.empty() ? 1.0 : std::stod(m.group));
    }
    return fired + share * (fixedCount - fired);
}

void CalcContext::projectileCount() {
    if (cfg.varOr("centralized loading projectiles", 0.0) > 0.0)   // Centralized Loading's lucky casts (SkillDps.cpp)
        db.add(builtin("ProjectileQuantity", ModType::Base, 2.0, "Centralized Loading"));
    double fired = s.projectiles.base;
    // Eruption skills: the hits of one eruption ("Each wave rains down 3 Comet(s)"). Fallen Star's Comets fall anywhere in
    // the Terra, so 1-3 land on the dummy (owner's clip); Config "projectiles hitting the dummy" lowers it.
    // Tidewell: Undertow adds Torrents to each eruption (owner, 2026-12-08).
    if (s.terra.eruptionHits > 0.0)
        fired = s.terra.eruptionHits + std::max(0.0, base("EruptionHitsAdd"));
    else if (s.projectiles.extraPer > 0)
        fired += std::min<double>(s.projectiles.extraCap, std::floor(base("ProjectileQuantity") / s.projectiles.extraPer));
    else if (s.projectiles.quantityApplies || s.projectiles.componentQuantity)
        fired += std::max(0.0, std::floor(base("ProjectileQuantity")));
    // Corrosion Focus: Splash: +1 Projectile for every +2 Projectile Quantity, up to 2 more, whatever the card's own count.
    for (const Mod& m : db.mods())
        if (m.stat == "ProjectilePerQuantity" && db.applies(m, ctx)) {
            const double every = std::stod(m.group), most = std::stod(m.group.substr(m.group.find('|') + 1));
            fired += std::clamp(m.value * std::floor(std::max(0.0, base("ProjectileQuantity")) / every), 0.0, most);
        }
    // Miraculous Gain's God of War's Blessing (owner, 2026-12-04): +2.5 Projectile Quantity while up, whole projectiles only.
    if (godOfWarUp > 0.0 && s.terra.eruptionHits <= 0.0 && s.projectiles.extraPer <= 0 &&
        (s.projectiles.quantityApplies || s.projectiles.componentQuantity)) {
        const double quantity = std::max(0.0, base("ProjectileQuantity"));
        fired += godOfWarUp * (std::floor(quantity + 2.5) - std::floor(quantity));
    }
    // "+1 Base Projectile Quantity" (Arrow Einherjar's Arrowstorm) adds to the card's base, even where Projectile
    // Quantity bonuses do not count.
    if (s.terra.eruptionHits <= 0.0) fired += base("BaseProjectileQuantity");
    // Beams that can hit the same enemy (owner, 2026-11-03: High Energy Beam's all hit, with its Shotgun Effect).
    if (s.projectiles.beamsHitSame) fired += std::max(0.0, std::floor(base("Beams")));
    // "Projectile Quantity is fixed at 1": that many, whatever the Quantity bonuses (owner, 2026-11-03).
    fired = fixedProjectiles(fired);
    // Threads of Arrows: a chance equal to the crit chance to double the Projectile Quantity (first pass's chance);
    // Multishot: +1% chance per +1% Double Damage chance (owner, 2026-12-04: x(1 + chance), capped at doubling).
    {
        double doubling = flagSet("CritDoublesProjectiles") ? cfg.varOr("crit chance", 0.0) : 0.0;
        if (const double per = base("DoubleDamageDoublesProjectiles"); per > 0.0) doubling += per * base("DoubleDamageChance") / 100.0;
        doubling = std::clamp(doubling, 0.0, 1.0);
        if (doubling > 0.0) {
            fired *= 1.0 + doubling;
            r.breakdown.add("Projectiles", std::format("{:.1f}% chance to double the projectiles: {:.3g} on average", doubling * 100.0, fired));
        }
    }
    // A prism's "Projectile Quantity Upper limit: 5" (owner, 2026-12-04): no more than that many, whatever the bonuses.
    if (const double cap = base("ProjectileQuantityCap"); cap > 0.0) fired = std::min(fired, cap);
    const double supportFalloff = base("ShotgunFalloff");
    // Blitz Strike (owner, 2026-12-03): Shotgun Effect for 2 s of every 3 (the card's falloff); outside it one projectile
    // lands, so the later ones count for the buff's share of the time.
    const double blitzEvery = base("BlitzInterval");
    blitzShare = flagSet("ShotgunWhileBlitz") && blitzEvery > 0.0 ? std::clamp(base("BlitzDuration") / blitzEvery, 0.0, 1.0) : 0.0;
    // "Has Shotgun Effect" with no number (owner, 2026-12-04): the skill's own falloff when its card states one (Split
    // Shot: Volley, 77%, as Blitz Strike takes Corrosive Throw's), else the in-game tooltip's "most skills' subsequent on
    // hit damage is 36%" (Sparkle: Magnetic Field). A support's own number wins.
    constexpr double kDefaultShotgunFalloff = 64.0;
    const bool granted = flagSet("ShotgunGranted");
    const double cardFalloff = s.projectiles.shotgunFalloffPct;
    const bool ownShotgun = s.projectiles.hasShotgun || supportFalloff > 0.0 || granted;
    const bool shotgun = ownShotgun || blitzShare > 0.0;
    if (ownShotgun) blitzShare = 0.0;
    const double falloffPct = supportFalloff > 0.0                ? supportFalloff
                              : granted && cardFalloff <= 0.0     ? kDefaultShotgunFalloff
                                                                  : cardFalloff;
    projectiles = shotgun ? fired : std::min(fired, 1.0);   // landing on the dummy
    shotgunOn = shotgun;
    // A bomb fires its projectiles in all directions; Radiation Effect fires them all at the target (owner, 2026-11-07).
    // How many reach the dummy depends on the skill and how the bombs land, so the user sets it (owner): Config "bomb
    // projectiles hitting the dummy", 1 by default (all with Radiation Effect), up to what the Shotgun Effect allows.
    if (throwsBombs) {
        const double aimed = flagSet("BombsAimed") ? projectiles : std::min(projectiles, 1.0);
        projectiles = std::clamp(cfg.varOr("bomb projectiles hitting the dummy", aimed), 1.0, projectiles);
    } else {
        // Bombard's shells auto-aim (owner's clips, 2026-12-07: 4 numbers a cast on one dummy, each a shell and its explosion).
        if (s.projectiles.autoAim) {
            if (flagSet("SingleShell")) fired = 1.0;   // Cannon: "only attacks once"
            else fired += std::max(0.0, base("ExtraShells"));   // Guided: one more shell a cast
            projectiles = fired;
        }
        if (const auto cap = cfg.var("projectiles hitting the dummy")) projectiles = std::clamp(*cap, 1.0, projectiles);
        // Sparkle's spread (owner, 2026-12-09): about 3 of 5 reach the dummy with Magnetic Field. ASSUMED 3 at most.
        else if (s.is("Sparkle")) projectiles = std::min(projectiles, 3.0);
        // Parabolic Splits (tlidb's Parabolic manual; owner's Bombard clips, 2026-12-07): on landing a projectile fires one
        // identical projectile per Split, 4 m away, which does not split again; on the dummy they all land (both clips:
        // 2 pieces a shell, Cannon's landing together), each at the card's "after splitting" damage (Bombard's -50%).
        // Config "split projectiles hitting the dummy" (per projectile) lowers it. ASSUMED: a piece rolls no crit of its own
        // and counts as one hit's worth of its share (its ailments too).
        if (s.projectiles.throwJumps > 0.0) {
            throwHits();
        } else if (s.tags & bit(SkillTag::Parabolic)) {
            const double splits = splitQuantity;
            if (splits > 0.0) {
                const auto land = [&](double n) { return std::clamp(cfg.varOr("split projectiles hitting the dummy", n), 0.0, n); };
                double landing = land(splits);
                // Fission: one use every cooldown (or every use, if slower) has its Splits doubled. ASSUMED: the
                // cooldown is not shortened by Cooldown Recovery Speed.
                // An attack's rate is worked out later (attackDps): read it here from one strike (ASSUMED close enough:
                // later speed buffs such as Frantic Shadow's are left out).
                const auto uses = [&] {
                    if (!(s.tags & bit(SkillTag::Attack)) || build.weapons.empty()) return r.castsPerSecond;
                    weaponHands();   // set again by attackDps
                    const double time = strike(false).time;
                    return time > 0.0 ? 1.0 / time : 0.0;
                };
                if (const double every = base("SplitDoublingInterval"), rate = every > 0.0 ? uses() : 0.0; rate > 0.0) {
                    const double doubled = std::min(1.0, 1.0 / (every * rate));
                    landing = (1.0 - doubled) * landing + doubled * land(2.0 * splits);
                    r.breakdown.add("Speed", std::format("Fission: {:.0f}% of uses split twice as much", doubled * 100.0));
                }
                const double share = std::max(0.0, 1.0 + base("SplitPieceDamage") / 100.0);
                r.breakdown.add("Speed", std::format("{:g} Splits: {:g} pieces a projectile land, each {:.0f}% of it", splits,
                                                     landing, share * 100.0));
                projectiles *= 1.0 + landing * share;
            }
        }
    }
    // Psionic Missile (owner, 2026-12-07): its missiles scatter at random around the target, so all of them land by
    // default and Config "psionic missiles hitting the dummy" lowers it; Emission's "always land dispersed" leaves the
    // first (at the target) alone on the dummy unless the Config says more. (No geometry: Skill Area is not read.)
    if (flagSet("LandsDispersed")) projectiles = std::min(projectiles, 1.0);
    if (s.is("Psionic Missile"))
        if (const auto cap = cfg.var("psionic missiles hitting the dummy")) projectiles = std::clamp(*cap, 1.0, fired);
    // Rain of Arrows (owner, 2026-12-08): its arrows spread too wide for all of them to land on the dummy; Config "rain of
    // arrows projectiles hitting the dummy" sets how many do (all by default).
    if (s.is("Rain of Arrows"))
        if (const auto cap = cfg.var("rain of arrows projectiles hitting the dummy")) projectiles = std::clamp(*cap, 1.0, projectiles);
    // Frost Spike (owner, 2026-10-28): its projectiles are the Icy Blades fired on each thrust hit, 2 plus the card's
    // own +1 at 60 Frostbite Rating (bonuses add none). They do not hit the thrust's target, so on the dummy none land
    // (owner, 2026-12-04, Rehan Frost Spike clip: one number a thrust; this replaces counting them all, as for packs);
    // with Glaciate they hit it too, all of them. Config "icy blades hitting the dummy" sets the count. Later blades
    // fall off only with a Shotgun Effect (Glaciate). The thrust stays one hit.
    if (s.projectiles.embersOnTarget) {
        hammerOfAshHits(fired, shotgun, falloffPct);
        projectiles = 1.0;
    } else if (s.projectiles.componentQuantity) {
        // Marked Rain of Arrows' Explosive Arrows (owner, 2026-12-07): all of them land by default, the first in full and
        // later ones at the Shotgun falloff; Config "explosive arrows hitting the dummy" lowers it. The cast's other part
        // (the Marked Arrow) stays one hit.
        const double landing = std::clamp(cfg.varOr(s.projectiles.component + "s hitting the dummy", fired), std::min(1.0, fired), fired);
        partProjectileHits = 1.0 + (landing - 1.0) * (1.0 - falloffPct / 100.0) * db.more({"ShotgunSubsequent"}, ctx);
        partProjectilesLanding = landing;
        projectiles = 1.0;
        r.breakdown.add("Speed", std::format("{:g} {}s a cast, {:g} hit the dummy (later ones at {:g}%): {:.3g} hits' worth", fired,
                                             s.projectiles.component, landing, 100.0 - falloffPct, partProjectileHits));
    } else if (!s.projectiles.component.empty()) {
        const double own = std::max(0.0, base("OwnProjectileQuantity"));
        // "+8% additional Damage for every +1 Projectile Quantity of this skill" also counts the bonuses that fire no blades
        // (owner's clips, 2026-12-30: Three Birds with One Stone took the damage from 826 to 1054, x1.10 x1.16). ASSUMED: they
        // and the card's own +1 add up.
        cfg.vars["own projectile quantity"] = own + std::floor(std::max(0.0, base("ProjectileQuantity")) + 1e-9);
        fired = s.projectiles.base + own;
        // Fired on another part's hit (Frost Spike's thrust), not the hit itself (a plain shotgun card's own projectiles).
        const bool offTarget = s.attackComponents.size() > 1 && s.projectiles.component != s.attackComponents.front().name &&
                               !flagSet("IcyBladesHitThrustTarget");
        const double landing = std::clamp(cfg.varOr("icy blades hitting the dummy", offTarget ? 0.0 : fired), 0.0, fired);
        const double later = shotgun ? (1.0 - falloffPct / 100.0) * db.more({"ShotgunSubsequent"}, ctx) : 1.0;
        partProjectileHits = landing < 1.0 ? landing : 1.0 + (landing - 1.0) * later;
        projectiles = 1.0;
        r.breakdown.add("Speed", std::format("{:g} {}s per thrust hit, {:g} hit the dummy, {:.3g} hits' worth", fired,
                                             s.projectiles.component, landing, partProjectileHits));
    }
    // Rain of Arrows: Payback (owner, 2026-12-08): each projectile hits the dummy again on its way back up. ASSUMED: the
    // return hits are later hits of the same cast, so they take the Shotgun falloff.
    if (flagSet("ProjectilesReturnToSky") && s.projectiles.component.empty()) {
        projectiles *= 2.0;
        r.breakdown.add("Speed", std::format("Payback: each projectile hits again on its return, {:g} hits a cast", projectiles));
    }
    r.projectiles = projectiles;
    firedProjectiles = fired;
    if (fired > 1.0 && !s.projectiles.componentQuantity)
        r.breakdown.add("Speed", std::format("{:g} projectiles fired, {:g} hit the dummy{}", fired, projectiles,
                                             shotgun ? std::format(" (Shotgun Effect, later ones at {:g}%)", 100.0 - falloffPct)
                                                     : s.projectiles.autoAim ? " (auto-aimed, all at full)" : " (no Shotgun Effect)"));
    r.doubleDamageChance = std::min(1.0, base("DoubleDamageChance") / 100.0);
    r.tripleDamageChance = std::clamp(base("TripleDamageChance") / 100.0, 0.0, 1.0);
    r.quadrupleShare = flagSet("QuadrupleFromOverflow") ? std::clamp(base("DoubleDamageChance") / 100.0 - 1.0, 0.0, 1.0) : 0.0;
    multipleDamage = multipleDamageNow();

    // Unfired bolts: the bolts of every cast still condensing when a bolt launches, its own cast included (see
    // docs/mechanics/homing_frost_bolt.md). ASSUMED (owner, 2026-10-27, to test further): a dummy test with 2
    // projectiles met Frost Barb's "at least 6 unfired Frost Bolts" (2T without Frost Barb, 2.8T with T1, 3.2T with
    // T0), which counting later casts only (4 bolts) does not. Each Tangle's copies of the bolts count too (owner,
    // 2026-10-30: a 1-projectile, 4-Tangle build's sheet loses additional damage when Frost Barb's 6-bolt line is taken
    // off).
    if (s.projectiles.condensationTime > 0 && !cfg.var("unfired bolts")) {
        const double condense = s.projectiles.condensationTime / (1.0 + s.projectiles.condensationCastSpeedEfficiency * castInc / 100.0);
        const double castsCondensing = std::floor(r.castsPerSecond * condense) + 1.0;
        cfg.vars["unfired bolts"] = std::min<double>(kUnfiredBoltHoldCap, fired * r.tangles * castsCondensing);
    }
    r.unfiredBolts = cfg.varOr("unfired bolts", 0.0);
    // "+N Penetration(s)" lines (Stasis Vault's "always Penetrate" is not one of them, owner), here because Frost Barb's
    // needs the unfired bolts.
    if (!cfg.var("projectile penetrations")) cfg.vars["projectile penetrations"] = std::max(0.0, base("ProjectilePenetrations"));
    // Later hits' coefficient: (100 - falloff)%, times "base damage coefficient for subsequent effects of Shotgun
    // Effect" bonuses (owner's reading: multiplicative).
    laterHit = (1.0 - falloffPct / 100.0) * db.more({"ShotgunSubsequent"}, ctx);
    if (blitzShare > 0.0) {
        laterHit *= blitzShare;
        r.breakdown.add("Speed", std::format("Blitz Strike: Shotgun Effect {:.0f}% of the time", blitzShare * 100.0));
    }
}

// Sweeping Fury (a prism's core, owner 2026-12-04): "On hit, Main Ranged Horizontal Projectile Skills have a 100% chance to
// cast an additional Main Skill, whose projectiles fire in a ring and deal -60% additional damage ... Does not affect
// Sentry Skills, Vertical Skills, and Channeled Skills": one more cast a cast, at 40% damage, that triggers no other. With
// no Shotgun Effect one of its projectiles hits the dummy; with one, Config "sweeping fury projectiles hitting dummy" (1 by
// default), the first at full and later ones at the Shotgun falloff (ASSUMED), apart from the main cast's hits.
void CalcContext::sweepingFury() {
    const double weight = base("SweepingFuryRing");
    constexpr TagMask needs = bit(SkillTag::Ranged) | bit(SkillTag::Horizontal) | bit(SkillTag::Projectile);
    constexpr TagMask excluded = bit(SkillTag::Sentry) | bit(SkillTag::Vertical) | bit(SkillTag::Channeled);
    if (weight <= 0.0 || !isMain || sentry || (s.tags & needs) != needs || (s.tags & excluded)) return;
    const double ring = shotgunOn ? std::max(1.0, cfg.varOr("sweeping fury projectiles hitting dummy", 1.0)) : 1.0;
    const double hits = weight * (1.0 + (ring - 1.0) * laterHit);
    r.hitsPerCast += hits;
    r.breakdown.add("Speed", std::format("Sweeping Fury: a ring cast a cast, {:g} of its projectiles on the dummy: +{:.2f} hits' worth",
                                         ring, hits));
}

// Fallen Star: Starfall (owner, 2026-12-08, its card and hover): every Comet that hits gives a Charge, the giant Comet's
// two hits too; at N Charges it drops a giant Comet that hits twice over 0.4 s at the line's additional Hit Damage. So
// a wave's Comets bring projectiles / (N - 2) giant Comets. ASSUMED: both its hits in full (one Comet, no Shotgun
// falloff), and the Comets' other bonuses (barrage waves) reach it as they reach the Comets.
void CalcContext::starfall() {
    const double charges = base("StarfallCharges");
    if (charges <= 2.0) return;
    const double giants = projectiles / (charges - 2.0);
    const double worth = giants * 2.0 * (1.0 + base("StarfallDamage") / 100.0);
    r.hitsPerCast += worth;
    r.breakdown.add("Speed", std::format("Starfall: {:g} Comet hits a wave, a giant Comet (2 hits) every {:g} Charges: +{:.3f} hits' worth",
                                         projectiles, charges, worth));
}

// Whirlwind Blade (owner's clip, 2026-12-08): each cast's blades hit the dummy once on the way (the cast's hits as worked
// out, Unsheath's "+X% additional Hit Damage when the Projectiles are flying" on these only), then stop on it and hit every
// card interval, rounded up to whole 1/30 s frames (0.25 s -> 8 frames: 16 video frames in the clip), until recalled after
// the card's 5 s; the next cast comes a cast time later. With 2 or more blades every blade's tick takes the Shotgun falloff,
// the first too (the clip's 3 blades: about 25% each; the owner: maybe a game bug, Config "whirlwind blade shotgun bug").
// ASSUMED: no hit on the way back.
// Lightning Storm (owner's test, 2026-12-26): a storm strikes every 0.5 s for its 5 s, 10 hits; Skill Duration makes it more,
// Cast Speed changes nothing, and each new storm strikes beside the ones still there, up to the card's 40.
// Surging Thunder (owner, 2026-12-08): "+X% additional damage for every S s duration, stacks up to N" counts each storm's own
// age, from 0 at its cast. A storm's strikes share its cast's crit roll (owner, the same day), as
// Blizzard's waves do. ASSUMED: the first strike lands at the cast (age 0); past 40 the oldest storm goes.
void CalcContext::stormStrikes() {
    double per = 0.0, step = 0.0, cap = 0.0;
    for (const Mod& m : db.mods()) {
        if (m.stat != "StormAgeDamage" || !db.applies(m, ctx)) continue;
        const auto slash = m.group.find('/');
        if (slash == std::string::npos) continue;
        per += m.value;
        step = std::stod(m.group.substr(0, slash));
        cap = std::stod(m.group.substr(slash + 1));
    }
    constexpr double kStrikeEvery = 0.5, kLasts = 5.0, kMaxStorms = 40.0;
    double lasts = kLasts * std::max(0.0, 1.0 + db.sum(ModType::Increased, {"SkillEffectDuration"}, ctx) / 100.0) *
                   db.more({"SkillEffectDuration"}, ctx);
    if (const double up = r.castsPerSecond * lasts; up > kMaxStorms) lasts *= kMaxStorms / up;
    double sum = 0.0;
    int strikes = 0;
    for (double age = 0.0; age < lasts - 1e-9; age += kStrikeEvery, ++strikes)
        sum += 1.0 + (step > 0.0 ? per / 100.0 * std::min(cap, std::floor(age / step + 1e-9)) : 0.0);
    if (strikes == 0) return;
    // Its base radius grows along with its damage, the same number in the same line.
    if (step > 0.0) stormWidening = per * std::min(cap, std::floor((strikes - 1) * kStrikeEvery / step + 1e-9));
    r.hitsPerCast *= sum;
    projectiles *= strikes;   // hits landing a cast, for ailments and on-hit effects
    // The Dummy lands them one by one, as a Barrage's waves, 16 game frames apart (owner's clip, 2027-01-02), one more than the card's 0.5 s.
    constexpr double kLandEvery = 16.0 / 30.0;
    r.barrageWaves.fixed = strikes;
    r.barrageWaves.gap = kLandEvery;
    r.barrageWaves.bonus = step > 0.0 ? per / 100.0 * kStrikeEvery / step : 0.0;
    r.breakdown.add("Hits", std::format("A storm strikes every {:g} s for {:.3g} s: {} hits a cast, {:.3g} storms at once", kStrikeEvery, lasts,
                                        strikes, r.castsPerSecond * lasts));
    if (per > 0.0) r.breakdown.add("Hits", std::format("Surging Thunder: x{:.3f} on average over a storm's strikes", sum / strikes));
}

// Sparkle's hits on the dummy from so many metres away, at a Projectile Speed (1 = its own), fitted on the owner's clips
// (2026-12-09; metres from the dummy's 4 m and 6 m rings). It leaves 0.8 m in front of you, covers 8.4 m slowing evenly to a
// stop 1.1 s after the cast, and hits every 0.25 s (whole 1/30 s frames: 8) from the moment the dummy is within 1.8 m,
// until it goes out after its 1.5 s. Projectile Speed adds or takes a flat share of its launch speed all along, so a slower
// one turns and comes back. The clips: 2 hits from 4.5 m, 3 from 7.3 m, 5 from 7.6 m and 4 from 8.5 m; at 80% speed 5 from 6.1 m and 6
// from 4.6 m. Strobe and Static Electricity shorten the interval and the 1.5 s.
namespace {
struct SparkleHits {
    int moving = 0, still = 0;   // still: the stationary one's hits, were it left where this one goes out
};
SparkleHits sparkleHitsFrom(double metres, double speed, double interval, double lasts) {
    constexpr double kAhead = 0.8, kTravel = 8.4, kStops = 1.1, kReach = 1.8, kStep = 1.0 / 60.0;
    // In 1/60 s; the clips show the moving one 2 past its time.
    const int every = 2 * std::max(1, static_cast<int>(std::ceil(interval * 30.0 - 1e-6)));
    const int life = static_cast<int>(std::lround(lasts * 60.0)), steps = life + 2;
    const double launch = 2.0 * kTravel / kStops;
    const auto at = [&](int f) {
        const double t = f * kStep, left = 1.0 - std::min(t, kStops) / kStops;
        return kAhead + kTravel * (1.0 - left * left) + (std::max(0.0, speed) - 1.0) * launch * t;
    };
    SparkleHits hits;
    for (int f = 0, next = 0; f <= steps; ++f) {
        if (f < next || std::abs(metres - at(f)) > kReach) continue;
        ++hits.moving;
        next = f + every;
    }
    // Static Electricity's (owner's clip, 2026-12-09): it lasts as long as the moving one and first hits 4 steps in
    // (5 hits at 1.2 s, twice).
    constexpr int kFirst = 4;
    if (life >= kFirst && std::abs(metres - at(steps)) <= kReach) hits.still = 1 + (life - kFirst) / every;
    return hits;
}
} // namespace

// Sparkle: Config "metres from the dummy" says where you stand (unset: where it hits most), "sparkle hits a cast" sets the
// count itself. ASSUMED: Skill Area does not change its reach.
void CalcContext::sparkleHits() {
    if (!s.is("Sparkle")) return;
    const double speed = (1.0 + db.sum(ModType::Increased, {"ProjectileSpeed"}, ctx) / 100.0) * db.more({"ProjectileSpeed"}, ctx);
    const double interval = 0.25 - base("SparkleIntervalCut");
    const double lasts = 1.5 * std::max(0.0, 1.0 + base("SparkleFlightDuration") / 100.0);
    const double chance = std::clamp(base("SparkleStillChance") / 100.0, 0.0, 1.0);
    const auto hitsFrom = [&](double from) {
        const SparkleHits n = sparkleHitsFrom(from, speed, interval, lasts);
        return n.moving + chance * n.still;
    };
    double metres = 0.0, count = 0.0;
    if (const auto set = build.config.var("metres from the dummy")) {   // cfg holds the 4 m default
        metres = *set;
        count = hitsFrom(metres);
    } else {
        // The middle of the first stretch with the most hits.
        int last = 0, first = 0;
        for (int d = 1; d <= 200; ++d) {   // 0.1 m steps
            const double n = hitsFrom(d * 0.1);
            if (n > count + 1e-9) {
                count = n;
                first = last = d;
            } else if (std::abs(n - count) < 1e-9 && d == last + 1) last = d;
        }
        metres = std::round((first + last) * 0.5) * 0.1;
        // What the Config tab's Position box shows as assumed.
        cfg.vars["metres from the dummy"] = metres;
        (void)cfg.var("metres from the dummy");
    }
    if (chance > 0.0)
        r.breakdown.add("Hits", std::format("Static Electricity: {:g}% chance of a still Sparkle, {:d} hits", chance * 100.0,
                                            sparkleHitsFrom(metres, speed, interval, lasts).still));
    const double hits = std::max(0.0, cfg.varOr("sparkle hits a cast", count));
    r.hitsPerCast *= hits;
    r.breakdown.add("Hits", std::format("Sparkle: {:g} hits a cast from {:.1f} m at x{:.3g} Projectile Speed", hits, metres, speed));
}

void CalcContext::bladeStay() {
    const double interval = s.projectiles.stayInterval, stay = s.projectiles.stayDuration;
    if (interval <= 0.0 || stay <= 0.0 || r.castsPerSecond <= 0.0) return;
    constexpr double kFrame = 1.0 / 30.0;
    // Swift Slash (owner, 2026-12-08): its seconds add to the card's interval, then Cast Speed (increased and additional)
    // shortens it.
    double raw = interval + std::max(0.0, base("BladeIntervalAdd"));
    if (flagSet("BladeIntervalCastSpeed")) raw /= (1.0 + castInc / 100.0) * castMore;
    const double tick = std::max(kFrame, std::ceil(raw / kFrame - 1e-6) * kFrame);
    const double ticks = std::floor(stay / tick + 1e-9);
    const bool bug = !cfg.flags.contains("whirlwind blade shotgun bug") || cfg.flag("whirlwind blade shotgun bug");
    const double perTick = projectiles >= 2.0 && shotgunOn && bug ? projectiles * laterHit : r.hitsPerCast;
    // Sharpen (owner, 2026-12-08): each hit by the blade's age, its flight counted (Config "whirlwind blade flying time",
    // 0.3 s from the owner's clip: 15-18 frames from leaving him to the first hit).
    auto aged = [&](double age) {
        double bonus = 0.0;
        for (const Mod& m : db.mods()) {
            if (m.stat != "BladeAgeDamage" || !db.applies(m, ctx)) continue;
            const auto slash = m.group.find('/');
            const double step = std::stod(m.group.substr(0, slash)), cap = std::stod(m.group.substr(slash + 1));
            bonus += m.value * std::min(cap, std::floor(age / step + 1e-9));
        }
        return 1.0 + bonus / 100.0;
    };
    const double flight = cfg.varOr("whirlwind blade flying time", 0.3);
    double tickWorth = 0.0;
    for (int j = 1; j <= static_cast<int>(ticks); ++j) tickWorth += aged(flight + j * tick);
    const double flying = r.hitsPerCast * (1.0 + std::max(0.0, base("FlyingHitDamage")) / 100.0) * aged(flight);
    r.hitsPerCast = flying + tickWorth * perTick;
    r.castsPerSecond = 1.0 / (stay + 1.0 / r.castsPerSecond);
    r.breakdown.add("Speed", std::format("Blades stay {:g} s on the dummy, hitting every {:.3f} s: 1 + {:g} hits ({:.3g} worth a tick), a "
                                         "cast every {:.3f} s",
                                         stay, tick, ticks, perTick, 1.0 / r.castsPerSecond));
}

void CalcContext::projectileHits() {
    r.hitsPerCast = 1.0 + (projectiles - 1.0) * laterHit;
    explosionBonuses();
    sweepingFury();
    starfall();
    // Chain Lightning: Web of Lightning with Merge (owner, 2026-12-08): a chain for each Jump, all of them on the one dummy,
    // the first in full and the rest at Merge's falloff. Either alone changes nothing on one dummy, and the skill's own
    // Jumps never hit it again.
    if (const double merge = base("ChainsMerge"); merge > 0.0 && flagSet("ChainPerJump") && jumps > 0.0) {
        r.hitsPerCast += jumps * (1.0 - merge / 100.0);
        r.breakdown.add("Speed", std::format("Web of Lightning and Merge: {:g} more chains on the dummy, x{:.2f} each", jumps,
                                             1.0 - merge / 100.0));
    }
    // Thunder Core (owner, 2026-10-30): with the player by its Sentry each Jump hits the dummy again, at the card's
    // Shotgun falloff; Lightning Lasso fires its bolts instead (2, +1 at the dummy while it is Numbed, up to its cap),
    // all on the dummy.
    if (const double lasso = base("LassoBolts"); lasso > 0.0) {
        double cap = lasso;
        for (const Mod& m : db.mods())
            if (m.stat == "LassoBolts" && db.applies(m, ctx)) cap = std::stod(m.group);
        const double bolts = std::min(cap, lasso + (cfg.flag("numbed") ? 1.0 : 0.0));
        r.hitsPerCast = 1.0 + (bolts - 1.0) * laterHit;
        r.breakdown.add("Speed", std::format("Lightning Lasso: {:g} bolts a cast, later ones x{:.2f}", bolts, laterHit));
    } else if (s.projectiles.jumpsRepeat && jumps > 0.0) {
        r.hitsPerCast += jumps * laterHit;
        r.breakdown.add("Speed", std::format("{:g} Jumps back at the dummy, x{:.2f} each", jumps, laterHit));
    } else if (flagSet("JumpOffGround") && jumps >= 2.0) {
        // Ice Lances: Rebound (owner, 2026-12-07): off the ground, back at the dummy, off the ground...: every second Jump
        // hits it again, at the card's Shotgun falloff.
        const double back = std::floor(jumps / 2.0 + 1e-9);
        r.hitsPerCast += back * laterHit;
        r.breakdown.add("Speed", std::format("Rebound: {:g} Jumps, {:g} back at the dummy off the ground, x{:.2f} each", jumps, back, laterHit));
    }
    // Returning Projectiles that "hit the enemies on their path again" (owner, 2026-11-03): the projectiles that landed
    // come back as new projectiles, one at full damage and the rest at the Shotgun falloff, so the cast's hits come twice;
    // "Returning Projectile Damage" scales only the returning ones.
    // A return chance (owner: any return means they hit again): that share of the projectiles comes back.
    const double returning = flagSet("ReturningProjectiles") ? 1.0 : std::clamp(base("ReturnChance") / 100.0, 0.0, 1.0);
    double back = 0.0;
    returnInstances = 0.0;
    // Projectiles fired on another part's hit (Frost Spike's Icy Blades): only they come back, not the thrust, and with
    // none on the dummy nothing hits it again.
    const std::string& part = s.projectiles.component;
    const bool fromPart = !part.empty() && !s.projectiles.componentQuantity && !s.projectiles.embersOnTarget &&
                          s.attackComponents.size() > 1 && part != s.attackComponents.front().name;
    if ((s.tags & bit(SkillTag::Projectile)) && !s.projectiles.cannotReturn && returning > 0.0 &&
        !(fromPart && partProjectileHits <= 0.0)) {
        back = returning * db.more({"ReturningProjectileDamage"}, ctx);
        returnInstances = returning;
        r.breakdown.add("Speed", std::format("Returning Projectiles hit again ({:.0f}% return): x{:.2f} hits' worth per cast",
                                             returning * 100.0, 1.0 + back));
    }
    // ASSUMED: a Return and a Recall are passes of their own, so their hits add.
    back += recalledPasses();
    if (fromPart)
        partProjectileHits *= 1.0 + back;
    else
        r.hitsPerCast *= 1.0 + back;
    r.returnPasses = returnInstances;
    r.returnWorth = back;
}

// Stasis Vault (Spacetime Dictator; owner, 2026-11-10): while it is up (Config "stasis vault active", on unless unticked),
// every Projectile of a Clockwork Core skill Recalls at the vault's edge, once (+1 a Jump, up to +2, with I Will
// Hunt You Down), unless its card says it cannot be Recalled, and hits the dummy again on the way back, as a returning
// one does; "Recalled Projectiles" lines scale those hits. I Come to Claim My Due: each Recall adds its stacks of
// Centralization, each set lasting 4 s on its own and the oldest refreshed at the cap, so the stacks held are the
// ones gained in the last 4 s, up to the cap. ASSUMED: every fired Projectile (Tangles' too) reaches the edge, and
// each Recall past the first brings it back again. Returns the recalled hits, as a share of the cast's.
double CalcContext::recalledPasses() {
    if (!flagSet("SpacetimeDictator") || !(s.tags & bit(SkillTag::ClockworkCore)) || !(s.tags & bit(SkillTag::Projectile)) ||
        s.projectiles.cannotRecall || !cfg.flag("stasis vault active"))
        return 0.0;
    const double recalls = 1.0 + std::max(0.0, std::floor(base("MaxRecallCount")));
    const double more = db.more({"RecalledProjectileDamage"}, ctx);
    returnInstances += recalls;
    if (const double perRecall = base("CentralizationPerRecall"); perRecall > 0.0 && !cfg.var("centralization stacks")) {
        const double recallsPerSecond = r.castsPerSecond * r.tangles * firedProjectiles * recalls;
        cfg.vars["centralization stacks"] = std::min(base("MaxCentralization"), std::floor(perRecall * recallsPerSecond * kRecentlySeconds));
        r.breakdown.add("Buffs", std::format("Centralization: {:.1f} Recalls a second, {:g} stacks", recallsPerSecond, cfg.vars["centralization stacks"]));
    }
    r.breakdown.add("Speed", std::format("Stasis Vault: Projectiles Recalled {:g} time(s), hitting again at x{:.2f}", recalls, more));
    return recalls * more;
}

// "For each time it was cast recently" (Forking Thunder: Swift Bolt): the skill's casts of the last 4 s, Spell Burst's
// casts included (owner, 2026-11-11).
void CalcContext::castsRecently() {
    spellProjectilesRecently();   // Counts.cpp
    if (cfg.var("skill casts recently") || !readsVar("skill casts recently")) return;
    const double casts = r.castsPerSecond + r.spellBurstsPerSecond * std::max(0.0, r.spellBurstCasts - 1.0);
    cfg.vars["skill casts recently"] = casts * kRecentlySeconds;
    r.breakdown.add("Buffs", std::format("Cast {:.1f} times in the last {:g} s", casts * kRecentlySeconds, kRecentlySeconds));
}

// Forking Thunder (owner, 2026-10-30): the spear hits the dummy with all its forks left ("for each remaining fork"),
// then forks into 2 (+ Projectile Quantity, up to +6) projectiles that miss the dummy, each forking again at max
// distance, up to the card's forks in all. "For each Projectile generated by this skill recently" counts the forked
// ones, not the spear, over the last 4 s (Spell Burst casts included).
void CalcContext::forkingThunder() {
    if (s.projectiles.forks > 0 && s.projectiles.forkProjectiles > 0.0) {
        const double perFork = s.projectiles.forkProjectiles + std::clamp(std::floor(base("ProjectileQuantity")), 0.0, s.projectiles.forkQuantityCap);
        double generated = 0.0, forkGeneration = 1.0;
        for (int i = 0; i < s.projectiles.forks; ++i) generated += (forkGeneration *= perFork);
        const double casts = r.castsPerSecond + r.spellBurstsPerSecond * (r.spellBurstCasts - 1.0);
        if (!cfg.var("remaining forks")) cfg.vars["remaining forks"] = s.projectiles.forks;
        if (!cfg.var("projectiles generated recently"))
            cfg.vars["projectiles generated recently"] = generated * casts * kRecentlySeconds;
        r.breakdown.add("Forks", std::format("{:g} forks of {:g} projectiles: {:g} forked projectiles per cast, {:.1f} in the last "
                                             "{:g} s; the spear hits with {:d} forks left",
                                             static_cast<double>(s.projectiles.forks), perFork, generated, generated * casts * kRecentlySeconds,
                                             kRecentlySeconds, s.projectiles.forks));
    }
}


// Triple Damage is rolled first; a hit that is not Triple can be Double, and with the overflow line a Double is
// Quadruple at the Double chance past 100% (owner, 2026-11-03). Read under the current Config, so a combo stage's
// own lines count ("+1.8% Double Damage Chance for Combo Finishers for every 1 Combo Point(s) consumed").
double CalcContext::multipleDamageNow() {
    const double dbl = std::min(1.0, base("DoubleDamageChance") / 100.0);
    const double triple = std::clamp(base("TripleDamageChance") / 100.0, 0.0, 1.0);
    const double quadruple =
        flagSet("QuadrupleFromOverflow") ? std::clamp(base("DoubleDamageChance") / 100.0 - 1.0, 0.0, 1.0) : 0.0;
    return triple * 3.0 + (1.0 - triple) * (1.0 + dbl * (1.0 + 2.0 * quadruple));
}

// Split Firebolt (its card): "the fireball forks into 3 small fireballs", more with Split; Focal Point counts them. On one
// dummy only the fireball's explosion hits, the small ones fly off past it (owner's screenshot, 2026-12-23): one hit a cast.
void CalcContext::smallFireballs() {
    constexpr double kSmallFireballs = 3.0;
    cfg.vars["forked small fireballs"] = kSmallFireballs + base("SmallFireballs");
}

// Fire Burst: Converge: "When the supported skill is triggered by its own Critical Strike, explodes 2 additional time(s)": the
// casts Violent Blast triggers (Speed.cpp triggeredCasts: one for each cast that crits). ASSUMED: each explosion a full hit.
void CalcContext::convergeExplosions() {
    const double more = base("CritTriggerExplosions"), crit = std::clamp(cfg.varOr("crit chance", 0.0), 0.0, 1.0);
    if (more <= 0.0 || crit <= 0.0) return;
    const double average = (1.0 + crit * (1.0 + more)) / (1.0 + crit);   // explosions a cast, your own and the triggered
    r.hitsPerCast *= average;
    projectiles *= average;
    r.breakdown.add("Speed", std::format("Converge: the triggered casts explode {:g} times, {:.3g} explosions a cast on average", 1.0 + more, average));
}

// Hammer of Ash on one enemy (owner's clips and tests, 2026-12-05). A use hits it once unless it consumes a Demolisher
// Charge: with the pummel in range only the pummel lands, out of range one Ember (its Embers never shotgun, and the
// pummel keeps them off the enemy it hits). A charged use's Embers deal nothing themselves; each fired Ember explodes,
// and the explosions shotgun with the pummel: after the pummel every explosion is a later hit (the falloff), with no
// pummel the first explodes in full. Config "out of hammer of ash pummel range"; "hammer of ash embers hitting the
// dummy" sets how many explosions land (all fired by default, Quantity bonuses counted). How far the dummy stands decides both too
// (owner's clips, 2027-01-01; ashAreas in Areas.cpp): past the pummel's reach it misses, and close up only the first Ember lands.
TOB_NOINLINE void CalcContext::hammerOfAshHits(double fired, bool shotgun, double falloffPct) {
    const AshAreas area = ashAreas();
    const bool inRange = area.pummelReaches && !cfg.flag("out of hammer of ash pummel range");
    // Blast Quake (owner's clip, 2026-12-23_2000): the Embers fly through and explode 3 times along their way (1 + 2 more), and 2
    // of the sets reach the dummy, from afar and next to it. More Skill Area may bring the third in (open): Config "blast quake
    // explosion sets hitting".
    const double sets = 1.0 + std::max(0.0, base("BlastQuakeExplosions"));
    const double setsHitting = sets > 1.0 ? std::clamp(std::floor(cfg.varOr("blast quake explosion sets hitting", 2.0)), 0.0, sets) : 1.0;
    // Blast Quake's Embers go off along their way, next to the dummy too, so its sets stand as counted.
    const double reaching = area.sideEmbersReach || sets > 1.0 ? fired : std::min(1.0, fired);
    const double landing = std::clamp(cfg.varOr("hammer of ash embers hitting the dummy", reaching), 0.0, fired) * setsHitting;
    const double later = shotgun ? (1.0 - falloffPct / 100.0) * db.more({"ShotgunSubsequent"}, ctx) : 1.0;
    pummelHits = inRange ? 1.0 : 0.0;
    explosionsFired = fired * sets;
    explosionsLanding = landing;
    partProjectileHits = inRange ? 0.0 : std::min(1.0, fired);
    explosionHits = inRange ? landing * later : landing < 1.0 ? landing : 1.0 + (landing - 1.0) * later;
    r.breakdown.add("Speed", std::format("{:g} Embers a use; uncharged: {}; charged: {}{:g} explosions, {:.3g} hits' worth", fired,
                                         inRange ? "the pummel" : "1 Ember", inRange ? "the pummel and " : "", landing,
                                         explosionHits));
}

namespace {
// The average of the best of `rolls` whole rolls from lo to hi.
double bestOfAverage(double lo, double hi, int rolls) {
    const int a = static_cast<int>(lo), b = static_cast<int>(hi);
    if (b <= a) return lo;
    const double n = b - a + 1;
    double mean = 0.0;
    for (int k = a; k <= b; ++k)
        mean += k * (std::pow((k - a + 1) / n, rolls) - std::pow((k - a) / n, rolls));
    return mean;
}
} // namespace

// Moon's Dawn (owner, 2026-12-07): the Moonblade forks on hit into 1-7 Secondary Moonblades that all hit the dummy, each
// at the card's second part (146-244); Projectile Quantity only makes them bigger. Its forks cannot Return or be
// Recalled, but a returning or Recalled Moonblade is an instance of its own and forks again (owner, 2026-12-07): forks
// come once for each Moonblade instance. ASSUMED: those forks take no Returning or Recalled Projectile Damage. Illumination: "Lucky Damage also affects the
// Projectile Quantity of the supported skill's forks": with Lucky Damage the count is the best of 2 rolls, Very Lucky
// the best of 3. They share one crit roll apart from the Moonblade's (the Dummy; on-crit effects count two rolls).
// ASSUMED: Unlucky Damage does not touch the count.
void CalcContext::moonblades() {
    const double lo = s.projectiles.forkRollMin, hi = s.projectiles.forkRollMax;
    double very = 0.0, lucky = 0.0;
    if (flagSet("ForkCountLucky")) {
        const auto [veryOn, veryShare] = timeShared("VeryLuckyDamage", ctx);
        very = veryOn ? 1.0 : std::clamp(veryShare, 0.0, 1.0);
        const auto [luckyOn, luckyShare] = timeShared("LuckyDamage", ctx);
        lucky = luckyOn ? 1.0 - very : std::clamp(luckyShare, 0.0, 1.0 - very);
    }
    const double count = (1.0 - very - lucky) * bestOfAverage(lo, hi, 1) + lucky * bestOfAverage(lo, hi, 2) +
                         very * bestOfAverage(lo, hi, 3);
    const auto& moon = s.spellParts[0];
    const auto& fork = s.spellParts[1];
    const double moonAvg = rollAverage(moon.min + addedMin, moon.max + addedMax, ctx);
    const double forkAvg = rollAverage(fork.min + addedMin, fork.max + addedMax, ctx);
    if (moonAvg <= 0.0) return;
    const double instances = 1.0 + returnInstances;   // the Moonblade and each of its Returns and Recalls
    const double worth = instances * count * forkAvg / moonAvg;   // the forks of a cast, in Moonblade hits
    const double moonHits = r.hitsPerCast;
    r.hitsPerCast += worth;
    r.forks = {worth / r.hitsPerCast, lo, hi, count, lucky, very, instances};
    r.breakdown.add("Forks", std::format("Secondary Moonblades: {:.2f} a Moonblade ({:g}-{:g}{}), {:.2f} Moonblades a cast, each fork "
                                         "x{:.3f} a Moonblade hit: x{:.3f} hits' worth a cast ({:.2f} the Moonblades')",
                                         count, lo, hi, very > 0.0 ? ", Very Lucky" : lucky > 0.0 ? ", Lucky" : "", instances,
                                         forkAvg / moonAvg, r.hitsPerCast, moonHits));
}

// Psionic Missile's supports (owner, 2026-12-07). Convergence: "+15% additional damage for subsequent projectile
// explosions in the same skill cast for each projectile fired, up to 5 time(s)": the k-th explosion after the first
// takes +15% x min(k, 5), on top of its Shotgun falloff. Emission: "Generates a pulse after all projectiles ... land,
// dealing additional damage once. Pulse Damage is equal to 150% of Explosion Damage": one more projectile hit a cast at
// 150% of a full explosion.
void CalcContext::explosionBonuses() {
    for (const Mod& m : db.mods()) {
        if (m.stat != "SubsequentExplosionDamage" || m.group.empty() || !db.applies(m, ctx)) continue;
        const double cap = std::stod(m.group);
        double extra = 0.0;   // the later explosions' bonus, in full hits
        for (int k = 1; k < static_cast<int>(std::ceil(projectiles - 1e-9)); ++k) {
            const double share = std::min(1.0, projectiles - k);   // a fraction of a missile lands at its share
            extra += share * laterHit * m.value / 100.0 * std::min(static_cast<double>(k), cap);
        }
        r.hitsPerCast += extra;
        if (extra > 0.0)
            r.breakdown.add("Speed", std::format("Subsequent explosions +{:g}% each per missile before (up to {:g}): +{:.3f} hits' worth",
                                                 m.value, cap, extra));
    }
    if (const double pulse = base("PulseDamage"); pulse > 0.0) {
        r.hitsPerCast += pulse / 100.0;
        r.breakdown.add("Speed", std::format("A pulse after the missiles land: +{:g}% of an explosion", pulse));
    }
}

// Hound's Fangs (owner, 2026-12-07). Each cast fires a Small Fang at the dummy and gains a Bite Charge; the 10th fires a
// Small Fang and a Massive Fang (2083-3124) together and the stacks go back to 0: a cycle of 10 casts.
// Volley: the 10th fires 10 more Small Fangs instead of the Massive Fang, all on the dummy at full damage.
// Sharp Teeth (without Volley; with it, it does nothing): the 10th fires only a Massive Fang, and every cast stays a
// Massive Fang until its 2 s run out, at -30% additional Cast Speed, gaining no stacks.
// Bone Piercer's Impale (tlidb hover): each hit adds a stack (up to 5) that later Small Fangs take as +8% additional
// damage each (multiplied); a Massive Fang removes them for +10% additional each. A cycle's Small Fangs see 0, 1, 2, 3,
// 4, then 5 stacks, the Massive Fang 5; with Volley they stay at 5. Pounce's "+X% additional Damage for Massive Fangs".
// The cast's worth is in Small Fang hits; with Sharp Teeth the casts a second are the cycle's.
// ASSUMED: Sharp Teeth's window starts with the 10th cast and holds max(1, 2 s x 0.7 x the cast rate) Massive Fangs
// (at least the 10th, however slow); only the first takes Impale's stacks (a Massive Fang leaves none).
void CalcContext::houndsFangs() {
    const double t = s.biteThreshold;
    const auto& small = s.spellParts[0];
    const auto& massive = s.spellParts[1];
    const double smallAvg = rollAverage(small.min + addedMin, small.max + addedMax, ctx);
    if (smallAvg <= 0.0 || t < 1.0) return;
    const double massiveWorth = rollAverage(massive.min + addedMin, massive.max + addedMax, ctx) / smallAvg *
                                db.more({"MassiveFangDamage"}, ctx);
    const bool impale = flagSet("ImpaleOnHit");
    constexpr double kImpaleMax = 5.0, kImpaleSmall = 0.08, kImpaleMassive = 0.10;
    auto smallSeeing = [&](double stacks) { return impale ? std::pow(1.0 + kImpaleSmall, std::min(stacks, kImpaleMax)) : 1.0; };
    auto massiveSeeing = [&](double stacks) { return impale ? 1.0 + kImpaleMassive * std::min(stacks, kImpaleMax) : 1.0; };
    auto smallRun = [&](int n) {   // n Small Fangs from 0 stacks
        double sum = 0.0;
        for (int i = 0; i < n; ++i) sum += smallSeeing(i);
        return sum;
    };
    const double volley = base("VolleyFangs");
    const double window = base("MassiveFangWindow");
    const int n = static_cast<int>(t);
    double worth = 0.0, casts = t, seconds = t / std::max(1e-9, r.castsPerSecond);
    std::string how;
    if (volley > 0.0) {
        worth = (t + volley) * smallSeeing(kImpaleMax);   // the stacks stay at their max
        how = std::format("Volley: every {:g}th cast fires {:g} more Small Fangs", t, volley);
    } else if (window > 0.0) {
        double slow = 0.0;
        for (const Mod& m : db.mods())
            if (m.stat == "MassiveFangWindow" && db.applies(m, ctx) && !m.group.empty()) slow = std::stod(m.group);
        const double rate = std::max(1e-9, r.castsPerSecond), slowRate = rate * std::max(0.05, 1.0 + slow / 100.0);
        const double massives = std::max(1.0, window * slowRate);
        casts = (t - 1.0) + massives;
        seconds = (t - 1.0) / rate + std::max(window, massives / slowRate);
        worth = smallRun(n - 1) + massiveWorth * (massiveSeeing(t - 1.0) + (massives - 1.0));
        r.castsPerSecond = casts / seconds;
        how = std::format("Sharp Teeth: {:g} Small Fang casts, then {:.2f} Massive Fangs in {:g} s at {:+g}% Cast Speed", t - 1.0,
                          massives, window, slow);
    } else {
        worth = smallRun(n) + massiveWorth * massiveSeeing(t);
        how = std::format("every {:g}th cast also fires a Massive Fang", t);
    }
    r.hitsPerCast *= worth / casts;
    r.breakdown.add("Speed", std::format("Hound's Fangs: {}; a Massive Fang x{:.2f} a Small Fang{}: x{:.3f} hits' worth a cast, "
                                         "{:.2f} casts/s", how, massiveWorth, impale ? ", Impale" : "", worth / casts, r.castsPerSecond));
}

} // namespace tob::calc
