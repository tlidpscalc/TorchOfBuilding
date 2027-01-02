#pragma once

#include "tob/AreaCircle.h"
#include "tob/Breakpoint.h"
#include "tob/Build.h"
#include "tob/Calc.h"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace tob {

struct DpsFactor {
    std::string name;
    double value;
};

// One part of a multi-part attack (e.g. Ice Shot's lances and explosion).
struct ComponentDps {
    std::string name;
    double dps = 0.0;
    bool included = true;   // config flag "exclude <name>" leaves it out of the total
};

// Damage over time from a damaging ailment (Ignite, Wilt, Trauma).
struct AilmentDps {
    std::string name;
    double dps = 0.0;
    double stacks = 0.0;        // average active stacks (Ignite/Trauma: uptime of their single stack)
    double baseDamage = 0.0;    // per stack per second, before scaling
    // From none, the seconds its stacks take to reach `stacks` (independent stacks build up over one duration, or sooner
    // at their cap); 0 when it is whole from the first hit. The Dummy's Cold Start builds it up (owner, 2026-11-09, ruling 5).
    double rampSeconds = 0.0;
    // What of `dps` is not the enemy's own (its resistance, damage taken and Affliction), for an ailment reflected onto you
    // (mechanics/Reflected.cpp): dps x this meets your defences instead. 0: it is not.
    double onYou = 0.0;
    double oneStack = 0.0;   // a second, one stack before the enemy: the Sheet's "Ignite DPS"
};

// One row of the character sheet: a total as the in-game sheet shows it, and every source behind it.
struct SheetSource {
    std::string source;   // "Gear: Belt: Arcanist Girdle", "Base"
    std::string value;    // "+52% bonus", "+15% additional", "+80"
};
struct SheetStat {
    std::string group;    // "Attributes", "Damage", "Critical Strike", ...
    std::string name;
    std::string value;
    std::vector<SheetSource> sources;
};

// The Sheet section of the hero trait's own figures (Special Ammo chance, Rampage uptime, ...).
inline constexpr const char* kHeroTraitGroup = "Hero Trait Effects";
// And of The Three Saints' (a tester's request, 2026-12-23): each element's levels and how often it is picked.
inline constexpr const char* kSaintsGroup = "The Three Saints";

struct BerserkParts;

// A combat state that builds up from a cold start (the Dummy tab's Cold Start, owner 2026-11-09,
// docs/review/dummy-simulator-questions.md): the Config value the calculation reads for it, what it held in this
// calculation, and how fast it comes once you start hitting. Each mechanic that averages such a state adds one.
struct ColdRamp {
    std::string var;          // the Config var the calculation reads ("fervor rating", "focus blessing")
    std::string label;        // shown on the Dummy tab's timeline
    double held = 0.0;        // its value here (the Pre-buffed value)
    double max = 0.0;         // its most (the timeline's scale)
    double perSecond = 0.0;   // gained a second while you hit; 0: all of it at the first hit (rate unknown or unbounded)
    double step = 1.0;        // the value moves in steps of this much (each recalculation of the Cold Start)
    bool row = true;          // a row on the Dummy's timeline (owner, 2026-11-10: none for "recently" amounts)
    std::string group = "Buffs";   // its timeline: "Buffs" or "Enemy debuffs"; `max` 0 is a row that is up or not
};

// A buff or debuff the calculation holds at its average though it comes by chance (owner, 2026-11-10: the Dummy rolls
// it). Each event (a use, a hit, a Shadow hit) rolls `chance`; a success adds `perProc` stacks lasting `seconds` each,
// at most one success per `interval`; an `onOff` buff is up for `seconds` after each success. `var` is the Config var
// that sets it (its stacks, or 1 / 0). `event` ties it to the run's own uses ("use"), hits ("hit", each rolling the
// chance) or Critical Strikes ("crit", every crit a success) of the skill that published it; empty, it has events of
// its own at `eventsPerSecond`; "pick", events of the `stream` at `eventsPerSecond`, each going to one of its states
// (`chance`: its share; Miraculous Gain). States with the same `stream` share their rolls before the run (Pre-buffed).
struct ChanceState {
    std::string var;
    std::string label;             // its timeline row
    std::string group = "Buffs";   // "Buffs" or "Enemy debuffs"
    std::string stream;
    double held = 0.0;             // the value this calculation used: its average
    double max = 0.0;              // the most stacks (0: no cap); unused for an on/off buff
    double eventsPerSecond = 0.0, chance = 0.0, perProc = 1.0, seconds = 0.0, interval = 0.0;
    bool onOff = false;
    std::string event;
};

// A Spirit Magus' Growth over time (owner, 2026-11-10), for the Dummy's Growth row: the Growth with neither an Empower
// Skill's nor Savage Growth's buff (Breeze at its average), an Empower Skill's Growth while it lasts (its own on/off state
// scales the damage), and Savage Growth's cycle (its buff after `savageUses` uses, falling from `savageFrom` to
// `savageTo` over `savageSeconds`). `steps`: Savage Growth's extra Growth values to work the DPS out at (Config
// "savage growth extra" sets it); empty without Savage Growth.
struct MagusGrowthCycle {
    double base = 100.0;
    double perBreeze = 0.0, breezeHeld = 0.0;   // Artificial Moon's Growth a Breeze stack, and the stacks in `base`
    double empower = 0.0, empowerSeconds = 0.0, empowerCooldown = 0.0;
    std::string empowerSkill;
    double savageUses = 0.0, savageUsesPerSecond = 0.0, savageSeconds = 0.0, savageFrom = 0.0, savageTo = 0.0;
    std::vector<double> steps;
};

// Iris's Vigilant Breeze over time (owner, 2026-11-10), for the Dummy: the Merged Magus' Life loop from the merge, frame by
// frame (1/30 s): its Breeze stacks and whether it is Reconjuring. A Pre-buffed run starts at `settledFrom` (s), a Cold
// Start at the merge. `plainDps`: the DPS of the Magi not Merged, all there is while Reconjuring.
struct VigilantTimeline {
    std::vector<float> stacks;
    std::vector<unsigned char> reconjuring;
    double settledFrom = 0.0;
    double plainDps = 0.0;
    double held = 0.0;   // the stacks' average while not Reconjuring
};

// A buff skill you cast by hand (owner, 2026-11-10: not by an Activation Medium, a trigger or Preparation), for the Dummy,
// which casts them one at a time: its cooldown and the seconds its cast animation takes (0: none, Dark Gate).
struct HandCast {
    std::string name;
    double cooldown = 0.0, castSeconds = 0.0;
};

// Synthetic Troops' Overload from a skill like Moto's Order Calling (owner, 2026-11-10), for the Dummy: the seconds between
// casts of each skill that gives it (Summon skills on their cooldowns, the troop skill's triggered recasts), its cooldown,
// how long it lasts, and whether a troop's first Overload is stronger (All In). Config "overload up" holds it: 0 down,
// 1 up, 2 a troop's first.
struct OverloadCycle {
    std::vector<double> casts;
    std::vector<std::string> skills;   // each cast's skill when it is cast by hand (HandCast), else empty
    double cooldown = 0.0, seconds = 0.0;
    bool firstDiffers = false;
};

namespace calc {
struct LifeLoad;
}

struct Defences;

// A SkillDpsResult's defences: its own copy, made with it, read as r.defences. Behind a pointer so this header need not
// include tob/Defence.h, which changes often (2026-12-26: 76 files compiled again for each edit); a .cpp that reads one
// includes it. Never bind a reference to a temporary result's defences (`const auto& d = calculateMainSkillDps(b).defences`):
// it goes with the result.
struct OwnDefences {
    OwnDefences();
    OwnDefences(const OwnDefences& other);
    OwnDefences(OwnDefences&& other);
    OwnDefences& operator=(const OwnDefences& other);
    OwnDefences& operator=(OwnDefences&& other);
    ~OwnDefences();

private:
    std::unique_ptr<Defences> own_;

public:
    Defences& defences;   // Max Life, Mana, Energy Shield and seals, resistances, EHP
};

struct SkillDpsResult : OwnDefences {
    std::vector<ComponentDps> components;
    std::vector<SheetStat> sheet;   // character-sheet totals for the main skill, in display order
    std::vector<AreaCircle> areas;       // the circles with a known base radius; radius 0: a part whose radius is not known
    double enemyMetres = 4.0;            // how far the enemy stands from you, for the Area tab
    bool areaSkill = false;              // the skill (or a skill of its Minions) has the Area tag, and an area to draw
    std::vector<SheetStat> gearStats;    // a worn legendary's own figures, shown the same way (kSaintsGroup)
    std::vector<SheetStat> elixirRows;   // each Elixir's Skill Effect, for the sheet (Elixirs.cpp)
    std::vector<SheetStat> traitStats;   // the hero trait's own figures, for the results panel; the sheet ends with them too
    DamageByType sheetRanges{};     // attacks: the main hand's hit per type at 100% weapon damage, before crit and the enemy
    std::vector<AilmentDps> ailments;
    // Vendetta's Sting: the gap between Vendetta casts and the time one takes (s), 0 without it.
    double vendettaInterval = 0.0, vendettaCastTime = 0.0;
    // Vendetta's own crit chance (uncapped, 0-1+), the main-skill casts each Vendetta triggers (1 + Feline Fury's extra
    // trigger chance), and the triggered casts' average excess-crit damage multiplier.
    double vendettaCrit = 0.0, vendettaTriggers = 1.0, vendettaExcessFactor = 1.0;
    // Vengeful Night Wraith: Phantom Vendettas a Vendetta cast, and their triggered casts' damage multiplier. Endless
    // Vendetta: the burst's length (s) and casts.
    double vendettaPhantoms = 0.0, vendettaPhantomFactor = 1.0, endlessBurst = 0.0;
    int endlessCasts = 0;
    double hitDps = 0.0;        // dps = hitDps + ailment DPS + reapingDps + explosionDps + deteriorationDps (+ illOmenDps)
    double reapingDps = 0.0;
    double bombThrowsPerSecond = 0.0;   // Escapist's
    double reapsPerSecond = 0.0;   // reaps a second from every source (the next pass's Blur gains from Reaping)
    double reapMomentsPerSecond = 0.0;   // the same, a "Reap 2 times" counted once (Sword Lily Leaf)
    // Blur gained on Reaping, from the reaps' own timing (Ailments.cpp blurOnReaps; 0: not worked out): its time
    // average, its average when each reap lands, and the seconds between Blur coming back.
    double blurReapAverage = 0.0, blurAtReaps = 0.0, blurReapCycle = 0.0;
    double explosionDps = 0.0;  // Burning Shot's explosion: a share of the Ignite DPS, once per cooldown
    double rippleDps = 0.0;     // Spell Ripple's Pulses: a share of the hits' final damage
    double deteriorationDps = 0.0;
    double baptismDps = 0.0;    // Rosa's Mercury Baptism: the recorded share of Elemental attack hits, as True Damage
    double markTriggerDps = 0.0;   // Marked Rain of Arrows: Hyper Blast: a share of the hits dealt before each Mark trigger, as True Damage
    double realmUptime = 0.0;   // Rosa's Realm of Mercury: share of the time it is up
    bool realmByTrigger = false;   // with Realm of Mercury: the skill is cast only by a trigger, so it fills no Pts
    std::vector<float> mercuryCycle;   // Mercury Pts each frame (1/30 s) of one cycle from a Mystic phase's start (Dummy row)
    double mercuryPtsHeld = 0.0, mercuryPtsMax = 0.0;
    // Rosa's Mana cycle (Rosa.cpp, owner 2026-12-04): current Mana each frame (1/30 s) from a Mystic phase's start, for the
    // Dummy's Mana hexagon. Repeats: one whole cycle; otherwise Realm never ends and the last frame holds. Empty without it.
    std::vector<float> manaCycle;
    bool manaCycleRepeats = true;
    std::size_t manaCycleMysticFrames = 0;   // the Mystic phase's frames at its start (Realm comes after)
    std::size_t manaCycleTail = 0;   // !manaCycleRepeats: the last frames repeat after the cycle (Realm's dips; else the last holds)
    // The Numbed stacks this skill's own lines keep on the enemy, and their strength a stack (BuildState::fullDpsNumbed).
    double ownNumbStacks = 0.0, ownNumbPerStack = 0.0;
    double igniteInflictsPerSecond = 0.0;   // the hits that Ignite
    double numbInflictsPerSecond = 0.0, ownNumbInflictsPerSecond = 0.0;   // every new Numbed; those of this skill's own lines
    double ownNumbHitStacks = 0.0;      // of them, its hits' Numb (1 + additional stacks)
    BuildState::NumbedCycle ownNumbCycle;   // this skill's own stacks over time, when its trigger's beat leaves gaps
    BuildState::NumbedCycle numbedCycle;    // the stacks on the dummy over time (up to 10); its DPS is their average
    bool ownNumbLightningOnly = true;   // their time-average (what the calculation used) and the max
    double turbulenceDps = 0.0; // Youga's Spacetime Turbulence: the recorded share of DoT and Reaping, as True Damage
    double coldPulseDps = 0.0;  // Gemma's Cold Pulse (Frostbitten Heart): its own hits, in dps
    bool wrongWeapon = false;       // the weapons held cannot use the skill: only triggers cast it (MainSkill::wrongWeapon)
    double handMobilityDps = 0.0;   // Config "cast only the mobility skill": the Mobility skill's own hits, in dps (dps includes them)
    // Rehan's Anger: Burst's DPS (for Berserk's share of the time, in dps), its cooldown (s) and Bursts a second while
    // Berserk; Max Rage, the build-up to it (s), Berserk's length (s; 0 when it never ends) and its share of the time.
    double burstDps = 0.0, burstCooldown = 0.0, burstsPerSecond = 0.0;
    double burstRawCooldown = 0.0;    // before it goes to whole frames
    bool burstSelfTriggers = false;   // Burst's own hit sets off the next one (SkillDps.cpp burstSustains)
    double burstCritCooldown = 0.0;   // Furious Roar: the Burst on Critical Strike's own cooldown (0: none)
    double maxRage = 0.0, rageBuildUp = 0.0, berserkDuration = 0.0, berserkUptime = 0.0;
    // Burst's own calculation (sheet, breakdown), its DPS and rates over the whole time (Berserk's share), for the app to
    // show as a skill of its own (owner, 2026-11-09). Its dps is burstDps; dps above includes it.
    std::shared_ptr<const SkillDpsResult> burst;
    // Seething Silhouette's Seething Spirit: its DPS over the whole time (it attacks while Berserk; dps above includes it)
    // and its own calculation, shown as a skill of its own as Burst is (owner, 2026-11-09).
    double seethingSpiritDps = 0.0;
    std::shared_ptr<const SkillDpsResult> seethingSpirit;
    std::string seethingSpiritSkill;   // the skill it casts
    std::vector<ColdRamp> coldRamps;   // the combat states this calculation averaged, for the Dummy tab's Cold Start
    std::optional<CommandGains> command;     // a troop skill's Command sources, for the Dummy to step tick by tick
    std::optional<MagusGrowthCycle> magusGrowth;   // a Spirit Magus' Growth that comes and goes, for the Dummy's row
    std::optional<VigilantTimeline> vigilant;      // the Merged Magus' Breeze and Reconjuring over time, for the Dummy
    std::optional<OverloadCycle> overload;         // Order Calling's Overload timing, for the Dummy to step
    std::optional<OverloadCycle> darkGateBuff;     // Focus Fire's and Shriek's buff, up `seconds` after each Dark Gate
    std::vector<HandCast> handCasts;               // the buff skills cast by hand, in slot order, for the Dummy
    // You attack or cast it yourself (owner, 2026-11-10): a hand cast's animation pauses it in the Dummy. Not for troops and
    // Spirit Magi, whose minions go on.
    bool pausesForCasts = true;
    std::vector<ChanceState> chanceStates;   // the chance-based buffs and debuffs it averaged, for the Dummy to roll
    // Rehan's Berserk cycle, part by part, for the Dummy simulator (null without the cycle).
    std::shared_ptr<const BerserkParts> berserkParts;
    // The cycle started from 0 Rage, for the Dummy's Cold Start, where it is not the one above (Rage Infusion; else null).
    std::shared_ptr<const BerserkParts> berserkFromTown;
    // The main skill's Life costs (skillCosts): a flat Life cost per cast (Life points), and "consumes X% of current Life"
    // per cast and per second (%). Seething Silhouette's Life swing reads them (owner, 2026-11-09).
    double lifeCostPerCast = 0.0, lifeConsumedPerCast = 0.0, lifeConsumedPerSecond = 0.0;
    double minionAttacksPerSecond = 0.0;       // every Minion of the skill's together
    double wiltPerHit = 0.0;                   // stacks of Wilt a hit inflicts on average, for the next pass
    double minionCritsPerSecond = 0.0;         // their Critical Strikes, for the next pass
    double summonUsesPerSecond = 0.0;          // the Summon Skill itself, in a settled fight
    double whimsyExplosionsPerSecond = 0.0;    // Escapist's (SpellBurst.cpp)
    double manaConsumedPerSecond = 0.0;        // the main skill's Mana costs a second ("for every 10% Mana consumed")
    std::vector<std::string> enemyAilments;     // the ailments on the enemy ("Ignite", "Numbed", ...), for the next pass
    double tenacityThereAtShockwave = 0.0;      // share of Safeguard Ring's shockwaves that take a Tenacity Blessing off you
    double focusDps = 0.0;      // Focus skills' strikes (Acute Strike, Glacial Spikes, ...), in dps
    double manaRestoreUses = 0.0, manaRestoreHits = 0.0;   // a second, of those that "restores N Mana on hit / when using skills" count
    double metresPerSecond = 0.0;   // you move (movePace, Barrier.h): Thunder Focus' Focus Pts, Tumbleweed Seed
    std::vector<std::string> idleFocus;   // the Focus skills this skill's hits or casts cannot feed (Full DPS asks its other parts)
    std::vector<BuildState::PublishedNumbed> focusNumbed;   // Thunder Focus: Tremor's Numbed stacks, in dps already
    double depravityDps = 0.0;  // Onset of Depravity's True Damage on an Elite; in dps only with Config "onset of depravity"
    double illOmenDps = 0.0;    // Ill Omen's True Damage on an Elite; in dps only with Config "ill omen" (the dummy never stacks it)
    double dps = 0.0;
    double uncappedDps = 0.0;       // dps before the game's damage cap (equal unless Config "damage cap" lowers dps)
    double averageHit = 0.0;        // one projectile, after every factor
    double castsPerSecond = 0.0;
    std::optional<CastBreakpoint> castBreakpoint;   // of a skill cast on whole frames
    double usedShare = 1.0;   // of those, the casts you use yourself, not triggered ones ("when using a skill")
    double atMaxPartHitsPerSecond = 0.0;   // a Beam's at-max part (Fire Explosion, Icy Blade): its hits a second
    double shadowHitsPerSecond = 0.0;   // Shadows' hits a second (Thunder Spike: Numb's chance rolls on them)
    double magusEnhancedPerSecond = 0.0;   // a Spirit Magus' Enhanced Skill uses a second (each Magus)
    double magusUltimatePerSecond = 0.0;   // its Ultimates a second
    double magusUsesPerSecond = 0.0;       // all its skill uses a second (Savage Growth counts them)
    // Divineshot's magazine reads these with every buff and value the calculation works out in (skills that consume ammo
    // only): the larger of the increased Attack and Cast Speed (%), the increased Projectile Speed (%), and what
    // multiplies Magic Shot's duration.
    double ammoSpeedBonus = 0.0, ammoProjectileSpeed = 0.0, magicShotDuration = 1.0;
    // The Heat Up cycle this skill's shots keep up, as Config vars for your skills that fire no ammo (Magazine.cpp
    // heatUpFromShots); empty without one.
    std::map<std::string, double> heatUpVars;
    double hitsPerCast = 0.0;       // after shotgun falloff
    double tangles = 1.0;
    double projectiles = 1.0;       // whole projectiles per cast or attack
    // Shadow Strike: the Shadows attacking with each cast (a fraction: a chance for one more) and their Shadow Damage scale;
    // the first at full damage, the rest at kShadowLaterHit. The Dummy rolls each Shadow's hits on their own.
    double ownHitShare = 1.0;   // of hitsPerCast, your own hits without the Shadows'
    double shadowCount = 0.0, shadowScale = 1.0;
    // Returning and Recalled projectiles (owner, 2026-12-07): each Return or Recall is an instance of its own that keeps the
    // first pass's crit roll (a crit going out crits coming back). Their passes a cast (a return chance gives a fraction)
    // and their damage over the cast's first pass.
    double returnPasses = 0.0, returnWorth = 0.0;
    // Moon's Dawn's Secondary Moonblades (owner, 2026-12-07): their share of a cast's hit damage, their count's range and
    // average, and the shares of the time their count is rolled Lucky (best of 2) or Very Lucky (best of 3). The forks of
    // a cast share one crit roll, apart from the Moonblade's; a returning or Recalled Moonblade forks again, its forks
    // keeping the outgoing forks' roll.
    struct Forks {
        double share = 0.0, min = 0.0, max = 0.0, average = 0.0, lucky = 0.0, veryLucky = 0.0;
        double instances = 1.0;   // Moonblade instances a cast that fork: the Moonblade, its Returns and Recalls
    } forks;
    double actionsPerSecond = 0.0;  // casts or attacks landing a second, Spell Burst casts included (0: castsPerSecond)
    double critChance = 0.0;
    double critChanceUncapped = 0.0;   // the rating's chance before the 100% cap (the sheet's "100% (107%)"; 0 if not read)
    // A hit's damage range as a share of its middle: (max - min) / (max + min) (spells: the card's base plus added
    // damage; attacks: the main hand's damage of each type after that type's multipliers), "additional Min / Max
    // Damage" in. The Dummy simulator rolls hits within it.
    double hitSpread = 0.0;
    // Where a hit's roll averages in its range (CalcContext::rollShare): 0.5, Lucky 2/3, Very Lucky 3/4, Unlucky 1/3;
    // with Extremity (`hitExtremes`) a hit is its highest or its lowest, the highest at this share.
    double hitRollShare = 0.5;
    bool hitExtremes = false;
    // Attacks: each hand in turn (one hit per weapon in turn), its non-crit hit over the hands' mean (`share`), its
    // range and crit chance. Empty for one hand and for spells (the fields above).
    struct HandHit {
        double share = 1.0, spread = 0.0, critChance = 0.0;
    };
    std::vector<HandHit> hands;
    double critMultiplier = 1.0;
    double critHitRatio = 1.0;      // a crit hit over a non-crit one (crit multiplier x "on crit" multipliers)
    double doubleDamageChance = 0.0;
    double tripleDamageChance = 0.0;     // rolled before Double Damage (owner, 2026-11-03)
    double quadrupleShare = 0.0;         // of the Double Damage hits, the share that deal Quadruple instead
    double deteriorationStacksPerSecond = 0.0;
    double erosionTakenFromMinions = 0.0;   // Bleak Grass' stacks on the enemy: % additional Erosion Damage taken, on average
    double cappedWindows = 0.0;     // share of 0.2 s windows over the damage cap (Config "damage cap per window")
    // A Combo skill's hits in their order (comboAttack), so the window cap plays a Starter and a Finisher at their own
    // sizes. Each stage's `damage` is one attack's average (crit and Double Damage in); chains of `chains` attacks walk
    // `order`, each attack at its Multistrike Count's multiplier (`countMultiplier`, "during Multistrike" gains
    // `gained` from count 1 on). Empty for other skills.
    struct ComboStage {
        double damage = 0.0, time = 0.0, extraTime = 1.0, gained = 1.0;
        int hits = 1;
        double tripled = 0.0, doubled = 0.0, quadShare = 0.0;
    };
    struct ComboPlan {
        std::vector<ComboStage> stages;
        std::vector<std::size_t> order;
        std::vector<std::pair<int, double>> chains;   // attacks in a chain, its chance
        std::vector<double> countMultiplier;
        int initialCount = 0;
        bool firstGains = false;   // the chain's first attack takes `gained` too (Stalker at 100%+ chance)
    };
    ComboPlan combo;
    // A Barrage spell's waves (Blizzard; castWaves, the Barrage rule): every cast drops `fixed` waves plus each chance
    // line's waves (chance, waves) on its share of the casts; the Nth wave deals x(1 + bonus x (N - 1)) and lands `gap`
    // seconds after the one before. The cast's hit (hitsPerCast) is their average; the Dummy lands them one by one, with
    // the cast's one crit roll. fixed 0: none.
    // A channelled Barrage (Inexhaustible Barrage) drops them on its release, every `releaseEvery` uses.
    struct BarrageWaves {
        double fixed = 0.0, bonus = 0.0, gap = 0.0, releaseEvery = 1.0;
        bool lastWave = false;   // Avalanche: every wave x(1 + bonus x (N - 1))
        double landing = 0.0;    // waves hitting the dummy (Config), 0: all
        std::vector<std::pair<double, double>> chances;
    };
    BarrageWaves barrageWaves;
    // Charges held in town (Lightning Storm's "+1 Max Charges"): a Cold Start's casts beside the first, `openingGap` s apart.
    int openingCasts = 0;
    double openingGap = 0.0;
    double unfiredBolts = 0.0;
    double multistrikeAttacks = 1.0;     // expected attacks per Multistrike chain (1 = no Multistrike)
    double demolisherEvery = 0.0;        // seconds between Demolisher Charges gained (0: none)
    double sentryPlacementsPerSecond = 0.0;   // a Sentry skill: your own casts or attacks that place it (the Sentries' are castsPerSecond)
    double usesPerThrow = 1.0;           // Escapist bombs: uses of the skill a throw (its bombs), 1 otherwise
    // Event Activation Media (SkillDps.cpp mediumEvents): this skill's own events a second for each Medium a buff or curse
    // sits on, and whether one of those came further apart than its cooldown (Full DPS then pools every part's events).
    std::map<std::string, double> mediumEventRates;
    bool mediumEventsShort = false;
    double comboFinishersPerSecond = 0.0;   // a Combo skill's Finishers cast a second, every Tangle's
    double spellBurstsPerSecond = 0.0;   // activations; each casts the spell Max Spell Burst + 1 times
    double spellBurstCasts = 0.0;        // casts per activation
    double spellBurstChargeSpeed = 0.0;  // % of the base, every bonus in it, charge gained on casts left out (0: no Spell Burst)
    double spellBurstRecharge = 0.0;     // s from one activation to the next full charge (Burst Activation: between triggers)
    // For the Dummy, which places the casts you make and bursts every `castsPerBurst`-th (0: no Spell Burst): a burst
    // cast's damage over a normal cast's, and the Ingenuity Overloads' burst casts a cast you make, spread evenly.
    double castsPerBurst = 0.0;
    double spellBurstScale = 1.0;
    double spellBurstExtraPerCast = 0.0;
    double frostbiteRating = 0.0;
    double igniteChance = 0.0;      // per hit, 0-1 (Flame Focus gains Focus Pts per Ignite inflicted)
    double blurRating = 0.0;   // time-average Blur Rating (or the Config value)
    double blurCycle = 0.0;    // seconds between Blur ending or being refreshed (0 = no Blur)
    bool blurRefreshed = false;   // Valerie's refresh: lost and gained each cycle, never gone
    double blurDecay = 0.0;       // Rating lost a second, for the Dummy's Blur row (0: not stepped)
    std::vector<DpsFactor> factors; // every multiplier on the hit, for breakdowns and tests
    Breakdown breakdown;
};

// Rehan's Berserk cycle, part by part (calculateMainSkillDps), for the Dummy simulator (tob/Dummy.h): the build-up's
// pass, then Berserk's own passes, each at its full rates while it acts. The long-run average is
// (1 - uptime) x buildUp + uptime x (armedShare x berserk + spiritShare x spirit + burst).
struct BerserkParts {
    std::shared_ptr<const SkillDpsResult> buildUp, berserk, spirit, burst;   // spirit, burst: null without them
    double maxRage = 100.0;
    double buildUpSeconds = 0.0;   // 0: Berserk all the time (Config "always berserk", or it never ends)
    double berserkSeconds = 0.0;   // 0: never ends
    bool fromTown = false;         // the run starts at 0 Rage, with a whole build-up even when Berserk then never ends
    double uptime = 1.0;
    // The share of Berserk you attack in (the last part of it: Ritual of Offering's Disarm comes first) and the share the
    // Spirit attacks in (the last part: Fury's Onslaught's Spirit arrives 2/3 s after your first use).
    double armedShare = 1.0, spiritShare = 1.0;
    // The Life swing (Seething Silhouette: self-damage, Life costs, Regain; engine/src/mechanics/LifeSwing.cpp): each
    // part's load, null when Life does not swing, and each part's average Missing Life (% of Max Life) once settled.
    std::shared_ptr<const calc::LifeLoad> buildUpLife, berserkLife;
    double buildUpMissing = 0.0, berserkMissing = 0.0;
};

// Hit DPS of the build's main skill against the configured enemy.
SkillDpsResult calculateMainSkillDps(const BuildState& build);

// Crit rolls a second (owner, 2026-12-04): a use rolls crit once per damage source, so one roll per cast or attack
// landing, per Spell Tangle group and per Shadow; its projectiles, Barrage waves and repeat hits share it. On-crit
// effects count these (Config "crit rolls per second", tob::critRolls), not hits.
inline double critRollsPerSecond(const SkillDpsResult& r) {
    const double uses = r.actionsPerSecond > 0.0 ? r.actionsPerSecond : r.castsPerSecond;
    return uses * std::max(1.0, r.tangles) *
           (1.0 + r.shadowCount + (r.forks.share > 0.0 ? 1.0 : 0.0));
}

// Full DPS (owner, 2026-10-31): the main skill plus every other active skill marked "full_dps" on the Skills tab, for
// builds whose damage comes from skills that are not the main skill (a main skill kept to trigger a Pactspirit like
// Kitty Express). ASSUMED: each included skill is worked out as if it were the main skill, with the rest of the build
// as it is, and the skills' DPS add up.
struct FullDpsPart {
    std::string skill;
    double dps = 0.0;
    bool main = false;
    SkillDpsResult result;   // the skill's whole calculation (sheet, breakdown) as the main skill
    // Two or more parts cast by hand with "rotation_casts" set share your time by the rotation's casts (owner,
    // 2026-12-04): this part's share of the time; dps is result.dps x share. 1 when it is not in a rotation.
    double rotationShare = 1.0;
    double rotationCasts = 0.0;   // its casts in the rotation (0: not in one)
};
struct FullDpsResult {
    double dps = 0.0;
    std::vector<FullDpsPart> parts;   // the main skill first, then the included skills in slot order
};
// `mainResult` is the main skill's result when the caller already has it.
FullDpsResult calculateFullDps(const GameData& data, const nlohmann::json& build, const SkillDpsResult* mainResult = nullptr);

// Config "damage cap": the game's 3T per 6 frames, on the average or per window; Ill Omen's True Damage is left uncapped.
SkillDpsResult withDamageCap(SkillDpsResult r, const Config& cfg);

// Whether calculateMainSkillDps reads this stat. Parsed mods of other stats are recognised but not
// modelled yet (e.g. weapon-local stats until attack DPS exists); the coverage report shows them.
bool isModelledStat(std::string_view stat);

// x1.10 per level 21..30 and x1.08 per level above 30.
double skillLevelDamageMultiplier(int level);

} // namespace tob
