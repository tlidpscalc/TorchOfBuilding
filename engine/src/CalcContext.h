#pragma once
// The state of one DPS calculation. calculateOnce (SkillDps.cpp) makes a CalcContext from the build and runs its steps in
// order (CalcContext::run). Each step is a member function in its mechanic family's file under mechanics/; the members
// below are the values the steps share, grouped by the file of the step that sets them. A step sees every Config write
// and built-in mod of the steps before it: docs/engine/calc-pipeline.md lists what each step reads and writes.
// An edit here rebuilds every mechanics file (~10 s against ~2 s for one of them): a helper only its own file calls need not
// be a member, a static function there that takes the CalcContext does.

#include "CalcPasses.h"
#include "NoInline.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <deque>
#include <format>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <vector>

namespace tob::calc {

struct SheetRows;   // SheetRows.h

struct CalcContext {
    explicit CalcContext(const BuildState& b) : build(b) {}
    SkillDpsResult run();   // SkillDps.cpp: the steps, then what the Dummy reads of them (recentRamps)
    SkillDpsResult runSteps();
    void heldTraitStats(SkillDpsResult& out);   // HeroTraits.cpp
    void ammoBonuses(SkillDpsResult& out);   // Speed.cpp: what the magazine reads (Magazine.cpp)
    // --- Context.cpp: for the Dummy -------------------------------------------------------------------------------------
    void recentRamps(SkillDpsResult& out);
    bool readsVar(std::string_view var);
    // A debuff on the dummy, always up while the build has it: a full row on the Dummy's Debuff Timeline.
    void debuffRow(const std::string& label) {
        if (std::ranges::none_of(r.coldRamps, [&](const ColdRamp& c) { return c.label == label; }))
            r.coldRamps.push_back({"", label, 1.0, 0.0, 0.0, 1.0, true, "Enemy debuffs"});
    }

    struct IllOmenRound {
        double dotStacks = 0.0;   // stacks the DoT has to add per round
        double extra = 0.0;       // stacks added for free per round
        double held = 0.0;        // stacks the enemy holds on average
    };

    struct BlessingTriggerTiming {
        double timer = 0.0, speed = 0.0, interval = 0.0, frames = 0.0;
    };

    // The skill's hits deal nothing (firingPasses, SkillDps.cpp): no Ignite, Wilt or Trauma, and nothing recorded off its hits.
    bool hitsDealNothing() const { return cfg.flag(kNoHitDamage); }
    struct AilmentDef {
        const char* name;
        const char* damageStat;
        DamageType type;
        double duration;
        double maxStacks;
    };

    struct EscapistRates { double whimsyEssence = 0.0, flash = 0.0, explosions = 0.0, ingenuity = 0.0, overloads = 0.0; };

    struct Strike {
        double damage = 0.0, erosion = 0.0, time = 0.0;   // per attack
        double elemental = 0.0;   // the Fire, Cold and Lightning part (Mercury Baptism records it)
        double speedInc = 0.0;
        double critChance = 0.0;  // the main hand's
    };

    static constexpr double kUnbounded = std::numeric_limits<double>::infinity();
    static constexpr AilmentDef kAilments[] = {
        {"ignite", "IgniteDamage", DamageType::Fire, 4.0, 1.0},
        {"wilt", "WiltDamage", DamageType::Erosion, 1.5, 30.0},
        {"trauma", "TraumaDamage", DamageType::Physical, 4.0, 1.0},
    };

    const BuildState& build;
    SkillDpsResult r;
    const MainSkill& s = build.main;
    // False when Full DPS works out another skill in the main skill's place: "Main Skill" lines are not its own.
    const bool isMain = (s.tags & bit(SkillTag::Main)) != 0;
    ModDB db = build.mods;          // copy: the engine's built-in buffs and debuffs are added below
    Config cfg = build.config;

    // --- Elixirs.cpp ----------------------------------------------------------------------------------------
    std::vector<Mod> elixirs;
    void applyElixirs();

    // --- Context.cpp: the defences again with what the steps found (Blur, Pure Heart, Realm of Mercury...) ----
    std::vector<Mod> defenceMods;
    std::set<std::string> defenceFlags;
    bool defenceStacks = false;     // a line reads Tenacity Blessing's stacks, Max Focus Blessing or the Sentries: again with them
    bool regenFromStacks = false;   // Life Regeneration was worked out again with the Blessing stacks
    void defenceFlag(const std::string& flag);
    bool defenceLifeConsumed = false;   // a defence line reads the Life consumed recently (Crimson King): again once it is known
    bool defencesChanged() const;   // a step found something the defences read
    BuildState defenceBuild();   // the build as the defences read it, with what the steps found
    void laterDefences();

    // --- DefenceStates.cpp ----------------------------------------------------------------------------------
    bool chargeKnown = false;   // the Energy Shield Charge is worked out with what the build does (shieldCharge)
    void defenceStates();
    void overShield();
    void defenceDamage();
    void holdTemporaryMana();
    double shieldChargeStartsEvery();
    void fortitude();
    void fortify();
    void shieldCharge();
    // --- DefenceUses.cpp
    void windBarrier();
    void emergencyAvoidance();
    void finisherRegain(double share);
    void redShoes();
    void controlRestores();
    void deflectionGains();
    void deflectionSources();
    void thrillBarrier();
    void barrierBurst();
    // What sets Barrier Burst's casts, for the Sheet (DefenceSheet.cpp).
    struct BarrierBurstPace {
        double damaged = 0.0;    // times a second you take damage
        double every = 0.0;      // s between two Barriers; 0: none comes, or nothing takes it
        double finds = 0.0, charges = 1.0;   // damages that find one Barrier, and charges held: the fewer cast
        double cooldown = 0.0, baseCooldown = 0.0;
        std::string limit;
        std::vector<std::pair<std::string, double>> from;
    } burstPace;
    double agilityDevoured = 0.0;   // NewGod.cpp: Agility Blessing stacks at each devouring

    // --- SpellBurst.cpp -------------------------------------------------------------------------------------
    std::optional<double> otherUsesCache;
    double waveBurst = 1.0;
    std::string waveBurstPart;
    bool bursts{};
    double burstRecharge = 0.0;
    double castsPerBurst = 0.0;
    double burstCharges = 0.0;   // Spell Burst charges a burst consumes (Max Spell Burst); it casts one time more
    void halveSpellBurst();
    void slowSpellBurst();
    void waveBursts();
    void spellBurst();
    void spellBurstTiming();
    void squidnovaSource();
    void squidnovaBuff();
    void burstCritRating();
    void turmoil();
    void burstCasts();
    double otherUses();
    double waveBurstFor(std::string part);
    double burstNatural = 0.0;   // s to a full charge without the main skill's own charge-on-cast rolls
    std::pair<double, double> burstTiming(double extraMore);
    int castsTogether = 1;   // Spacetime Illusions that cast at the same moment
    double burstSlots(double casts, int first);

    // --- Escapist.cpp ---------------------------------------------------------------------------------------
    bool throwsBombs{};
    double usesPerThrow = 1.0;   // Escapist: uses of the skill a throw (attackRate)
    // Hits a use of each part on the dummy: a projectile component's landing projectiles, and Hammer of Ash's pummel,
    // Ember and explosions (Projectiles.cpp, hammerOfAshHits).
    double ashExplosionsPerHit();   // Hit.cpp
    double partHits(const std::string& name) const {
        if (s.projectiles.embersOnTarget) {
            if (name == "pummel") return pummelHits;
            if (name == "explosion") return explosionHits;
        }
        if (name == "steep strike" && s.steepFlames > 0.0) return steepFlameHits;
        return name == s.projectiles.component ? partProjectileHits : 1.0;
    }
    double bombCritChance = 0.0;
    double overloadsPerSecond = 0.0;
    double machineCasts = 0.0;
    void escapistBombs();
    void whimsySignal();
    void contingencyMachines();
    void machineHits();
    double bombThrowsPerSecond(const EvalContext& c);
    double bombsPerThrow(const EvalContext& c);
    std::pair<double, double> spareBombs(const EvalContext& c);
    std::pair<double, std::string> groupOf(std::string_view stat);
    EscapistRates escapistRates(double burstsPerSecond, double casts, double overloads);

    // --- Context.cpp ----------------------------------------------------------------------------------------
    VarResolver resolver;
    EvalContext ctx;
    double jumps{};
    bool jumpsConfigured = false;   // the Config sets "jumps"
    bool stalker{};
    double stalkerStacks{};
    double movementSpeed{};
    EvalContext character;
    double characterRecovery{};
    void situationDefaults();
    // Counts.cpp: what "recently" and "for each" lines count that the build itself settles.
    void levelAndCritCounts();
    void evasionsRecently();
    void havingDeflection();
    void everyNthDouble();
    void spellProjectilesRecently();
    void summonerCounts();
    void varResolver();
    void regainedRecently();
    void countJumps();
    void movementOnEvents();
    void movementFrom(std::string_view event, double perSecond);
    void movementAndStacks();
    void attributes();
    void weaponSituation();
    void characterTiming();
    void skillCosts();
    double base(std::string_view stat);
    bool flagSet(std::string_view stat);
    std::pair<bool, double> timeShared(std::string_view stat, const EvalContext& c);
    double attribute(std::string_view stat);
    double mainStatPoints(const std::vector<std::string>& stats);   // the main stats that add damage
    double characterDuration(double seconds);

    // --- Hit.cpp --------------------------------------------------------------------------------------------
    double mainStatPerPoint{};
    bool physicalTakenAsLightning{};
    bool physicalTakenAsFire{};
    bool duringMultistrike = false;   // "... during Multistrike" (Devouring Tide): on for a chain's attacks with a count
    std::vector<Conversion> conversions;
    double trinity{};
    EvalContext hitCtx;
    double addedMin{};
    double addedMax{};
    double perHitBase{};
    double baseAvg{};
    // Flat added damage of the types other than the spell's own, as much of the own type as it is worth after every factor
    // (hitPortions): for one hit, and for all the hits of baseAvg.
    double otherFlat = 0.0, otherFlatAll = 0.0;
    double mainStat = 0.0;
    double inc{};
    std::vector<std::pair<double, DamageTypeMask>> hitShares;
    double onCrit{};
    double castsLanding{};
    double castDamage{};
    void enemySide();
    void damageRolls();
    double resistanceReversal{};   // Reactive Rainbow: the share of your hits at the enemy's Elemental Resistance turned negative
    void collectConversions();
    void trinityPenetration();
    void erosionPenFromElemental();
    void mainHandForSpells();
    void spellHit();
    void hitPortions();
    void spellCrit();
    void spellDps();
    void mainSpellRepeats();
    void thunderbolts();
    double enemyArmor(const ModDB& d, DamageType t, const EvalContext& c);
    double enemyRes(const ModDB& d, const EvalContext& c);
    DamageType mitigatedAs(DamageType t);
    double luckyCrit(double chance);
    double rollShare(const EvalContext& c, bool hit = false);
    double rollAverage(double min, double max, const EvalContext& c);
    std::vector<DamagePortion> withGained(std::vector<DamagePortion> portions);
    bool skillDeals(DamageType type);
    std::vector<DamagePortion> dealtPortions();   // skillDeals' units of each type dealt
    DamageType baptismInfiltrationType();         // Rosa.cpp
    void factor(std::string name, double v);
    double baseAverage(const EvalContext& c);
    double hitsOfBase();
    DamageRange addedTo(DamageType t);
    // A part's or an extra hit's damage (its own type's average `avg`) over the hit's, their flat damage of other types in.
    double overBase(double avg) const { return baseAvg > 0.0 ? (avg + otherFlat) / (baseAvg + otherFlatAll) : 0.0; }

    // --- Sentries.cpp ---------------------------------------------------------------------------------------
    bool sentry{};
    double sentries{};
    void sentryCounts();
    void spellSentries();
    double demolisherSpeed();
    bool sentriesPlaced() const;
    bool sentriesPlacedBy(double rate);
    struct SentryTurn {   // a Sentry a trigger keeps replacing: how long it stands, how long of that it attacks, how many are placed a second
        double seconds = 0.0, active = 0.0, perSecond = 0.0;
    };
    std::optional<SentryTurn> sentryTurn();
    void replacedSentryChains(const std::function<double(double, double)>& attack, double wait);
    double sentryFrequency(const EvalContext& c, double speedInc, double speedMore);
    double sentryDemolisher(double castRate);

    // --- IllOmen.cpp ----------------------------------------------------------------------------------------
    bool illOmen{};
    bool illOmenCounted{};
    IllOmenRound omenRound;
    void illOmenRounds();
    void addTurbulence();
    void addIllOmen();

    // --- Tangles.cpp ----------------------------------------------------------------------------------------
    bool tangled{};
    void tangleCount();

    // --- Blessings.cpp --------------------------------------------------------------------------------------
    bool hasReaping{};
    bool nonCrits{};
    std::optional<double> hitsPerSecond;
    std::optional<double> castsPerSecond;
    double critChance{};
    bool tenacityToAgility{};
    bool agilityToTenacity{};
    double agilityBonus{};
    double tenacityBonus{};
    double focusBonus{};
    double desecrationMax = 3.0;
    void desecration();   // Blessings.cpp
    void addDepravity();   // IllOmen.cpp
    std::optional<double> fixedMax;   // "Max stacks of each Blessing: N": its value, since db.add moves the mods
    double maxFocus{};
    double maxAgility{};
    double maxTenacity{};
    double focus{};
    double agility{};
    double tenacity{};
    double blessingsConsumed = 0.0;
    double triggerInc = 0.0;
    double triggerMore{};
    std::optional<BlessingTriggerTiming> triggerTiming;   // for the Sheet: the interval and its breakpoints
    void blessingSources();
    void blessingCounts();
    void blessingEffects();
    void minionBlessings();   // your Minions' own stacks (Commander's Gambit), into troopDb and minionTenacity
    double minionTenacity{}, minionFocus{}, minionAgility{};
    void allyBlessings();   // Troops.cpp: from a follower's lines for allies
    void minionFervor();    // Troops.cpp
    double blessingEffect(const std::string& type);
    void blessingTriggers();
    double generation(const std::string& t, double* gains = nullptr);   // stacks a second; `gains`: how often
    bool hasSource(const std::string& t);
    double blessingStacks(const std::string& t, double max, bool canGain, const std::string& alsoFrom = {});
    bool sourceWorks(std::string_view need);
    double blessingMax(const std::string& t);
    double chainChance();   // the Multistrike chance a chain of the main skill has (0 when it cannot Multistrike)
    void spendBonuses(const std::string& t, double rate, double spentPerCast, double regular, bool configured);
    void veryLuckySpend(const std::string& t, double rate, double regular, bool configured);
    void multistrikeMaxSpeed();
    double blessingSpends = 0.0;   // stacks of the type being counted spent a second, for "consumed recently"

    // --- Channelling.cpp ------------------------------------------------------------------------------------
    bool channelled{};
    double maxChannel{};
    bool spendsChannel{};
    double channelRounds{};
    double atMaxPartRounds{};   // rounds per at-max part (Fire Explosion, Icy Blade); 0 for none
    double barrageWaves = 0.0;
    double barrageProjectiles = 0.0;   // Bombard with a gun: a release's projectiles, waves growing (barrageWaveBonus)
    double firstHits{};
    double extraDamage = 0.0;   // other parts, in first-part hits per second
    double extraHits = 0.0;   // their hits per second
    double extraAilmentHits = 0.0;   // the same weighted by the Shotgun falloff, for ailments
    void channelling();
    void barrageWaveBonus(double fixed);   // the Barrage rule: chance waves, damage increase per wave
    void castWaves();
    double waveGap();   // seconds between a Barrage spell's waves
    void tides();   // Tides.cpp
    void holyDomain();   // HolyDomain.cpp
    void channelledParts();
    void channelledSpell();
    double ringTurnsPerSecond() const;   // Ring of Blades' blades
    void galeSeconds();

    // --- Speed.cpp ------------------------------------------------------------------------------------------
    double loopShare = 1.0;   // the main skill's share of the time
    double jumpFrameScale = 1.0;   // Wrathful Vault's jump: the sheet's rate over the whole frames' rate (Speed.cpp)
    bool mainCastByHand();     // Speed.cpp
    double mobilityInterval = 0.0;   // seconds between Mobility casts, 0 = none
    double castInc{};
    double castMore{};
    void mobilitySkills();
    void castRate();
    void alternateCasts();
    void tangleBreakpoint();
    void noteBreakpoint(bool trigger, double frames, double speed, double increased, double next, double below);
    void comboBreakpoint(const std::vector<std::size_t>& order, const std::vector<bool>& early, const std::vector<std::pair<double, double>>& timing);
    void fixedCooldownCasts();
    double recoveredCooldown(double seconds);
    bool waitsForCooldown = false;   // Lightning Storm: its cooldown, not its cast time, sets its casts
    void stormCooldown();
    void leapInPlace();
    void spiralHits();
    double bardSongTicks();
    void bardSong(double speed);
    void triggeredCasts();
    double usedShare(double casts);
    double triggeredMainCasts(bool note);   // the main skill's triggered casts a second (attackRate adds them too)
    void attackSpeedFalloff();
    bool attackSpeedFallsOff();   // Gale Slash's Mobility falloff
    double weaponsSpeed() const;
    double increasedAttackSpeed(double speedInc);   // attacks a second before the additional bonuses
    double handAttackRate(double speedInc, double more);   // attacks a second by hand, all bonuses and the falloff in
    double jumpRate(double sheetRate);   // Wrathful Vault's jumps a second, whole frames, at the sheet's rate
    double extraComboPoints(int starters);   // Attacks.cpp
    void windWake();

    // --- Ailments.cpp ---------------------------------------------------------------------------------------
    bool noElementalAilments{};
    std::vector<std::string> minionAilments;
    std::set<std::string> ailments;
    double fight{};
    std::optional<Mod> explosion;
    void elementalAilments();
    void frostbite();
    void iceCage();
    void ignite();
    void ablaze();
    void ailmentsOnEnemy();
    bool skillNumbs{};             // a skill of yours Numbs the dummy (ailmentsOnEnemy)
    bool ownHitNumbs{};            // this skill's own hits Numb (ailmentsOnEnemy)
    double felineNumbStacks{};
    double ownNumbStacks{};        // the stacks this skill's own lines keep up (otherNumbStacks)     // Feline Figure's own stacks held, with Charging Equation
    bool dealsLightning{};         // the skill's damage is or becomes Lightning
    bool hitsLightning{};          // or has some Lightning in it: the weapon's, flat added, gained (damageTypesDealt)
    double otherNumbStacks();
    void countNumbInflicts();
    double trueBodyNumbStacks(double stacks, double interval, double seconds);
    double numbSeconds() const;   // a Numb's duration
    BuildState::NumbedCycle numbCycle(double hitStacks);
    BuildState::NumbedCycle numbedOnDummy(double raw, double fromSkills);
    bool trueBodyOwn{};   // True Body is this skill's own line
    double trueBodyEach{}, trueBodyInterval{}, trueBodyHeld{};   // True Body's stacks a landing, its interval and average
    void numbed();
    double felineCritNumbed(double stacks);
    void ailmentTypeCounts();
    void ailmentDefs();
    void burningShot();
    void afflictionEffect();
    void maxAffliction();
    void trueFlame();
    double afflictionPerPoint();
    double frostbiteEffect(const EvalContext& c);
    double groupSum(std::string_view stat, const std::string& group);
    double ailmentRollFactor(const std::string& ailment, double hitCritChance);
    double rampAverage(double rampTime);
    void addAilments(double hitsPerSec, double flatAddedAvg, double shotgunShare = 1.0);
    struct FinisherDeterioration {   // a Combo Finisher's own (Crescent Slash: Rising)
        double damageShare = 0.0, hitShare = 0.0, extraStacks = 0.0, damageScale = 1.0;
    };
    void addDeterioration(double erosionHitDps, double hitRate, const FinisherDeterioration& finisher);
    FinisherDeterioration finisherDeterioration(const std::vector<double>& stageDamage, const std::vector<double>& stageHits);

    // --- Legendaries.cpp ------------------------------------------------------------------------------------
    bool saints{};
    std::array<std::pair<DamageType, double>, 3> saintsPick;
    void saintsPicks();
    void threeSaints();
    void sagesInsight();

    // --- EnemyDebuffs.cpp -----------------------------------------------------------------------------------
    std::map<DamageType, double> infiltrations;
    bool infiltrationsSet{};
    void frail();
    void infiltrationTypes();
    void infiltrationEffects();
    void allInfiltrations();
    void crowdControl();
    void illWill();
    void condensedFrost();
    void ailmentOrControlTypes();
    void firstFlake();
    bool enemyGets(std::string_view stat);
    void barbarianIntimidation();
    void followerDebuffs();
    void synergyShift();
    double controlInTurn();
    double controlTurnShare = 0.0;   // of the time Paralysis is up by it, and Weaken as long
    // Reflected.cpp
    void reflectedOnYou();
    bool keptOff(const char* ailment) const;
    bool dealsInfiltrationType(DamageType type);
    void hasInfiltration(DamageType type, double up);
    void inflictInfiltration(DamageType type, double share, const std::string& source);

    // --- Buffs.cpp ------------------------------------------------------------------------------------------
    double terraCastRate = 0.0;
    void warcry();
    void fervor();
    double fervorToLife(double rating, double perSecond);
    double blurFromAvoiding();
    void tranquility();
    void fervorDistance(bool fervorOn);
    void blur();
    void blurDefences();
    double reapPulse(const std::vector<std::pair<const Mod*, double>>& sources);
    void followerReaps(double dotDps);
    void nightFeather();
    void playerBuffs();
    void hasten();
    void stealth();
    void ferocity();
    void repentanceAndProfane();
    void stackBuffs();
    void leapBuff();
    bool consumesMana();
    void valkyriesHymn();
    void auraBuffStacks();
    void spellTorrent(double full);
    void mysticSpread();
    void skillBuffStacks();
    void critBuffStates();
    // Publishes a chance-based state for the Dummy (one per var: a later pass's replaces it).
    void addChanceState(ChanceState state) {
        std::erase_if(r.chanceStates, [&](const ChanceState& c) { return c.var == state.var; });
        r.chanceStates.push_back(std::move(state));
    }

    // --- Chains.cpp ----------------------------------------------------------------------------------------
    void chainsOfEnslavement();
    void governance();

    // --- SpacetimeIllusion.cpp ------------------------------------------------------------------------------
    double illusionWeight = 1.0;
    void spacetimeIllusion();

    // --- Projectiles.cpp ------------------------------------------------------------------------------------
    double projectiles{};
    double fixedProjectiles(double fired);
    double firedProjectiles{};   // fired a cast, landing on the dummy or not (all reach Stasis Vault's edge)
    double partProjectileHits = 1.0;
    double partProjectilesLanding = 1.0;   // Marked Rain of Arrows: Explosive Arrows on the dummy a cast (whole hits, for crit rolls)
    double pummelHits = 1.0, explosionHits = 1.0;   // Hammer of Ash
    double steepFlameHits = 1.0;   // Flame Slash: a Steep Strike's fire torrents on the dummy, later ones at the falloff
    void fireTorrents();
    double explosionsFired = 0.0;                   // Hammer of Ash: on the dummy or not
    double stormWidening = 0.0;                     // Surging Thunder: % base radius at a storm's last strike (Areas.cpp draws it)
    double explosionsLanding = 0.0;                 // Hammer of Ash: whole explosions on the dummy a charged use
    double chargedUseEvery = 0.0;                   // seconds between the uses that consume one (0: none)
    double chargedUseShare = 0.0;                   // the share of uses that consume a Demolisher Charge (Attacks.cpp)
    void hammerOfAshHits(double fired, bool shotgun, double falloffPct);
    double multipleDamage{};
    double laterHit{};
    bool shotgunOn{};   // projectileCount: the skill has a Shotgun Effect (its own, a support's or Blitz Strike's)
    double blitzShare{};   // Blitz Strike: share of the time with its Shotgun Effect (projectileCount)
    void smallFireballs();
    void convergeExplosions();
    void splitCount();   // a Parabolic skill's Splits, before damage (Grenade reads them)
    double splitQuantity = 0.0;   // the average cast's; with Projectile Split splitLuck of the casts have splitsLucky, the rest splitsUsual
    double splitsUsual = 0.0, splitsLucky = 0.0, splitLuck = 0.0;
    struct ThrownHits { double hits, jumps; };
    static constexpr double kThunderboltRadius = 3.5;   // metres, its explosion with no Skill Area
    double thunderboltRadius();
    ThrownHits thrownHits(double splits);
    ThrownHits thrownHits();   // Thunderbolt Overload: its explosions on the dummy, Splits and Jumps
    void throwHits();
    void throwJumpsSoFar();
    void projectileCount();
    double multipleDamageNow();   // Double / Triple / Quadruple Damage under the current Config (a combo stage's)
    void projectileHits();
    void bladeStay();
    void stormStrikes();
    void sparkleHits();
    double recalledPasses();
    void forkingThunder();
    void moonblades();
    void explosionBonuses();
    void houndsFangs();
    void frostTerraOnEnemy();
    void winterBite();      // Frost Terra: Winter's Bite's debuff, after terra() counts the Charges consumed
    void stormCurrents();   // Storm Field: Conduction's Currents bonus
    double returnInstances = 0.0;   // a cast's returning and Recalled passes of its projectiles (projectileHits)
    void castsRecently();

    // --- ShadowStrike.cpp -----------------------------------------------------------------------------------
    double shadowShare = 0.0;   // the Shadows' part of a cast's damage (for Mirage)
    double shadowCount = 0.0;
    void shadowTracking();
    void shadowAttacks();

    // --- Areas.cpp ------------------------------------------------------------------------------------------
    void skillAreas();
    struct Flames {
        double count = 0.0, steps = 0.0, onDummy = 0.0;   // steps: full 115% Area bonuses; onDummy: Config's count where it has one
        double width = 0.0;                  // metres across one
        std::vector<double> angles;          // degrees off the dummy, the nearest first
    };
    Flames steepStrikeFlames() const;
    AreaCircle flamesArea() const;
    struct AshAreas {
        double pummel = 0.0, explosion = 0.0;   // metres, with Skill Area
        bool pummelReaches = true, sideEmbersReach = true;   // the dummy, where it stands
        double behind = 0.0, side = 0.0;   // where the side Embers go off: metres behind the dummy and beside it
    };
    AshAreas ashAreas() const;
    AreaCircle emberArea(const AshAreas& a);

    // --- Troops.cpp -----------------------------------------------------------------------------------------
    bool magus{};
    ModDB troopDb;
    double command{};
    double levelFactor{};
    TagMask troopTags{};
    double recasts = 0.0;
    double life{};
    void phantomBlink();   // Troops.cpp
    double selfDestructSeconds(const MainSkill::MinionSkill& ms);   // Troops.cpp
    double selfDestructRate(const MainSkill::MinionSkill& ms, bool report);   // Troops.cpp
    double alive = 1.0;
    std::size_t n{};
    std::vector<double> perSecond;
    std::vector<double> speeds;
    std::vector<double> magusCycle;
    double beamCoefficientBuff{};   // darkGateBuff: Shriek's part of a later beam's Shotgun coefficient, by its uptime
    double overloadUp{};          // troopOverload: the share of the time Overload is up
    double overloadShare = 0.0;   // ... with or without a speed bonus, for the Minions' own defences
    double overloadSpeed{};       // troopOverload: its increased speed while up (averaged into troopDb as overloadUp x it)
    double overloadUpDamage = 1.0;    // troopOverload: its damage multiplier while up, and on average (troopDb holds the average)
    double overloadAverageDamage = 1.0;
    std::vector<double> overloadPairing;   // rotate: x on each skill's hits for Overload's speed and damage coming together
    struct MagusSpeedBuff {
        Mod averaged;       // as added to troopDb: its value x its uptime
        double uptime{};
    };
    std::vector<MagusSpeedBuff> magusSpeedBuffs;   // troopRotation: a Magus' Empower Skill speed buffs, for rotate
    double magusFramedSpeed(const MainSkill::MinionSkill& ms, const EvalContext& mc, std::string_view speedStat, double speedInc,
                            double speedMore);
    std::vector<ModDB> skillDbs;
    double critShare{};
    double yourRating{};
    double yourCritDamage{};
    double perTroop = 0.0;
    std::vector<double> sheetHit;
    std::vector<double> sheetCritChance;
    std::vector<double> sheetCritMultiplier;
    SkillDpsResult troopsAndMagi();
    void troopMods();
    void minionArmor();
    void commandSteps();
    void troopUses();
    void recentlySummoned();
    void troopOverload();
    void darkGateBuff();
    void risingEdge();
    double machinesJoy(double cooldown, double lasts);
    void troopRotation();
    void minionSpellBurst();
    void mainHandForMinions();
    void minionStates();
    DamageRange minionWeapon{};   // the main-hand weapon's damage, part of the Minions' Base Damage
    void minionCounts();
    void troopSkillMods();
    void troopHits();
    void troopAilments();
    void magusReaps();
    void troopSheet();
    std::vector<std::string> troopSheetAttributes();
    double useHits(const MainSkill::MinionSkill& ms);
    double useRolls(const MainSkill::MinionSkill& ms);
    double minionBeams(const MainSkill::MinionSkill& ms);
    EvalContext skillCtx(const MainSkill::MinionSkill& ms);
    void rotate(bool report);
    double mainStatFactor(const MainSkill::MinionSkill& ms);

    // --- Magi.cpp -------------------------------------------------------------------------------------------
    EvalContext magusCtx;
    bool merged{};
    bool tango{};
    bool cannotUseUltimate{};
    double softStorm{};
    double worldWithin = 0.0;
    double enhancedChance{};
    double magusCastings = 1.0;   // the Fire Magus' castings an Enhanced cast makes, on average (Double/Triple Casting)
    void sweepingFury();
    void starfall();   // Projectiles.cpp: Fallen Star: Starfall's giant Comets
    double devourPeriod();   // NewGod.cpp: seconds between two devourings (0: none)
    double takeEvery(double period, double rate, bool configured, double& held, double wait = 0.0);   // NewGod.cpp
    double blessingGainKept(const std::string& t);   // StackLoss.cpp, a Netherrealm map's losses
    void loseBlessings(const std::string& t, double rate, double gains, bool configured, double& regular);
    void shockwaveTakes(const std::string& t, double rate, bool configured, double& regular);
    void devourBlessing(const std::string& t, double rate, bool configured, double& regular);   // NewGod.cpp
    double devourFervor(double rating, double perSecond, bool fixed);   // NewGod.cpp
    double miraculousGains();   // Blessings.cpp: Miraculous Gain's triggers a second
    void raiseToMax(const std::string& t, double up, double& stacks);   // Blessings.cpp: Miraculous Gain's max Blessings
    void miraculousSkills();   // Blessings.cpp: its Empower and Defensive skills' lines, by the Gains a second
    void miraculousStates(double gains);   // Blessings.cpp: its picks, rolled per Gain in the Dummy
    double godOfWarUp = 0.0;   // Miraculous Gain's 5 stacks of God of War's Blessing: share of time up (blessingCounts)
    double ultimateBonus = 0.0;
    void magusTraits();
    void magusNourishment();
    void fullBloom();
    void euphoria();
    void magusTriggers();
    double magusUses(std::size_t i);
    double triggersByUses(std::size_t i);
    double triggersByDamage(std::size_t i);
    double empowerTriggers(std::size_t i) { return triggersByUses(i) + triggersByDamage(i); }
    void minionHitStacks();
    void naturesParty(double held, double share, double effect, bool onlyUltimates);
    double deteriorating = 0.0;   // Nature's Party: the share of the Erosion Magus' uses that inflict Deterioration
    std::vector<double> magusTriggered;      // each skill's triggered uses a second (Frequent Quake, Malignant)
    std::vector<double> magusTriggerHits;    // their hits a use
    std::vector<double> magusTriggerBoost;   // the Empower buffs' full value over their averaged value
    double magusStat(const char* stat);
    double nourishInterval();
    double magiGrowth();

    // --- Attacks.cpp ----------------------------------------------------------------------------------------
    std::vector<WeaponStats> weapons;
    Config mainCfg;
    Config offCfg;
    double pct = 100.0;
    Strike plain;
    double msDamage = 1.0;
    double msTime = 1.0;
    double msAtMax = 1.0;
    double msChance{};
    double increment{};
    double msFull{};
    double msExtraChance{};
    double msSteepShare = -1.0;   // Thunder Slash: the damage share of its Steep Strikes from Multistrikes (-1: none)
    EvalContext allTypes;
    double flat{};
    double attacksPerSecond{};
    double mirage = 1.0;
    double mirageHits = 1.0;
    double dpsAt100{};
    double includedHits = 0.0;
    SkillDpsResult attackDps();
    void weaponHands();
    DamageByType weaponDamage(const WeaponStats& w, const EvalContext& hand);
    void weaponBaseDamage();
    double offHandMerge();   // the off-hand's share joined to the main hand, 0 when both hands attack
    void attackStrike();
    void multistrike();
    SkillDpsResult comboAttack();
    struct IceSpikes {   // Frost Impact: waves a use, each one's average worth
        double waves = 1.0, scale = 1.0;
    };
    IceSpikes iceSpikes(double demoShare, double demoScale);
    std::vector<AreaCircle::Copy> iceSpikeWaves() const;   // each wave of a charged use, the first a plain one's too (Areas.cpp)
    void attackRate();
    void attackParts();
    void attackResults();
    void mercuryBaptism();   // a share of the Elemental hit DPS while Realm of Mercury is up
    void markTrigger();      // Hyper Blast: True Damage on each Mark trigger
    void eradicateDebuff();  // EnemyDebuffs.cpp: Shadow Shot: Eradicate's debuff on the dummy
    double landingHitsPerUse = 0.0;   // attackParts: whole hits on the dummy a use (crit rolls), every included part
    Strike strike(bool log);
    double multistrikeGain(double without);
    double multistrikeSteepShare(double every, const std::function<double(double, double)>& attack);
    double extraTime(double speedInc);
    double multistrikeCountStacks(double count);
    double multistrikeCountShot(double count);
    double chainLastCount(double length);   // the Multistrike Count a chain of `length` attacks ends at
    double multistrikeChainTime(double length);
    double playedTime(const std::string& stage, bool lastFinisher, double seconds) const;

    // --- Rosa.cpp -------------------------------------------------------------------------------------------
    void unsulliedBlade();
    void mysticMercury();
    double lifeCostShare();
    double skillCost();          // Context.cpp: the main skill's cost a cast (Mana, or Life with ManaCostToLife)
    double manaSpentPerSecond(double useRate);
    double currentManaSpentPerSecond(double useRate);   // the shares of current Mana (0-1) its uses take a second
    double unsealedMana() const;
    double skillCostPerCast();   // Context.cpp: the main skill's Mana Cost a cast (0 when it costs Life)
    struct MercuryCycle {
        double mysticSeconds = 0.0, realmSeconds = 0.0, averagePts = 0.0;
        double realmMana = 1.0;      // Mana held inside Realm, a share of Unsealed Max Mana, averaged over its attacks
        std::vector<float> frames;   // Pts each 1/30 s of one cycle (Realm never ends: the fill, then the max)
        double consumedPerSecond = 0.0;   // Mana consumed a second over the cycle (Mystic Mercury, and costs with Utmost Devotion)
        std::vector<float> mana;          // current Mana each 1/30 s from a Mystic phase's start
        bool manaRepeats = true;          // the Mana frames are one cycle; false: Realm never ends, the tail repeats
        std::size_t manaTail = 0;         // Realm never ends: the last frames, Realm settled, repeat after the cycle
    };
    MercuryCycle mercuryCycle(double maxPts, double aps);
    // Realm of Mercury's attacks, one by one, as shares of Unsealed Max Mana: what each attack spends (its `cost` and `pctMana` %
    // of current Mana, with Utmost Devotion) and Mystic Mercury's retained take, and the Mana held after each.
    struct RealmMana {
        double share = 1.0;           // Mana held after each attack, averaged over the attacks
        double spentPerAttack = 0.0;  // cost and % of current Mana an attack (Utmost Devotion's Mana spent)
        double takenPerAttack = 0.0;  // Mystic Mercury's retained take an attack
        std::vector<double> held;     // after each attack, the first ones (up to kRealmAttacksKept)
        std::vector<double> dipped;   // the same attacks' Mana after their spending, before Realm's restore (Dummy only)
    };
    RealmMana realmMana(double start, double attacks, double cost, double pctMana);
    double rosaManaPerSecond = -1.0;   // mysticMercury: Mana consumed a second by Rosa's cycle; skillCosts reads it
    void baptismSpeed(double mysticSeconds, double realmSeconds, double realmShare);

    // --- BonusShares.cpp ------------------------------------------------------------------------------------
    void bonusShares();
    void rhythmMovement();
    void projectileSpeedShares();

    // --- Anger.cpp ------------------------------------------------------------------------------------------
    void angerBurst();

    // --- Vendetta.cpp ---------------------------------------------------------------------------------------
    void vendettaSting();

    // --- Dirges.cpp -----------------------------------------------------------------------------------------
    void damageTypesDealt();
    void lowestAttributeDirge();

    // --- Terra.cpp ------------------------------------------------------------------------------------------
    void mirroredShade();
    void shadowSwampMoves();
    void shadowSwampHits();
    double swampMoveRate = 0.0;   // Shadow Swamp: moves (each an explosion) per second
    double splatterRate = 0.0;    // Splatter's Shadow Shots on the dummy per second
    bool swampStillWater = false;
    void terra();
    double terraLasts = 0.0;   // terra: one Terra's time, to its end or the next cast
    void terraExpansion();
    double batters();   // Hail Mary: Batters a cast
    void smallFlameTerras();
    void eruptions();

    // --- Sheet.cpp ------------------------------------------------------------------------------------------
    void fillSheet();
    bool dealsDotItself() const;
    // What comes back of Mana a second, as points and as % of Max Mana, at this many uses and hits a second of the main skill.
    struct ManaRates { double regenFlat = 0.0, regenPct = 0.0, restoreFlat = 0.0, restorePct = 0.0; };
    ManaRates manaRates(const Defences& d, double uses, double hits);
    void manaRestoreEvents(SkillDpsResult& out);
    double temporaryMana();
    void manaRecoverySheet(SkillDpsResult& out);
    void spellSheetRanges();   // r.sheetRanges for a spell
    // fillSheet's sections, each at its place in the in-game sheet's order; each writes only what the build uses.
    void sheetBreakpoint(SheetRows& w);    // Damage, after the speed rows: a skill cast on whole frames
    void sheetIgnite(const std::function<std::string(double)>& compact);   // Damage, after the damage ranges
    void sheetMultistrike(SheetRows& w);   // Damage, after the speed rows
    void sheetAdventure(SheetRows& w, bool readsSealedMana);   // Other: Movement Speed, Duration, CDR, Skill Area, Sealed Mana
    void sheetBattle(SheetRows& w);        // Other: ailment chances, Max Sentry Quantity
    void sheetEngineOnly(SheetRows& w, const std::string& group);   // DoT, ailment, Affliction, Reaping and Numbed rows
    // Overall's attribute rows: the main stats and those `from`'s lines in use read, and the rows themselves.
    std::vector<std::string> sheetAttributes(const ModDB& from, const std::vector<EvalContext>& asked,
                                             const std::vector<std::string>& mainStats);
    void sheetAttributeRows(SheetRows& w, const std::vector<std::string>& attributes);
    std::vector<EvalContext> dealtContexts(const EvalContext& base);   // base, and as each type the skill deals
    bool appliedLineReads(std::string_view name);   // an applied line's "per" or condition names a var with this in it
    bool appliedLineReadsVar(std::string_view name);   // ... names this var exactly (or as a part of a sum)
    // --- DefenceSheet.cpp: the Sheet's defensive part, for every build, from the finished defences
    void defenceSheet(SkillDpsResult& out);
    void defenseRows(SheetRows& w, const Defences& d, const ModDB& lines, const EvalContext& dc);
    void hitsTaken(SheetRows& w, const Defences& d, const ModDB& lines, const EvalContext& dc);
    void blockRows(SheetRows& w, const Defences& d, const ModDB& lines, const EvalContext& dc);
    void barrierRows(SheetRows& w, SkillDpsResult& out, const ModDB& lines, const EvalContext& dc);
    void barrierBurstRows(SheetRows& w, const ModDB& lines);
    void recoveryRows(SheetRows& w, const Defences& d, const ModDB& lines, const EvalContext& dc);
    // --- Sheet.cpp
    void sheetReadStats(SheetRows& w, const std::string& group);   // Life lost, Charges, Jumps, Knockback, combat states
    bool appliesStat(std::string_view stat);   // an applied line has this stat
};

} // namespace tob::calc
