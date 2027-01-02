#pragma once

#include "tob/ModDB.h"
#include "tob/RestorationTrigger.h"

#include <algorithm>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace tob {

struct BuildState;

// The character's Max Life, Max Mana and Max Energy Shield, and the Mana (or Life) sealed by passive skills
// (tlidb Life, Mana, Shield, Seal and Sealed Mana Compensation; owner, 2026-10-27):
//   Max Life   = (50 + 13 x (level - 1) + flat) x (1 + increased %) x each additional
//   Max Mana   = (40 + 5 x (level - 1) + flat) x (1 + increased %) x each additional
//   Max ES     = (worn items' local Energy Shield + flat) x (1 + increased %) x each additional
//                + "Adds X% of Max Life to Energy Shield" of the final Max Life
//                + Ward's "Adds X% of Sealed Mana/Life as Energy Shield" (ASSUMED: also unscaled)
//   Each passive skill seals its card % x its supports' Mana Cost Multipliers (each fixed at 95% by Off The Beaten
//   Track) / Sealed Mana Compensation
//   (1 + increased, x each additional; the global lines and that skill's own "for the supported skill" ones).
//   Armor      = flat (gear Armor too) x (1 + increased) x each additional, at least 0. Damage reduction (tlidb Armor):
//                Armor / (0.9 x Armor + 3000 + 300 x min(enemy level, 90)); 60% of it (+ "Armor Effective Rate for
//                Non-Physical Damage") against non-Physical Damage. Each is capped at 80% after that (owner).
//   Evasion    = (2 per level gained + flat, gear Evasion too) x (1 + increased) x each additional. Evade chance (tlidb
//                Evade): 1 - (Accuracy x 1.15) / (Accuracy + 0.5 x Evasion^0.75), between 0 and 75%.
//   Resistance = the lines' sum (Elemental counts for Fire, Cold and Lightning); the effective one is at most the Max
//                Resistance, 60% + "Max ... Resistance" lines, never above 90% (tlidb Resistance).
//   Block      = Attack / Spell Block Chance up to 100%; Block Ratio 30% + lines, up to 60% + "Block Ratio Upper
//                Limit" lines, never above 80% (tlidb Block).
struct Defences {
    // The attributes after their bonuses, as the calculation reads them, and Movement Speed's increase (%, the Config's
    // "movement speed" when set): for summaries (shared builds' "reported"), not read by the calculation from here.
    double strength = 0.0, dexterity = 0.0, intelligence = 0.0;
    double movementSpeed = 0.0;
    double maxLife = 0.0;
    double maxMana = 0.0;
    double maxEnergyShield = 0.0;
    double shieldFullEvery = 0.0;   // s between two times it is full and a line takes it; 0: none does
    struct Seal {
        std::string skill;
        double percent = 0.0;   // of Max Mana, or of Max Life when it seals Life
        bool life = false;      // "Replaces Sealed Mana of the supported skill with Sealed Life"
    };
    std::vector<Seal> seals;
    double sealedManaPercent = 0.0;   // all seals of Mana together, at most 100
    double manaSealNeeded = 0.0;      // the same before that cap: over 100, the game would not let them all be on
    double lifeSealNeeded = 0.0;
    double sealedLifePercent = 0.0;
    double sealedMana = 0.0;
    double sealedLife = 0.0;
    double unsealedMana = 0.0;
    double unsealedLife = 0.0;

    double missingPoolsRestoreOnBlock = 0.0;
    // Life and Energy Shield restored, given the deficits at a resolved Block event.
    std::pair<double, double> restorationOnBlock(double lifeHeadroom, double shieldHeadroom) const;

    // Scale the charge rate and the delay independently at the configured shield snapshot.
    double energyShieldChargeSpeedMultiplier = 1.0;
    double energyShieldChargeIntervalMultiplier = 1.0;
    double manaRegenSpeedMultiplier = 1.0;
    // The Energy Shield Charge in a fight (HitSurvival.cpp), from setShieldCharge.
    struct ShieldCharge {
        double speed = 1.0;              // Charge Speed with no Energy Shield left
        std::vector<double> perOwned;    // "-6% additional ... for every 5% Energy Shield currently owned": each line's % at full
        struct Start {                   // "When Reaping, immediately starts Charging Energy Shield. Interval: 2 s"
            std::string need;            // "Hit", "Crit", "Reaping", "SpellBurst" or "Tangle"
            double interval = 0.0;
        };
        std::vector<Start> starts;
        double startEvery = 0.0;         // the quickest of them that the build does, every this many seconds; 0: none
        bool startsOnBlock = false;      // "when Blocking"
        bool startsOnLow = false;        // "upon entering Low Energy Shield status"
        double firmSeconds = 0.0;        // a hit does not stop it for this long after it starts (1e9: never)
        double firmBelow = 0.0;          // ... nor while Energy Shield is below this share of its max
        double speedAt(double owned) const;   // with this share (0-1) of Max Energy Shield left
    };
    ShieldCharge shieldCharge;

    double currentPoolsLossOnCast = 0.0;
    // Amounts lost for one skill cast, using the Life and Energy Shield just before that cast.
    std::pair<double, double> poolLossOnCast(double currentLife, double currentShield) const;

    double armor = 0.0;
    double armorReduction = 0.0;              // against Physical hits, 0-0.8
    double armorReductionNonPhysical = 0.0;
    double evasion = 0.0;
    double evadeChance = 0.0;                 // 0-0.75, against attacks
    double spellEvadeChance = 0.0;            // against spells: 60% of Evasion unless a line lifts that
    double avoidChance = 0.0;                 // Chance to Avoid Damage, 0-0.6
    double spellAvoidChance = 0.0;            // against spells: "avoid Spell Damage" added
    double blockedAvoidChance = 0.0;          // "chance to avoid Blocked damage", 0-1
    double deflectionLess = 0.0;              // max Deflection after an evade: this share less of the next hit
    // With Config "seconds between enemy hits": the stacks an attack that lands meets on average, of how many, and what Evade,
    // Avoid, Block and Deflection leave on average of each of hitSurvival's many hits.
    double deflectionHeld = 0.0, deflectionMax = 0.0, averagedHits = 1.0;
    double ailmentAvoidance = 0.0;            // chance to avoid Elemental Ailments, %
    double excessAilmentAvoidance = 0.0;      // the lines' total past 100%
    // {"Slow", 0.45}: "-55% Slow Effect received", every crowd control effect's lines added in (0: immune). `own`: a line names it.
    struct EffectReceived { std::string effect; double share = 1.0; bool own = false; };
    std::vector<EffectReceived> effectsReceived;
    double received(std::string_view effect) const;   // 1 when no line changes it
    std::vector<std::string> immunities;      // "Trauma", "Crowd Control", ...
    // Fire, Cold, Lightning, Erosion: the lines' total, the cap, and what applies (the lower of the two).
    struct Resistance {
        double total = 0.0;
        double max = 60.0;
        double effective = 0.0;
    };
    Resistance fire, cold, lightning, erosion;
    double attackBlock = 0.0;   // %, at most 100
    double spellBlock = 0.0;
    bool blockLucky = false;    // Crosser: both chances rolled twice
    bool attackBlockLucky = false, spellBlockLucky = false;   // which are (Cause Without Effect: the higher one)
    double blockRatio = 30.0;   // %, against attacks; Castling's is each form's own Block Chance
    double spellBlockRatio = 30.0;
    double blurAvoid = 0.0;     // of avoidChance, what Blur gives (0-1)
    // Regain (tlidb Regain manual): on hit, this % of missing Life / Energy Shield at once, at most 30%, once per interval
    // (base 0.5 s, each its own). Twinblade Onslaught (owner, 2026-11-08) turns a share of both into Restoration Over Time,
    // in place of dual wielding's Attack Block: what is left as Regain, and that share. The shares add (Rebirth's too), up to
    // 100% (owner, 2026-11-08). ASSUMED: the 30% cap comes first.
    double lifeRegain = 0.0, shieldRegain = 0.0;
    double lifeRegainOnSheet = 0.0, shieldRegainOnSheet = 0.0;   // what the game's sheet shows: before "Double Life Regain", below 0 too
    double lifeRegainInterval = 0.5, shieldRegainInterval = 0.5;
    double lifeRegainAsRestoration = 0.0, shieldRegainAsRestoration = 0.0;
    // How the converted share restores (owner's clips, 2026-11-08, read from the HUD Life to the point): each Regain makes
    // a Restoration of that % of the missing Life at the hit, given evenly over 2 s in 0.1 s ticks, the first at once;
    // several run side by side. The share left as Regain comes at once, as usual.
    double regainRestorationSeconds = 2.0;
    // Life Regeneration a second (Life points): % of Max Life and flat, times Life Regeneration Speed (Defence.cpp).
    double lifeRegenPerSecond = 0.0;
    bool cannotRestoreLife = false;     // "Cannot restore Life": no Regeneration, Regain or restore of it
    double lifeRegainBelow = 100.0;     // Life Regain works only under this % of Max Life
    bool lifeRegainFromShield = false, shieldRegainFromLife = false;   // it reads the other pool's missing part too
    // Restores of a share of the pool or of what is missing of it, or of points (ModParserRecovery.cpp).
    struct Restore {
        enum class Pool { Life, Shield, Mana } pool = Pool::Life;
        enum class Of { Max, Missing, Flat } of = Of::Max;
        double amount = 0.0;    // % or points
        std::string need;       // "Time", what you do ("Cast", "Spell", "Crit", ...) or what the enemy does to you
                                // ("Block", "HitTaken", "Low", "Severe": HitSurvival.cpp)
        double interval = 0.0;  // s
        double every = 0.0;     // for "Time" and what you do: once this many seconds; 0: never
    };
    std::vector<Restore> restores;
    // Recovered a second with `missing` (0-1) of the pool gone: Regeneration, Regain (you keep hitting) and the restores
    // that come by themselves or from what you do. Not the Energy Shield Charge, nor what an enemy's hit sets off.
    double lifeRecovery(double missing) const;
    double shieldRecovery(double missing) const;
    // Mana regenerated and restored a second against what the main skill spends (Sheet.cpp manaRecoverySheet); 0: not known.
    double manaRecovery = 0.0, manaSpent = 0.0;
    double tonicMana = 0.0;   // a second from Mana Tonics, beside manaRecovery
    // Injury Buffer (rules and sources: HitSurvival.cpp): this % of each hit taken is deducted over the next 4 s. The sum
    // of the lines, at most 80. The EHP below does not read it: all of the damage still comes.
    double injuryBuffer = 0.0;
    // Stasis Vault with I See No Doomsday Today: this share (0-1) of each hit is not taken at once; `heldTaken` of it comes
    // `heldSeconds` later. Up as the Config's Stasis Vault is. The EHP below does not read it either.
    double held = 0.0, heldTaken = 0.0, heldSeconds = 0.0;
    // What a hit that would kill you sets off (HitSurvival.cpp), each once an interval; shown, and played over many hits only.
    struct FatalSave {
        double chance = 100.0;        // %
        double restores = 0.0;        // % of Max Life; 0: "keep at least 1 Life"
        bool everything = false;      // Spacetime Inversion: Energy Shield and Mana too, and the held hits are gone
        double takenLess = 0.0, seconds = 0.0;   // % less damage taken, for this long after it
        double interval = 0.0;        // s
        double temporary = 0.0, lostOver = 0.0;   // Temporary Life, % of Max Life, and the seconds the same amount is lost over
    };
    std::vector<FatalSave> fatalSaves;
    // What your own skills and lines take from you, once every `every` seconds (0: never): played over many hits. A cost never
    // kills (LifeSwing.cpp's rule); `damage` is damage you take, and can.
    struct Loss {
        enum class Pool { Life, Shield, Mana, Damage } pool = Pool::Life;
        enum class Of { Max, Current, Flat, MaxPools } of = Of::Current;   // MaxPools: of Max Life and Max Energy Shield together
        double amount = 0.0;    // % or points
        std::string need;       // "Time", "Cast", "Hit", "Wilt", "Whimsy", or "Full": as the pool fills up, at most once an interval
        double interval = 0.0, every = 0.0;
    };
    std::vector<Loss> losses;
    // Lost a second with this share (0-1) of the unsealed Life and of Energy Shield left.
    // The share (0-1) of the pool's max that its "Full" losses take: a full pool is never kept.
    double lostAtFull(Loss::Pool pool) const;
    double lifeLoss(double left) const;
    double shieldLoss(double left) const;
    double manaLoss() const;       // beside what skills cost
    double manaRestored() const;   // by lines, beside regeneration; not shares of what is missing
    // Restoration Skills (Restoration.h): played over many hits, a charge each time what casts them says so.
    struct RestorationSkill {
        std::string name;
        double life = 0.0;        // points
        double seconds = 0.0, every = 0.0, charges = 1.0, below = 100.0, atLowLife = 1.0;
        bool sticky = false;
        double moreTaken = 0.0;   // %
        RestorationTrigger::On on = RestorationTrigger::On::Life;   // On::Shield: `below` is Energy Shield's
        double cooldown = 0.0;    // the least s between two casts: its own, Preparation's timer or an event Medium's events
        std::string medium;
        double severeCharge = 0.0, severeEvery = 0.0;   // Emergency Aid: charges a Severe Injury gives, at most once so many s
    };
    std::vector<RestorationSkill> restorationSkills;
    double leaveLowLess = 0.0, leaveLowSeconds = 0.0;   // The Brave's Dirge: % less damage taken for a while after Low Life
    // Temporary Life (tlidb Life: extra Life, taken first), counted in maxLife and unsealedLife; whole again every so many seconds (0: once).
    double temporaryMana = 0.0;    // Elixir of Immortality's, counted in maxMana and unsealedMana
    double troopOverload = 0.0;    // the share of the time (0-1) your Synthetic Troops have Overload
    double temporaryLife = 0.0, temporaryLifeEvery = 0.0;
    // "X% of damage taken is transferred to a random Minion": of hits, not of damage over time (tlidb Damage Transfer: "Hit
    // Damage and Secondary Damage"); a line at most 60%, all at most 90%. The sum (0-1) is in TypeEhp::taken; what kills the
    // Minion that takes it: MinionDefence.h.
    struct Transfer {
        std::string skill;   // whose Minions take it; empty: a random one of all
        double share = 0.0;
    };
    std::vector<Transfer> transfers;
    double toMinion = 0.0;
    double minionTenacity = 0.0;   // Tenacity Blessing stacks your Minions hold (Commander's Gambit), for MinionDefence.h; set by the DPS calculation
    double manaBeforeLife = 0.0, energyShieldBypass = 0.0;   // shares, 0-1, as the pool below reads them
    // Config "seconds between enemy hits" (0 = unset) and the fight's length, for hitSurvival's repeated hits: "fight
    // duration", or 60 s when that is unset (ASSUMED).
    double enemyHitEvery = 0.0, enemyFightSeconds = 60.0;
    // The enemy's Critical Strikes on you: the chance (0-1; 1 by Malign Embrace while the enemy is Nearby, else Config
    // "enemy critical strike chance", 5% unset) and what one multiplies a hit by, after your Critical Strike Damage
    // Mitigation (Config "enemy critical strike damage", 150% unset).
    double enemyCritChance = 0.05, enemyCritMultiplier = 1.5;
    // hitSurvival's hits: it rolls no dice, so they are crits only when every hit is one (owner, 2026-12-22).
    double simulatedCrit() const { return enemyCritChance >= 1.0 ? enemyCritMultiplier : 1.0; }

    // Barrier (tlidb: a Shield of 20% of the sum of Max Life and Max Energy Shield, absorbing 50% of the Hit Damage taken): up on
    // a build with a source of it (owner, 2026-12-25), both 0 without one. Once a hit, or once for many hits (ASSUMED).
    double barrierShield = 0.0, barrierAbsorption = 0.0;   // absorption: 0-1
    // Over many hits: gained again this many seconds apart once it is gone (0: not by itself; "Cannot gain another Barrier when a
    // Barrier is present", tlidb). Webbed Arcane Headscarf's is gone after barrierBreaks hits under barrierBreaksBelow Energy Shield.
    double barrierEvery = 0.0, barrierBreaks = 0.0, barrierBreaksBelow = 0.0;
    // Stoneskin: the same with 70%, in front of the Barrier, whole again every stoneskinEvery seconds (Defence.cpp).
    double stoneskin = 0.0, stoneskinAbsorption = 0.0, stoneskinEvery = 0.0;
    double elementalShield = 0.0, elementalShieldAbsorption = 0.0;   // Scion of Light's, for Elemental Damage alone (Defence.cpp)
    // The Hit Damage taken that empties `pool` behind a shield, and behind both.
    static double behind(double pool, double shield, double absorption) {
        return absorption >= 1.0 ? pool + shield : std::min(pool / (1.0 - absorption), pool + shield);
    }
    double withBarrier(double pool) const { return behind(behind(pool, barrierShield, barrierAbsorption), stoneskin, stoneskinAbsorption); }

    // Effective HP by incoming damage type (see calculateDefences).
    double bulwark = 0.0;        // Bulwark: a pool in front of the others, whole again every bulwarkEvery seconds
    double bulwarkEvery = 0.0;
    double ehpPool = 0.0;   // damage it takes to empty Life, before mitigation
    struct TypeEhp {
        double taken = 1.0;      // damage taken per 1 hit damage of this type, after conversion and mitigation; no crit
        double maxHit = 0.0;     // the biggest single normal hit survived: pool / taken
        double maxCritHit = 0.0; // ... of a hit that crits, before its crit
        double averageHit = 0.0;     // the biggest hit survived with the enemy's crits averaged in (not your avoidance)
        double attackEhp = 0.0;  // average over many attack hits: evade and Attack Block count
        double spellEhp = 0.0;   // ... spell hits: Spell Block counts
        double dotEhp = 0.0;     // damage over time: resistance and damage-taken lines only
    };
    TypeEhp physicalEhp, fireEhp, coldEhp, lightningEhp, erosionEhp;
    // Ignite, Trauma or Wilt Damage lived through, when a line of yours changes it from other damage over time of its type (infinite: none).
    struct AilmentEhp { std::string ailment; double ehp = 0.0; };
    std::vector<AilmentEhp> ailmentEhp;
};

// Config "enemy level" (default 90, the formula's cap) and "enemy accuracy" (default: tli-dps-calc's monster Accuracy at
// that level, 130 at level 1 to 680 from level 90) set the attacker.
//
// EHP (a model, not a game number; proposed 2026-10-28, open questions marked ASSUMED):
//   pool       = Bulwark + Temporary Life + min(x / (1 - f), x + unsealed Mana), x = unsealed Life + Max ES, or min(Life / b, Life + ES) when b of
//                the damage bypasses Energy Shield; f = "X% of damage is taken from Mana before Life" (at most 100%).
//   taken(T)   = sum over the types U a hit of type T becomes ("Converts X% of Physical Damage taken to Fire Damage";
//                "random Elemental" is a third each, owner: fair) of share x (1 - Armor reduction for U) x (1 - U's
//                effective resistance) x (1 + plain damage-taken lines) x each additional damage-taken line.
//   max hit    = pool / taken(T), a normal hit (Stoneskin, then a Barrier absorb their share first, withBarrier; not for damage over time); one that crits / the enemy's crit multiplier too (the hit before its crit).
//                Taken conversion comes before mitigation and applies to every form of damage, over 100% scaled back
//                proportionally (tlidb Damage Type Conversion, Damage Form).
//   attack EHP = pool / taken(T) / (1 + crit chance x (crit multiplier - 1)) / ((1 - evade) x (1 - avoid) x
//                (1 - Attack Block chance x Block Ratio)). "Chance to avoid Blocked damage" adds to the ratio's side, and
//                Deflection gained on an evade takes its share off the hit after one.
//   spell EHP  = the same with Spell Block, and evade from 60% of Evasion (owner: spells reduce your Evasion by 40%
//                unless "Spell Damage will not additionally reduce Evasion by default"; "additional Evasion on Spell
//                Damage" multiplies it). Avoid = Chance to Avoid Damage, at most 60% (tlidb).
//   DoT EHP    = pool / taken(T) without Armor: no Armor, Block, Evade, Avoid or crit (tlidb Damage
//                Form; only Hit Damage crits, tlidb Critical Strike).
// How often Regain fires, from its interval as the sheet shows it: once a frame (1/30 s) at most, a shorter interval is wasted
// (owner, 2026-12-26).
double regainSeconds(double interval);

Defences calculateDefences(const BuildState& build);
// The hits taken are `factor` as big: every hit survived shrinks by it, damage over time does not.
void scaleHitsTaken(Defences& d, double factor);
// A resistance as the sheet shows it: what applies, and past the max the lines' total in brackets, as the crit chance
// row does ("75% (112%)").
std::string resistanceText(const Defences::Resistance& res);
// What a "of Max Mana as Energy Shield" line adds, at most its "up to" (Mod::group).
double shieldFromMana(double maxMana, const Mod& line, double percent);
// Life Regeneration a second (Life points) from the build's lines, read with `ctx` (Defences::lifeRegenPerSecond; the
// calculation works it out again once Blessing stacks are known, for "per stack of Tenacity Blessing owned").
double lifeRegeneration(const ModDB& db, const EvalContext& ctx, double maxLife);
// The Energy Shield Charge's speed, interval, starts and protection from the build's lines, read with `ctx`.
void setShieldCharge(Defences& d, const ModDB& db, const EvalContext& ctx);
// The build's restores (Defences::restores), read with `ctx`.
void setRestores(Defences& d, const ModDB& db, const EvalContext& ctx);
// Whether a line of yours deals you damage as you fight ("if you have taken damage recently").
bool damagesYou(const ModDB& db, EvalContext ctx);
// The ailments kept off you: the chance and Defences::immunities, read with `ctx`.
void setAilmentAvoidance(Defences& d, const ModDB& db, const EvalContext& ctx);
// The build's losses (Defences::losses) from its lines, read with `ctx`; the calculated skill's own costs are added with its rates.
void setLosses(Defences& d, const ModDB& db, const EvalContext& ctx);
// How often what you do starts the charge and brings a restore: `perSecond` says how often the build does what each needs
// (0: never). calculateDefences knows only that you keep hitting; the calculation sets it again from its rates
// (mechanics/DefenceStates.cpp).
void setFightRates(Defences& d, const std::function<double(std::string_view)>& perSecond);
// The restores and losses as often as the first pass brought them (Config vars, named by firstPassEvery); false before any pass.
std::string firstPassEvery(const std::string& need, double interval);
bool firstPassRates(Defences& d, const Config& cfg);

// A sealing skill's Sealed Mana Compensation: the stats of lines naming it ("for Steadfast", also read for its Precise
// version; "for Spirit Magus Skills" for a "Summon ... Magus" skill), and its total increased compensation asked as
// that skill (skillCtx carries its name and card tags, so "for the supported skill" and "for Aura Skills" count).
std::vector<std::string> namedCompensationStats(const std::string& skillName);
double sealedManaCompensation(const ModDB& db, const std::string& skillName, const EvalContext& skillCtx);

} // namespace tob
