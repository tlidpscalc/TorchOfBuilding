#pragma once
// The game's numbers the calculation uses, by name. A header of their own (2026-12-22), so changing one does not rebuild
// what only reads results (tob/SkillDps.h). A number only one .cpp uses can live there instead: then only it rebuilds.

namespace tob {

namespace constants {
inline constexpr double kBaseSpellCritRating = 500.0;     // confirmed via the character sheet
inline constexpr double kMainStatDamagePerPoint = 0.5;    // % additional damage per main-stat point (confirmed)
inline constexpr double kLevelDamageTo30 = 1.10;          // per level 21..30 (confirmed)
inline constexpr double kLevelDamageAbove30 = 1.08;       // per level above 30 (confirmed)
inline constexpr double kBaseFrostbiteRating = 10.0;
inline constexpr double kFrostbiteRatingCap = 120.0;
inline constexpr double kFrozenAt = 100.0;   // Frozen at a Frostbite Rating of 100 or more (owner, 2026-10-25)
// Frozen non-boss enemies are Frost-Sealed for 1 s every 3 s (in-game tooltip; seen on the dummy, 2026-10-25).
inline constexpr double kFrostSealDuration = 1.0;
// Rosa | Unsullied Blade's Max Mercury Pts (owner, 2026-11-01; not on tlidb). Config "max mercury pts" overrides it.
inline constexpr double kDefaultMaxMercuryPts = 100.0;
inline constexpr double kFrostSealInterval = 3.0;
inline constexpr double kBaseMaxBlessings = 4.0;
inline constexpr double kBaseMovementSpeed = 6.5;   // metres a second (tlidb Movement Speed manual)
inline constexpr double kRecentlySeconds = 4.0;     // "recently" = the last 4 s (owner)
// Channelled skills' own rates (cards, owner's dummy tests 2026-10-27; see SkillDps.cpp).
inline constexpr double kThundercloudMaxFrequencyStacks = 9.0;   // "Attack Frequency reaches max at 9 channeled stacks"
inline constexpr double kRingOfBladesMaxBlades = 5.0;            // "up to 5 Projectile(s)"
inline constexpr double kHowlingGaleFrequency = 1.5;             // "Base Attack Frequency: 1.5"
inline constexpr double kElectricFieldSeconds = 2.0;    // Charged Pummel: "The Electric Field lasts 2s."
inline constexpr double kElectricFieldPerStack = 0.2;   // "Each channeled stack grants +0.2s Electric Field Duration."
inline constexpr double kElectricFieldTick = 1.0 / 3.0;   // its card says 0.3 s; the owner's clip (2027-01-02): every 10 game frames
inline constexpr double kEliteEnemyCount = 5.0;     // an Elite counts as 5 enemies for enemy counts (owner)
inline constexpr double kMaxBlurRating = 100.0;       // gaining Blur gives 100 Rating, the max (tlidb Blur manual)
inline constexpr double kBlurDecayPerSecond = 10.0;   // Rating lost per second; Blur ends at 0 (tlidb Blur manual)
inline constexpr double kBaseMaxTangles = 2.0;
inline constexpr double kMaxTangleCap = 4.0;
inline constexpr double kDualWieldAttackBlock = 30.0;
inline constexpr double kDualWieldAttackSpeed = 10.0;   // additional
inline constexpr double kMarkDamageTaken = 30.0;       // Spectral Slash's Mark: additional damage taken from the skill
inline constexpr double kMinionMaxBlessing = 4.0;      // each Blessing's "Initial max stacks: 4" (tlidb), a Minion's own
inline constexpr double kFerocityPhysical = 10.0;      // Ferocity: +10% additional Physical Damage (tlidb)
inline constexpr double kShadowTrackingRadius = 9.5;  // Shadows' Tracking Area: 9.5 m around you (tlidb Shadow Strike)
inline constexpr double kShadowLaterHit = 0.3;        // Shadows after the first on one enemy: -70% additional (tlidb)
inline constexpr double kMarkCritDamageTaken = 10.0;   // Mark (owner): +10% additional Critical Strike Damage taken
inline constexpr double kScorchResistanceCut = 20.0;   // Scorch in place of Ignite (owner, 2026-11-03): -20% resistances
inline constexpr int kUnfiredBoltHoldCap = 10;
inline constexpr double kRippleInterval = 0.03;   // Spell Ripple's "Interval: 0.03s": one timer for all Pulses (owner)
inline constexpr double kMaxActionsPerSecond = 30.0;   // the game's attack and cast speed cap (owner)
// The game's damage cap (owner): 3T per player in every 6 frames, at 30 frames a second, so 15T a second.
inline constexpr int kFramesPerSecond = 30;
inline constexpr int kDamageCapFrames = 6;
inline constexpr double kDamageCapPerWindow = 3e12;
inline constexpr double kDamageCapPerSecond = kDamageCapPerWindow * kFramesPerSecond / kDamageCapFrames;
inline constexpr double kMultistrikeAttackSpeed = 20.0;      // increased attack speed for the extra attacks
inline constexpr double kSpellBurstRechargeSeconds = 2.0;   // full recharge at base speed, any Max Spell Burst
// A burst's casts land this far apart. ASSUMED (owner, 2026-12-04): to check against a clip of a Spell Burst
// (docs/mechanics/needs-dummy-testing.md).
inline constexpr double kSpellBurstCastGap = 0.15;
// Ill Omen (the game's Help): an Elite gains a stack per 5% of its Max Life in Damage Over Time taken; 10 stacks deal
// True Damage equal to 20% of its Max Life.
inline constexpr double kMaxSentries = 4.0;   // Sentries up at once in a map (tlidb Sentry manual)
inline constexpr double kDistantMetres = 6.0;   // an enemy this far away or farther is Distant (tlidb: "6m away")
// A new Sentry's first attack comes 0.64 s after it appears, 0.50 s with Artisan's Start Time nodes, -8% three times and -25%
// (owner's clips of one Ghost Blade Sentry, 2026-12-26): so half of it is the Start Time and half does not shorten. ASSUMED:
// every Sentry skill's is the same (docs/mechanics/needs-dummy-testing.md).
inline constexpr double kSentryStartSeconds = 0.32;
inline constexpr double kSentryFirstAttackSeconds = 0.32;
// Stalker (tlidb keyword): "+13% additional damage during Multistrike for every stack of Stalker. Initial max stacks: 3".
// Youga: the Spacetime Illusion casts the main skill once every 1.5 s; Torment (tlidb keyword) is +5% additional
// Damage Over Time per stack, up to 3.
inline constexpr double kIllusionInterval = 1.5;
inline constexpr double kTormentPerStack = 5.0;
inline constexpr double kTormentMaxStacks = 3.0;
inline constexpr double kStalkerBaseStacks = 3.0;
inline constexpr double kStalkerDamagePerStack = 13.0;
inline constexpr double kIllOmenEliteThreshold = 5.0;
inline constexpr double kIllOmenMaxStacks = 10.0;
inline constexpr double kIllOmenTrueDamage = 20.0;
inline constexpr double kIllOmenMaxEfficiency = 100.0;   // Cumulative Efficiency's maximum (the game's Help)
// Escapist (tlidb hovers): Whimsy Signal +20% additional Spell Damage taken; a Whimsy Explosion takes 100 Whimsy Essence
// and restores 25 Ingenuity Essence; Ingenuity Overload takes 100 and casts the Main Skill with +200% additional Max
// Spell Burst (3x). Contingency Inspiration Machines last 5 s (hover "Unable to move for 5s"; the owner's clip).
inline constexpr double kWhimsySignalBase = 20.0;
inline constexpr double kWhimsyExplosionCost = 100.0;
inline constexpr double kIngenuityPerExplosion = 25.0;
inline constexpr double kIngenuityOverloadCost = 100.0;
inline constexpr double kOverloadBurstMultiple = 3.0;
inline constexpr double kContingencyMachineSeconds = 5.0;
} // namespace constants

} // namespace tob
