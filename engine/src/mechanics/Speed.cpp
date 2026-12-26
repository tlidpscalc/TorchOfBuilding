// Cast speed, Mobility skills, triggered casts.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"
#include "SkillUse.h"

namespace tob::calc {

static constexpr double kLeapInPlace = 2.67;   // leapInPlace

// Mobility Skills (owner, 2026-10-28). With Config "used mobility skill recently" the player casts the equipped
// Mobility Skill just often enough to keep its effects up: once per 4 s ("recently"; the "for 4-5 s after using a
// Mobility Skill" buffs stay up too). Each cast takes its cast time from the main skill; its own damage is not
// counted. A Mobility main skill counts every cast. Only a main skill cast by hand loses time: not one cast by
// Clockwork Core, an Activation Medium (other than Still Attack and Motionless) or a Blessing trigger (owner).
// An Attack Mobility Skill attacks at the weapons' speed with the build's Attack Speed bonuses, its increased bonus
// falling off as below (a spell at its card's Cast Speed); Config "mobility cast time" sets the seconds per cast.
// Gale Slash: "This skill's Attack Speed bonus falls off at a rate equal to that of a normal Mobility Skill" (tlidb's
// Mobility manual: "Attack Mobility Skills enjoy a smaller Attack Speed bonus than the actual bonus (Base Attack Speed is
// not affected)"). The first 0.1 s of an attack at the weapon's speed is not shortened by the increased bonus; the
// additional bonuses shorten all of it (owner, 2026-11-25: the logged in-game speeds to every digit, 1.5 and 1.665 /s
// weapons from -2% to +246%, and the six sheet shots of 2026-11-20 on a 1.35 /s weapon, within rounding). Soaring stops it.
// Every Attack Mobility Skill falls off the same way (owner, 2026-12-04: Groundshaker with Wrathful Vault's Mobility
// tag, "since it's a mobility skill"), the ruled 0.1 s unless its movement has its own numbers below.
// Wrathful Vault's jump and Rumbling Thunder's charge (owner, 2026-12-04, "add it"): the same curve with a longer part
// the increased bonus does not shorten, plus a part no Attack Speed shortens: seconds a cast = (u + (1 / weapons' speed
// - u) / increased) / additional + fixed. ASSUMED: fitted to in-game sheet readings, not a ruling.
//  - Wrathful Vault: u 0.135 s, fixed 0.020 s. The owner's sheets (1.59 and 1.83 /s weapons, one and two hands, +4% to
//    +220% increased, additional up to 1.40) and a player's panel readings (Discord, 2026-12-04, 2.04 /s weapon,
//    additional up to 3.0, which shows the fixed part): within 0.5% bar the owner's slowest one-weapon sheets (1.2-1.8%).
//  - Rumbling Thunder: u 0.251 s, fixed 0.015 s. The owner's six sheets (1.83 /s weapon, +54% to +220%, additional up
//    to 1.40): within 0.5%; its fixed part is the less certain (no high additional reading).
// Whether u and the fixed part stay seconds on every weapon is ASSUMED (Wrathful Vault's held on two weapons).
// Wrathful Vault's jumps take whole game frames (1/30 s), in bands of the sheet's rate (owner's twelve clips of
// 2026-12-04/05, sheet 3.1 to 10.9 /s, read frame by frame; distance and Movement Speed change nothing). ASSUMED fit:
//  - below 7.15 /s: ceil(30 x (0.082 + 0.817 / sheet)) frames (every clip's frames; 3.1 /s 11, 4.0 /s 9, 5.3 /s 8,
//    6.0-6.85 /s 7, 7.0-7.12 /s 6);
//  - 7.15 to 10.7 /s: 5 frames (clips 7.18-10.53 /s);
//  - 10.7 to 16.4 /s: 4 frames (clip 10.92 /s; a player's table, Discord 2026-12-04, from 10.45-10.79 /s);
//  - from 16.4 /s: 3 frames (that table, 16.0-16.9 /s; no clip).
// The sheet keeps the sheet's rate.
// Tests: tests/test_build_attacks.cpp; docs/mechanics/needs-dummy-testing.md.
namespace {
struct Falloff {
    double unhastened;   // seconds of an attack the increased bonus does not shorten
    double fixed;        // seconds a cast no Attack Speed shortens
};
constexpr Falloff kRuledFalloff{0.1, 0.0};
constexpr Falloff kWrathfulVaultJump{0.135, 0.020};
constexpr Falloff kRumblingThunderCharge{0.251, 0.015};

Falloff falloffOf(const ModDB& db, const EvalContext& c) {
    if (db.flag("WrathfulVaultJump", c)) return kWrathfulVaultJump;
    if (db.flag("RumblingThunderCharge", c)) return kRumblingThunderCharge;
    return kRuledFalloff;
}

// Attacks a second at `speed` (the weapons') with the increased bonus `factor` (1 + bonus), the Mobility falloff in.
double fallenOffSpeed(double speed, double factor, double unhastened) {
    if (speed <= 0.0 || factor <= 0.0) return speed * factor;
    return 1.0 / (unhastened + (1.0 / speed - unhastened) / factor);
}

// Casts a second from attacks a second `rate` (the bonuses in) with `fixed` seconds added to each.
double withFixedTime(double rate, double fixed) {
    return rate > 0.0 && fixed > 0.0 ? 1.0 / (1.0 / rate + fixed) : rate;
}

// Game frames a Wrathful Vault jump takes at the sheet's rate `sheet` (above).
double vaultJumpFrames(double sheet) {
    if (sheet >= 16.4) return 3.0;
    if (sheet >= 10.7) return 4.0;
    if (sheet >= 7.15) return 5.0;
    return std::ceil(kFramesPerSecond * (0.082 + 0.817 / sheet) - 1e-9);
}
} // namespace

bool CalcContext::attackSpeedFallsOff() {
    const bool attackMobility = (s.tags & bit(SkillTag::Attack)) && (s.tags & bit(SkillTag::Mobility));
    return !sentry && (attackMobility || flagSet("MobilityAttackSpeedFalloff")) && !flagSet("NoAttackSpeedFalloff");
}

double CalcContext::weaponsSpeed() const {
    // Both hands attack at the average of the weapons' speeds (owner's sheet: 1.35 and 1.46 swords give
    // 1.405 x bonuses on each hand, whichever hand holds which); with Joined Force or Conspire `weapons` holds the main
    // hand only, so it is that weapon's own speed (owner, 2026-11-25).
    double speed = 0.0;
    for (const WeaponStats& w : weapons) speed += w.attackSpeed / static_cast<double>(weapons.size());
    return speed;
}

// Attacks a second with the increased bonus (in %), before the additional ones.
double CalcContext::increasedAttackSpeed(double speedInc) {
    const double speed = weaponsSpeed(), factor = 1.0 + speedInc / 100.0;
    return attackSpeedFallsOff() ? fallenOffSpeed(speed, factor, falloffOf(db, ctx).unhastened) : speed * factor;
}

// Attacks a second by hand: the increased bonus (in %, falling off) and the additional ones (`more`), then the falloff's
// fixed part.
double CalcContext::handAttackRate(double speedInc, double more) {
    const double rate = increasedAttackSpeed(speedInc) * more;
    return attackSpeedFallsOff() ? withFixedTime(rate, falloffOf(db, ctx).fixed) : rate;
}

double CalcContext::jumpRate(double sheetRate) {
    if (sheetRate <= 0.0 || !attackSpeedFallsOff() || !db.flag("WrathfulVaultJump", ctx)) return sheetRate;
    return kFramesPerSecond / vaultJumpFrames(sheetRate);
}

void CalcContext::attackSpeedFalloff() {
    if (!attackSpeedFallsOff() || weaponsSpeed() <= 0.0) return;
    const double bonus = db.sum(ModType::Increased, {"AttackSpeed", "Speed"}, ctx);
    if (bonus <= 0.0) return;
    r.breakdown.add("Speed", std::format("Mobility Skill falloff: +{:.1f}% Attack Speed bonus keeps +{:.1f}%", bonus,
                                         (increasedAttackSpeed(bonus) / weaponsSpeed() - 1.0) * 100.0));
}

// The bonuses Divineshot's reload, Special Ammo chance and Magic Shot run on, read once the steps are done: the build's
// own lines miss the Blessings, Hasten and lines counted from a worked-out value (Fleeting Sky's Attack and Cast Speed
// for every 1% Lightning Resistance, issue #48).
void CalcContext::ammoBonuses(SkillDpsResult& out) {
    if (!(s.tags & bit(SkillTag::Projectile)) || !flagSet("ConsumesAmmo")) return;
    EvalContext attack = ctx, spell = ctx;
    attack.skillTags |= bit(SkillTag::Attack);
    spell.skillTags |= bit(SkillTag::Spell);
    out.ammoSpeedBonus = std::max(db.sum(ModType::Increased, {"AttackSpeed", "Speed"}, attack),
                                  db.sum(ModType::Increased, {"CastSpeed", "Speed"}, spell));
    out.ammoProjectileSpeed = db.sum(ModType::Increased, {"ProjectileSpeed"}, ctx);
    out.magicShotDuration = (1.0 + db.sum(ModType::Increased, {"SkillEffectDuration", "MagicShotDuration"}, ctx) / 100.0) *
                            db.more({"SkillEffectDuration", "MagicShotDuration"}, ctx);
}

// Gale Slash's Wind Wake: a stack for every Combo Point a Starter gains, kept between combos, up to 20 (owner,
// 2026-11-20), so a settled fight holds 20; each is "1.5% additional Critical Strike Rating for this skill" (the card).
// Config "wind wake stacks" sets the stacks.
void CalcContext::windWake() {
    if (!flagSet("WindWakeSource")) return;
    constexpr double kMaxStacks = 20.0, kCritPerStack = 1.5;
    const double stacks = std::clamp(cfg.var("wind wake stacks").value_or(kMaxStacks), 0.0, kMaxStacks);
    Mod m = builtin("CritRating", ModType::Additional, kCritPerStack * stacks, "Wind Wake");
    m.skillScope = s.name;
    db.add(m);
    r.breakdown.add("Buffs", std::format("Wind Wake: {:g} stacks, +{:g}% additional Critical Strike Rating", stacks, kCritPerStack * stacks));
}

void CalcContext::mobilitySkills() {
    // The Dummy (owner, 2026-11-10): a hand cast's animation pauses the main skill only when you cast or attack with it by
    // hand, not when a trigger casts it (True Flame Immolation by Immolating World's).
    r.pausesForCasts = r.pausesForCasts && mainCastByHand();
    if (s.tags & bit(SkillTag::Mobility)) {
        cfg.flags["used mobility skill recently"] = true;
        if (s.tags & bit(SkillTag::Attack)) cfg.flags["used attack mobility skill recently"] = true;
    } else if (build.mobility && cfg.flag("used mobility skill recently")) {
        const BuildState::MobilitySkill& m = *build.mobility;
        const bool attack = m.tags & bit(SkillTag::Attack);
        const EvalContext mctx{m.tags, 0, &cfg, m.name, &resolver};
        double castTime = 0.0;
        if (const auto t = cfg.var("mobility cast time")) {
            castTime = std::max(0.0, *t);
        } else {
            double speed = m.castSpeed;
            if (attack && !build.weapons.empty()) {
                // The average of the hands that attack: the main hand's own speed with Joined Force or Conspire (owner, 2026-11-25).
                const std::size_t hands = offHandMerge() > 0.0 ? 1 : build.weapons.size();
                speed = 0.0;
                for (std::size_t h = 0; h < hands; ++h) speed += build.weapons[h].attackSpeed / static_cast<double>(hands);
            }
            const double factor = 1.0 + db.sum(ModType::Increased, {attack ? "AttackSpeed" : "CastSpeed", "Speed"}, mctx) / 100.0;
            // An attack's increased bonus falls off (Attack Mobility Skill), unless the skill says it no longer does.
            const bool fallsOff = attack && !db.flag("NoAttackSpeedFalloff", mctx);
            const Falloff falloff = falloffOf(db, mctx);
            // Its card's Movement Speed share as additional Attack Speed (Spiral Strike), as when it is the main skill.
            const double shared = attack ? std::min(m.movementSpeedShareCap, m.movementSpeedShare / 100.0 *
                                                                                 db.sum(ModType::Increased, {"MovementSpeed"}, mctx))
                                         : 0.0;
            speed = (fallsOff ? fallenOffSpeed(speed, factor, falloff.unhastened) : speed * factor) *
                    db.more({attack ? "AttackSpeed" : "CastSpeed", "Speed"}, mctx) * (1.0 + std::max(0.0, shared) / 100.0);
            if (fallsOff) speed = withFixedTime(speed, falloff.fixed);
            if (baseSkillName(m.name) == "Leap Attack" && !cfg.flag("long leaps")) speed *= kLeapInPlace;
            castTime = speed > 0.0 ? 1.0 / speed : 0.0;
            if (fallsOff && speed > 0.0 && db.flag("WrathfulVaultJump", mctx)) castTime = vaultJumpFrames(speed) / kFramesPerSecond;
        }
        mobilityInterval = kRecentlySeconds;
        const bool byHand = mainCastByHand();
        if (byHand) loopShare = std::max(0.0, loopShare - castTime / mobilityInterval);
        if (attack) cfg.flags["used attack mobility skill recently"] = true;
        // Cast by hand all the time, the main skill never (SkillDps handMobilityDps): its own rate, said there.
        if (const double jumps = cfg.varOr("mobility casts per second", 0.0); s.neverByHand && jumps > 0.0)
            mobilityInterval = 1.0 / jumps;
        else r.breakdown.add("Speed", std::format("{} cast every {:g} s for its effects: {:.3f} s each, the main skill keeps "
                                             "{:.1f}% of the time{}", m.name, mobilityInterval, castTime, loopShare * 100.0,
                                             byHand ? "" : " (the main skill is not cast by hand)"));
    }
    emergencyAvoidance();   // DefenceUses.cpp
    // "For every Mobility Skill cast recently" (owner, 2026-11-01: from the build's rates): the one cast every 4 s, or a
    // Mobility main skill's own casts of the last 4 s.
    // With the Config switch on, those lines sit at their stack cap (owner, 2026-11-03).
    if (!cfg.var("mobility skills cast recently")) {
        double recent = 0.0;
        if (cfg.flag("used mobility skill recently")) {
            recent = 1.0;
            for (const Mod& m : db.mods())
                if (m.per && m.per->var == "mobility skills cast recently")
                    recent = std::max({recent, m.per->maxStacks.value_or(1.0), m.per->maxSteps.value_or(1.0)});
        }
        if ((s.tags & bit(SkillTag::Mobility)) && castsPerSecond) recent = std::max(recent, *castsPerSecond * kRecentlySeconds);
        cfg.vars["mobility skills cast recently"] = recent;
    }
}

// Leap Attack: "The closer the jump distance, the faster the Base Attack Speed of this skill". The owner's clip (2026-12-26_1042):
// leaping on the spot landed every 15.0 frames of 1/60 s at the sheet's 1.55 a second and every 12.1 at 1.80, 2.6 and 2.75 times
// the sheet; far leaps every 40 at 1.55, the sheet's own speed. ASSUMED: 2.67 at both speeds, and leaps on the spot on the dummy
// (Config "long leaps": the sheet's speed); the distances between are not measured.
void CalcContext::leapInPlace() {
    if (!s.is("Leap Attack") || cfg.flag("long leaps")) return;
    attacksPerSecond *= kLeapInPlace;
    r.breakdown.add("Speed", std::format("Leaping on the spot: x{:g} Attack Speed", kLeapInPlace));
}

// You cast or attack with the main skill yourself: not Tangled, not cast by Clockwork Core or an Activation Medium (other
// than Still Attack and Motionless), not by a Blessing trigger (owner).
bool CalcContext::mainCastByHand() {
    // Firepower Coverage's automatic bombs bypass any animation (owner, 2026-12-05): they keep throwing through hand casts.
    if (throwsBombs && flagSet("AutoThrowBombs")) return false;
    return !tangled && !s.autoCast && std::none_of(db.mods().begin(), db.mods().end(), [&](const Mod& b) {
        return b.stat == "BlessingTrigger" && b.value > 0.0 && db.applies(b, ctx);
    });
}

// Spell Tangles cast on whole 1/30 s frames, a cast's time rounded up (owner's clips, 2026-12-26: Chromatic Shot at 3.30
// casts/s every 10 frames, at 3.35 every 9). Clockwork Core's Tangles keep the exact Cast Speed (same day: Split Firebolt
// at 3.27, every 9.2 frames on average). ASSUMED: Activation Medium: Tangle as Spell Tangle, and a skill with
// Clockwork Core too as Clockwork Core.
void CalcContext::tangleBreakpoint() {
    if (!s.spellTangle || s.clockworkCore || r.castsPerSecond <= 0.0) return;
    const double exact = r.castsPerSecond;
    const double frames = std::max(1.0, std::ceil(constants::kFramesPerSecond / exact - 1e-9));
    r.castsPerSecond = constants::kFramesPerSecond / frames;
    r.breakdown.add("Speed", std::format("Spell Tangles cast every {:g} whole frames (1/30 s): {:.2f} casts a second at {:.2f} Cast Speed{}",
                                         frames, r.castsPerSecond, exact,
                                         frames > 1.0 ? std::format("; next breakpoint {:.2f}", constants::kFramesPerSecond / (frames - 1.0)) : ""));
}

// --- Speed and projectiles ---------------------------------------------------------------------
void CalcContext::castRate() {
    castInc = db.sum(ModType::Increased, {"CastSpeed", "Speed"}, ctx);
    castMore = db.more({"CastSpeed", "Speed"}, ctx);
    r.castsPerSecond = std::min(kMaxActionsPerSecond, s.baseCastSpeed * (1.0 + castInc / 100.0) * castMore);
    tangleBreakpoint();
    r.castsPerSecond *= loopShare;
    // Not cast by hand (its slot's box): only triggers cast it (triggeredCasts).
    // Activation Medium: Tangle creates the Tangles automatically. Once attached they cast at your Cast Speed.
    if (s.neverByHand && !(s.spellTangle && s.medium == "Activation Medium: Tangle")) r.castsPerSecond = 0.0;
    if (s.tags & bit(SkillTag::Spell)) bardSong((1.0 + castInc / 100.0) * castMore * loopShare);
    // Scorching Beam's Fire Explosion comes once per trip to max (owner): "for every explosion ... recently" counts
    // those of the last 4 s.
    if (atMaxPartRounds > 0.0 && s.spellParts.size() >= 2 && !cfg.var("explosions recently"))
        cfg.vars["explosions recently"] = kRecentlySeconds * r.castsPerSecond / atMaxPartRounds;
}

// A cooldown of `seconds` after Cooldown Recovery Speed, within the card's limits.
double CalcContext::recoveredCooldown(double seconds) {
    const double recovery = (1.0 + db.sum(ModType::Increased, {"CooldownRecoverySpeed"}, ctx) / 100.0) *
                            db.more({"CooldownRecoverySpeed"}, ctx);
    double cooldown = recovery > 0.0 ? seconds / recovery : seconds;
    if (s.cooldownFloor > 0.0) cooldown = std::max(cooldown, s.cooldownFloor);
    if (s.cooldownCeiling > 0.0) cooldown = std::min(cooldown, s.cooldownCeiling);
    return cooldown;
}

// Lightning Storm (owner's test, 2026-12-26): a storm a cooldown, which Cooldown Recovery Speed shortens. "+1 Max Charges"
// holds one more cast: a Cold Start opens with it (Dummy.cpp addPass) and then casts as each comes off cooldown, so the
// average rate stays the cooldown's. It cannot be Tangled. ASSUMED: Activation Media wait for the cooldown too. Speed Phantom
// and Black Hole as main skills wait for theirs the same way.
void CalcContext::stormCooldown() {
    const double cooldown = recoveredCooldown(s.cardCooldown);
    if (cooldown <= 0.0 || r.castsPerSecond * cooldown <= 1.0) return;
    if (const double charges = std::floor(std::max(0.0, base("MaxCharges"))); charges > 0.0 && !s.autoCast) {
        r.openingCasts = static_cast<int>(charges);
        r.openingGap = 1.0 / r.castsPerSecond;
    }
    r.castsPerSecond = 1.0 / cooldown;
    waitsForCooldown = true;
    r.breakdown.add("Speed", std::format("Cooldown {:g} s ({:.3g} s after Cooldown Recovery Speed): {:.3g} casts a second{}", s.cardCooldown,
                                         cooldown, r.castsPerSecond,
                                         r.openingCasts > 0 ? std::format(", {} more at the start of a Cold Start", r.openingCasts) : ""));
}

// Freezing Point (owner, 2026-12-02): "The cooldown of the supported skill becomes 2 s", and with no casting action the
// skill is used on that cooldown whatever its Cast Speed (otherwise its casts are capped by it). ASSUMED: Cooldown
// Recovery Speed shortens it, as other skills' cooldowns, within the card's limits.
// "+2 s to the cooldown of the supported skill" (Shadow Shot: Eradicate, owner 2026-12-04): added to the card's cooldown
// or the one a support sets (none: the added seconds alone).
void CalcContext::fixedCooldownCasts() {
    const double added = base("SkillCooldownAdd");
    const double set = added > 0.0 ? std::max(base("SkillCooldownSet"), s.cardCooldown) + added : base("SkillCooldownSet");
    if (set <= 0.0) return;
    const double cooldown = recoveredCooldown(set);
    const double rate = 1.0 / std::max(cooldown, 1e-3);
    const bool noCast = flagSet("NoCastingAction");
    r.castsPerSecond = noCast ? std::min(kMaxActionsPerSecond, rate) : std::min(r.castsPerSecond, rate);
    r.breakdown.add("Speed", std::format("Cooldown {:g} s ({:.3g} s after Cooldown Recovery Speed){}: {:.3g} casts a second", set,
                                         cooldown, noCast ? ", no casting action" : "", r.castsPerSecond));
}

// Selena's Bard (owner, 2026-11-10): a skill that is not Channeled, Mobility or instant is used by Bard Song, which
// channels a stack every 0.8 s over your speed and at max stacks casts a bubble that uses the whole skill once. A Spell
// ticks at its Cast Speed bonuses (its own cast time does not count); an Attack at its weapons' attack rate, worked out as
// for any weapon attack (tlidb's hover: Weapon Attack Speed and Attack Speed bonuses). Loud Song (Config) casts as normal.
// The ticks per bubble: 4, plus "+1 max Channeled Stacks", less "+1 min" (twice with Sea Foam Nocturne).
double CalcContext::bardSongTicks() {
    if (!flagSet("BardSong") || cfg.flag("loud song") || (s.tags & (bit(SkillTag::Channeled) | bit(SkillTag::Mobility))) ||
        !(s.tags & (bit(SkillTag::Spell) | bit(SkillTag::Attack))))
        return 0.0;
    const double minStacks = std::max(0.0, base("MinChanneledStacks")) * (flagSet("BardMinTwice") ? 2.0 : 1.0);
    return std::max(1.0, 4.0 + std::max(0.0, base("MaxChanneledStacks")) - minStacks);
}

// `speed`: ticks a second over 0.8 s (a Spell's Cast Speed bonuses, an Attack's attacks a second).
void CalcContext::bardSong(double speed) {
    const double ticks = bardSongTicks();
    if (ticks <= 0.0) return;
    constexpr double kBardSongInterval = 0.8;   // tlidb's Bard Song hover
    r.castsPerSecond = std::min(kMaxActionsPerSecond, speed / (kBardSongInterval * ticks));
    r.breakdown.add("Speed", std::format("Bard Song: a bubble every {:g} ticks of {:.3g} s, {:.3g} uses a second", ticks,
                                         kBardSongInterval / speed, r.castsPerSecond));
}

// "Triggers the Main Active Skill every 1.5 s" (owner, 2026-11-01): one more cast every interval, beside your own,
// whatever the Cast Speed. ASSUMED: each is a full cast of the main skill, and "for Triggered Skills" lines do not
// reach it (see docs/mechanics/needs-dummy-testing.md).
// The Main Active Skill's casts a second from triggers beside your own: every-X-s triggers and Miraculous Gain's 10 casts.
// Attacks add them to their attack rate (attackRate), each a full attack. `note`: the Speed lines.
double CalcContext::triggeredMainCasts(bool note) {
    if (sentry || !isMain) return 0.0;
    double triggered = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "MainSkillTriggerInterval" && m.value > 0.0 && db.applies(m, ctx)) triggered += 1.0 / m.value;
    if (note && triggered > 0.0)
        r.breakdown.add("Speed", std::format("{:.3g} triggered casts a second on top of {:.3g} of your own", triggered, r.castsPerSecond));
    // Not cast by hand, with a Mobility skill that is (SkillDps handMobilityDps sets its casts a second): "Triggers the Main
    // Shadow Strike Skill 2 time(s) when casting an Attack Mobility Skill" on each of them.
    if (const double jumps = cfg.varOr("mobility casts per second", 0.0); s.neverByHand && jumps > 0.0)
        if (const double per = base("MobilityShadowTriggers"); per > 0.0 && cfg.flag("used attack mobility skill recently")) {
            triggered += per * jumps;
            if (note)
                r.breakdown.add("Speed", std::format("{:.3g} Attack Mobility casts a second, each triggers {:g}: +{:.3g} casts a second", jumps,
                                                     per, per * jumps));
        }
    // Miraculous Gain (Blessings.cpp): a quarter of its picks cast the Main Active Skill 10 times.
    if (const double gains = miraculousGains(); gains > 0.0) {
        // The Dummy sets the trains of 10 casts going on (miraculousStates): 5 casts a second each.
        const double extra = cfg.var("miraculous gain casts") ? 5.0 * std::max(0.0, cfg.varOr("miraculous gain casts", 0.0))
                                                              : gains * 0.25 * 10.0;
        triggered += extra;
        if (note)
            r.breakdown.add("Speed", std::format("Miraculous Gain: {:.3g} a second, a quarter of them 10 casts: +{:.3g} casts a second",
                                                 gains, extra));
    }
    return triggered;
}

// Of `casts` a second, the share you use yourself (SkillUse.h): none of a triggered skill's, not the main skill's triggers
// beside your own, and for Sentries your casts that place them.
double CalcContext::usedShare(double casts) {
    if (!skillUsed(s)) return 0.0;
    if (casts <= 0.0) return 1.0;
    if (sentry) return r.sentryPlacementsPerSecond > 0.0 ? r.sentryPlacementsPerSecond / casts : 1.0;
    return std::clamp(1.0 - triggeredMainCasts(false) / casts, 0.0, 1.0);
}

void CalcContext::triggeredCasts() {
    if (const double triggered = triggeredMainCasts(true); triggered > 0.0)
        r.castsPerSecond = std::min(kMaxActionsPerSecond, r.castsPerSecond + triggered);
    // Fire Burst: Violent Blast (owner, 2026-12-04): "When the supported skill lands a Critical Strike, triggers the supported
    // skill on the target once", and that cast does not trigger it again: one more cast for each cast that crits, from the
    // first pass's crit chance. ASSUMED: a cast crits at the hit's crit chance (one roll), the repeat adds no cast time.
    if (flagSet("CritRetrigger")) {
        const double crit = std::clamp(cfg.varOr("crit chance", 0.0), 0.0, 1.0);
        const double own = r.castsPerSecond;
        r.castsPerSecond = std::min(kMaxActionsPerSecond, own * (1.0 + crit));
        r.breakdown.add("Speed", std::format("Violent Blast: {:.1f}% of casts crit and cast it again: {:.3g} casts a second", crit * 100.0,
                                             r.castsPerSecond));
    }
    // Ring of Ice: Cascade: each ring that hits has the card's chance of a second Icy Ring there ("When defeating the enemies,
    // +20% chance to be triggered again"), which sets off no other. ASSUMED: it deals the ring's full damage and takes no time.
    if (const double share = base("IcyRingOnHit"); share > 0.0 && s.is("Ring of Ice")) {
        constexpr double kRingOnDefeat = 0.20;
        const double chance = std::min(1.0, kRingOnDefeat * share / 100.0);
        r.castsPerSecond = std::min(kMaxActionsPerSecond, r.castsPerSecond * (1.0 + chance));
        r.breakdown.add("Speed", std::format("Cascade: {:.0f}% of rings make another where they hit: {:.3g} rings a second", chance * 100.0,
                                             r.castsPerSecond));
    }
    // Scorching Pulse (its card): "If there's any Flame Core within 15m when this skill is used, then this skill is triggered
    // again after 1 s". ASSUMED: with Flame Core in an active slot its Sentry is in reach; the second pulse sets off no third.
    // Config "flame core nearby" sets it.
    if (s.is("Scorching Pulse") &&
        cfg.flags.try_emplace("flame core nearby", std::ranges::find(build.slotNames, "Flame Core") != build.slotNames.end()).first->second) {
        r.castsPerSecond = std::min(kMaxActionsPerSecond, r.castsPerSecond * 2.0);
        r.breakdown.add("Speed", std::format("A Flame Core in reach: each cast pulses again, {:.3g} a second", r.castsPerSecond));
    }
    // A skill only a trigger casts (Gemma's Cold Pulse, Build.cpp): the trigger's rate, whatever the Cast Speed.
    if (const auto rate = build.config.var("triggered casts per second"); rate && !sentriesPlacedBy(*rate)) {
        r.castsPerSecond = std::min(kMaxActionsPerSecond, *rate);
        r.breakdown.add("Speed", std::format("Cast only by its trigger: {:.3g} a second", r.castsPerSecond));
    }
}

} // namespace tob::calc
