#include "tob/Defence.h"
#include "tob/SkillDps.h"
#include "tob/GameData.h"
#include "Barrier.h"
#include "CalcContext.h"
#include "SkillUse.h"
#include "SheetRows.h"
#include "CommandTimeline.h"
#include "FullDps.h"
#include "NoInline.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <deque>
#include <format>
#include <tuple>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <vector>

namespace tob {

using calc::kMagusLifeRegen;
using calc::kReconjuringHeal;
using calc::SheetRows;
using calc::blendShares;
using calc::calculateMainOnly;
using calc::calculateUncapped;
using calc::magusGrowthAveraged;
using calc::MixPart;
using calc::mixResults;
using calc::LifeLoad;
using calc::LifeSwing;
using calc::lifeCycle;
using calc::lifeSwing;
using calc::scaleDps;

bool isModelledStat(std::string_view stat) {
    if (stat.starts_with("SealedManaCompensationFor:")) return true;   // Defence.cpp, per named skill
    if (stat.starts_with("AuraEffectFor:")) return true;               // ModDB::effectScale, per named aura
    for (const char* gear : {"GearDefenseFor:", "GearArmorFor:", "GearEvasionFor:", "GearShieldFor:"})
        if (stat.starts_with(gear)) return true;                       // LoadContext::gearSlotDefence, per gear slot
    // Blessing sources (Blessings.cpp sourceWorks), and Prophecy of Revelation's spends (blessingStacks).
    if (stat.ends_with("BlessingSourceIgnited") || stat.ends_with("BlessingSourceNumbed") ||
        stat.ends_with("BlessingSourceElementalAilment") || stat.ends_with("BlessingSourceWarcry") || stat.ends_with("BlessingSourceMultistrike"))
        return true;
    if (stat == "BlessingSpendBonus" || stat == "BlessingVeryLucky" || stat == "MultistrikeMaxSpeed" || stat == "FrostSealDuration" ||
        stat == "AttackBlockToSpell")
        return true;
    static const std::set<std::string, std::less<>> kUsed = {
        "MaxMultistrikeProc", "BeamLength", "BeamLengthToArea", "TroopLifeConsume", "ManaCostToLife", "SkillCost", "SkillCostFixed", "ImmuneToFrostbite", "ImmuneToNumbed", "ImmuneToWeaken", "ImmuneToBlinding", "ImmuneToBlindingAndWeaken", "ImmuneToParalysis", "ImmuneToParalysisAndSlow", "ImmuneToSlow", "ImmuneToIgnite", "ImmuneToCurses", "EnemyCritRating", "EvasionUnlucky", "EnemyCritDamage", "ImmuneToElementalAilments", "ImmuneToCrowdControl", "MinionLuckyOnCrit", "AilmentBaseMore",
        "DemolisherRestoreFixed", "CurseCap", "DefensiveCastEffect", "ReapRemovesAffliction", "ElixirsToMinions", "MinionCritShare",
        "MinionOnlyDealDamage",
        "MinionDamagePerSummoned", "MaxBondStacks",   // read as the build loads (Build.cpp addLine, load/Minions.cpp bond)
        // Youga's Stasis Vault (Projectiles.cpp) and Chains of Enslavement (Chains.cpp).
        "SpacetimeDictator", "RecalledProjectileDamage", "MaxRecallCount", "CentralizationPerRecall", "MaxCentralization",
        "ProjectilePenetrations", "SpacetimeConqueror", "ChainsMaxLinks", "ChainsTransferRatio", "ChainsTransferBonusCap",
        "ShadowTrackingArea", "ShadowTrackingAreaShare",
        "GovernancePerHit", "MaxGovernance",
        "Damage", "HitDamage", "DamageTaken", "CritRating", "CritDamage", "CritHitDamage", "CritDamageTaken", "CastSpeed", "Speed",
        "Penetration", "ArmorPenetration", "DoubleDamageChance", "ExtraHitChance", "Intelligence", "Strength", "Dexterity", "SkillLevel",
        "ProjectileQuantity", "ProjectileSpeed", "SkillEffectDuration", "ConvertDamage", "CooldownRecoverySpeed", "SealedManaCompensation",
        "AuraEffect", "CurseEffect", "HitKeepsCurses", "HitRemovesCurses", "SparkleIntervalCut", "SparkleFlightDuration", "SparkleStillChance", "FrostbiteEffect", "FrostbiteRating", "ColdInfiltrationEffect",
        "SpellAggressionEffect", "NightFeatherEffect", "SelvesEffect", "ParalysisEffect", "CrowdControlEffect", "AttackBlock", "SpellBlock", "MaxTangle", "TangleAttach", "FixedFervorRating", "WarcryMinEnemies", "WarcryEffect", "SpellBurstChargeOnCast", "HalveMaxSpellBurst", "CanActivateSpellBurst", "FullBurstTriggersMain", "FullBurstTriggersMainAt", "FinisherCanBurst", "BurstChainDamage", "EruptionHitsAdd", "FlyingHitDamage", "BladeIntervalAdd", "BladeIntervalCastSpeed", "BladeAgeDamage", "AtMaxExtraBlades", "AtMaxExtraBladeDamage", "FrozenVolleyCooldown", "StormAgeDamage", "SecondRingAtCharges", "BlazingExplosionDamage",
        "IllOmen", "IllOmenEfficiency", "IllOmenMinStacks", "IllOmenPerStack", "IllOmenExtraStackAt",
        "AreaBuffMaxStacks", "MaxSentryQuantity", "SentryLimit", "StalkerSource", "MaxStalkerStacks", "HuntingInstinct", "MultistrikeMaxCountAdd", "MultistrikeMaxCountDamage", "SpacetimeIllusion", "IllusionUnlimited", "CannotCastMainSkill", "IllusionCastFrequency", "IllusionFrequencyPerRecovery", "IllusionDamageFromCastSpeed", "IllusionDamagePerFrequency", "SpacetimeIllusionLimit", "SpacetimeIllusionDamage", "TwistedSpacetime", "TormentSource", "TurbulenceRecord", "TurbulenceRecordBonus", "Jumps", "LassoBolts", "SentryDemolisherInterval", "SentryUnbroken", "DetonationDamagePerChance", "MultistrikeInitialCount", "MultistrikeMaxCountChance", "MovementSpeedAttackDamageShare", "MovementSpeedMobilitySpeedShare", "MovementSpeedAttackSpeedShare", "MaxDamageToDot", "TriggeredSkillInterval", "MainSkillTriggerInterval", "ColdPulseInterval", "ColdPulseFrostbiteInterval", "ColdPulseFrostbite", "FrostbiteRatingCap", "FrostbiteRatingPerAffliction", "CondensedFrost", "BardSong", "TideEffect", "TideSource", "UnderseaBallad", "BardMinTwice", "ElectrifySource", "MaxElectrify", "FelineFigure", "FelineFigureNumbs", "FelineNumbedDuration", "FelineCharging", "FelineCanCrit", "NumbedOwnStacks", "ShadowNumbChance", "NumbedPerInterval", "HolyDomainSource", "ChargeCalling", "SelfDestructDamage", "FuelWarEvery", "IgnoreModuleCooldown", "MechanicalPartChance", "DesecrationOnBlessing", "SacrificialPawn", "MountainOfSins", "DepravityTrueDamage", "IncarnationLowLife", "EssentialSpeed", "DesperationStacks", "NoGuardSource", "NoGuardEffect", "NoGuardEffectSelf", "MurderousIntentRegen", "MurderousIntentRestoration", "NumbedFromAgility", "NumbedPerFocus", "ConsumesNumbed", "FelineCritNumbed", "CondensedFrostEffect", "InflictWeaken", "InflictSlow", "InflictBlind", "InflictTaunt", "DormantEntanglement", "TangleOnMinions", "MinionAilmentBase", "MinionAilmentChance", "EnemyArmor", "DeemEnemyLowLife", "NonFullLifeIsLow", "SpellTangle", "MainStatDamageRatio", "BarrageWaveDamage", "BarrageExtraWaves", "BarrageBaseWaves", "BarrageTotalWaves", "NoBarrageWaveBonus", "DropSpeedFromCastSpeed", "BarrageWavesTogether", "BarrageAllLastWave", "EruptionInterval", "EruptedFireBombs", "EruptionNoCastSpeed", "BlitzInterval", "BlitzDuration", "ShotgunWhileBlitz", "ProjectilesPerMultistrikeCount", "ProjectilesPerMultistrikeCountMax", "MultistrikeBuffDamage", "MultistrikeBuffAttackSpeed", "NoCastingAction", "DebuffsTakeEmpowerEffect", "SkillCooldownSet", "SkillCooldownAdd", "AttackSpeedFixed", "MaxAfflictionDotDamage", "MaxAfflictionResistanceCut", "FollowerReapSource", "ProjectileQuantityCap", "MagusDoubleCastChance", "MagusTripleCastChance", "MagusCastingCritDamage", "CritRetrigger", "CritDoublesProjectiles", "DoubleDamageDoublesProjectiles", "HaresAgilityStacks", "FinisherMaxMultistrike", "SweepingFuryRing", "MiraculousGain", "WarcryDurationPerEnemy", "LifeConsumedPerCast", "LifeConsumedPerSecond", "ManaConsumedPerCast", "TormentOnReap", "TormentEffect", "BlurRatingPerSecond", "FixedBlurRating", "DoubleMaxWarcryStacks", "ErosionToDeterioration", "FocusSpeedMovementSpeedShare", "MovementSpeed", "SkillBuffMaxStacksBonus", "BaseProjectileQuantity", "SentriesPerCast", "SentryCastFrequency", "CastSpeedToSentryFrequency",
        "AttackSpeedToSentryFrequency", "SentrySpellBurst", "SentryMultistrike", "SentryMultistrikeLockout", "SentryStartTime", "MultistrikeExtraDamage",
        "MaxFocusBlessing", "AddedDamageMin", "AddedDamageMax", "GrantSkill", "InflictFrostbite",
        "InflictColdInfiltration", "InflictDealtInfiltration", "OnlyDealDamage", "SpellHitResistanceCut", "EnemyResistanceIncrease", "IgnoreEnemyResistance", "IgnoreEnemyArmor", "OneMinionPerTroopSkill", "NonMainTroopEmptySlotDamage", "InflictFireInfiltration", "FireInfiltrationEffect", "InflictLightningInfiltration",
        "InflictLightningInfiltrationOnCrit", "LightningInfiltrationEffect", "CannotInflictIgnite",
        "CannotInflictFrostbite", "UnluckyDamage", "InflictFrail", "InflictParalysis", "GainSpellAggression", "GainAttackAggression", "AttackAggressionEffect", "Hasten",
        "NightFeatherSource", "FocusBlessingSource", "LuckyCrit", "UnluckyCrit", "GuaranteedCrit", "NoMainStatDamage", "PhysicalTakenAsLightning", "PhysicalTakenAsFire", "PurgatorySource", "PurgatoryDuration", "PurgatoryCooldown", "PurgatoryCharges", "FrostfireCasts", "FrostfireDuration", "FrostfireCooldown", "FrostfireCooldownRecovery", "FrostfireDurationPct", "FrostfireRadianceSeconds", "EnemyResistanceFixed", "HastenEffect", "LowestAttributeDamage", "Conspire", "JoinedForces", "AttackSpeed",
        // Weapon-local stats build the weapon used by attack skills.
        "WeaponBaseMin", "WeaponBaseMax", "WeaponAddedMin", "WeaponAddedMax", "WeaponDamage", "WeaponAttackSpeed",
        "WeaponCritRating",
        // Ailments and damage over time.
        "AilmentBaseMin", "AilmentBaseMax", "AilmentFromFlatMin", "AilmentFromFlatMax", "AilmentChance", "IgniteChanceNotIgnited", "AilmentDuration",
        "AfflictionPerSecond", "AfflictionEffect", "DotDamage", "AilmentDamage", "IgniteDamage", "WiltDamage", "TraumaDamage",
        "ReapSource", "ReapingDuration", "ReapingRecoverySpeed", "ReapingRecoveryFixed", "ReapingDurationPerAilmentType",
        "CannotReap", "ReapTwiceChance", "PulseOnReap", "UnselectedIngredients", "GainsDefensive", "BurstBlast", "BurstOnAnyHit", "RageOnAnyUse",
        "DeteriorationChance", "DeteriorationExtraStacks", "DeteriorationDamage", "DeteriorationDuration", "FissureLasts", "FissureTick", "SpreadingFissureDamage", "SelfDestructSplits", "SelfDestructSplitDamage", "CollapseDamage", "CollapseInterval", "ProfaneSource", "HasProfane", "ProfaneEffect", "IllWillSource", "RepentanceSource", "MaxRepentanceStacks", "EmberExplosionDamage",
        "MaxSpellBurst", "SpellBurstChargeSpeed",
        "MultistrikeChance", "MultistrikeIncrement", "MultistrikeAttackSpeed",
        "AshEvery", "ExtraWiltPerTerra", "SmallFlameTerra", "AutoSummonFromRecovery", "CannotCrit", "Constellation", "GashPerTerraCharge", "ComboPointOnFinisherCrit", "ArenaSource", "RenownSource", "LacerationSource", "LacerationEffectPerTrauma", "MomentumDamage", "ObliterateInterval", "DeteriorationNeedsObliterate", "DeteriorationTicks", "WindfieldDuration", "StormSource", "StormEffectPerUse", "SaintsConversion", "SaintsDamage", "SaintsLevelPerResistance", "ElementalLevelsNoBonus", "Extremity", "MultistrikeGainAs", "MaxAfflictionHitDamage", "ExtraAura", "FervorSource", "FervorRatingGain", "FervorEffect", "AgilityBlessingSource", "MaxAgilityBlessing", "BlurSource", "BlurEffect", "KnockbackDistance", "BaseMaxChanneledStacks", "MaxChanneledStacks", "MinChanneledStacks", "DemolisherInterval", "DemolisherRestorationSpeed", "PummelDemolisherDamage", "SteepStrikeChance", "NoSteepStrikeChance", "NoSteepStrike", "SteepStrikeDamage", "SweepSlashDamage", "SteepStrikeDamagePerChance", "MultistrikeIncrementPerSteepChance", "SteepEveryMultistrikes", "SkillArea", "SkillAreaToSteepStrike", "SteepStrikeAttemptOnFrozen", "SolarRing", "ShotgunFalloff", "ShotgunGranted", "ShotgunSubsequent", "WeaponBaseDamage", "HandAddedMin", "HandAddedMax", "HandAttackSpeed", "TerraChargeMax", "TerraChargeOnCast", "TerraTickAffliction", "TerraChargeSpeed", "TerraChargeBonus", "TerraChargeFromSpellBurst", "TerraDurationFromCritRating", "TerraRecastReap", "CrimsonShadePer", "CrimsonShadeMax", "CrimsonShadeDamage", "DanceStep", "TerraMedium", "CrimsonTide", "TerraCurse", "BarrageWaveInterval", "InflictMark", "InflictMarkOnCrit", "MarkEffect", "ProjectileSpeedToDamage", "ShadowQuantity", "ShadowDamage", "SkillBuffMaxStacks", "OwnProjectileQuantity", "RecourseBonus", "RecourseHits",
        "MirageInterval", "Ferocity", "MobilityShadowTriggers", "ProjectileSpeedDamageShare", "FervorExtraEffect", "SkillBuffReplaced", "ShadowHitAttackSpeed", "BlurRegainAfterLoss", "BlurRefreshInterval", "BlurEndDamage",
        "InflictIntimidated", "IntimidatingEffect", "LuckyDamage", "VeryLuckyDamage", "OffHandMerge", "ReplaceMainSkill", "SupportMainSkill", "HitDamageTaken", "DotDamageTaken", "AilmentDoubleChance", "AilmentDamageOnCrit", "ElementalPenToErosion", "MainHandToSpells", "MainHandCritToSpells", "AilmentDamagePerChance", "BlessingEffect", "WarcryInstant", "AfflictionExtraTaken", "AfflictionInitial", "AfflictionToFireHit", "TriggeredSkill", "MaxCurses", "MysticSpread", "CastSpeedToBurstCharge", "ElixirEffect", "ElixirDuration", "ElixirChargingProgress", "ElixirEffectFromLife", "ScentBottleSlot", "PreparesSkill", "PreparedEffectShare", "PrepareInterval", "MaxDamage", "MinDamage", "GainAs",
        "ComboFinisherAmplification", "ComboPointsPerStarter", "ComboFinisherCharges", "ComboSequenceReset", "MaxEnergy", "ClonesPerEnemy", "ClonesPerEnemyMax",
        "SteepStrikeAfterMoving", "SteepTriggerPerExcess", "SteepTriggerDamage", "SteepTriggerArea", "BladesAtOnce", "MaxBladesPerQuantity", "MaxBladesFromQuantity",
        "WarcryEffectPerCastBuff", "MirroredShadeInterval", "FervorDistanceDamage", "FireTorrentsPerArea", "AshPerHitAtJumps", "JumpsAtRarest", "SplitQuantityChance", "AshExtraDetonations", "AshExplosionsPerQuantity", "ForkCountLucky", "LandsDispersed", "LandsTogether", "SubsequentExplosionDamage", "PulseDamage", "PulseSource", "ImpaleOnHit", "VolleyFangs", "MassiveFangWindow", "NoAutoMassiveFang", "MassiveFangDamage", "SplitQuantity", "SplitQuantityMax", "SplitExcessDamage", "SplitDoublingInterval", "InflictDebuff", "CannotSplit", "SplitPieceDamage", "SingleShell", "ExtraShells", "MaxSummonableFixed", "MaxSpiritMagiWhileOut", "MagusEmpowerDuration", "MagusTriggerInterval", "MagusTriggersUltimate", "MagusTriggerIntervalAdd", "MagusTriggerCastSpeed", "SwampMoveDotPerCharge", "SwampMoveDot", "SplatterInterval", "SplatterDamage", "StillWater", "SkillDotDamage", "JumpOffGround", "PermafrostInterval", "PermafrostDuration", "FrostTerraStacks", "TerraQuantity", "IngredientEffect", "MaxMirroredShadeStacks", "CastBuffSeconds", "CastBuffMaxStacks", "MarkTriggerOnCrit", "MarkTriggerTrueDamage", "RainfallRelease", "AttackSpeedToHitDamage", "DebuffSeconds", "DebuffHitDamageTaken", "SentryMaxCountChance", "SteepExplosionDamage", "ThunderstrikeHitsAgain", "ProjectilesReturnToSky", "ExplosionsHitProjectileTargets", "AuraEffectReceived", "DistanceCritRating", "MultistrikeAlwaysMax", "MultistrikeMaxCount", "AttackSpeedToDemolisher", "StarfallCharges", "StarfallDamage", "DotRollMin", "DotRollMax", "CurrentsMaxTargets", "CurrentsTargetBoost", "WinterBiteTaken", "ChainPerJump", "FinisherExtraBeams", "ProjectilesPerBarrageWave", "ChainsMerge", "BarrageReplenishChance",
        "EmpowerEffect", "DefensiveEffect", "OriginEffect", "MaxCharges", "InflictEnhancedMark", "InflictNumbedOnLightningHit",
        "FocusBlessingSourceTangle", "FocusBlessingSourceSpellBurst", "NonMainNoTangleOrBurst",
        // Defences (Defence.cpp), read by "for every 100 Max Mana" style lines.
        "MinionLifeLoss", "AilmentDamageTaken", "EffectReceived", "EffectReceivedAtHalfBlock", "MinionBlock", "OverloadLifeRegen", "MergedRegainShare", "BarrierBreaks", "BarrierTriggersMain", "BarrierPerMetre", "BarrierOnDefensive", "BarrierOnMobility", "BarrierClock", "BarrierWait", "BarrierOnDamage", "ExcessToTemporaryMana", "TemporaryMana", "GearArmorPct", "GearEvasionPct", "RestoreUnderControl", "BarrierOnDefeat", "DeflectionWhenHit", "DeflectionOnReap", "DeflectionPerMove", "DeflectionWhenCalm", "DeflectionLasts", "DeflectionForAgility", "DeflectionForDevoured", "DeflectionGain", "DeflectionKept",
        "ThrillOnAilment", "ImmuneAfterCast", "AvoidPerChanneledStack", "EvasionPerMobilityUse", "FinisherRegain", "TroopRegainToYou", "FrostfireRegen", "TerraTrueDamagePerSpeed", "TerraDamageTakenPerSpeed",
        "DeflectionLingers", "ControlReflected", "AilmentsReflected", "TonicMana", "TonicManaFlat", "CannotChargeShield", "CannotRegenMana", "ElementalShield", "ElementalShieldAbsorption", "EvasionLucky", "ShieldIntervalToLife", "BarrierAbsorbs", "MinionRestore", "MinionImmune", "SummonerArmorShare", "PlayerLifeToMinions", "PlayerShieldToMinions",   // MinionDefence.cpp
        "FullShieldMana", "FullShieldSpellDamage", "DamagePerTemporaryLife", "FervorToLife", "ManaCostToLifeShare", "BlurRatingOnCast", "BlurRatingOnAvoid", "BlurOnShieldCharge", "BlockChanceIsRatio", "BlockChance", "BlockedTakenBack", "MaxResistancePerExcessAvoidance", "MaxResistanceAsEffective", "CannotAvoidDamage",
        "ShieldPerFullLoss", "SevereChargingProgress", "PoolLoss", "RestorationEffect", "RestorationEffectAtLow", "RestorationDuration", "RestorationInstant", "RestorationSticky", "NoRestorationSkills", "RestorationMoreTaken", "MaxRestorationCharges", "RestorationHeal", "TemporaryLife", "ExcessToTemporaryLife", "ElixirTakenLess", "TakenPerSpiritUse", "TakenLessLeavingLow", "TakenToMinion", "TakenAfterOverload", "HitsHeld", "FatalSave", "BarrierSource", "BarrierShield", "BarrierAbsorption", "ArmorToBarrier", "BarrierAbsorbsNothing", "EnemyDotDuration", "MonsterDamageToLife", "MonsterDamageToShield", "ManaRegenFlat", "ManaRegenSpeed", "ManaRegenPct", "ManaRestoreOnHit", "ManaRestoreOnUse", "ManaRestoreOnSpellUsePct",
        "MaxLife", "MaxMana", "MaxEnergyShield", "GearEnergyShield", "LifeToEnergyShield", "SealsLife", "NonMainTerraNoDamage", "MaxMercuryPtsPerMana", "MercuryPtsFromMana", "BaptismAttackSpeed", "CostFreeBelowTenthMana", "SpecialScentBottleSlot", "SquidnovaSource", "SquidnovaEffect", "ElixirChargeRefund", "AttackSpeedToBurstCharge", "GearSealsMana", "GearSealsLife",
        "SealedManaToEnergyShield", "SealedLifeToEnergyShield", "FixedSupportManaMultiplier", "Armor", "Evasion",
        "CastEffect", "ShieldChargeOnCast", "ShieldChargeFirmOnCast", "RegainDoubledOnCast", "RegainDoubled", "BulwarkFromArmor", "StoneskinShield", "StoneskinAbsorption", "StoneskinEvery", "TakenWithoutDeflection",
        "AvoidSpellDamage", "AvoidElementalAilments", "AvoidElementalAilmentsPerErosion", "AvoidBlockedDamage", "MaxEvade", "CannotEvade",
        "CannotBlockAttacks", "DeflectionOnEvade", "MaxDeflection", "FireResistanceToColdLightning", "MaxFireResistanceToColdLightning",
        "ManaToEnergyShield", "EvasionFixedZero", "ImmuneToTrauma", "ImmuneToWilt", "ImmuneToFreeze", "ImmuneToTaunt",
        "ImmuneToTraumaDamage", "ImmuneToWiltDamage", "ImmuneToIgniteDamage",
        "ArmorNonPhysicalRate", "FireResistance", "ColdResistance", "LightningResistance", "ErosionResistance",
        "MaxFireResistance", "MaxColdResistance", "MaxLightningResistance", "MaxErosionResistance", "BlockRatio",
        "MaxBlockRatio", "InjuryBuffer", "IncomingDamage", "IncomingHitDamage", "IncomingDotDamage", "ManaBeforeLife", "TakenConversion",
        "OriginHitMitigation", "OriginDotMitigation",
        "EnergyShieldBypass", "CritDamageMitigation", "EnemyGuaranteedCrit", "AvoidDamage", "NoSpellEvasionPenalty", "SpellEvasion",
        // No DPS effect on their own (owner): the effects they lengthen or widen are counted as always up.
        "CurseDuration", "FervorDuration", "NumbedDuration", "TangleDuration", "AuraArea", "HolyDomainRadius",
        "WarcryCooldownRecoverySpeed", "NumbedEffect", "FrailEffect", "FelineStimulantSource", "MaxFelineStimulant", "AutoThrowBombs", "PenFromMinElementalResistance", "SpellDamageAlsoAttack", "TrinityMultiplier", "MysticMercurySource", "RealmDrain", "MysticRetain", "RealmManaRestored", "BaptismRecord", "BaptismPts", "BaptismInfiltration", "MysticMercuryEffect", "MysticMercuryActive", "RealmOfMercuryEffect", "PureHeartSource", "MaxPureHeart", "NumbedBase", "InflictNumbedOnCrit",
        "NumbedExtraStacks", "CannotInflictElementalAilments", "AilmentLimit", "AilmentExtraStacks",
        "IgniteExplosion", "IgniteTrail", "ExplosionDamage", "ExplosionIgniteDamageTaken", "NoExplosion", "ChannelHeldAtMax", "RippleChance", "RipplePercent",
        "MaxTenacityBlessing", "TenacityBlessingSource", "TenacityBase", "AllBlessingBase", "AllBlessingTaken", "BlessingMaxFixed",
        "MissingPoolsRestoreOnBlock",
        "EnergyShieldChargeSpeed", "EnergyShieldChargeInterval", "ShieldChargeStart", "ShieldChargeOnLow", "ShieldChargeFirm",
        "ShieldChargeFirmBelow", "FortitudeSource", "MaxFortitude", "AdditionalFortitude",
        "Restore", "LifeRegainBelow", "LifeRegainFromShield", "ShieldRegainFromLife", "CannotRestoreLife", "ShieldChargeOnBlock",
        "CurrentPoolsLossOnCast",
        // Blessings gained only in ways a dummy test never triggers: no stacks unless set in the Config.
        "FocusBlessingSourceOffDummy", "AgilityBlessingSourceOffDummy", "TenacityBlessingSourceOffDummy",
        "AgilityBlessingSourceSpellBurst", "TenacityBlessingSourceSpellBurst", "FocusBlessingSourceFrostbite",
        "AgilityBlessingSourceFrostbite", "TenacityBlessingSourceFrostbite", "FocusBlessingSourceReaping",
        "AgilityBlessingSourceReaping", "TenacityBlessingSourceReaping", "FocusBlessingSourceCurse",
        "AgilityBlessingSourceCurse", "TenacityBlessingSourceCurse", "FocusBlessingSourceNonCrit",
        "AgilityBlessingSourceNonCrit", "TenacityBlessingSourceNonCrit", "AdditionalFocusBlessing",
        "AdditionalAgilityBlessing", "AdditionalTenacityBlessing", "TenacityMaxBonusToFocus", "BiggestMaxBonusToFocus",
        "CannotGainAgilityBlessing", "BlessingCastBonus", "BlessingPeriodicConsume", "BlessingLostEvery", "BlessingGainLost", "BlessingDurationOnMap", "FervorGainWait", "DevourBlessings", "DevourNextSkills",
        "NourishTroops", "NourishTroopsLessLoss", "NourishFrostbite", "NourishLightning", "NourishCritDamage", "NourishCritRating", "NourishArmor",
        "NourishArmorCap", "NourishDeterioration", "MachinesJoy", "MachinesJoyStacks", "BlessingLostPerBurst", "LeapBuffMax", "LeapBuffDamage",
        "IceSpikeWaveDamage", "IceSpikeWavesFlat", "IceSpikesStay", "IceSpikeWaves", "FinisherHitsOnce", "FinisherSynchrony", "FinisherDeterioration", "ChargeRaid", "SolemnChill",
        "SkillDotFromCrit", "SpiritUsesRanged", "RagePerRangedUse", "BlockRatioWhenEqual", "HigherBlockLucky", "DemolisherOnFreeze",
        "MaxElectricFields", "IgniteSpeedOnTerra", "ThunderboltEvery", "MaxThunderbolts", "ThunderboltSeconds", "ThunderboltsPerBeam",
        "ThunderboltAgain", "ThunderboltsUncounted", "ThunderboltSalvo",
        "BarbarianIntimidation", "ControlInTurn", "VigilanceEffect", "SerpentBind", "MaxChannelBonusToMin", "DemolisherAtMaxChannel", "SteamrollPulse", "LoudSongInBard", "IcyRingOnHit",
        "ArmorBreak", "AttackHitsTaken", "MaxMysticSpread", "MysticSpreadCircle", "MaxStealth", "StealthSource", "FortifyGain", "FocusBase", "MinionNoSpellBurst", "MinionsGainMainHand", "MinionsGainBelt", "MinionHasten", "MinionFerocity", "MinionFervorSource", "MinionFocusBlessingSource", "MinionAgilityBlessingSource", "MinionTenacityBlessingSource", "MinionProfane", "MinionSpellAggression", "MinionAttackAggression", "AfflictionPoint", "ResistanceReversalPerExcessAvoidance", "CommandReturnSpeed", "ScorchFireResistance", "SupportMainSkillInTurn", "GrantDew", "FortifyLoss", "FortifySpeed", "FortifyKept", "MinionsGainBlessings", "MinionMaxBlessings", "ElementalInfiltration", "SynergyShift", "SynergyShiftEffect",
        "HailMaryBatter", "BlastQuakeExplosions", "LunarRingChance", "BlockLucky", "ValkyriesHymnSource", "MaxValkyriesHymn", "SmallFireballs", "CritTriggerExplosions", "ProjectilePerQuantity", "FocusPtsConsumed", "FocusIntervalCastSpeed",
        "LeapBuffArea", "CentralizedLoadingChance", "InflictAllInfiltrations", "SecondaryExplosionChance", "GaleFrequencyPerStack", "ExtraThunderclouds", "MinionBladesEach", "MinionBladesUpTo", "NamedMinionSkillDamage", "SupportSealsMana", "MainSpellRepeatChance", "RecentlySummonedDamage", "RecentlySummonedCritRating", "OwnGrowthShare", "Turmoil", "TurmoilEffect", "Ablaze", "AblazeEffect", "DevourFervorCritRating", "DevourFervorCritDamage", "BanquetLoss", "GodsBoon", "GodsBoonBuff",
        "GodsBoonExtraStacks", "GodsBoonRecovery", "IceCage", "DivineRealm", "DivineRealmConvertOutside", "DivineRealmConvertInside",
        "DivineRealmMaxShareOutside", "DivineRealmMaxShareInside", "InflictDesecration", "BlessingToDesecration",
        "ExtremeDesecration", "BlessingTrigger",
        // The owner's rulings of 2026-11-03; MaxSyntheticTroops, SyntheticTroopsFixed and SelfIgnited are read in Build.cpp.
        "MinionProjectileSpeedToDamage", "MagusEmpoweredProjectiles", "NourishmentGain", "NourishmentCooldown", "NourishmentLoss", "NourishmentLossPerStack", "NourishmentDamage",
        "NourishmentMaxStacks", "NourishmentEmpowerShare", "NourishmentOriginShare", "MaxSpiritMagi", "MagusSummonable",
        "EnhancedChanceZero", "NoNourishmentBonus", "WorldWithinArmor", "WorldWithinCap", "FullBloom", "FullBloomUltimateCooldown",
        "UltimateCooldownRecovery", "VigilantBreeze", "VigilantDrain", "BreezeGain", "BreezeGainCap", "BreezeLoss",
        "MergedUltimateNoCooldown", "UltimateLifeCost", "UltimateBreeze", "WhisperLife", "WhisperInterval", "WhisperCap", "AllMerged",
        "MergedDamagePerMagus", "WarmestPer", "WarmestPerCap", "MergingStream", "SoftStormEvery", "MagiCannotUseUltimate",
        "BlowingPer", "BlowingPerCap", "ReconjuringRegen", "SavageGrowthUses", "SavageGrowthSeconds", "SavageGrowthFrom", "SavageGrowthTo", "NurturingRegenShare", "LifeRegenPct", "LifeRegenFlat", "LifeRegenSpeed",
        "EnhancedSkillChance", "MaxSummonableMinions", "MagusEmpoweredDamage", "MagusGrowth", "ReturningProjectiles", "ReturningProjectileDamage", "ReturnChance", "StabInTheBack", "Beams", "MaxSyntheticTroops", "SyntheticTroopsFixed", "HalveSyntheticTroops", "CommandPerSecond", "MaxCommand", "CommandBurst", "TriggerEvery", "TriggerCooldown", "CastSpeedAsTriggerRecovery", "InstructionsOnCrit", "InstructionsPerChannelStack", "InstructionDamage", "RhythmMoveDamage", "MobilityAttackSpeedFalloff", "WrathfulVaultJump", "RumblingThunderCharge", "NoAttackSpeedFalloff", "NoAttackSpeedDamage", "WindWakeSource", "ComboFinisherRepeat", "ComboPointsOnStarterCrit", "ComboPointsAfterStarter1", "TroopsSummonedAtATime", "ModuleCooldownSet", "OverloadOnSummon", "OverloadWindow",
        "OverloadGrantsDamage", "DarkGateBuffSeconds", "DarkGateBuffBeamCoefficient", "MagusWhileEmpowerDamage", "MagusEnhancedExplosions", "MagusStrikeInterval", "MagusNoActiveEmpower", "AlternateCastSpeed", "DoubleDamageEveryCasts", "MagusEmpowerPrepared", "MagusOwnerCooldownRecovery", "MagusEmpowerWhenDamaged", "MagusMeltingExplosion", "MagusReapPerCritDamage", "DarkGateBuffDamage", "DarkGateBuffAttackSpeed", "OverloadDamage", "OverloadSpeed", "OverloadFirstEffect", "OverloadOnSpawn", "TroopLifetime",
        "OverloadDuration", "OverloadEffect", "SpeedOnTroopDoubleDamage", "TroopDoubleDamageBecomesTriple",
        "BlurSourceReaping", "WeakenOnBlurEnd", "ScorchIgnite", "BaseProjectilesFixed", "CannotInflictWilt",
        "CannotInflictTrauma", "CannotInflictNumbed", "NoCritDamage", "NoPhysicalConversion", "NoEmpowerSkills", "SelfIgnited",
        "WiltDurationBelow", "WeaponFixedAttackSpeed", "WeaponFixedCritRating",
        "FocusSpeed", "FocusEffect", "FocusPtsRequired", "FocusPtsOnDefeat", "MovementSpeedOnEvent", "MovementSpeedPerOrigin", "OwnTrauma", "OwnWilt", "OwnVoidOrbs", "BlessingDuration", "BlessingGainMaxChance", "AttackAggressionOnDefeat", "RestorationCooldownRecovery", "EmpowerDefensiveDuration", "MinionMaxCurses", "FollowerMaxCurses", "FollowerCurse", "NoManaCost", "MovementSpeedMobilityRecoveryShare", "TranscendencePer", "TranscendenceRetrigger", "MeltingStrike", "FocusOnHit", "GrantFocusBuff", "GrantOrigin", "SupportPassiveSlots", "SupportTaggedSkills", "TripleDamageChance", "QuadrupleFromOverflow", "BlessingConsumePerCast", "WaveSpellBurst",
        // Escapist: Whimsy and Ingenuity (owner, 2026-11-07).
        "WhimsySignalSource", "WhimsySignalBase", "WhimsySignalEffect", "WhimsyEffect", "IngenuityOverload", "WhimsyEssenceRegen", "WhimsyEssenceRecovery",
        "WhimsyOnBurst", "WhimsyPerBurstCharges", "FlashWhimsyChance", "IngenuityKeepChance", "IngenuityRestoration", "HyperResonance", "ContingencyMachines",
        // Escapist: Blast Nova's bombs (owner, 2026-11-07).
        "BombsPerThrow", "MaxBombs", "BombThrowRate", "AttackSpeedToBombSpeed", "BombThrowSpeed", "BombQuantityChance", "BombsAimed", "IcyBladesHitThrustTarget", "SpareBombs",
        // Divineshot's magazine (owner, 2026-11-08; calculateUncapped).
        "ConsumesAmmo", "AutoReload", "MagazineCapacity", "ReloadTime", "ReloadQuantity", "ReloadSpeedFromSpeed", "ReloadSpeedPerProjectileSpeed",
        "ReloadQuantityPerProjectileSpeed", "MagazinePerQuantity", "SpecialAmmoChance", "SpecialAmmoChanceFromSpeed",
        "SpecialAmmoInOrder", "MagicShotChance", "MagicShotDuration", "MagicShotWholeMagazine", "MagicShotExtension",
        "HeatUpGain", "BurstCritCooldown", "BlankFiring", "VendettaNoCooldown", "VendettaPhantom", "PhantomDamage", "NoDualWieldSpeed", "NoDualWieldBlock", "EnergyShieldFixedZero", "RegainToRestoration", "LifeRegain", "ShieldRegain", "RegainInterval", "LifeRegainInterval", "ShieldRegainInterval", "VendettaExtraTrigger", "VendettaExcessDamage", "IncisiveSource", "IncisiveEffect", "IncisiveDuration", "VendettaArea", "VendettaAreaShare", "OverheatedReload", "HeatUpEffect", "HeatUpStartsMax", "OverheatedNoReload", "BurningRed", "RagePerMeleeUse", "RagePerChannelStack", "BerserkSource", "BerserkDrain", "BurstCooldown", "BerserkRageGain", "BurstRageCost", "BurstCritRage", "BurstCdrFromAttackSpeed", "BurstArea", "RageGained", "BerserkRageGained", "BerserkTwiceMaxRage", "BerserkRagePerUse", "SeethingSpirit", "SeethingSpiritAlways", "DisarmedInBerserk", "SeethingSpiritDuration", "BerserkNoDrain", "SpiritCastRage", "DisarmedFor", "SelfDamageCurrentLife", "RagePerDamageTaken", "PassiveLifeRegain", "RagePerLifeConsumed", "NumbedLifeRestore", "AuraBuffPerStack", "AuraBuffMaxStacks", "AuraBuffDuration", "AuraBuffGain",   // Focus skills' Focus Pts (their strikes, calculateMainSkillDps)
    };
    return kUsed.contains(stat);
}

double skillLevelDamageMultiplier(int level) {
    const int to30 = std::clamp(level, 20, 30) - 20;
    const int above30 = std::max(0, level - 30);
    return std::pow(constants::kLevelDamageTo30, to30) * std::pow(constants::kLevelDamageAbove30, above30);
}

// One calculation (CalcContext.h): its steps in order, each in its family's file under mechanics/. A step sees
// every Config write and built-in mod of the steps before it (docs/engine/calc-pipeline.md).
SkillDpsResult calc::CalcContext::run() {
    SkillDpsResult out = runSteps();
    recentRamps(out);   // Context.cpp
    heldTraitStats(out);   // HeroTraits.cpp
    ammoBonuses(out);   // Speed.cpp
    out.usedShare = usedShare(out.castsPerSecond);   // Speed.cpp
    out.defences.troopOverload = overloadShare;
    manaRestoreEvents(out);   // Sheet.cpp
    if (!out.sheet.empty()) manaRecoverySheet(out);   // Sheet.cpp
    if (!out.sheet.empty()) defenceSheet(out);   // DefenceSheet.cpp
    return out;
}

SkillDpsResult calc::CalcContext::runSteps() {
    applyElixirs();   // Elixirs.cpp
    miraculousSkills();   // Blessings.cpp
    unsulliedBlade();   // Rosa.cpp
    situationDefaults();   // Context.cpp
    frostTerraOnEnemy();   // Terra.cpp
    shadowSwampMoves();   // Terra.cpp
    escapistBombs();   // Escapist.cpp
    // Dance of the Deep: "Non-Main Terra Skill cannot deal damage" (a Terra skill ticked for Full DPS that is not the main one).
    if ((s.tags & bit(SkillTag::Terra)) && !isMain && flagSet("NonMainTerraNoDamage")) {
        r.breakdown.add("DPS", "Dance of the Deep: a Terra skill other than the Main Terra Skill deals no damage");
        return std::move(r);
    }
    varResolver();   // Context.cpp
    regainedRecently();   // Context.cpp
    enemySide();   // Hit.cpp
    sentryCounts();   // Sentries.cpp
    movementAndStacks();   // Context.cpp
    warcry();   // Buffs.cpp
    illOmenRounds();   // IllOmen.cpp
    halveSpellBurst();   // SpellBurst.cpp
    attributes();   // Context.cpp
    damageRolls();   // Hit.cpp
    collectConversions();   // Hit.cpp
    weaponSituation();   // Context.cpp
    splitCount();   // Projectiles.cpp
    if (s.is("Split Firebolt")) smallFireballs();   // Projectiles.cpp
    tangleCount();   // Tangles.cpp
    nightFeather();   // Buffs.cpp
    blessingSources();   // Blessings.cpp
    characterTiming();   // Context.cpp
    blessingCounts();   // Blessings.cpp
    holdTemporaryMana();   // DefenceStates.cpp
    blessingEffects();   // Blessings.cpp
    minionBlessings();   // Blessings.cpp
    defenceStates();   // DefenceStates.cpp
    defenceDamage();   // DefenceStates.cpp
    repentanceAndProfane();   // Buffs.cpp
    fervor();   // Buffs.cpp
    channelling();   // Channelling.cpp
    setAilmentAvoidance(r.defences, db, character);   // Defence.cpp; again, with Fervor and the channelled stacks known
    windBarrier();   // DefenceUses.cpp
    if (channelled && s.is("Howling Gale")) galeSeconds();   // Channelling.cpp
    tides();   // Tides.cpp
    holyDomain();   // HolyDomain.cpp
    blur();   // Buffs.cpp
    stackBuffs();   // Buffs.cpp
    leapBuff();   // Buffs.cpp
    valkyriesHymn();   // Buffs.cpp
    if (flagSet("StealthSource")) stealth();   // Buffs.cpp
    playerBuffs();   // Buffs.cpp
    bonusShares();   // BonusShares.cpp
    rhythmMovement();   // BonusShares.cpp
    hasten();   // Buffs.cpp
    angerBurst();   // Anger.cpp
    if (build.vendetta.cooldown > 0.0) vendettaSting();   // Vendetta.cpp
    projectileSpeedShares();   // BonusShares.cpp
    redShoes();   // DefenceUses.cpp
    deflectionSources();   // DefenceUses.cpp
    mobilitySkills();   // Speed.cpp
    r.metresPerSecond = movePace(cfg, db, EvalContext{0, 0, &cfg, "", ctx.resolver});   // Barrier.h; for the Focus strikes
    slowSpellBurst();   // SpellBurst.cpp
    ferocity();   // Buffs.cpp
    elementalAilments();   // Ailments.cpp
    damageTypesDealt();   // Dirges.cpp
    frostbite();   // Ailments.cpp
    if (cfg.flag("frostbitten")) iceCage();   // Ailments.cpp
    trinityPenetration();   // Hit.cpp
    erosionPenFromElemental();   // Hit.cpp
    saintsPicks();   // Legendaries.cpp
    if (saints) threeSaints();   // Legendaries.cpp
    frail();   // EnemyDebuffs.cpp
    whimsySignal();   // Escapist.cpp
    ignite();   // Ailments.cpp
    if (flagSet("Ablaze")) ablaze();   // Ailments.cpp
    infiltrationTypes();   // EnemyDebuffs.cpp
    sagesInsight();   // Legendaries.cpp
    infiltrationEffects();   // EnemyDebuffs.cpp
    allInfiltrations();   // EnemyDebuffs.cpp
    auraBuffStacks();   // Buffs.cpp
    if (flagSet("MysticMercurySource")) mysticMercury();   // Rosa.cpp
    lowestAttributeDirge();   // Dirges.cpp
    mysticSpread();   // Buffs.cpp
    crowdControl();   // EnemyDebuffs.cpp
    chainsOfEnslavement();   // Chains.cpp
    ailmentsOnEnemy();   // Ailments.cpp
    if (ailments.contains("Numbed")) numbed();   // Ailments.cpp
    ailmentTypeCounts();   // Ailments.cpp
    ailmentOrControlTypes();   // EnemyDebuffs.cpp
    if (flagSet("ControlReflected") || flagSet("AilmentsReflected")) reflectedOnYou();   // Reflected.cpp
    followerDebuffs();   // EnemyDebuffs.cpp
    synergyShift();   // EnemyDebuffs.cpp
    thrillBarrier();   // DefenceUses.cpp
    if (r.frostbiteRating > 0.0) condensedFrost();   // EnemyDebuffs.cpp, before First Flake's deemed rating
    if (r.frostbiteRating > 0.0) firstFlake();   // EnemyDebuffs.cpp
    weaponBaseDamage();   // Attacks.cpp
    if ((s.tags & (bit(SkillTag::SyntheticTroop) | bit(SkillTag::SpiritMagus))) && !s.minions.skills.empty()) {
        skillAreas();   // Areas.cpp
        return troopsAndMagi();   // Troops.cpp
    }
    alternateCasts();   // Speed.cpp
    everyNthDouble();   // Counts.cpp
    castRate();   // Speed.cpp
    fixedCooldownCasts();   // Speed.cpp
    if (s.barrierShare > 0.0) barrierBurst();   // DefenceUses.cpp
    blessingTriggers();   // Blessings.cpp
    skillBuffStacks();   // Buffs.cpp
    critBuffStates();   // Buffs.cpp
    mirroredShade();   // Terra.cpp
    if ((s.tags & bit(SkillTag::Terra)) && s.terra.chargeMax > 0.0) terra();   // Terra.cpp
    if (s.is("Haunting Abomination")) terraExpansion();   // Terra.cpp
    winterBite();   // Terra.cpp
    stormCurrents();   // Terra.cpp
    eruptions();   // Terra.cpp
    waveBursts();   // SpellBurst.cpp
    spellSentries();   // Sentries.cpp
    if (isMain && flagSet("SpacetimeIllusion") && (s.tags & bit(SkillTag::Spell)) && !(s.tags & bit(SkillTag::Channeled)) && !sentry) spacetimeIllusion();   // SpacetimeIllusion.cpp
    triggeredCasts();   // Speed.cpp
    if (s.is("Lightning Storm") || s.is("Speed Phantom") || s.is("Black Hole")) stormCooldown();   // Speed.cpp
    skillCosts();   // Context.cpp
    projectileCount();   // Projectiles.cpp
    projectileHits();   // Projectiles.cpp
    // Speed Phantom leaves a Remnant before and after its move; 1 reaches the dummy (owner, 2026-11-02), 2 at Config "remnant stacks" 2.
    if (s.is("Speed Phantom")) r.hitsPerCast *= std::clamp(cfg.varOr("remnant stacks", 1.0), 1.0, 2.0);
    spiralHits();   // Speed.cpp
    if (flagSet("CritRetrigger")) convergeExplosions();   // Projectiles.cpp
    if (base("HailMaryBatter") > 0.0) {   // each Batter is a hit of its own
        r.hitsPerCast *= batters();
        projectiles *= batters();
    }
    bladeStay();   // Projectiles.cpp
    if (s.is("Lightning Storm")) stormStrikes();   // Projectiles.cpp
    sparkleHits();   // Projectiles.cpp
    if (s.projectiles.forkRollMax > 0.0) moonblades();   // Projectiles.cpp
    if (s.biteThreshold > 0.0 && s.spellParts.size() >= 2) houndsFangs();   // Projectiles.cpp
    castWaves();   // Channelling.cpp
    governance();   // Chains.cpp
    if (s.tags & bit(SkillTag::ShadowStrike)) shadowAttacks();   // ShadowStrike.cpp
    skillAreas();   // Areas.cpp
    ailmentDefs();   // Ailments.cpp
    burningShot();   // Ailments.cpp
    if (base("AfflictionPerSecond") > 0 || cfg.varOr("affliction", 0.0) > 0.0) afflictionEffect();   // Ailments.cpp
    maxAffliction();   // Ailments.cpp
    trueFlame();   // Ailments.cpp
    if (s.steepFlames > 0.0) fireTorrents();   // Attacks.cpp
    if ((s.tags & bit(SkillTag::Attack)) && !build.weapons.empty()) return attackDps();   // Attacks.cpp
    spellBurst();   // SpellBurst.cpp
    if (bursts) squidnovaSource();   // SpellBurst.cpp
    if (bursts) spellBurstTiming();   // SpellBurst.cpp
    if (bursts) squidnovaBuff();   // SpellBurst.cpp
    contingencyMachines();   // Escapist.cpp
    burstCritRating();   // SpellBurst.cpp
    if (bursts && flagSet("Turmoil")) turmoil();   // SpellBurst.cpp
    forkingThunder();   // Projectiles.cpp
    castsRecently();   // Projectiles.cpp
    mainHandForSpells();   // Hit.cpp
    spellHit();   // Hit.cpp
    hitPortions();   // Hit.cpp
    spellCrit();   // Hit.cpp
    if (bursts) burstCasts();   // SpellBurst.cpp
    machineHits();   // Escapist.cpp
    mainSpellRepeats();   // Hit.cpp
    thunderbolts();   // Hit.cpp
    channelledParts();   // Channelling.cpp
    if (channelled && (s.tags & bit(SkillTag::Spell))) channelledSpell();   // Channelling.cpp
    shadowSwampHits();   // Terra.cpp
    spellDps();   // Hit.cpp
    return std::move(r);
}

namespace {

SkillDpsResult calculateOnce(const BuildState& build) {
    return calc::CalcContext(build).run();
}

} // namespace

namespace {

// A hit's roll in its range over its average roll (mean 1), as the Dummy rolls it (Dummy.cpp rollFactor).
double rangeRoll(std::mt19937_64& rng, const SkillDpsResult& r) {
    if (r.hitSpread <= 0.0) return 1.0;
    const double share = std::clamp(r.hitRollShare, 0.01, 0.99);
    double u = static_cast<double>(rng() >> 11) * 0x1.0p-53;
    if (r.hitExtremes) u = u < share ? 1.0 : 0.0;
    else if (share > 0.5) u = std::pow(u, (1.0 - share) / share);
    else if (share < 0.5) u = 1.0 - std::pow(1.0 - u, share / (1.0 - share));
    return (1.0 + r.hitSpread * (2.0 * u - 1.0)) / (1.0 + r.hitSpread * (2.0 * share - 1.0));
}

// A Combo skill's hits frame by frame (owner, 2026-11-23: a Starter and a Finisher, and each Multistrike Count, differ
// far too much for one average size): chains of attacks walk the combo's order as comboAttack does, each attack at
// its stage's average over its own crit, Triple / Double Damage and range rolls. Scaled so the hits add up to the
// skill's hit DPS (the passes the calculation blends, Bull's Rage on and off, keep their share).
// ASSUMED: an attack's hits land in its frame (Soaring's repeat "after a brief delay" too).
void comboFrames(const SkillDpsResult& r, std::vector<double>& frame, std::mt19937_64& rng) {
    using namespace constants;
    const SkillDpsResult::ComboPlan& plan = r.combo;
    auto chance = [&rng]() { return static_cast<double>(rng() >> 11) * 0x1.0p-53; };
    auto rolls = [&](double p) { return p >= 1.0 || (p > 0.0 && chance() < p); };
    const double c = std::clamp(r.critChance, 0.0, 1.0);
    const double critAverage = (1.0 - c) + c * r.critHitRatio;
    const double seconds = static_cast<double>(frame.size()) / kFramesPerSecond;
    double t = 0.0, dealt = 0.0;
    std::size_t step = 0;
    while (t < seconds) {
        int chain = plan.chains.front().first;
        if (plan.chains.size() > 1 && chance() < plan.chains[1].second) chain = plan.chains[1].first;
        for (int k = 0; k < chain && t < seconds; ++k) {
            const SkillDpsResult::ComboStage& st = plan.stages[plan.order[step++ % plan.order.size()]];
            const int count = std::min(k + plan.initialCount, chain - 1);
            const double multiple = st.tripled * 3.0 + (1.0 - st.tripled) * (1.0 + st.doubled * (1.0 + 2.0 * st.quadShare));
            const double at = plan.countMultiplier[static_cast<std::size_t>(std::min<int>(count, static_cast<int>(plan.countMultiplier.size()) - 1))] *
                              (count >= 1 ? st.gained : 1.0);
            const double unit = st.damage * at / st.hits / (critAverage * multiple);   // one non-crit hit
            const auto f = static_cast<std::size_t>(t * kFramesPerSecond);
            for (int j = 0; j < st.hits && f < frame.size(); ++j) {
                double v = unit * rangeRoll(rng, r);
                if (rolls(c)) v *= r.critHitRatio;
                if (rolls(st.tripled)) v *= 3.0;
                else if (rolls(st.doubled)) v *= rolls(st.quadShare) ? 4.0 : 2.0;
                frame[f] += v;
                dealt += v;
            }
            t += st.time * (k == 0 ? 1.0 : st.extraTime);
        }
    }
    const double k = dealt > 0.0 ? (r.hitDps + r.rippleDps) * seconds / dealt : 0.0;
    for (double& v : frame) v *= k;
}

// Average DPS left after capping every 6-frame window at 3T, from 10 minutes of fighting frame by frame.
// ASSUMED (to test, see docs/mechanics/needs-dummy-testing.md):
// - Casts or attacks land evenly spaced; a Spell Burst's casts are spread like the others. Combo skills play their
//   stages in order instead (comboFrames).
// - Each one's hits (projectiles x Tangle copies) land in the same frame, or spread evenly over Config
//   "cast spread frames" frames; Spell Ripple's Pulses ride on the hits that spawn them.
// - Every hit rolls crit and Double Damage on its own. Ailments and other damage over time are spread evenly.
// A fixed random seed keeps the result the same on every run.
double windowCappedDps(const SkillDpsResult& r, const Config& cfg, double& cappedShare) {
    using namespace constants;
    constexpr int seconds = 600;
    constexpr int frames = seconds * kFramesPerSecond;
    const double rate = r.actionsPerSecond > 0.0 ? r.actionsPerSecond : r.castsPerSecond;
    const int hits = std::max(1, static_cast<int>(std::lround(r.projectiles * r.tangles)));
    const int spread = std::max(1, static_cast<int>(std::lround(cfg.varOr("cast spread frames", 1.0))));
    const double c = std::clamp(r.critChance, 0.0, 1.0), d = std::clamp(r.doubleDamageChance, 0.0, 1.0);
    const double t = r.tripleDamageChance, q = r.quadrupleShare;
    const double perAction = rate > 0.0 ? (r.hitDps + r.rippleDps) / rate : 0.0;
    const double multiple = t * 3.0 + (1.0 - t) * (1.0 + d * (1.0 + 2.0 * q));
    const double unit = perAction / hits / (((1.0 - c) + c * r.critHitRatio) * multiple);   // a non-crit single hit

    std::vector<double> frame(frames, 0.0);
    std::mt19937_64 rng(20261027);
    auto rolls = [&rng](double p) { return p >= 1.0 || (p > 0.0 && static_cast<double>(rng() >> 11) * 0x1.0p-53 < p); };
    const bool combo = !r.combo.stages.empty() && !r.combo.order.empty() && !r.combo.chains.empty();
    if (combo) comboFrames(r, frame, rng);
    for (long i = 0; !combo && rate > 0.0 && unit > 0.0; ++i) {
        const int first = static_cast<int>((static_cast<double>(i) + 0.5) / rate * kFramesPerSecond);
        if (first >= frames) break;
        for (int j = 0; j < hits; ++j) {
            double v = unit;
            if (rolls(c)) v *= r.critHitRatio;
            if (rolls(t)) v *= 3.0;
            else if (rolls(d)) v *= rolls(q) ? 4.0 : 2.0;
            if (const int f = first + j * spread / hits; f < frames) frame[f] += v;
        }
    }
    const double smooth = std::max(0.0, r.dps - r.hitDps - r.rippleDps) * kDamageCapFrames / kFramesPerSecond;
    // The share kept scales the exact average, so the random rolls add no noise when nothing is capped.
    double kept = 0.0, total = 0.0;
    int over = 0;
    for (int w = 0; w + kDamageCapFrames <= frames; w += kDamageCapFrames) {
        double sum = smooth;
        for (int f = w; f < w + kDamageCapFrames; ++f) sum += frame[f];
        over += sum > kDamageCapPerWindow ? 1 : 0;
        kept += std::min(sum, kDamageCapPerWindow);
        total += sum;
    }
    cappedShare = static_cast<double>(over) / (frames / kDamageCapFrames);
    return total > 0.0 ? r.dps * kept / total : r.dps;
}

} // namespace

// The game caps damage at 3T per player in every 6 frames, 15T a second (owner). Off by default, so builds past it
// still compare. Config "damage cap" applies it to the average; "damage cap per window", alone or with it, window by
// window (owner, 2026-11-23: Legolas_V2 takes the window cap without the 15T one).
// Ill Omen's True Damage, like elimination and other life removal, is not capped (owner, 2026-10-30): it is set aside
// and added back after.
SkillDpsResult withDamageCap(SkillDpsResult r, const Config& cfg) {
    r.uncappedDps = r.dps;
    if (!cfg.flag("damage cap") && !cfg.flag("damage cap per window")) return r;
    const double uncapped = std::min((cfg.flag("ill omen") ? r.illOmenDps : 0.0) + (cfg.flag("onset of depravity") ? r.depravityDps : 0.0), r.dps);
    r.dps -= uncapped;
    if (cfg.flag("damage cap per window")) {
        r.dps = std::min(r.dps, windowCappedDps(r, cfg, r.cappedWindows));
        r.breakdown.add("DPS", std::format("damage cap per 0.2 s window: {:.0f}% of windows over 3T, {:.4g} DPS lowered to {:.4g}",
                                           r.cappedWindows * 100.0, r.uncappedDps, r.dps));
    } else if (r.dps > constants::kDamageCapPerSecond) {
        r.dps = constants::kDamageCapPerSecond;
        r.breakdown.add("DPS", std::format("damage cap: {:.4g} DPS lowered to {:.4g} (3T per 6 frames)", r.uncappedDps, r.dps));
    }
    r.dps += uncapped;
    return r;
}

// A Curse as it is cast (CalcContext.h); curseUptime below says how these make its uptime.
calc::CurseTimes calc::curseTimes(const BuildState& build, const BuildState::CurseTiming& t) {
    const EvalContext ctx{t.tags, 0, &build.config, t.name, nullptr};
    return {.lasts = t.duration * (1.0 + build.mods.sum(ModType::Increased, {"SkillEffectDuration", "CurseDuration"}, ctx) / 100.0) *
                     build.mods.more({"SkillEffectDuration", "CurseDuration"}, ctx),
            .cooldown = t.cooldown / ((1.0 + build.mods.sum(ModType::Increased, {"CooldownRecoverySpeed"}, ctx) / 100.0) *
                                      build.mods.more({"CooldownRecoverySpeed"}, ctx)),
            .prepare = build.mods.sum(ModType::Base, {"PrepareInterval"}, ctx),
            .every = build.mods.sum(ModType::Base, {"TriggerEvery"}, ctx)};
}

namespace {

// The build with some curses gone from the enemy. A curse takes its own lines and its supports' with it (Deepened
// Curse: "if affected by curses inflicted by the supported skill").
BuildState withoutCurses(const BuildState& build, const std::vector<std::string>& dropped) {
    auto droppedHere = [&](const Mod& m) {
        if (m.effectStat == "CurseEffect" && std::ranges::find(dropped, m.effectScope) != dropped.end()) return true;
        return m.source.starts_with("Support: ") && std::ranges::any_of(dropped, [&](const std::string& c) {
                   return m.source.ends_with(" (" + c + ")");
               });
    };
    BuildState trial = build;
    ModDB mods;
    for (const Mod& m : build.mods.mods())
        if (!droppedHere(m)) mods.add(m);
    trial.mods = std::move(mods);
    auto isDropped = [&](const std::string& c) { return std::ranges::find(dropped, c) != dropped.end(); };
    std::erase_if(trial.curses, isDropped);
    std::erase_if(trial.installedCurses, isDropped);
    // The count the build set ("for every Curse on the enemy") follows; one set in the Config stays.
    if (const auto count = build.config.var("curses on enemy"); count && *count == static_cast<double>(build.curses.size()))
        trial.config.vars["curses on enemy"] = static_cast<double>(trial.curses.size());
    return trial;
}

// r becomes (1 - share) x r + share x other, for every DPS figure the two passes can differ in.
void blendResults(SkillDpsResult& r, const SkillDpsResult& other, double share) {
    auto mix = [&](double& v, double b) { v = (1.0 - share) * v + share * b; };
    mix(r.dps, other.dps);
    mix(r.uncappedDps, other.uncappedDps);
    mix(r.hitDps, other.hitDps);
    mix(r.reapingDps, other.reapingDps);
    mix(r.explosionDps, other.explosionDps);
    mix(r.rippleDps, other.rippleDps);
    mix(r.deteriorationDps, other.deteriorationDps);
    mix(r.deteriorationStacksPerSecond, other.deteriorationStacksPerSecond);
    mix(r.averageHit, other.averageHit);
    mix(r.critChance, other.critChance);
    mix(r.critChanceUncapped, other.critChanceUncapped);
    if (r.ailments.size() == other.ailments.size())
        for (std::size_t i = 0; i < r.ailments.size(); ++i) mix(r.ailments[i].dps, other.ailments[i].dps);
    if (r.components.size() == other.components.size())
        for (std::size_t i = 0; i < r.components.size(); ++i) mix(r.components[i].dps, other.components[i].dps);
}

// Gemma's Purgatory (Flame of Pleasure; owner, 2026-11-10). It follows you, so the dummy is in it while it is up. It
// lasts its duration after Skill Effect Duration; each charge's cooldown (after Cooldown Recovery Speed) starts when it
// is used, and a new one is cast as soon as the last ends with a charge ready, so with N charges it is up N x duration
// out of every cooldown, at most all the time. Infernal Damnation counts the whole seconds since it was cast, from 0
// again in each one. A pass inside it and one outside (without its Scorch) are blended by its uptime; Config "purgatory
// uptime" (%) sets it. ASSUMED: a charge is used the moment one is ready (its 1 s auto-cast interval left out).
TOB_NOINLINE std::optional<SkillDpsResult> purgatoryBlend(const BuildState& build) {
    const EvalContext character{0, 0, &build.config, "", nullptr};
    const ModDB& db = build.mods;
    if (!db.flag("PurgatorySource", character) || build.config.flags.contains("purgatory done") || !build.config.flag("in purgatory"))
        return std::nullopt;
    const double base = db.sum(ModType::Base, {"PurgatoryDuration"}, character);
    const double cooldownBase = db.sum(ModType::Base, {"PurgatoryCooldown"}, character);
    if (base <= 0.0 || cooldownBase <= 0.0) return std::nullopt;
    const double duration = base * (1.0 + db.sum(ModType::Increased, {"SkillEffectDuration"}, character) / 100.0) *
                            db.more({"SkillEffectDuration"}, character);
    const double cooldown = cooldownBase / ((1.0 + db.sum(ModType::Increased, {"CooldownRecoverySpeed"}, character) / 100.0) *
                                            db.more({"CooldownRecoverySpeed"}, character));
    const double charges = 1.0 + std::max(0.0, std::floor(db.sum(ModType::Base, {"PurgatoryCharges", "MaxCharges"}, character)));
    double uptime = std::min(1.0, charges * duration / cooldown);
    if (const auto set = build.config.var("purgatory uptime")) uptime = std::clamp(*set / 100.0, 0.0, 1.0);
    // The time-weighted whole seconds of one Purgatory: second k counts for min(1, duration - k) of its time.
    double seconds = 0.0;
    for (int k = 1; k < duration; ++k) seconds += k * std::min(1.0, duration - k);
    seconds /= duration;
    BuildState in = build;
    in.config.flags["purgatory done"] = true;
    if (!in.config.var("purgatory seconds")) in.config.vars["purgatory seconds"] = seconds;
    SkillDpsResult r = calculateMainOnly(in);
    if (uptime < 1.0) {
        std::vector<std::string> scorched;   // Banquet of Bliss' curse is on the dummy only inside it
        const auto inside = [](const Mod& m) { return std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "in purgatory"; }); };
        for (const std::string& c : build.curses) {
            // Unless a skill slot or another line keeps the same curse on it (the strongest of them counts).
            const auto timing = std::ranges::find(build.curseTimings, c, &BuildState::CurseTiming::name);
            if (timing != build.curseTimings.end() && timing->by != BuildState::CurseTiming::By::Trigger) continue;
            bool here = false, elsewhere = false;
            for (const Mod& m : db.mods())
                if (m.stat == "TriggeredSkill" && normalizeText(c) == normalizeText(m.group)) (inside(m) ? here : elsewhere) = true;
            if (here && !elsewhere) scorched.push_back(c);
        }
        BuildState out = withoutCurses(in, scorched);
        out.config.flags["in purgatory"] = false;
        if (out.curses.empty()) out.config.flags["cursed"] = false;
        blendResults(r, calculateMainOnly(out), 1.0 - uptime);
    }
    calc::traitStat(r, "Purgatory uptime", calc::traitPercent(uptime));
    calc::traitStat(r, "Purgatory duration", calc::traitSeconds(duration));
    calc::traitStat(r, "Purgatory cooldown", calc::traitSeconds(cooldown), {{"Charges", std::format("{:g}", charges)}});
    r.breakdown.add("Buffs", std::format("Purgatory: lasts {:.2f} s, {:g} charge(s) of {:.2f} s cooldown, up {:.0f}% of the time; "
                                         "{:.2f} whole seconds on average inside it",
                                         duration, charges, cooldown, uptime * 100.0, seconds));
    return r;
}

// The share of Ice-Fire Radiance left, (1 - tau / falloff) above 0, integrated from tau = a to b s after Rampage ends.
double radianceIntegral(double a, double b, double falloff) {
    if (falloff <= 0.0) return 0.0;
    a = std::clamp(a, 0.0, falloff);
    b = std::clamp(b, 0.0, falloff);
    return (b - a) - (b * b - a * a) / (2.0 * falloff);
}

// Gemma's Frostfire Rampage (Ice-Fire Fusion; owner, 2026-11-10, and the owner's clip of the same day: 13% Cooldown
// Recovery Speed, 18% Skill Effect Duration, Rampage 5.9 s, starts 8.93-9.03 s apart). It lasts its duration after
// Skill Effect Duration; its cooldown (after Cooldown Recovery Speed) starts when it starts; once it ends the N Fire or
// Cold casts are made again, and it starts on the next cast with both done. So a cycle is max(cooldown, duration + N
// casts) plus half a cast on average. Ice-Fire Radiance is full at each end and falls off evenly to 0 (owner: model the
// falloff); its average share goes into the pass outside Rampage, and into the one inside when the gap is shorter than
// the falloff. Config "frostfire rampage uptime" (%) sets the uptime. ASSUMED: the main skill's casts are the Fire and
// Cold casts; "Frostfire Rampage Duration" and "... Cooldown Recovery Speed" add to the general lines; the falloff is
// linear.
// Thea's Incarnation (owner, 2026-11-10): the dummy is deemed at Low Life for 6.5 s (x Skill Effect Duration) once every
// 10 s (/ Cooldown Recovery Speed), counted from the first damage. A pass with the dummy at Low Life and one without are
// blended by that uptime; Config "enemy low life uptime" (%) sets it. A line that always deems it so keeps it on.
TOB_NOINLINE std::optional<SkillDpsResult> incarnationBlend(const BuildState& build) {
    const EvalContext character{0, 0, &build.config, "", nullptr};
    const ModDB& db = build.mods;
    if (build.config.flags.contains("incarnation done") || !build.config.flag("enemy at low life") ||
        db.flag("DeemEnemyLowLife", character))
        return std::nullopt;
    const Mod* source = nullptr;
    for (const Mod& m : db.mods())
        if (m.stat == "IncarnationLowLife" && db.applies(m, character)) source = &m;
    if (!source || source->group.empty()) return std::nullopt;
    const double duration = source->value * (1.0 + db.sum(ModType::Increased, {"SkillEffectDuration"}, character) / 100.0) *
                            db.more({"SkillEffectDuration"}, character);
    const double cooldown = std::stod(source->group) / ((1.0 + db.sum(ModType::Increased, {"CooldownRecoverySpeed"}, character) / 100.0) *
                                                        db.more({"CooldownRecoverySpeed"}, character));
    double uptime = cooldown > 0.0 ? std::min(1.0, duration / cooldown) : 1.0;
    if (const auto set = build.config.var("enemy low life uptime")) uptime = std::clamp(*set / 100.0, 0.0, 1.0);
    BuildState in = build;
    in.config.flags["incarnation done"] = true;
    SkillDpsResult r = calculateMainOnly(in);
    if (uptime < 1.0) {
        BuildState out = in;
        out.config.flags["enemy at low life"] = false;
        out.config.flags["enemy at low life or full life"] = out.config.flag("enemy at full life");
        blendResults(r, calculateMainOnly(out), 1.0 - uptime);
    }
    calc::traitStat(r, "Incarnation uptime", calc::traitPercent(uptime),
                    {{"The enemy deemed at Low Life for", calc::traitSeconds(duration)}, {"Cooldown", calc::traitSeconds(cooldown)}});
    r.breakdown.add("Buffs", std::format("Incarnation: the enemy at Low Life {:.2f} s of every {:.2f} s, {:.0f}% of the time",
                                         duration, cooldown, uptime * 100.0));
    return r;
}

// Ice-Fire Radiance: "Regenerates 10% Life and Mana per second when entering Frostfire Rampage. The effect gradually falls off
// to 0 within 3 s", on average over a cycle.
static void frostfireRegen(SkillDpsResult& r, const ModDB& db, const EvalContext& character, double cycle) {
    double percent = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "FrostfireRegen" && db.applies(m, character)) percent += m.value * radianceIntegral(0.0, cycle, std::stod(m.group)) / cycle;
    if (percent <= 0.0 || r.defences.cannotRestoreLife) return;
    ModDB with = db;
    with.add(calc::builtin("LifeRegenPct", ModType::Base, percent, "Ice-Fire Radiance"));
    r.defences.lifeRegenPerSecond += lifeRegeneration(with, character, r.defences.maxLife) - lifeRegeneration(db, character, r.defences.maxLife);
}

TOB_NOINLINE std::optional<SkillDpsResult> frostfireBlend(const BuildState& build) {
    const EvalContext character{0, 0, &build.config, "", nullptr};
    const ModDB& db = build.mods;
    const double casts = db.sum(ModType::Base, {"FrostfireCasts"}, character);
    if (casts <= 0.0 || build.config.flags.contains("frostfire done")) return std::nullopt;
    const double base = db.sum(ModType::Base, {"FrostfireDuration"}, character);
    const double cooldownBase = db.sum(ModType::Base, {"FrostfireCooldown"}, character);
    if (base <= 0.0 || cooldownBase <= 0.0) return std::nullopt;
    const double duration = base * std::max(0.0, 1.0 + db.sum(ModType::Increased, {"SkillEffectDuration", "FrostfireDurationPct"}, character) / 100.0) *
                            db.more({"SkillEffectDuration", "FrostfireDurationPct"}, character);
    const double cooldown = cooldownBase / ((1.0 + db.sum(ModType::Increased, {"CooldownRecoverySpeed", "FrostfireCooldownRecovery"}, character) / 100.0) *
                                            db.more({"CooldownRecoverySpeed", "FrostfireCooldownRecovery"}, character));
    double falloff = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "FrostfireRadianceSeconds" && db.applies(m, character)) falloff = std::max(falloff, m.value);
    BuildState in = build;
    in.config.flags["frostfire done"] = true;
    in.config.flags["frostfire rampage"] = true;
    BuildState out = in;
    out.config.flags["frostfire rampage"] = false;
    const auto setRadiance = in.config.var("frostfire radiance");
    // The Dummy steps Rampage itself ("frostfire rampage up", 1 or 0).
    if (const auto up = build.config.var("frostfire rampage up")) {
        BuildState& pass = *up >= 0.5 ? in : out;
        if (!setRadiance) pass.config.vars["frostfire radiance"] = 0.0;
        return calculateMainOnly(pass);
    }
    if (!setRadiance) in.config.vars["frostfire radiance"] = 0.0;
    SkillDpsResult r = calculateMainOnly(in);
    const double perCast = r.castsPerSecond > 0.0 ? 1.0 / r.castsPerSecond : 0.0;
    const double cycle = std::max({cooldown, duration + casts * perCast, 1e-6}) + 0.5 * perCast;
    double uptime = std::min(1.0, duration / cycle);
    if (const auto set = build.config.var("frostfire rampage uptime")) uptime = std::clamp(*set / 100.0, 0.0, 1.0);
    const double gap = std::max(0.0, cycle - duration);
    const double radianceIn = duration > 0.0 ? radianceIntegral(gap, gap + duration, falloff) / duration : 0.0;
    const double radianceOut = gap > 0.0 ? radianceIntegral(0.0, gap, falloff) / gap : 0.0;
    const double inPlain = r.dps;
    if (!setRadiance && radianceIn > 0.0) {
        in.config.vars["frostfire radiance"] = radianceIn * 100.0;
        r = calculateMainOnly(in);
    }
    if (uptime < 1.0) {
        if (!setRadiance) out.config.vars["frostfire radiance"] = radianceOut * 100.0;
        blendResults(r, calculateMainOnly(out), 1.0 - uptime);
    }
    frostfireRegen(r, db, character, cycle);
    calc::traitStat(r, "Frostfire Rampage uptime", calc::traitPercent(uptime), {{"One every", calc::traitSeconds(cycle)}});
    calc::traitStat(r, "Frostfire Rampage duration", calc::traitSeconds(duration));
    calc::traitStat(r, "Frostfire Rampage cooldown", calc::traitSeconds(cooldown));
    r.breakdown.add("Buffs", std::format("Frostfire Rampage: lasts {:.2f} s, cooldown {:.2f} s, {:g} casts to build up, a cycle of {:.2f} s, "
                                         "up {:.0f}% of the time", duration, cooldown, casts, cycle, uptime * 100.0));
    if (falloff > 0.0)
        r.breakdown.add("Buffs", std::format("Ice-Fire Radiance: falls off over {:g} s; {:.0f}% of it on average outside Rampage, {:.0f}% inside",
                                             falloff, radianceOut * 100.0, radianceIn * 100.0));
    // The Dummy's Buff Timeline: Rampage on for its duration every cycle, Radiance falling off after each end. The Dummy
    // scales the two rows apart (their ratios multiply), so Radiance's held share is its average weighted by the DPS
    // without it in and out of Rampage: the rows then multiply back to this DPS.
    if (!build.config.var("frostfire rampage uptime") && uptime < 1.0) {
        r.chanceStates.push_back({"frostfire rampage up", "Frostfire Rampage", "Buffs", "frostfire", uptime, 0.0, 1.0 / cycle, 1.0, 1.0, duration, 0.0, true, ""});
        if (falloff > 0.0 && !setRadiance) {
            BuildState outPlain = out;
            outPlain.config.vars["frostfire radiance"] = 0.0;
            const double wIn = uptime * inPlain, wOut = (1.0 - uptime) * calculateMainOnly(outPlain).dps;
            const double held = wIn + wOut > 0.0 ? (wIn * radianceIn + wOut * radianceOut) / (wIn + wOut) : 0.0;
            r.chanceStates.push_back({"frostfire radiance", "Ice-Fire Radiance", "Buffs", "frostfire", held * 100.0, 100.0, 1.0 / cycle, 1.0, 1.0,
                                      duration, falloff, false, "frostfire"});
        }
    }
    return r;
}

// Event Activation Media (owner, 2026-11-22): what they cast is renewed every max(the time between their events, its
// cooldown); with no events it is never cast. With Full DPS every part's events count. Multistrike fires on each attack chain that reaches its max Multistrike
// Count (each chain's last attack: chains a second; none without Multistrike), Spell Burst on each Spell Burst, Demolisher
// on each Demolisher Charge gained, Resonance each time the skill on Resonance Activation is used (the main skill's casts,
// or a buff's casts on its cycle). ASSUMED: Full DPS parts each fire them all fight long, as their DPS adds. Other Media fire on their
// cooldown (Elite and Boss on the dummy, Start / Root, Life / Energy Shield / Severe Injury: owner, 2026-11-22).
std::optional<double> mediumEvents(const std::string& medium, const SkillDpsResult& r, const BuildState& build) {
    // Full DPS pools the parts' events (calculateFullDps): every skill you use fires them.
    if (const auto pooled = build.config.var(std::string(kMediumEventsVar) + medium)) return *pooled;
    if (medium == "Activation Medium: Multistrike")
        return r.multistrikeAttacks > 1.0 && r.multistrikeAttacks > 0.0 ? r.castsPerSecond / r.multistrikeAttacks : 0.0;
    if (medium == "Activation Medium: Spell Burst") return r.spellBurstsPerSecond;
    if (medium == "Activation Medium: Demolisher") return r.demolisherEvery > 0.0 ? 1.0 / r.demolisherEvery : 0.0;
    if (medium == "Activation Medium: Resonance") {
        constexpr const char* kActivation = "Activation Medium: Resonance Activation";
        // ASSUMED: with neither (Selves of All Realms, whose casts are not modelled) it fires on its cooldown.
        bool known = build.main.medium == kActivation;
        double uses = known ? r.castsPerSecond : 0.0;
        for (const BuildState::BuffUptime& u : build.buffUptimes)
            if (u.medium == kActivation && u.cooldown > 0.0) {
                uses += 1.0 / u.cooldown;
                known = true;
            }
        return known ? std::optional<double>(uses) : std::nullopt;
    }
    return std::nullopt;
}

// Empower buffs and Warcries on an event Medium: their lines were loaded at the uptime of their cooldown; when the
// events come further apart, the lines are scaled down to duration / time between events and the pass is run again.
// Config "<skill> uptime" sets the uptime (read at load).
TOB_NOINLINE std::optional<SkillDpsResult> mediumEventBuffs(const BuildState& build) {
    constexpr const char* kDone = "medium event buffs";
    if (build.config.flags.contains(kDone)) return std::nullopt;
    const bool any = std::ranges::any_of(build.buffUptimes, [&](const BuildState::BuffUptime& u) {
        return !u.medium.empty() && !build.config.var(normalizeText(u.name) + " uptime") &&
               mediumEvents(u.medium, SkillDpsResult{}, build).has_value();
    });
    if (!any) return std::nullopt;
    BuildState on = build;
    on.config.flags[kDone] = true;
    SkillDpsResult r = calculateMainOnly(on);
    bool changed = false;
    std::vector<std::string> notes;
    for (BuildState::BuffUptime& u : on.buffUptimes) {
        if (u.medium.empty() || build.config.var(normalizeText(u.name) + " uptime")) continue;
        const std::optional<double> events = mediumEvents(u.medium, r, on);
        if (!events) continue;
        const double gap = *events > 0.0 ? 1.0 / *events : std::numeric_limits<double>::infinity();
        notes.push_back(std::format("{}: {}, {:.2f} events/s, renewed every {:.2f} s", u.name, u.medium, *events,
                                    std::max(gap, u.cooldown)));
        r.mediumEventRates[u.medium] = *events;
        if (gap <= u.cooldown) continue;
        r.mediumEventsShort = true;
        const double uptime = std::isfinite(gap) && u.duration > 0.0 ? std::min(1.0, u.duration / gap) : 0.0;
        if (uptime >= u.uptime - 1e-12 || u.uptime <= 0.0) continue;
        const double scale = uptime / u.uptime;
        for (Mod& m : on.mods.mutableMods())
            if (m.source == "Empower: " + u.name || m.source == "Warcry: " + u.name) m.value *= scale;
        u.uptime = uptime;
        u.cooldown = std::isfinite(gap) ? gap : 0.0;
        changed = true;
    }
    if (changed) {
        const std::map<std::string, double> rates = std::move(r.mediumEventRates);
        r = calculateMainOnly(on);
        for (const auto& [medium, rate] : rates) r.mediumEventRates[medium] = rate;
        r.mediumEventsShort = true;
    }
    for (const std::string& note : notes) r.breakdown.add("Buffs", note);
    return r;
}

// Curse uptime (owner, 2026-11-22): a curse lasts its card duration after Skill Effect Duration and Curse Duration and is
// renewed every
// - Preparation: max(its "Prepares ... every N s", its cooldown after Cooldown Recovery Speed) (owner's runs, 2026-10-30:
//   Biting Cold dropped off with less Duration; ASSUMED: Preparation waits for the cooldown);
// - an Activation Medium: max(the Medium's "every N s", if any, that cooldown), as a Medium's Empower buff is;
// - a gear or talent line's trigger: max(the line's own cooldown, the time between the main skill's hits);
// - cast by hand: its cooldown (owner, 2026-11-22), with no cast time (owner, 2026-12-30).
// A shorter duration leaves the enemy uncursed in between: the passes with and without the curse are blended by its
// uptime. Config "<curse> curse up" sets the uptime (the Dummy's timeline: 1 or 0).
TOB_NOINLINE std::optional<SkillDpsResult> curseUptime(const BuildState& build) {
    using By = BuildState::CurseTiming::By;
    for (const BuildState::CurseTiming& t : build.curseTimings) {
        const std::string done = "curse uptime: " + t.name;
        if (build.config.flags.contains(done) || std::ranges::find(build.curses, t.name) == build.curses.end()) continue;
        const auto [cardLasts, cooldown, prepare, every] = calc::curseTimes(build, t);
        const By by = prepare > 0.0 ? By::Medium : t.by;
        if (t.duration <= 0.0) continue;
        double lasts = cardLasts;
        BuildState on = build;
        on.config.flags[done] = true;
        SkillDpsResult r = calculateMainOnly(on);
        // Shackles of Malice (owner, 2026-12-09): each cast's explosion takes the Curse off, so it lasts no longer than
        // until the next cast. ASSUMED: the explosion that removes a Curse still has its effect.
        const EvalContext mainCtx{build.main.tags, 0, &build.config, build.main.name, nullptr};
        const bool stripped = build.mods.sum(ModType::Flag, {"HitRemovesCurses"}, mainCtx) > 0.0 &&
                              build.mods.sum(ModType::Flag, {"HitKeepsCurses"}, mainCtx) <= 0.0;
        if (stripped && r.castsPerSecond > 0.0) lasts = std::min(lasts, 1.0 / (r.castsPerSecond * r.tangles));
        double renewed = 0.0;
        std::string how;
        if (prepare > 0.0) {
            renewed = std::max(prepare, cooldown);
            how = std::format("Preparation {:g} s, cooldown {:.2f} s", prepare, cooldown);
        } else if (by == By::Medium) {
            renewed = std::max(every, cooldown);
            how = every > 0.0 ? std::format("Activation Medium every {:g} s, cooldown {:.2f} s", every, cooldown)
                              : std::format("Activation Medium, cooldown {:.2f} s", cooldown);
            if (const std::optional<double> events = mediumEvents(t.medium, r, build)) {
                r.mediumEventRates[t.medium] = *events;
                if (*events <= 0.0 || 1.0 / *events > renewed) r.mediumEventsShort = true;
                renewed = *events > 0.0 ? std::max(renewed, 1.0 / *events) : std::numeric_limits<double>::infinity();
                how = std::format("{}, {:.2f} events/s, cooldown {:.2f} s", t.medium, *events, cooldown);
            }
        } else if (by == By::Hand) {
            renewed = cooldown;
            // A trait that prepares the installed Curses (Pungent Stimulant Salt) casts it, not you, as it does Empower
            // Skills (ASSUMED: on the cooldown, like those).
            const bool prepared = std::ranges::any_of(build.mods.mods(), [](const Mod& m) { return m.stat == "PreparesSkill" && m.value > 0.0; });
            how = std::format("{}, cooldown {:.2f} s", prepared ? "prepared by Pungent Stimulant Salt" : "cast by hand", cooldown);
            // Curses have no cast time, whatever their cards' Cast Speed says (owner's test, 2026-12-30): the main skill
            // goes on through the cast in the Dummy.
            if (!prepared && cooldown > 0.0) r.handCasts.push_back({t.name, cooldown, 0.0});
        } else {
            const double hits = r.castsPerSecond * r.hitsPerCast * r.tangles;
            renewed = std::max(t.triggerCooldown, hits > 0.0 ? 1.0 / hits : 0.0);
            how = std::format("triggered, cooldown {:g} s, {:.2f} hits/s", t.triggerCooldown, hits);
        }
        const std::string upVar = normalizeText(t.name) + " curse up";
        const auto set = build.config.var(upVar);
        const double uptime = set ? std::clamp(*set, 0.0, 1.0) : renewed > 0.0 ? std::min(1.0, lasts / renewed) : 1.0;
        if (uptime < 1.0) {
            BuildState off = withoutCurses(on, {t.name});
            if (off.curses.empty()) off.config.flags["cursed"] = false;
            // Paralysis from hits on the Cursed target lasts 4 s past the curse (owner, 2026-12-05; tlidb's base 4 s).
            if (const double gap = renewed - lasts; std::isfinite(renewed) && gap > 0.0)
                off.config.vars.try_emplace("paralysis after curse", std::min(1.0, 4.0 / gap));
            blendResults(r, calculateMainOnly(off), 1.0 - uptime);
        }
        r.breakdown.add("Buffs", std::format("{}: lasts {:.2f} s, renewed every {:.2f} s ({}), up {:.0f}% of the time", t.name, lasts,
                                             renewed, how, uptime * 100.0));
        // The Dummy's Debuff Timeline (owner, 2026-11-09, ruling 4): on from each cast for its duration, off until the
        // next. ASSUMED: the first cast is at the first hit.
        if (!set && uptime < 1.0 && std::isfinite(renewed))
            r.chanceStates.push_back({upVar, t.name, "Enemy debuffs", "", uptime, 0.0, 1.0 / renewed, 1.0, 1.0, lasts, 0.0, true, ""});
        return r;
    }
    return std::nullopt;
}

// Origin Tartarus: Safeguard Ring (owner's clip and ruling, 2027-01-02): each shockwave takes Ignite, Numbed, Frostbite and Wilt off the
// enemy, and your next hit that inflicts one puts it back, so each is up for the share of the time your hits and chance give
// (putBackShare; the clip's Numbed, a hit every 1.81 s: 29%, seen 27%). What was taken off leaves its Curse on the enemy and on you, 5 s
// each time. ASSUMED: the ailments come and go independently; one that only another source inflicts is back at once; the Curses,
// Lv. 20 (owner's hits, 2027-01-02: 2.7K to 4.1K with the follower, whose Tactical Synergy took increased damage from 229% to 259%:
// x1.39 is left), on average over the time they are up, with your Curse Effect as the follower's other Curses. A Curse
// you inflict too is on the enemy once, the stronger of the two (owner, 2027-01-02): the one that gives more DPS.
// Tenacity Blessing taken off you leaves Timid the same way.
struct ClearedAilment {
    const char *ailment, *flag, *curse;
    std::optional<DamageType> type;   // none: Timid, all Hit Damage
};
constexpr ClearedAilment kTimid{"", "", "Timid", std::nullopt};   // for Tenacity Blessing taken off you (StackLoss.cpp shockwaveTakes)
constexpr ClearedAilment kCleared[] = {{"Ignite", "ignited", "Scorch", DamageType::Fire},
                                       {"Numbed", "numbed", "Electrocute", DamageType::Lightning},
                                       {"Frostbite", "frostbitten", "Biting Cold", DamageType::Cold},
                                       {"Wilt", "wilted", "Corruption", DamageType::Erosion}};

double inflictChance(const SkillDpsResult& r, const BuildState& build, std::string_view ailment, double hits) {
    if (ailment == "Ignite") return hits > 0.0 ? std::min(1.0, r.igniteInflictsPerSecond / hits) : 0.0;
    if (ailment == "Wilt") return std::min(1.0, r.wiltPerHit);
    const EvalContext ctx{build.main.tags, 0, &build.config, build.main.name, nullptr};
    if (ailment == "Numbed" && !build.mods.flag("InflictNumbedOnLightningHit", ctx) && build.mods.flag("InflictNumbedOnCrit", ctx)) return r.critChance;
    return 1.0;
}

constexpr double kClearedCurseTaken = 39.0;   // tlidb, each of the five at Lv. 20

void addClearedCurse(BuildState& b, const ClearedAilment& c, double up);

// On you, and on the enemy unless your own copy of it is the stronger.
void clearedCurse(BuildState& b, const ClearedAilment& c, double up) {
    const EvalContext you{0, 0, &b.config, "", nullptr};
    if (!b.mods.flag("ImmuneToCurses", you)) {
        Mod onYou = calc::builtin(c.type ? "IncomingDamage" : "IncomingHitDamage", ModType::Additional, kClearedCurseTaken * up, std::format("{} (Safeguard Ring)", c.curse));
        if (c.type) onYou.damageTypes = bit(*c.type);
        b.mods.add(std::move(onYou));
    }
    if (std::ranges::find(b.curses, c.curse) == b.curses.end()) return addClearedCurse(b, c, up);
    BuildState theirs = withoutCurses(b, {c.curse});
    std::erase_if(theirs.curseTimings, [&](const BuildState::CurseTiming& t) { return t.name == c.curse; });
    addClearedCurse(theirs, c, up);
    if (calculateMainOnly(theirs).dps > calculateMainOnly(b).dps) b = std::move(theirs);
}

void addClearedCurse(BuildState& b, const ClearedAilment& c, double up) {
    Mod m = calc::builtin(c.type ? "DamageTaken" : "HitDamageTaken", ModType::Additional, kClearedCurseTaken * up, std::format("{} (Safeguard Ring)", c.curse));
    if (c.type) m.damageTypes = bit(*c.type);
    m.effectStat = "CurseEffect";
    m.effectScope = c.curse;
    b.mods.add(std::move(m));
    if (const auto count = b.config.vars.find("curses on enemy"); count != b.config.vars.end() && count->second == static_cast<double>(b.curses.size()))
        count->second += 1.0;
    b.curses.push_back(c.curse);
    b.followerCurses.push_back(c.curse);
    b.config.flags["cursed"] = true;
}

TOB_NOINLINE std::optional<SkillDpsResult> clearedAilments(const BuildState& build) {
    constexpr const char* kDone = "cleared ailments worked out";
    constexpr double kCurseSeconds = 5.0;
    const double every = build.ailmentsClearedEvery;
    if (every <= 0.0 || build.config.flags.contains(kDone)) return std::nullopt;
    BuildState on = build;
    on.config.flags[kDone] = true;
    SkillDpsResult r = calculateMainOnly(on);
    const double hits = r.castsPerSecond * r.hitsPerCast * r.tangles;
    std::vector<std::pair<const ClearedAilment*, double>> up;
    const auto cursedFor = [&](double there) { return 1.0 - std::pow(1.0 - there, kCurseSeconds / every); };
    const double tenacity = r.tenacityThereAtShockwave;
    if (tenacity > 0.0) clearedCurse(on, kTimid, cursedFor(tenacity));
    for (const ClearedAilment& c : kCleared) {
        if (std::ranges::find(r.enemyAilments, c.ailment) == r.enemyAilments.end() || hits <= 0.0) continue;
        const double chance = inflictChance(r, on, c.ailment, hits);
        up.emplace_back(&c, build.config.flags.contains(c.flag) || chance <= 0.0 ? 1.0 : calc::putBackShare(hits, chance, every));
        // On the enemy at a shockwave, so its Curse comes: renewed by any of those in the Curse's 5 s.
        const double there = chance <= 0.0 ? 1.0 : 1.0 - calc::notPutBack(hits, chance, every);
        clearedCurse(on, c, cursedFor(there));
    }
    if (up.empty() && tenacity <= 0.0) return r;
    r = calculateMainOnly(on);
    const SkillDpsResult full = r;
    for (const auto& [c, share] : up) {
        if (share < 1.0) {
            BuildState off = on;
            off.config.flags[c->flag] = false;
            SkillDpsResult without = calculateMainOnly(off);
            // Each ailment's own ratio on what the others left.
            if (full.dps > 0.0 && r.dps != full.dps) scaleDps(without, r.dps / full.dps);
            blendResults(r, without, 1.0 - share);
        }
        r.breakdown.add("Ailments", std::format("{}: taken off by Safeguard Ring every {:.2f} s, up {:.0f}% of the time", c->ailment, every, share * 100.0));
    }
    return r;
}

// Cat's Night Safari (Erika Wind Stalker's Memory Revival): a stack of Interest a second dealing damage to an Elite, and at 5
// Hunting Instinct (tlidb): "+1 to Initial Multistrike Count and Max Multistrike Count. +15% additional Attack Damage to
// attacks that reach max Multistrike Count. Lasts for 30s. Unable to gain Interest during Hunting Instinct". Up 30 s of every
// 30 s and the time the 5 stacks take. ASSUMED: Skill Effect Duration does not lengthen it. Config "hunting instinct up"
// sets the share of the time (the Dummy's timeline: 1 or 0).
TOB_NOINLINE std::optional<SkillDpsResult> huntingInstinct(const BuildState& build) {
    constexpr const char* kDone = "hunting instinct worked out";
    constexpr const char* kUp = "hunting instinct up";
    constexpr double kSeconds = 30.0, kStacks = 5.0, kInterval = 1.0;
    const EvalContext ctx{build.main.tags, 0, &build.config, build.main.name, nullptr};
    if (build.config.flags.contains(kDone) || !build.mods.flag("HuntingInstinct", ctx) || !build.mods.flag("StalkerSource", ctx))
        return std::nullopt;
    BuildState off = build;
    off.config.flags[kDone] = true;
    const auto set = build.config.var(kUp);
    if (!set && build.config.flag("not fighting an elite")) return calculateMainOnly(off);
    BuildState on = off;
    on.mods.add(calc::builtin("MultistrikeInitialCount", ModType::Base, 1.0, "Hunting Instinct"));
    on.mods.add(calc::builtin("MultistrikeMaxCountAdd", ModType::Base, 1.0, "Hunting Instinct"));
    on.mods.add(calc::builtin("MultistrikeMaxCountDamage", ModType::Additional, 15.0, "Hunting Instinct"));
    SkillDpsResult r = calculateMainOnly(on);
    if (r.castsPerSecond <= 0.0) return r;
    // The first stack comes on the next hit, the others an interval apart, or as hits land when they are slower.
    const double gap = 1.0 / r.castsPerSecond;
    const double gain = gap + (kStacks - 1.0) * std::max(kInterval, gap);
    const double uptime = set ? std::clamp(*set, 0.0, 1.0) : kSeconds / (kSeconds + gain);
    if (uptime < 1.0) blendResults(r, calculateMainOnly(off), 1.0 - uptime);
    calc::traitStat(r, "Hunting Instinct uptime", calc::traitPercent(uptime));
    r.breakdown.add("Buffs", std::format("Hunting Instinct: {:g} s, gained in {:.1f} s: up {:.0f}% of the time", kSeconds, gain, uptime * 100.0));
    if (!set)
        r.chanceStates.push_back({kUp, "Hunting Instinct", "Buffs", "", uptime, 0.0, 1.0 / (kSeconds + gain), 1.0, 1.0, kSeconds, 0.0, true, ""});
    return r;
}

} // namespace

SkillDpsResult calc::calculateMainOnly(const BuildState& build) {
    if (auto cleared = clearedAilments(build)) return std::move(*cleared);
    if (auto hunting = huntingInstinct(build)) return std::move(*hunting);
    if (auto events = mediumEventBuffs(build)) return std::move(*events);
    if (auto frostfire = frostfireBlend(build)) return std::move(*frostfire);
    if (auto purgatory = purgatoryBlend(build)) return std::move(*purgatory);
    if (auto incarnation = incarnationBlend(build)) return std::move(*incarnation);
    // Curse limit (owner, 2026-10-28): an enemy carries 1 Curse, plus 1 for each "You can cast N additional Curses";
    // curses past the limit overwrite each other. For now the best ones stay (owner): every choice of curses within
    // the limit is calculated and the highest DPS kept.
    const EvalContext character{0, 0, &build.config, "", nullptr};
    std::size_t limit = 1 + static_cast<std::size_t>(std::max(0.0, build.mods.sum(ModType::Base, {"MaxCurses"}, character)));
    // "You can only cast 1 Curses" (Hekate's Vision, owner, 2026-11-06).
    if (const double cap = build.mods.sum(ModType::Base, {"CurseCap"}, character); cap > 0.0) limit = std::min(limit, static_cast<std::size_t>(cap));
    // Vorax: "Minions can cast 1 additional Curse(s)". ASSUMED: on top of yours, and only a Curse your Minions trigger fills it.
    // The follower's Curses have a limit of their own, 1 and its "Followers can inflict 4 additional Curse(s)": they never take a place of
    // yours (owner's test, 2027-01-02: Biting Cold stayed beside the follower's Scorch and Electrocute).
    const std::size_t yours = limit;
    const auto extraPlaces = [&](std::string_view stat) { return static_cast<std::size_t>(std::max(0.0, build.mods.sum(ModType::Base, {stat}, character))); };
    const std::size_t forMinions = extraPlaces("MinionMaxCurses"), forFollower = 1 + extraPlaces("FollowerMaxCurses");
    // How many of these curses sit in the extra places; the rest need yours.
    const auto inExtra = [&](const std::vector<std::string>& curses) {
        const auto of = [&](const std::vector<std::string>& whose) {
            return static_cast<std::size_t>(std::ranges::count_if(curses, [&](const std::string& c) { return std::ranges::find(whose, c) != whose.end(); }));
        };
        return std::min(curses.size(), std::min(of(build.minionCurses), forMinions) + std::min(of(build.followerCurses), forFollower));
    };
    const std::size_t extra = inExtra(build.curses);
    limit = std::min(yours, build.curses.size() - extra) + extra;
    if (build.curses.size() > limit && build.curses.size() < 16) {
        std::optional<SkillDpsResult> best;
        std::vector<std::string> bestKept;
        const std::size_t n = build.curses.size();
        for (unsigned mask = 0; mask < (1u << n); ++mask) {
            if (static_cast<std::size_t>(std::popcount(mask)) != limit) continue;
            std::vector<std::string> kept, dropped;
            for (std::size_t i = 0; i < n; ++i) (mask & (1u << i) ? kept : dropped).push_back(build.curses[i]);
            if (kept.size() - inExtra(kept) > yours) continue;
            const BuildState trial = withoutCurses(build, dropped);
            SkillDpsResult r = calculateMainOnly(trial);
            if (!best || r.dps > best->dps) {
                best = std::move(r);
                bestKept = kept;
            }
        }
        std::string keptText, droppedText;
        for (const std::string& c : build.curses)
            (std::ranges::find(bestKept, c) != bestKept.end() ? keptText : droppedText) += (c + ", ");
        best->breakdown.add("Buffs", std::format("Curse limit {}: {} on the enemy; {} overwritten", limit,
                                                 keptText.substr(0, keptText.size() - 2),
                                                 droppedText.substr(0, droppedText.size() - 2)));
        return *best;
    }
    if (auto cursed = curseUptime(build)) return std::move(*cursed);
    // Cohesion: "for the next Main Skill used every 1 s" boosts one use per interval (owner, 2026-10-28). Crit feeds
    // many things, so a plain and a boosted pass are blended by the share of uses that get it. The Config's "cohesion
    // boost" switch, when set, forces it fully on or off.
    double interval = 0.0;
    for (const Mod& m : build.mods.mods())
        if (std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "cohesion boost"; }))
            interval = std::max(interval, m.group.empty() ? 1.0 : std::stod(m.group));
    if (interval <= 0.0 || build.config.flags.contains("cohesion boost"))
        return withDamageCap(calculateUncapped(build), build.config);
    BuildState plainBuild = build, boostedBuild = build;
    plainBuild.config.flags["cohesion boost"] = false;
    boostedBuild.config.flags["cohesion boost"] = true;
    SkillDpsResult r = calculateUncapped(plainBuild);
    const SkillDpsResult boosted = calculateUncapped(boostedBuild);
    const double uses = r.castsPerSecond * interval;
    const double share = uses > 1.0 ? 1.0 / uses : 1.0;
    blendResults(r, boosted, share);
    r.breakdown.add("DPS", std::format("Cohesion: 1 use every {:g} s boosted, {:.0f}% of {:.2f} uses/s", interval,
                                       share * 100.0, r.castsPerSecond));
    return withDamageCap(std::move(r), build.config);
}

namespace calc {   // shared with the family files (CalcContext.h)

static bool readsRegained(const ModDB& db) {
    return std::ranges::any_of(db.mods(), [](const Mod& m) {
        return (m.per && m.per->var == "time you have regained in the last 8s") ||
               (m.stat.find("BlessingSource") != std::string::npos && m.group.starts_with("regain|")) ||
               std::ranges::any_of(m.conditions, [](const Condition& c) {
                   return c.flag == "regained in the last 8s" || c.flag == kLifeRegainTriggered || c.flag == kShieldRegainTriggered;
               });
    });
}

// Whether the pass's own costs and lines took Life or Energy Shield (Defences::losses at the pass's rates). Damage you take goes to both.
static void primeLosses(Config& cfg, SkillDpsResult pass, const BuildState& build) {
    using Pool = Defences::Loss::Pool;
    chargeStartRates(pass, build);
    auto lost = [&](Pool pool) {
        return std::ranges::any_of(pass.defences.losses, [&](const Defences::Loss& l) {
            return (l.pool == pool || l.pool == Pool::Damage) && l.every > 0.0 && l.amount > 0.0;
        });
    };
    cfg.flags[kFirstPassLifeLost] = lost(Pool::Life);
    cfg.flags[kFirstPassShieldLost] = lost(Pool::Shield);
}

// What the pass's hits and uses restore and take, for Elixir of Immortality's excess (Defence.cpp firstPassRates).
static void primeRestores(Config& cfg, SkillDpsResult pass, const BuildState& build) {
    if (std::ranges::none_of(build.mods.mods(), [](const Mod& m) { return m.stat == "ExcessToTemporaryMana" || m.stat == "ExcessToTemporaryLife"; })) return;
    chargeStartRates(pass, build);
    cfg.vars["first pass rates"] = 1.0;
    cfg.vars["first pass mana restore uses"] = pass.manaRestoreUses;
    cfg.vars["first pass mana restore hits"] = pass.manaRestoreHits;
    auto set = [&](const auto& lines) {
        for (const auto& l : lines)
            if (l.need != "Time") cfg.vars[firstPassEvery(l.need, l.interval)] = l.every;
    };
    set(pass.defences.restores);
    set(pass.defences.losses);
}

static SkillDpsResult hitPasses(const BuildState& build) {
    SkillDpsResult r = calculateOnce(build);
    // Buffs gained on Critical Strike, and Numbing on crit, need the skill's crit chance and hit rate. Neither
    // depends on them, so a first pass finds both and a second uses them. ASSUMED: Keep It Up's -25% Critical Strike
    // Rating a stack does; the first pass has its max stacks, so its crit chance is the lowest the stacks allow.
    std::set<double> critBuffs;
    const bool regained = readsRegained(build.mods);
    bool numbOnCrit = regained;
    for (const Mod& m : build.mods.mods()) {
        if (m.critBuffSeconds > 0.0) critBuffs.insert(m.critBuffSeconds);
        numbOnCrit = numbOnCrit || m.castBuffSeconds > 0.0;   // a buff gained when casting needs casts per second
        // Blessing consumption compares stacks gained per second (hits, crits, casts) with stacks spent.
        numbOnCrit = numbOnCrit || m.stat == "InflictNumbedOnCrit" || m.stat == "ShadowNumbChance" ||
                     (m.stat == "NumbedOwnStacks" && m.group.starts_with("true body|")) ||   // True Body lands on uses
                     m.stat == "NumbedFromAgility" || m.stat.ends_with("BlessingSourceNonCrit") ||
                     m.stat == "BlessingCastBonus" || m.stat == "BlessingPeriodicConsume" || m.stat == "BlessingLostEvery" || m.stat == "BlessingGainLost" ||
                     m.stat == "BlessingDurationOnMap" || m.stat == "DevourBlessings" || m.stat == "GodsBoon" ||
                     m.stat == "BlessingConsumePerCast" || m.stat == "BlessingLostPerBurst" || m.stat == "LeapBuffDamage" || m.stat == "MovementSpeedOnEvent" || m.stat == "BlessingVeryLucky" || m.stat == "MultistrikeMaxSpeed" ||
                     // Prophecy of Revelation's sources: on an ailing enemy, Regain, Mana spent, Warcries, chains.
                     (m.stat.find("BlessingSource") != std::string::npos && !m.group.empty()) ||
                     m.stat == "ThrillOnAilment" || m.stat == "DeflectionOnReap" || m.stat == "ExcessToTemporaryMana" || m.stat == "ExcessToTemporaryLife" ||
                     m.stat == "BanquetLoss" || m.stat == "MysticMercurySource" ||   // Rosa's Mercury cycle counts attacks
                     (m.per && m.per->var == "hits recently") || m.stat == "LifeConsumedPerCast" || m.stat == "ManaCostToLife" || m.stat == "ManaCostToLifeShare" ||
                     (m.per && m.per->var == "mana consumed recently") ||
                     m.stat == "StabInTheBack" || m.stat == "AttackHitsTaken" ||
                     m.stat == "BlurSourceReaping" ||   // Blur gained at the first pass's reaps a second   // its share of casts with Blur needs casts per second
                     m.stat == "AuraBuffGain" ||   // Cruelty's stacks come from uses a second
                     (m.per && m.per->var == "double damage hits recently") ||
                     (m.per && m.per->var == "critical strike dealt recently") ||
                     (m.per && m.per->var == "casts per second") || readsPrimedCount(m) ||
                     m.stat == "CritRetrigger" || m.stat == "CritDoublesProjectiles" ||   // the first pass's crit chance (J7)   // stacks gained a use (Relentless, owner 2026-12-04)
                     std::ranges::any_of(m.conditions, [](const Condition& c) { return c.var.starts_with("deterioration stacks in "); });
    }
    // Husk gives Elixirs Charging Progress on Critical Strike.
    const bool husk = std::any_of(build.elixirs.begin(), build.elixirs.end(), [](const auto& e) { return e.huskProgress > 0.0; });
    const bool leaf = std::ranges::any_of(build.elixirs, [](const auto& e) { return e.leafProgress > 0.0; });   // on Reaping
    // Tumbleweed Seed gives it for metres moved: at the Movement Speed the first pass worked out.
    const bool tumbleweed = r.metresPerSecond > 0.0 && std::ranges::any_of(build.elixirs, [](const auto& e) { return e.moveProgress > 0.0; });
    // Debuffs per stack of Trauma, Wilt or Scorch (an Ignite) on the enemy scale the hits, but the stacks are worked out with the ailments
    // after them: the second pass takes the first one's (owner, 2026-11-02: the engine's own counts; Config sets them).
    const bool ailmentStacks = std::ranges::any_of(build.mods.mods(), [&](const Mod& m) {
        if (m.stat == "ScorchFireResistance") return !build.config.var("ignite stacks");
        return m.per && (m.per->var == "wilt stacks" || m.per->var == "trauma stacks") && !build.config.var(m.per->var);
    });
    if (critBuffs.empty() && !numbOnCrit && !husk && !leaf && !tumbleweed && !ailmentStacks) return r;
    // The next pass takes this one's rates. Rosa's Mercury cycle runs on the attack rate, which the cycle itself changes
    // (Realm's Attack Speed): it repeats until the rate settles (within 0.5%, at most 4 passes; GRosa2_Mana 2026-12-04).
    auto primed = [&](const SkillDpsResult& prev) {
        BuildState again = build;
        for (const AilmentDps& a : prev.ailments)
            if (!build.config.var(a.name + " stacks")) again.config.vars[a.name + " stacks"] = a.stacks;
        if (regained) primeLosses(again.config, prev, build);
        primeRestores(again.config, prev, build);
        const double hits = prev.castsPerSecond * prev.hitsPerCast;
        again.config.vars["crit chance"] = prev.critChance;
        if (tumbleweed) again.config.vars["first pass metres per second"] = prev.metresPerSecond;
        if (leaf) again.config.vars["reap moments per second"] = build.config.var("reaps per second").value_or(prev.reapMomentsPerSecond);
        again.config.vars["hits per second"] = hits;
        again.config.vars["crit rolls per second"] = critRollsPerSecond(prev);
        again.config.vars["casts per second"] = prev.castsPerSecond;
        again.config.vars.try_emplace("spell bursts per second", prev.spellBurstsPerSecond);
        again.config.vars.try_emplace("mana consumed per second", prev.manaConsumedPerSecond);
        again.config.vars["first pass temporary mana"] = prev.defences.temporaryMana;
        for (const std::string& a : prev.enemyAilments) {   // Blessing sources on an Ignited / Numbed / Frostbitten enemy
            const std::string flag = a == "Ignite" ? "ignited" : a == "Numbed" ? "numbed" : a == "Frostbite" ? "frostbitten" : "";
            if (!flag.empty()) again.config.flags["first pass " + flag] = true;
        }
        again.config.vars.try_emplace("shadow hits per second", prev.shadowHitsPerSecond);
        again.config.vars.try_emplace("reaps per second", prev.reapsPerSecond);   // Blur gained on Reaping   // Thunder Spike: Numb
        // Double Damage hits of the last 4 s, and Deterioration stacks inflicted over "Lasts for N s" (owner, 2026-11-03).
        again.config.vars.try_emplace("double damage hits recently", hits * prev.doubleDamageChance * constants::kRecentlySeconds);
        // Critical Strikes of the last 4 s (issue #11: Aeterna Martyr's "for each Critical Strike dealt recently" read none),
        // a Beam's at-max part's crits too (owner, 2026-12-05: Immolate's explosions count).
        again.config.vars.try_emplace("critical strike dealt recently",
                                      (hits + prev.atMaxPartHitsPerSecond) * prev.critChance * constants::kRecentlySeconds);
        primeCounts(again, prev);   // mechanics/Counts.cpp
        for (const Mod& m : build.mods.mods())
            for (const Condition& c : m.conditions)
                if (c.var.starts_with("deterioration stacks in ") && !build.config.var(c.var))
                    again.config.vars[c.var] = prev.deteriorationStacksPerSecond * std::stod(c.var.substr(24));
        return again;
    };
    SkillDpsResult first = r;
    SkillDpsResult second = calculateOnce(primed(first));
    const bool mercury = std::ranges::any_of(build.mods.mods(), [](const Mod& m) { return m.stat == "MysticMercurySource"; });
    for (int pass = 0; mercury && pass < 2 && second.castsPerSecond > 0.0 &&
                       std::abs(second.castsPerSecond - first.castsPerSecond) > 0.005 * second.castsPerSecond;
         ++pass) {
        first = second;
        second = calculateOnce(primed(first));
    }
    // God of Swords: the troops' crits raise the Attack Speed that lands them. Numbed inflicted: its rate needs the first pass's hits.
    auto countMoved = [&](std::string_view var, double SkillDpsResult::*rate) {
        return std::abs(second.*rate - first.*rate) > 0.005 * second.*rate &&
               std::ranges::any_of(build.mods.mods(), [&](const Mod& m) { return m.per && m.per->var == var; });
    };
    for (int pass = 0; pass < 4 && (countMoved("minion critical strikes recently", &SkillDpsResult::minionCritsPerSecond) ||
                                    countMoved("numbed inflicted recently", &SkillDpsResult::numbInflictsPerSecond));
         ++pass) {
        first = second;
        second = calculateOnce(primed(first));
    }
    // Blur gained on Reaping (owner, 2026-12-05): reaps land with the Blur Rating of that moment, high since a reap gave it,
    // while the DoT runs at Blur's time average; both from the reaps' own timing (Ailments.cpp blurOnReaps). One pass
    // with the Rating at reaps finds the DoT they reap, one with the time average the rest.
    if (second.blurReapCycle > 0.0) {
        const double average = second.blurReapAverage, atReaps = second.blurAtReaps, cycle = second.blurReapCycle;
        auto pinned = [&](double rating) {
            BuildState b = primed(second);
            b.config.vars["blur rating"] = rating;
            b.config.vars["blur cycle"] = cycle;
            return b;
        };
        const SkillDpsResult reaped = calculateOnce(pinned(atReaps));
        BuildState b = pinned(average);
        for (const AilmentDps& a : reaped.ailments) b.config.vars.try_emplace("reaped dot " + a.name, a.dps);
        second = calculateOnce(b);
        second.blurReapAverage = average;
        second.blurAtReaps = atReaps;
        second.blurReapCycle = cycle;
        second.breakdown.add("Buffs", std::format("Blur gained on Reaping: {:.0f} Rating on average, {:.0f} when reaps land, "
                                                  "back every {:.1f} s", average, atReaps, cycle));
    }
    const double hits = first.castsPerSecond * first.hitsPerCast;
    for (double secs : critBuffs)
        second.breakdown.add("Buffs", std::format("On Critical Strike for {:g} s: a crit lands within it {:.0f}% of the time "
                                                  "({:.1f}% crit, {:.2f} hits/s)", secs,
                                                  (1.0 - std::pow(1.0 - first.critChance, hits * secs)) * 100.0,
                                                  first.critChance * 100.0, hits));
    return second;
}

// Restoration Skills on an event Medium: cast no more often than its events (mediumEvents), and never without any.
static void restorationEvents(SkillDpsResult& r, const BuildState& build) {
    std::erase_if(r.defences.restorationSkills, [&](Defences::RestorationSkill& s) {
        if (s.on != RestorationTrigger::On::Ready) return false;
        const std::optional<double> events = mediumEvents(s.medium, r, build);
        if (!events) return false;
        r.mediumEventRates[s.medium] = *events;
        if (*events <= 0.0 || 1.0 / *events > s.cooldown) r.mediumEventsShort = true;   // Full DPS pools every part's events
        if (*events > 0.0) s.cooldown = std::max(s.cooldown, 1.0 / *events);
        return *events <= 0.0;
    });
}

// Ignite, Wilt and Trauma come "on hit" (tlidb), so a skill whose hits deal nothing inflicts none, whatever base damage and chance
// other lines bring: one that only deals Damage Over Time, a curse, an attack with no weapon or flat damage (owner, 2027-01-02:
// Thunder Spike on Rhythm with Flame Focus' Ignite). Only the finished hit tells, so such a skill is worked out again without.
static SkillDpsResult firingPasses(const BuildState& build) {
    SkillDpsResult r = hitPasses(build);
    if (r.averageHit > 0.0 || r.hitDps > 0.0 || (build.main.tags & bit(SkillTag::Summon))) return r;
    if (std::ranges::none_of(build.mods.mods(), [](const Mod& m) {
            return m.stat == "AilmentBaseMin" || m.stat == "AilmentBaseMax" || m.stat == "AilmentFromFlatMin" || m.stat == "AilmentFromFlatMax" ||
                   m.stat == "BaptismInfiltration";
        }))
        return r;
    BuildState hitless = build;
    hitless.config.flags[kNoHitDamage] = true;
    return hitPasses(hitless);
}

SkillDpsResult calculateFiring(const BuildState& build) {
    SkillDpsResult r = firingPasses(build);
    chargeStartRates(r, build);   // DefenceStates.cpp
    restorationEvents(r, build);
    return r;
}

// Every DPS figure and rate times share (the time spent firing).
void scaleDps(SkillDpsResult& r, double share) {
    for (double* v : {&r.dps, &r.uncappedDps, &r.hitDps, &r.reapingDps, &r.explosionDps, &r.rippleDps, &r.deteriorationDps,
                      &r.baptismDps, &r.markTriggerDps, &r.turbulenceDps, &r.illOmenDps, &r.depravityDps, &r.castsPerSecond, &r.actionsPerSecond,
                      &r.spellBurstsPerSecond, &r.deteriorationStacksPerSecond})
        *v *= share;
    for (AilmentDps& a : r.ailments) a.dps *= share;
    for (ComponentDps& c : r.components) c.dps *= share;
}

SkillDpsResult mixResults(const std::vector<MixPart>& parts) {
    SkillDpsResult out = *parts.front().result;
    double* dpsFields[] = {&out.dps, &out.uncappedDps, &out.hitDps, &out.reapingDps, &out.explosionDps, &out.rippleDps,
                           &out.deteriorationDps, &out.baptismDps, &out.markTriggerDps, &out.turbulenceDps, &out.illOmenDps, &out.depravityDps, &out.averageHit};
    double* rateFields[] = {&out.castsPerSecond, &out.actionsPerSecond, &out.spellBurstsPerSecond, &out.deteriorationStacksPerSecond,
                            &out.critChance};
    for (double* v : dpsFields) *v = 0.0;
    for (double* v : rateFields) *v = 0.0;
    for (AilmentDps& a : out.ailments) a.dps = 0.0;
    for (ComponentDps& c : out.components) c.dps = 0.0;
    for (const MixPart& part : parts) {
        const SkillDpsResult& r = *part.result;
        const double d = part.share * part.factor;
        const double dpsFrom[] = {r.dps, r.uncappedDps, r.hitDps, r.reapingDps, r.explosionDps, r.rippleDps,
                                  r.deteriorationDps, r.baptismDps, r.markTriggerDps, r.turbulenceDps, r.illOmenDps, r.depravityDps, r.averageHit};
        const double rateFrom[] = {r.castsPerSecond, r.actionsPerSecond, r.spellBurstsPerSecond, r.deteriorationStacksPerSecond, r.critChance};
        for (std::size_t i = 0; i < std::size(dpsFields); ++i) *dpsFields[i] += d * dpsFrom[i];
        for (std::size_t i = 0; i < std::size(rateFields); ++i) *rateFields[i] += part.share * rateFrom[i];
        for (AilmentDps& a : out.ailments)
            for (const AilmentDps& b : r.ailments)
                if (b.name == a.name) a.dps += d * b.dps;
        if (r.components.size() == out.components.size())
            for (std::size_t i = 0; i < out.components.size(); ++i) out.components[i].dps += d * r.components[i].dps;
    }
    return out;
}

} // namespace calc

// Lines worked out from the main skill's casts a second, so a first pass finds those (owner, 2026-11-05). A Multistrike's
// attacks each count as a cast.
//   Momentum (Shamed): one cast in each interval gets its additional Attack Damage.
//   Storm (Heart of the Storm): up for the windfield's share of its cooldown, with Cooldown Recovery Speed and Skill Effect
//     Duration; its Effect stacks count the skill's uses of the last 4 s, not a trigger's casts (SkillUse.h).
//     Another Attack Horizontal Projectile Skill in use (ticked for Full DPS) keeps them at max (owner, 2026-12-26: Corrosive Throw
//     on Activation Medium: Motionless beside a Rhythm skill). Its +125% at 10 m grows evenly with distance (owner's
//     assumption); Config "metres from the dummy" sets it, 4 m unless set, the Proximity the player is assumed to stand in.
//   Obliterate (Ruinous Star): one cast in each interval is converted to Erosion, the rest deal their usual damage.
//   Ash (Hot Night's Embrace): every Nth Fire Skill cast, no crits and +30% additional Fire Damage, as a share of the time. Casts
//     during Ash count, but it cannot refresh, so the next one starts on the first cast after it drops. ASSUMED: the main skill's
//     casts are the Fire Skill casts counted.
SkillDpsResult calc::calculateWithCastShares(const BuildState& build) {
    constexpr double kStormDamage = 125.0, kStormDistance = 10.0, kStormProjectileSpeed = 30.0, kProximity = 4.0;
    constexpr TagMask kStormTags = bit(SkillTag::Attack) | bit(SkillTag::Horizontal) | bit(SkillTag::Projectile);
    constexpr TagMask kNotObliterated = bit(SkillTag::Channeled) | bit(SkillTag::Sentry) | bit(SkillTag::Terra) | bit(SkillTag::Tangle);
    const TagMask tags = build.main.tags;
    const EvalContext ctx{tags, 0, &build.config, build.main.name, nullptr};
    auto first = [&](std::string_view stat) -> const Mod* {
        for (const Mod& m : build.mods.mods())
            if (m.stat == stat && build.mods.applies(m, ctx)) return &m;
        return nullptr;
    };
    const bool isMain = (tags & bit(SkillTag::Main)) != 0;
    const Mod* momentum = isMain ? first("MomentumDamage") : nullptr;
    const Mod* windfield = (tags & kStormTags) == kStormTags && build.mods.flag("StormSource", ctx) ? first("WindfieldDuration") : nullptr;
    const Mod* obliterate = isMain && !(tags & kNotObliterated) ? first("ObliterateInterval") : nullptr;
    const Mod* ash = (tags & bit(SkillTag::Fire)) ? first("AshEvery") : nullptr;
    if (!momentum && !windfield && !obliterate && !ash) return calculateMainOnly(build);

    const SkillDpsResult plainMain = calculateMainOnly(build);
    const double casts = plainMain.castsPerSecond;
    // "Your next Main Skill" enhances a whole throw of Escapist bombs, every bomb of it (owner, 2026-12-05: Obliterate and
    // the other "next Main Skill" lines, Pedigree of Gods too): one throw per interval.
    const double throws = casts / std::max(1.0, plainMain.usesPerThrow);
    auto oneCastEvery = [throws](double interval) { return throws * interval > 1.0 ? 1.0 / (throws * interval) : 1.0; };
    BuildState state = build;
    std::string notes;
    // Every "+X% for the next Main Skill every N s" (Momentum, Ronin): one use per interval gets it.
    if (momentum)
        for (const Mod& each : build.mods.mods()) {
            if (each.stat != "MomentumDamage" || !build.mods.applies(each, ctx)) continue;
            const double share = oneCastEvery(std::stod(each.group));
            Mod m;
            m.stat = "HitDamage";
            m.type = ModType::Additional;
            m.value = each.value * share;
            m.requiredTags = each.requiredTags;
            m.source = each.source + " (next Main Skill)";
            state.mods.add(std::move(m));
            notes += std::format("{} on {:.0f}% of {:.2f} {} a second. ", each.source, share * 100.0, throws, plainMain.usesPerThrow > 1.0 ? "throws" : "casts");
        }
    if (windfield) {
        const double lasts = windfield->value * (1.0 + build.mods.sum(ModType::Increased, {"SkillEffectDuration"}, ctx) / 100.0) *
                             build.mods.more({"SkillEffectDuration"}, ctx);
        const double cooldown = std::stod(windfield->group) /
                                ((1.0 + build.mods.sum(ModType::Increased, {"CooldownRecoverySpeed"}, ctx) / 100.0) *
                                 build.mods.more({"CooldownRecoverySpeed"}, ctx));
        const double up = cooldown > 0.0 ? std::min(1.0, lasts / cooldown) : 1.0;
        double effect = 1.0;
        for (const Mod& e : build.mods.mods())
            if (e.stat == "StormEffectPerUse" && build.mods.applies(e, ctx)) {
                const double most = std::stod(e.group), own = skillUsed(build.main) ? casts * constants::kRecentlySeconds : 0.0;
                effect += e.value / 100.0 * ((build.otherUsedTags & kStormTags) == kStormTags ? most : std::min(most, own));
            }
        const double metres = std::clamp(build.config.varOr("metres from the dummy", kProximity), 0.0, kStormDistance);
        Mod damage;
        damage.stat = "Damage";
        damage.type = ModType::Additional;
        damage.value = kStormDamage * metres / kStormDistance * effect * up;
        damage.requiredTags = kStormTags;
        damage.source = windfield->source + " (Storm)";
        state.mods.add(std::move(damage));
        Mod speed;
        speed.stat = "ProjectileSpeed";
        speed.type = ModType::Increased;
        speed.value = kStormProjectileSpeed * effect * up;
        speed.requiredTags = kStormTags;
        speed.source = windfield->source + " (Storm)";
        state.mods.add(std::move(speed));
        notes += std::format("Storm up {:.0f}% of the time, x{:.2f} effect, {:g} m from the dummy. ", up * 100.0, effect, metres);
    }
    SkillDpsResult r = calculateMainOnly(state);
    if (obliterate) {
        const double share = oneCastEvery(obliterate->value);
        BuildState enhanced = state;
        enhanced.config.flags["enhanced by obliterate"] = true;
        enhanced.config.vars["obliterate share"] = share;
        // Obliterate converts what the skill's other conversions leave (owner, 2026-12-05: Hammer of Ash's Physical goes to
        // Fire, then Obliterate takes the Fire to Erosion).
        for (const char* from : {"physical", "fire", "cold", "lightning"}) {
            double taken = 0.0;
            for (const Mod& c : state.mods.mods())
                if (c.stat == "ConvertDamage" && c.group.starts_with(std::string(from) + ">") && state.mods.applies(c, ctx))
                    taken += state.mods.effectiveValue(c, ctx);
            if (taken >= 100.0) continue;
            Mod m;
            m.stat = "ConvertDamage";
            m.type = ModType::Base;
            m.value = 100.0 - taken;
            m.group = std::string(from) + ">erosion";
            m.source = "Obliterate";
            enhanced.mods.add(std::move(m));
        }
        blendResults(r, calculateMainOnly(enhanced), share);
        notes += std::format("Obliterate on {:.0f}% of {:.2f} {} a second. ", share * 100.0, throws, plainMain.usesPerThrow > 1.0 ? "throws" : "casts");
    }
    if (ash && casts > 0.0) {
        constexpr double kAshDamage = 30.0;
        const double lasts = std::stod(ash->group);
        const double share = lasts / std::max(ash->value / casts, lasts + 1.0 / casts);
        BuildState burning = state;
        Mod noCrit;
        noCrit.stat = "CannotCrit";
        noCrit.type = ModType::Flag;
        noCrit.value = 1.0;
        noCrit.source = "Ash";
        burning.mods.add(std::move(noCrit));
        Mod fire;
        fire.stat = "Damage";
        fire.type = ModType::Additional;
        fire.value = kAshDamage;
        fire.damageTypes = bit(DamageType::Fire);
        fire.source = "Ash";
        burning.mods.add(std::move(fire));
        blendResults(r, calculateMainOnly(burning), share);
        notes += std::format("Ash up {:.0f}% of the time. ", share * 100.0);
    }
    r.breakdown.add("DPS", notes);
    return r;
}

namespace calc {   // shared with the family files (CalcContext.h)
// Each result's DPS weighed by its share; the first result keeps its other numbers.
void blendShares(SkillDpsResult& r, const std::vector<std::pair<double, SkillDpsResult>>& parts) {
    auto sum = [&](auto field) {
        double v = 0.0;
        for (const auto& [w, p] : parts) v += w * p.*field;
        return v;
    };
    r.hitDps = sum(&SkillDpsResult::hitDps);
    r.dps = sum(&SkillDpsResult::dps);
    r.uncappedDps = sum(&SkillDpsResult::uncappedDps);
    for (AilmentDps& a : r.ailments) {
        double v = 0.0;
        for (const auto& [w, p] : parts) {
            const auto it = std::ranges::find(p.ailments, a.name, &AilmentDps::name);
            if (it != p.ailments.end()) v += w * it->dps;
        }
        a.dps = v;
    }
}

} // namespace calc

static SkillDpsResult mainSkillDpsOnce(const BuildState& build);

// The Brave's Dirge: "+30% additional damage for 2s upon entering Low Life" (owner, 2026-12-25: by the Life cycle). The share of the
// time (0-1) within those seconds, from the Life swing; Config can set it.
static constexpr const char* kLowLifeEntries = "entered low life uptime";
static void lowLifeWindow(LifeLoad& load, const ModDB& db, const EvalContext& ctx) {
    for (const Mod& m : db.mods())
        if (m.per && m.per->var == kLowLifeEntries && !m.group.empty()) load.lowWindow = std::max(load.lowWindow, std::stod(m.group));
    if (db.flag("NonFullLifeIsLow", ctx)) load.lowBelow = 95.0;
}

// Seething Silhouette's Life (owner, 2026-11-09, rulings 9, 15-17): Life swings under self-damage and Life costs, and
// Regain gives it back (LifeSwing.cpp). Run when something takes Life (self-damage, "Consumes X% of current Life") or a
// line reads it (Hysteria's Rage, "per 1% Missing Life", "per X Life consumed recently", a Life consumed threshold).
static bool swingsLife(const ModDB& db) {
    auto readsLife = [](const std::string& var) {
        return var == "missing life" || var == "life lost" || var == "life consumed recently" || var == "life points consumed recently" ||
               var == kLowLifeEntries;
    };
    return std::ranges::any_of(db.mods(), [&](const Mod& m) {
        return m.stat == "SelfDamageCurrentLife" || m.stat == "RagePerDamageTaken" || m.stat == "RagePerLifeConsumed" ||
               m.stat == "LifeConsumedPerCast" || m.stat == "LifeConsumedPerSecond" || (m.per && readsLife(m.per->var)) ||
               std::ranges::any_of(m.conditions, [&](const Condition& c) { return !c.var.empty() && readsLife(c.var); });
    });
}

// "When inflicting Numbed, restores X% Missing Life ... Interval: Y s" (owner, 2026-12-04): a restore at each hit that
// inflicts Numbed, at most once an interval. ASSUMED: every hit of a pass that leaves the dummy Numbed inflicts it, and
// the Seething Spirit's hits count as yours (as for Regain).
static void numbedRestore(LifeLoad& load, const ModDB& db, const EvalContext& ctx, const SkillDpsResult& pass, double hitsPerSecond) {
    load.restoreShare = load.restoreEvery = 0.0;
    if (hitsPerSecond <= 0.0 || std::ranges::find(pass.enemyAilments, "Numbed") == pass.enemyAilments.end()) return;
    double interval = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "NumbedLifeRestore" && !m.group.empty() && db.applies(m, ctx)) {
            load.restoreShare += m.value;
            interval = std::max(interval, std::stod(m.group));
        }
    if (load.restoreShare > 0.0) load.restoreEvery = std::max(interval, 1.0 / hitsPerSecond);
}

// One part of the cycle's load: its self-damage, the skill's Life costs at `casts` uses a second, Regain (your hits, or
// Split Form's passive Regain) and restores on inflicting Numbed.
static LifeLoad berserkLifeLoad(const BuildState& build, const SkillDpsResult& pass, const EvalContext& ctx, double casts, bool hits) {
    const ModDB& db = build.mods;
    LifeLoad load;
    for (const Mod& m : db.mods())
        if (m.stat == "SelfDamageCurrentLife" && db.applies(m, ctx) && !m.group.empty()) {
            load.selfDamageShare += m.value;
            load.selfDamageInterval = std::stod(m.group);
        }
    load.casts = casts;
    load.perCastFlat = pass.lifeCostPerCast;
    load.perCastShare = pass.lifeConsumedPerCast;
    load.perSecondShare = pass.lifeConsumedPerSecond;
    load.regains = hits || db.flag("PassiveLifeRegain", ctx);
    lowLifeWindow(load, db, ctx);
    numbedRestore(load, db, ctx, pass, hits ? casts * std::max(1.0, pass.hitsPerCast) : 0.0);
    return load;
}

// Hysteria: Rage for each share of Max Life + Max Energy Shield taken as damage (any self-damage, ruling 9) and for each
// share of Max Life consumed (Life costs, ruling 15). Rage a second, before "Rage gained" bonuses.
static double lifeRage(const BuildState& build, const Defences& d, const LifeSwing& life, const EvalContext& ctx) {
    const ModDB& db = build.mods;
    const double pool = std::max(0.0, d.maxLife) + std::max(0.0, d.maxEnergyShield);
    double rage = 0.0;
    for (const Mod& m : db.mods()) {
        if ((m.stat != "RagePerDamageTaken" && m.stat != "RagePerLifeConsumed") || m.group.empty() || !db.applies(m, ctx)) continue;
        const double share = std::stod(m.group) / 100.0;
        if (share <= 0.0) continue;
        if (m.stat == "RagePerDamageTaken" && pool > 0.0) rage += m.value * life.selfDamagePerSecond / (share * pool);
        else if (m.stat == "RagePerLifeConsumed" && d.maxLife > 0.0) rage += m.value * life.consumedPerSecond / (share * d.maxLife);
    }
    return rage;
}

// Rehan's Berserk (Anger: owner, 2026-11-09, docs/review/anger-questions.md 8-13; Seething Silhouette: owner, 2026-11-09,
// seething-silhouette-questions.md 1-3). Rage (Max Rage 100, tlidb) climbs for each use of a Melee Attack skill while not
// Berserk (Anger: 5 for each channelled stack; Seething Silhouette's 10 a use counts channelled skills too), with "Rage
// gained" bonuses; the dummy does not hit you, so taking damage gives none. At Max Rage you are Berserk: every per-Rage
// line reads twice Max Rage the whole time, and (Anger) attacks trigger Burst on hit (no more often than its cooldown).
// Berserk drains its Rage a second (Seething Silhouette: and the Rage each Melee Attack use costs) until it runs out
// (Righteous Fury: gains 40 a second instead, and each Burst costs 4; Frenzy Furious: 3 Rage for each Burst crit, once
// per 0.03 s at most), so it lasts Max Rage / the net drain, for ever when there is none. The time blends the build-up
// (per-Rage lines at Max Rage / 2) and Berserk, by their shares; Config "always berserk" counts Berserk alone. Rage, its
// uses and their cost come from one skill, the Melee Attack gaining the most Rage a second. ASSUMED: a channelled skill's
// stacks come at its casts a second; the other skills ticked for Full DPS read their Rage from Config.
//
// Each part's Life (the Life swing) is known only after its passes, but lines reading it can change those passes' speed
// (Warrior's "0.3% Attack Speed for every 1% of Life lost"): a first round finds the Life, each part settled on its own;
// the next runs every pass with it, the Life now one swing across the cycle's two parts at the last round's lengths
// (lifeCycle), and rounds go on while those lengths move.
namespace {
struct CycleLife {
    LifeSwing building, berserk;
    bool known = false;
    double maxLife = 0.0;
    LifeLoad berserkLoad;               // the last round's Berserk load
    double buildUp = 0.0, duration = 0.0;   // the last round's part lengths (0: none, each part settles on its own)
};
} // namespace

static SkillDpsResult berserkCycle(const BuildState& build, CycleLife& life);

// "Lost Life recently" from the Life swing (owner, 2026-11-09: Ritual of Offering's self-damage keeps Warrior's "+8%
// additional damage if you have lost Life recently" up; the dummy run standing still read 187.4K, the app 185.5K with it,
// 171.8K without): on in a part of the cycle that loses Life (self-damage or Life costs), and in the other part too when
// that one lasts no longer than "recently". The Config's own setting wins.
static void lostLifeRecently(Config& cfg, const Config& own, const LifeSwing& part, const LifeSwing& other, double partSeconds) {
    constexpr const char* kFlag = "lost life recently";
    auto loses = [](const LifeSwing& l) { return l.selfDamagePerSecond + l.consumedPerSecond > 0.0; };
    constexpr double kRegainedSeconds = 8.0;   // "Regained in the last 8s": the other part's losses count within them
    cfg.flags[calc::kSwingLosesLife] = loses(part) || (loses(other) && partSeconds > 0.0 && partSeconds <= kRegainedSeconds);
    if (own.flags.contains(kFlag)) return;
    cfg.flags[kFlag] = loses(part) || (loses(other) && partSeconds > 0.0 && partSeconds <= constants::kRecentlySeconds);
}

// Low Life and Full Life from the Life swing (owner, 2026-11-09): each part of the cycle is at Low Life (under 35% of Max
// Life; any loss with "Non-Full Life state will be considered as Low Life") or Full Life (95% or more) when its Life is
// there at least half its time. ASSUMED: the switch goes by the larger share, not a blend of both states. The Config's
// own setting wins.
static void lifeStates(Config& cfg, const BuildState& build, const LifeSwing& part) {
    const EvalContext character{0, 0, &build.config, "", nullptr};
    if (!build.fullLifeSet) cfg.flags["full life"] = part.fullShare >= 0.5;
    if (!build.lowLifeSet)
        cfg.flags["low life"] = part.lowShare >= 0.5 || (part.fullShare < 0.5 && build.mods.flag("NonFullLifeIsLow", character));
}

// The Life consumed "recently" (the last 4 s) in a part of the cycle (owner, 2026-11-09): the cycle's parts are shorter
// than that, so at each moment the window reaches back through this part and the ones before it. Averaged over the part,
// `rate` (a second) for `seconds`, then the other part at `otherRate` for `otherSeconds`, over and over. A part with no
// length known (no cycle, or Berserk for ever) counts its own rate alone.
static double recentAcrossCycle(double rate, double seconds, double otherRate, double otherSeconds) {
    const double window = constants::kRecentlySeconds;
    if (seconds <= 0.0 || otherSeconds <= 0.0) return rate * window;
    constexpr int kSamples = 64;
    double sum = 0.0;
    for (int i = 0; i < kSamples; ++i) {
        double left = window;
        const double now = std::min(left, (i + 0.5) / kSamples * seconds);
        double amount = now * rate;
        left -= now;
        for (bool other = true; left > 0.0; other = !other) {
            const double take = std::min(left, other ? otherSeconds : seconds);
            amount += take * (other ? otherRate : rate);
            left -= take;
        }
        sum += amount;
    }
    return sum / kSamples;
}

// The Seething Spirit casting a combo skill has no combo of its own: each of its attacks takes the next stage of yours, as
// each of yours does (owner's clip, 2026-12-04, Rehan2 Spectral Slash: after your one attack it does the next stage). Both
// attack at their own rates, so the stages fall to whoever attacks next; the Spirit takes some of your Finishers, and they
// lose what only your hits have (Fury's Onslaught's "+X% additional damage dealt by the player"). Each one's own combo
// plan (a stage's damage and time, its Multistrike chains) is played on one shared sequence over a long fight, both from
// its start, and again with a sequence each; each one's combo damage scales by the two's ratio. ASSUMED: Multistrike
// chains are drawn evenly from their chances (a golden-ratio sequence), you attack first, and ties go to you.
namespace {
struct ComboShares {
    double you = 1.0, spirit = 1.0;
};
} // namespace
// Ancestral Hate: "For every Attack Skill used by Seething Spirit within 2s, +3% additional Hit Damage taken by you, up to 30%",
// for the share of the time the Spirit is out. ASSUMED: each of its casts is one use.
// Its casts cost your Life too (owner's recordings, 2026-11-09), at their rate over the whole fight.
TOB_NOINLINE static void spiritToll(Defences& d, const ModDB& db, const EvalContext& ctx, TagMask tags, const SkillDpsResult& spirit, double share) {
    const double casts = spirit.castsPerSecond;
    if (casts * share > 0.0)
        for (const auto& [of, amount] : {std::pair{Defences::Loss::Of::Flat, spirit.lifeCostPerCast}, {Defences::Loss::Of::Current, spirit.lifeConsumedPerCast}})
            if (amount > 0.0) d.losses.push_back({Defences::Loss::Pool::Life, of, amount, "Spirit", 0.0, 1.0 / (casts * share)});
    if (!(tags & bit(SkillTag::Attack))) return;
    for (const Mod& m : db.mods()) {
        if (m.stat != "TakenPerSpiritUse" || !db.applies(m, ctx)) continue;
        const auto bar = m.group.find('|');
        const double percent = std::min(std::stod(m.group.substr(bar + 1)), m.value * casts * std::stod(m.group.substr(0, bar)));
        scaleHitsTaken(d, 1.0 + percent / 100.0 * share);
    }
}

TOB_NOINLINE static ComboShares sharedCombo(const SkillDpsResult::ComboPlan& you, const SkillDpsResult::ComboPlan& spirit) {
    auto usable = [](const SkillDpsResult::ComboPlan& p) {
        return !p.stages.empty() && !p.order.empty() && !p.chains.empty() && !p.countMultiplier.empty();
    };
    if (!usable(you) || !usable(spirit) || you.order.size() != spirit.order.size()) return {};
    constexpr double kSeconds = 600.0, kGolden = 0.6180339887498949;
    struct Actor {
        const SkillDpsResult::ComboPlan* plan;
        double next = 0.0, draws = 0.0, dealt = 0.0;
        int chainAt = 0, chainLength = 0;
        std::size_t step = 0;   // its own sequence's place (a sequence each)
    };
    auto play = [&](bool shared) {
        std::array<Actor, 2> a{Actor{&you}, Actor{&spirit}};
        std::size_t sharedStep = 0;
        while (true) {
            Actor& x = a[1].next < a[0].next ? a[1] : a[0];
            if (x.next >= kSeconds) break;
            const SkillDpsResult::ComboPlan& p = *x.plan;
            if (x.chainAt >= x.chainLength) {
                x.draws += kGolden;
                const double draw = x.draws - std::floor(x.draws);
                x.chainLength = p.chains.size() > 1 && draw < p.chains[1].second ? p.chains[1].first : p.chains.front().first;
                x.chainAt = 0;
            }
            std::size_t& step = shared ? sharedStep : x.step;
            const SkillDpsResult::ComboStage& st = p.stages[p.order[step++ % p.order.size()]];
            const int count = std::min(x.chainAt + p.initialCount, x.chainLength - 1);
            const std::size_t at = std::min<std::size_t>(static_cast<std::size_t>(std::max(0, count)), p.countMultiplier.size() - 1);
            x.dealt += st.damage * p.countMultiplier[at] * (count >= 1 ? st.gained : 1.0);
            x.next += std::max(1e-3, st.time * (x.chainAt == 0 ? 1.0 : st.extraTime));
            ++x.chainAt;
        }
        return std::pair{a[0].dealt, a[1].dealt};
    };
    const auto [youShared, spiritShared] = play(true);
    const auto [youAlone, spiritAlone] = play(false);
    return {youAlone > 0.0 ? youShared / youAlone : 1.0, spiritAlone > 0.0 ? spiritShared / spiritAlone : 1.0};
}

// A pass's hit damage times a factor (its ailments and other parts as they are).
static void scaleHits(SkillDpsResult& r, double factor) {
    const double cut = r.hitDps * (1.0 - factor);
    r.dps -= cut;
    r.uncappedDps -= cut;
    r.hitDps *= factor;
    r.averageHit *= factor;
    for (ComponentDps& c : r.components) c.dps *= factor;
}

// Fury's Onslaught's Spirit appears only some time into each Berserk ("a fixed frame animation", owner), then casts at its
// rate: its first Rage comes 40 frames of 60 after your first use in Berserk (owner's clips, 2026-12-26: 38 to 41 in ten
// starts, at 7 and at 12 attacks a second), and that use an interval after Berserk begins. The 0.9 s into Berserk read
// before at 5.9 and 3.7 attacks a second (2026-11-09) is the same two parts. Until then Berserk drains by your uses alone.
// Berserk's length and the share of it the Spirit attacks in, from the drain with it and its own part (its casts' cost less
// the Rage they give).
namespace {
struct SpiritArrival {
    double duration, share;
};
} // namespace
constexpr double kArrivalSeconds = 40.0 / 60.0;
static double arrivalSeconds(double uses) {
    return kArrivalSeconds + (uses > 0.0 ? 1.0 / uses : 0.0);
}
static SpiritArrival spiritArrival(double maxRage, double drain, double spiritDrain, double arrival) {
    const double early = drain - spiritDrain;
    if (early > 0.0 && maxRage / early <= arrival) return {maxRage / early, 0.0};   // over before it comes
    if (drain <= 0.0) return {0.0, 1.0};                                             // never ends
    const double duration = arrival + (maxRage - std::max(0.0, early) * arrival) / drain;
    return {duration, (duration - arrival) / duration};
}

// Rage Infusion's "+40% Rage gained" counts only once Berserk has been active for 5 s (owner, 2026-12-26, tested in game).
// From 0 Rage, Berserk may run out before that, over and over; entered and left alone for those 5 s (without the natural
// drain, Rage does not fall while you stand still), the same build may hold it for ever. The app's DPS is then of the
// Berserk held; the Dummy's Cold Start plays the one from 0 Rage.
namespace {
struct LateRage {
    double from = 0.0;    // s into Berserk; 0: no such line
    double mult = 1.0;    // "Rage gained" from then
};
struct BerserkLength {
    double duration = 0.0;    // 0: never ends
    double spiritShare = 1.0, armedShare = 1.0;
    double lateShare = 0.0;   // the share of it past LateRage::from
};
struct BerserkDrain {
    double net = 0.0;         // a second, before LateRage counts, the Spirit out
    double spirit = 0.0;      // the Spirit's part of it (its casts' cost less the Rage they give)
    double lateGain = 0.0;    // what LateRage adds
    double lateCost = 0.0;    // your uses once no longer Disarmed
    double arrival = 0.0;     // when the Spirit comes (s)
};
} // namespace

static LateRage lateRage(const ModDB& db, const EvalContext& ctx) {
    LateRage late;
    double increased = db.sum(ModType::Increased, {"RageGained"}, ctx);
    for (const Mod& m : db.mods())
        if (m.stat == "BerserkRageGained" && db.applies(m, ctx)) {
            increased += m.value;
            late.from = std::stod(m.group);
        }
    late.mult = (1.0 + increased / 100.0) * db.more({"RageGained"}, ctx);
    return late;
}

// Berserk's length from Max Rage on entering it, stretch by stretch: until the Spirit comes, until LateRage counts, and on.
static BerserkLength lateBerserk(double maxRage, const BerserkDrain& d, double from, bool disarmed) {
    const std::array<std::pair<double, double>, 3> stretches{{{std::min(d.arrival, from), d.net - d.spirit},
                                                              {from, d.net},
                                                              {std::numeric_limits<double>::infinity(), d.net - d.lateGain + d.lateCost}}};
    double at = 0.0, rage = maxRage;
    for (const auto& [until, drain] : stretches) {
        if (drain > 0.0 && rage / drain <= until - at) {
            at += rage / drain;
            const double past = std::max(0.0, at - from) / at;
            return {at, std::max(0.0, at - d.arrival) / at, disarmed ? past : 1.0, past};
        }
        rage = std::min(maxRage, rage - drain * (until - at));
        at = until;
    }
    return {0.0, 1.0, 1.0, 1.0};
}

// The cycle from 0 Rage for the Dummy's Cold Start, when Berserk itself is held for ever.
static std::shared_ptr<const BerserkParts> coldBerserk(const BerserkParts& held, const BerserkLength& length, double buildUp,
                                                       double sharedCombo) {
    auto cold = std::make_shared<BerserkParts>(held);
    cold->fromTown = true;
    cold->buildUpSeconds = buildUp;
    cold->berserkSeconds = length.duration;
    cold->spiritShare = held.spirit ? length.spiritShare : 0.0;
    cold->uptime = length.duration > 0.0 ? length.duration / (length.duration + buildUp) : 1.0;
    if (held.spirit && sharedCombo > 0.0 && length.spiritShare < 1.0) {   // you are alone in your combo until the Spirit comes
        SkillDpsResult you = *held.berserk;
        scaleHits(you, (1.0 - length.spiritShare * (1.0 - sharedCombo)) / sharedCombo);
        cold->berserk = std::make_shared<const SkillDpsResult>(std::move(you));
    }
    return cold;
}

// Command moves through the fight, and with Dark Gate's bursts so does Overload, from the same casts (owner, 2026-11-10):
// the troops' damage is the fight's average of the build at each frame's Command and Overload together, not the build
// at their averages (a speed step, the Machinist's +1% for every 2 Command, can lift Overload's attacks a whole 1/15 s
// tick from 50 Command: Moto1_Test's three runs 862K, 810K and 761K). The build is calculated at each whole Command the
// fight reaches and just below the next (Command lines step at whole values), straight lines between.
TOB_NOINLINE static SkillDpsResult commandTimeline(const BuildState& build, SkillDpsResult r) {
    constexpr double kSeconds = 300.0, kSkip = 30.0;   // a settled fight, past the hit-dependent gains' climb
    if (r.dps <= 0.0) return r;
    constexpr const char* kDarkGateUp = "dark gate buff up";   // CalcContext::darkGateBuff
    auto scaled = [&r](double k, std::string note) {
        r.breakdown.add("Troops", std::move(note));
        r.dps *= k;
        r.uncappedDps *= k;
        r.hitDps *= k;
        return r;
    };
    if (!build.command || !r.command) {
        if (!r.darkGateBuff) return r;
        // Command held (Config): the buff's time up and down apart.
        const double up = std::min(1.0, r.darkGateBuff->seconds / r.darkGateBuff->casts.front());
        auto held = [&](double value) {
            BuildState s = build;
            s.config.vars[kDarkGateUp] = value;
            return mainSkillDpsOnce(s).dps;
        };
        const double k = (up * held(1.0) + (1.0 - up) * held(0.0)) / r.dps;
        return scaled(k, std::format("Dark Gate's support buff up and down apart: x{:.4f} on the build at its average", k));
    }
    const std::vector<dummy::SettledFrame> frames = dummy::settledCommandOverload(r, kSeconds);
    const auto from = static_cast<std::size_t>(kSkip * constants::kFramesPerSecond);
    if (frames.size() <= from) return r;
    const bool overloadMoves = r.overload.has_value(), darkGateMoves = r.darkGateBuff.has_value();
    std::map<std::tuple<int, int, double>, double> at;
    auto dpsAt = [&](const dummy::SettledFrame& frame, double command) {
        const auto key = std::tuple{frame.overload, frame.darkGate, command};
        if (const auto it = at.find(key); it != at.end()) return it->second;
        BuildState s = build;
        s.config.vars["command"] = command;
        if (overloadMoves) s.config.vars["overload up"] = frame.overload;
        if (darkGateMoves) s.config.vars[kDarkGateUp] = frame.darkGate;
        return at[key] = mainSkillDpsOnce(s).dps;
    };
    constexpr double kBelow = 1e-3;
    double sum = 0.0;
    for (std::size_t f = from; f < frames.size(); ++f) {
        const double whole = std::floor(frames[f].command + 1e-9);
        const double low = dpsAt(frames[f], whole), high = dpsAt(frames[f], whole + 1.0 - kBelow);
        sum += low + (high - low) * std::clamp((frames[f].command - whole) / (1.0 - kBelow), 0.0, 1.0);
    }
    const double average = sum / static_cast<double>(frames.size() - from);
    const double k = average / r.dps;
    return scaled(k, std::format("Command and Overload through the fight: x{:.4f} on the build at their averages "
                                 "({} calculations)", k, at.size()));
}

static SkillDpsResult mainSkillDpsCycled(const BuildState& build);

// The main skill not cast by hand, a Mobility skill that is (LoadContext::handMobilitySkill; owner, 2026-12-04): you cast
// the Mobility skill all the time, at its own rate, and its casts trigger the main skill ("Triggers the Main Shadow Strike
// Skill 2 time(s) when casting an Attack Mobility Skill": CalcContext::triggeredMainCasts); both skills' DPS. ASSUMED: each
// jump is one cast at the skill's own attack rate (with the Mobility falloff and Wrathful Vault's whole frames, Speed.cpp); the Mobility skill is worked out as a Full DPS part is (Berserk's cycle
// is the main skill's only).
static SkillDpsResult handMobilityDps(const BuildState& build) {
    const SkillDpsResult jumps = calculateMainSkillDps(*build.handMobility);
    BuildState main = build;
    main.handMobility.reset();
    main.config.vars["mobility casts per second"] = jumps.castsPerSecond;
    main.config.flags["used mobility skill recently"] = true;
    main.config.vars.try_emplace("mobility skills cast recently", jumps.castsPerSecond * constants::kRecentlySeconds);
    SkillDpsResult r = mainSkillDpsCycled(main);
    r.handMobilityDps = jumps.dps;
    r.dps += jumps.dps;
    r.uncappedDps += jumps.dps;
    r.breakdown.add("DPS", std::format("{} cast by hand all the time: {:.3g} casts a second, {:.4g} DPS (added)", build.mobility->name,
                                       jumps.castsPerSecond, jumps.dps));
    return r;
}

SkillDpsResult calculateMainSkillDps(const BuildState& build) {
    SkillDpsResult r = build.handMobility ? handMobilityDps(build) : mainSkillDpsCycled(build);
    calc::finishTraitStats(r);
    if (build.main.wrongWeapon) {
        r.wrongWeapon = true;
        r.breakdown.add("Speed", std::format("Your weapon cannot use {}: only triggers cast it", build.main.name));
    }
    if (const MainSkill& s = build.main; s.burstTriggerAt > 0.0)   // Solid River
        r.breakdown.add("Spell Burst", s.triggerCanBurst
            ? std::format("Full Spell Burst triggers the main skill: Charge Speed {:.4g}% of the base, {:.4g}% needed", s.burstTriggerSpeed, s.burstTriggerAt)
            : std::format("Full Spell Burst does not trigger the main skill: Charge Speed {:.4g}% of the base, {:.4g}% needed", s.burstTriggerSpeed, s.burstTriggerAt));
    return r;
}

// Whether a line reads your Life: how much is lost, or Low or Full Life.
static bool readsLifeState(const ModDB& db) {
    auto var = [](const std::string& v) { return v == "missing life" || v == "life lost" || v == kLowLifeEntries; };
    auto flag = [](const std::string& f) { return f == "low life" || f == "full life" || f == "lost life recently"; };
    return std::ranges::any_of(db.mods(), [&](const Mod& m) {
        return (m.per && var(m.per->var)) || std::ranges::any_of(m.conditions, [&](const Condition& c) { return var(c.var) || flag(c.flag); });
    });
}

// Without a Berserk cycle (every build, owner 2026-12-26: Recklessness' cost feeds its own damage for Life lost): the Life swings under
// every loss and restore of Life the finished defences hold (your costs, your lines, Regain, Regeneration), then the calculation runs
// again with what that leaves, until the average Life settles (it can change how often you lose Life). "Life consumed recently" stays the costs' own
// (Context.cpp skillCosts; owner, 2026-11-01). Restoration Skills are cast in it (LifeSwing.cpp). ASSUMED:
// a skill ticked for Full DPS swings under its own costs alone. `swung`: the build as last run.
static SkillDpsResult withLifeSwing(const BuildState& build, BuildState& swung) {
    SkillDpsResult r = mainSkillDpsOnce(build);
    if (!readsLifeState(build.mods)) return r;
    const EvalContext character{0, 0, &build.config, "", nullptr};
    constexpr int kRounds = 4;
    double last = -1.0;
    for (int round = 0; round < kRounds; ++round) {
        calc::restorationEvents(r, build);
        LifeLoad load;
        load.rates = &r.defences;
        load.regains = !(build.main.tags & bit(SkillTag::Minion)) || build.mods.flag("PassiveLifeRegain", character);
        lowLifeWindow(load, build.mods, character);
        const LifeSwing life = lifeSwing(r.defences, load);
        // By what is missing: Life that nothing restores ends at the bottom, with nothing left to take.
        const bool loses = life.consumedPerSecond + life.selfDamagePerSecond > 0.0 || life.missingPercent > r.defences.sealedLifePercent + 0.01;
        if (round == 0 && !loses) return r;
        if (std::abs(life.missingPercent - last) < 0.5) break;
        last = life.missingPercent;
        swung = build;
        for (const char* var : {"missing life", "life lost"})
            if (!build.config.var(var)) swung.config.vars[var] = life.missingPercent;
        swung.config.vars[kLowLifeEntries] = build.config.varOr(kLowLifeEntries, life.enteredShare);
        swung.config.flags[calc::kSwingLosesLife] = loses;
        if (!build.config.flags.contains("lost life recently")) swung.config.flags["lost life recently"] = loses;
        lifeStates(swung.config, build, life);
        r = mainSkillDpsOnce(swung);
        if (load.lowWindow > 0.0 && life.enteredShare > 0.0)
            r.breakdown.add("Buffs", std::format("Entering Low Life: within its {:g} s {:.0f}% of the time", load.lowWindow, life.enteredShare * 100.0));
    }
    return r;
}

static SkillDpsResult mainSkillDpsCycled(const BuildState& build) {
    if (!build.berserkCycle) {
        BuildState swung = build;
        const SkillDpsResult r = withLifeSwing(build, swung);
        return commandTimeline(swung, r);
    }
    CycleLife life;
    SkillDpsResult r = berserkCycle(build, life);
    if (!life.known) return r;   // no line reads the Life swing
    constexpr int kRounds = 4;
    for (int round = 1; round < kRounds; ++round) {
        const double buildUp = life.buildUp, duration = life.duration;
        r = berserkCycle(build, life);
        auto moved = [](double was, double now) { return std::abs(now - was) > 0.01 * std::max(was, now); };
        if (round > 1 && !moved(buildUp, life.buildUp) && !moved(duration, life.duration)) break;
    }
    return r;
}

// Furious Roar (Rehan's Memory Revival): "Attacks trigger Burst once on Critical Strike while Berserk is active. Cooldown:
// 0.3s", besides the Bursts on hit: the Bursts it adds a second. After each its cooldown (shortened as Burst's) runs and the
// next crit comes; a hit that crits can trigger both (owner, 2026-12-10). ASSUMED: every hit rolls its own crit.
static double critBursts(double hits, double critChance, double cooldown) {
    const double crits = hits * std::clamp(critChance, 0.0, 1.0);
    if (cooldown <= 0.0 || crits <= 0.0) return 0.0;
    return 1.0 / (std::max(cooldown, 1.0 / hits) + 1.0 / crits - 1.0 / hits);
}

// The skill whose hits trigger Burst while Berserk: the Attack you use with the most hits a second, the main skill or one ticked
// for Full DPS (owner, 2026-11-09). Shadows add none (Burst's cooldown, owner, 2026-12-31): ASSUMED they strike with you, so theirs
// land while the Burst your own hit set off is on cooldown; for a Burst on crit any of them can be the one. With Hero's Resourcefulness a Spell that hits too. Its hits a second, crit chance and name.
static std::tuple<double, double, std::string> burstTrigger(const BuildState& build, const SkillDpsResult& inBerserk,
                                                            const std::vector<SkillDpsResult>& others) {
    const bool anyHit = build.mods.flag("BurstOnAnyHit", EvalContext{0, 0, &build.config, "", nullptr});
    std::tuple<double, double, std::string> best{0.0, 0.0, ""};
    auto consider = [&](const BuildState& s, const SkillDpsResult& r) {
        if (!(s.main.tags & bit(SkillTag::Attack)) && !(anyHit && (s.main.tags & bit(SkillTag::Spell)) && r.averageHit > 0.0)) return;
        const double h = r.castsPerSecond * std::max(1.0, r.hitsPerCast * r.ownHitShare);
        if (h > std::get<0>(best)) best = {h, 1.0 - std::pow(1.0 - std::clamp(r.critChance, 0.0, 1.0), 1.0 + r.shadowCount), s.main.name};
    };
    consider(build, inBerserk);
    for (std::size_t i = 0; i < build.burstTriggers.size(); ++i) consider(*build.burstTriggers[i], others[i]);
    return best;
}

// Auto-burst: once its cooldown is short enough, Burst's own hit triggers the next Burst, so one Attack keeps it going at its cooldown's
// rate. ASSUMED (owner, 2026-12-31, from a player's "around 15 bursts a second"; untested, docs/mechanics/needs-dummy-testing.md): from a
// cooldown of two frames on, once it is on whole frames (CalcContext::angerBurst). Slower, its hit does not trigger the next one (owner, 2026-11-09). A Melee Attack that only starts Berserk
// sets it off as well. Burst Blast is a Spell: only where any hit triggers it. The Bursts on crit still come from your own hits.
static bool burstSustains(const BuildState& build, double cooldown, double hits) {
    constexpr double kSustainSeconds = 2.0 / constants::kFramesPerSecond;
    const bool triggers = (build.burst->main.tags & bit(SkillTag::Attack)) ||
                          build.mods.flag("BurstOnAnyHit", EvalContext{0, 0, &build.config, "", nullptr});
    return triggers && cooldown > 0.0 && cooldown <= kSustainSeconds + 1e-9 && (hits > 0.0 || !build.berserkStarters.empty());
}

// Burst Blast "can activate Spell Burst". ASSUMED: a main skill that bursts spends the charges first, so then it never does (the
// caller asks only when the main skill does not).
static void blastBursts(BuildState& burst) {
    if (!burst.main.is("Burst Blast")) return;
    Mod can;
    can.stat = "CanActivateSpellBurst";
    can.type = ModType::Flag;
    can.value = 1.0;
    can.source = "Burst Blast";
    burst.mods.add(std::move(can));
}

// Burst's rows in the Sheet's Berserk group (owner, Anger ruling 13).
static void burstRows(SkillDpsResult& r, const BuildState& build, double bursts, double hits, double onCrit, const std::string& trigger) {
    const ModDB& db = build.mods;
    const EvalContext character{0, 0, &build.config, "", nullptr};
    auto row = [&](const std::string& name, const std::string& value, std::vector<SheetSource> sources = {}) {
        r.sheet.push_back({"Berserk", name, value, std::move(sources)});
    };
    const double frames = std::round(r.burstCooldown * constants::kFramesPerSecond), raw = r.burstRawCooldown * constants::kFramesPerSecond;
    row("Burst cooldown", std::format("{:.3f} s", r.burstCooldown),
        {{"Base", std::format("{:g} s", db.sum(ModType::Base, {"BurstCooldown"}, character))},
         {"Raw interval", std::format("{:.3f} s = {:.2f} frames", r.burstRawCooldown, raw)},
         {"Rounded up to whole frames", std::format("{:g} frames of 1/{} s", frames, constants::kFramesPerSecond)}});
    if (frames > 1.0)
        r.sheet.back().sources.push_back({"Next breakpoint", std::format("{:.1f}% more Cooldown Recovery Speed: {:g} frames",
                                                                          std::max(0.0, raw / (frames - 1.0) - 1.0) * 100.0, frames - 1.0)});
    row("Bursts per second", std::format("{:.3f}", bursts),
        {{r.burstSelfTriggers ? "Fast enough to trigger itself: a cooldown of two frames (0.067 s) or less"
                              : "The cooldown, or the hits a second of the Attack that triggers it if fewer", ""},
         {trigger.empty() ? std::string("No Attack in use") : trigger + "'s hits a second", std::format("{:.3f}", hits)},
         {"On Critical Strike (Furious Roar)", onCrit > 0.0 ? std::format("{:.3f}", onCrit) : std::string("none")}});
    if (onCrit <= 0.0) r.sheet.back().sources.pop_back();
    // Its radius: 3 m (tlidb hover) x Burst Area (additional) and Skill Area, by the square root (owner, 2026-12-30).
    {
        constexpr double kBurstRadius = 3.0;
        Config burstCfg = build.config;
        burstCfg.flags["burst skill"] = true;
        const EvalContext bctx{bit(SkillTag::Attack) | bit(SkillTag::Melee) | bit(SkillTag::Area), 0, &burstCfg, "Burst", nullptr};
        const double scale = calc::radiusForArea(1.0, (1.0 + db.sum(ModType::Increased, {"SkillArea", "BurstArea"}, bctx) / 100.0) * db.more({"SkillArea", "BurstArea"}, bctx));
        const double radius = kBurstRadius * scale;
        r.areas.push_back({"Burst", kBurstRadius, radius, AreaCircle::Kind::Damage, true});
        row("Burst radius", std::format("{:.2f} m", radius),
            {{"Base", std::format("{:g} m", kBurstRadius)}, {"Skill Area and Burst Area", std::format("x{:.3f}", scale)}});
    }
}

// The trait's rows on the results panel, with why when Berserk never starts.
static void berserkTraits(SkillDpsResult& r, double gained, bool anyUse, const SkillDpsResult* spirit) {
    const double uptime = r.berserkUptime;
    calc::traitStat(r, "Berserk uptime", calc::traitPercent(uptime));
    if (uptime <= 0.0 && !anyUse)
        calc::traitStat(r, "Berserk never starts", "No Melee Attack",
                        {{"Only Melee Attacks build Rage", ""},
                         {"Tick one for Full DPS on the Skills tab, or turn on \"Always in Berserk\" in the Config tab", ""}});
    calc::traitStat(r, "Berserk duration", r.berserkDuration <= 0.0 ? std::string("Always Up") : calc::traitSeconds(r.berserkDuration));
    calc::traitStat(r, "Max Rage", std::format("{:g}", r.maxRage), {{"Built up in", gained > 0.0 ? calc::traitSeconds(r.rageBuildUp) : std::string("never")}});
    if (r.burst) {
        calc::traitStat(r, "Bursts a second while Berserk", std::format("{:.3g}", r.burstsPerSecond),
                        r.burstSelfTriggers ? std::vector<SheetSource>{{"Fast enough to trigger itself: a cooldown of two frames (0.067 s) or less", ""}} : std::vector<SheetSource>{});
        calc::traitStat(r, "Burst cooldown", std::format("{:.3f} s", r.burstCooldown));
    }
    if (spirit) calc::traitStat(r, "Seething Spirit casts a second", std::format("{:.3g}", spirit->castsPerSecond), {{"While Berserk", ""}});
}

// The Sheet's Missing Life of each part, for a build whose Life swings.
static void missingLifeRows(SkillDpsResult& r, const LifeSwing& buildingLife, const LifeSwing& berserkLife) {
    auto row = [&](const std::string& name, const std::string& value, std::vector<SheetSource> sources) {
        r.sheet.push_back({"Berserk", name, value, std::move(sources)});
    };
    row("Missing Life (build-up)", SheetRows::pct(buildingLife.missingPercent),
        {{"Average, as Life costs take it and Regain gives it back", ""},
         {"Life consumed a second", std::format("{:.4g}", buildingLife.consumedPerSecond)}});
    row("Missing Life (Berserk)", SheetRows::pct(berserkLife.missingPercent),
        {{"Average, as self-damage and Life costs take it and Regain gives it back", ""},
         {"Self-damage a second", std::format("{:.4g}", berserkLife.selfDamagePerSecond)},
         {"Life consumed a second", std::format("{:.4g}", berserkLife.consumedPerSecond)}});
}

static SkillDpsResult berserkCycle(const BuildState& build, CycleLife& life) {
    constexpr double kMaxRage = 100.0;
    const ModDB& db = build.mods;
    const EvalContext character{0, 0, &build.config, "", nullptr};
    const double maxRage = kMaxRage + db.sum(ModType::Base, {"MaxRage"}, character);
    double berserkAuraUses = 0.0;   // set below: uses a second that roll for Cruelty's stacks while Berserk
    auto withRage = [&](const BuildState& from, double rage, bool berserk) {
        BuildState s = from;
        s.config.vars["rage"] = rage;
        s.config.flags["berserk"] = berserk;
        if (berserk && berserkAuraUses > 0.0) s.config.vars["aura stack uses"] = berserkAuraUses;
        if (life.known) {   // the first round's Life for this part (the Config's own values win)
            const LifeSwing& part = berserk ? life.berserk : life.building;
            for (const char* var : {"missing life", "life lost"})
                if (!build.config.var(var)) s.config.vars[var] = part.missingPercent;
            s.config.vars[kLowLifeEntries] = build.config.varOr(kLowLifeEntries, part.enteredShare);
            const LifeSwing& other = berserk ? life.building : life.berserk;
            const double seconds = berserk ? life.duration : life.buildUp, otherSeconds = berserk ? life.buildUp : life.duration;
            if (!build.config.var("life consumed recently") && life.maxLife > 0.0)
                s.config.vars["life consumed recently"] =
                    recentAcrossCycle(part.consumedPerSecond, seconds, other.consumedPerSecond, otherSeconds) / life.maxLife * 100.0;
            lostLifeRecently(s.config, build.config, part, other, seconds);
            lifeStates(s.config, build, part);
        }
        return s;
    };
    SkillDpsResult inBerserk = mainSkillDpsOnce(withRage(build, 2.0 * maxRage, true));
    std::vector<SkillDpsResult> othersBerserk;
    for (const auto& other : build.burstTriggers) othersBerserk.push_back(mainSkillDpsOnce(withRage(*other, 2.0 * maxRage, true)));
    // Seething Silhouette's Spirit casts your skill while Berserk (owner, 2026-11-09, rulings 4-8). With Ritual of Offering
    // you are Disarmed then: Berserk's DPS is the Spirit's alone, and you use no skill that costs Rage.
    const bool disarmed = build.seethingSpirit && build.seethingSpirit->config.flag("disarmed");
    std::optional<SkillDpsResult> spirit;
    if (build.seethingSpirit) spirit = mainSkillDpsOnce(withRage(*build.seethingSpirit, 2.0 * maxRage, true));
    // Cruelty's stacks are yours (CalcContext::auraBuffStacks): while Berserk your uses and the Spirit's casts both roll
    // for them. ASSUMED: the Spirit's hits count as yours for it.
    if (spirit && std::ranges::any_of(db.mods(), [](const Mod& m) { return m.stat == "AuraBuffGain"; })) {
        berserkAuraUses = (disarmed ? 0.0 : inBerserk.castsPerSecond) + spirit->castsPerSecond;
        inBerserk = mainSkillDpsOnce(withRage(build, 2.0 * maxRage, true));
        spirit = mainSkillDpsOnce(withRage(*build.seethingSpirit, 2.0 * maxRage, true));
    }
    SkillDpsResult playerBerserk = inBerserk;

    // Rage comes from the Melee Attack that gains the most a second, the main skill or one ticked for Full DPS (owner,
    // 2026-11-09: you use one skill at a time, so uses are never summed); its uses while Berserk are the ones that cost.
    const SkillDpsResult building = mainSkillDpsOnce(withRage(build, maxRage / 2.0, false));
    const double rangedRage = db.sum(ModType::Base, {"RagePerRangedUse"}, character);
    bool ranged = rangedRage > 0.0 && (build.main.tags & bit(SkillTag::Ranged));   // the skill the Rage comes from
    const bool anyUse = db.flag("RageOnAnyUse", character);
    auto rageFrom = [&](const BuildState& s, const SkillDpsResult& res) {
        // Starfall Wasteland: "Generates 15 Rage when using a Ranged Skill".
        if (rangedRage > 0.0 && (s.main.tags & bit(SkillTag::Ranged))) return rangedRage * res.castsPerSecond * res.usedShare;
        // Hero's Resourcefulness: any skill's use. ASSUMED: the ones you cast, not those a Medium triggers.
        if (anyUse && !(s.main.tags & bit(SkillTag::Attack)) && !(s.main.tags & bit(SkillTag::Channeled)))
            return db.sum(ModType::Base, {"RagePerMeleeUse"}, character) * res.castsPerSecond * res.usedShare;
        if (!anyUse && (!(s.main.tags & bit(SkillTag::Melee)) || !(s.main.tags & bit(SkillTag::Attack)))) return 0.0;
        double perUse = db.sum(ModType::Base, {"RagePerMeleeUse"}, character);
        if (s.main.tags & bit(SkillTag::Channeled))
            if (const double stack = db.sum(ModType::Base, {"RagePerChannelStack"}, character); stack > 0.0) perUse = stack;
        return perUse * res.castsPerSecond;
    };
    double perSecond = rageFrom(build, building);
    std::string rageSkill = perSecond > 0.0 ? build.main.name : std::string();
    double berserkUses = perSecond > 0.0 ? inBerserk.castsPerSecond : 0.0;
    for (std::size_t i = 0; i < build.burstTriggers.size(); ++i) {
        const BuildState s = withRage(*build.burstTriggers[i], maxRage / 2.0, false);
        if (const double v = rageFrom(s, mainSkillDpsOnce(s)); v > perSecond) {
            perSecond = v;
            rageSkill = s.main.name;
            ranged = rangedRage > 0.0 && (s.main.tags & bit(SkillTag::Ranged));
            berserkUses = othersBerserk[i].castsPerSecond;
        }
    }
    const double armedUses = berserkUses;
    if (disarmed) berserkUses = 0.0;
    // "Rage gained" bonuses, with the Sheet's Max Life for Split Form's "for every 40 Max Life" (owner, ruling 11).
    Config lifeCfg = build.config;
    if (!lifeCfg.var("max life")) lifeCfg.vars["max life"] = inBerserk.defences.maxLife;
    const EvalContext lifeCtx{0, 0, &lifeCfg, "", nullptr};
    const double rageMult = (1.0 + db.sum(ModType::Increased, {"RageGained"}, lifeCtx) / 100.0) * db.more({"RageGained"}, lifeCtx);
    const bool swinging = swingsLife(db);
    calc::restorationEvents(inBerserk, build);   // the swing casts them
    const Defences& defences = inBerserk.defences;
    LifeSwing buildingLife, berserkLife;
    double buildUpLifeRage = 0.0;
    const bool cycles = life.known && life.buildUp > 0.0 && life.duration > 0.0;
    const LifeLoad buildingLoad = berserkLifeLoad(build, building, character, building.castsPerSecond, true);
    if (swinging) {
        buildingLife = cycles ? lifeCycle(defences, buildingLoad, life.buildUp, life.berserkLoad, life.duration).first
                              : lifeSwing(defences, buildingLoad);
        buildUpLifeRage = lifeRage(build, defences, buildingLife, character);
    }
    double gained = (perSecond + buildUpLifeRage) * rageMult;
    double buildUp = gained > 0.0 ? maxRage / gained : 0.0;

    // Burst (Anger): triggered by the Attack you use with the most hits a second, the main skill or one ticked for Full DPS
    // (owner, 2026-11-09), while Berserk.
    double hits = 0.0, bursts = 0.0, onCrit = 0.0, triggerCrit = 0.0;
    bool sustained = false;
    std::string trigger;
    std::optional<SkillDpsResult> burst;
    if (build.burst) {
        std::tie(hits, triggerCrit, trigger) = burstTrigger(build, inBerserk, othersBerserk);
        sustained = burstSustains(build, inBerserk.burstCooldown, hits);
        bursts = sustained ? 1.0 / inBerserk.burstCooldown : inBerserk.burstCooldown > 0.0 ? std::min(hits, 1.0 / inBerserk.burstCooldown) : hits;
        onCrit = critBursts(hits, triggerCrit, inBerserk.burstCritCooldown);
        bursts += onCrit;
        BuildState burstState = withRage(*build.burst, 2.0 * maxRage, true);
        burstState.config.vars["triggered casts per second"] = bursts;
        if (inBerserk.spellBurstsPerSecond <= 0.0) blastBursts(burstState);
        burst = calculateMainOnly(burstState);
    }

    // Berserk's net drain a second.
    Config berserkCfg = build.config;
    berserkCfg.flags["berserk"] = true;
    berserkCfg.vars["rage"] = 2.0 * maxRage;
    const EvalContext berserkCtx{build.main.tags, 0, &berserkCfg, build.main.name, nullptr};
    double drain = db.flag("BerserkNoDrain", berserkCtx) ? 0.0 : db.sum(ModType::Base, {"BerserkDrain"}, berserkCtx);
    if (const double gain = db.sum(ModType::Base, {"BerserkRageGain"}, berserkCtx); gain > 0.0)
        drain = db.sum(ModType::Base, {"BurstRageCost"}, berserkCtx) * bursts - gain;
    // Starfall Wasteland's Rage has no "when not in the Berserk state", so your Ranged uses go on giving it then; only Melee
    // Attack skills cost Rage while Berserk. ASSUMED: the Seething Spirit's own uses give none.
    const double useCost = ranged ? 0.0 : db.sum(ModType::Base, {"BerserkRagePerUse"}, berserkCtx) * db.more({"BerserkRagePerUse"}, berserkCtx);
    if (ranged) drain -= rangedRage * rageMult * berserkUses;
    drain += useCost * berserkUses;
    if (burst)
        for (const Mod& m : db.mods())
            if (m.stat == "BurstCritRage" && db.applies(m, berserkCtx)) {
                const double interval = m.group.empty() ? 0.0 : std::stod(m.group);
                const double crits = bursts * std::min(1.0, burst->critChance);
                drain -= m.value * (interval > 0.0 ? std::min(crits, 1.0 / interval) : crits);
            }
    // Growing Anger (owner, 2026-11-09, ruling 10): Rage for each Spirit cast, twice on a Double Damage one, once per
    // interval at most. ASSUMED: "Rage gained" bonuses scale it, as they do the build-up's.
    double spiritRage = 0.0;
    if (spirit) {
        const BuildState& sp = *build.seethingSpirit;
        Config spiritCfg = sp.config;
        spiritCfg.vars["rage"] = 2.0 * maxRage;
        const EvalContext spiritCtx{sp.main.tags, 0, &spiritCfg, sp.main.name, nullptr};
        const double doubled = std::clamp(sp.mods.sum(ModType::Base, {"DoubleDamageChance"}, spiritCtx) / 100.0, 0.0, 1.0);
        for (const Mod& m : db.mods())
            if (m.stat == "SpiritCastRage" && db.applies(m, berserkCtx)) {
                const double interval = m.group.empty() ? 0.0 : std::stod(m.group);
                const double casts = interval > 0.0 ? std::min(spirit->castsPerSecond, 1.0 / interval) : spirit->castsPerSecond;
                spiritRage += m.value * (1.0 + doubled) * casts;
            }
        spiritRage *= rageMult;
        drain -= spiritRage;
        // Its casts cost Rage as your uses do, Disarmed or not (owner's recordings, 2026-11-09, the Rage globe: with Fury's
        // Onslaught Berserk lasted ~2.2 s, 5 for each of your 5.8 uses and its 4.0 casts a second, less Hysteria's; with
        // Ritual of Offering, Disarmed, 10 at each of its casts besides the natural 10 a second, 1.9-2.0 s).
        drain += useCost * spirit->castsPerSecond;
    }
    // ASSUMED: while Disarmed you use no skill and land no hit (no Life costs of your own), for the whole of Berserk even
    // when Rage Infusion arms you after 5 s. The Spirit's hits give you Regain (owner, 2026-11-09).
    double hysteriaRage = 0.0;
    if (swinging) {
        LifeLoad load = berserkLifeLoad(build, inBerserk, berserkCtx, disarmed ? 0.0 : berserkUses, !disarmed || spirit.has_value());
        if (spirit) {   // its casts cost your Life (owner's recordings, 2026-11-09)
            load.spiritCasts = spirit->castsPerSecond;
            load.spiritPerCastFlat = spirit->lifeCostPerCast;
            load.spiritPerCastShare = spirit->lifeConsumedPerCast;
            // Fury's Onslaught's Spirit arrives a while in (spiritArrival): its Life costs from then (owner, 2026-12-04).
            if (!disarmed && db.sum(ModType::Base, {"SeethingSpiritDuration"}, berserkCtx) > 0.0) load.spiritDelay = arrivalSeconds(berserkUses);
            numbedRestore(load, db, berserkCtx, *spirit,
                          (disarmed ? 0.0 : berserkUses * std::max(1.0, inBerserk.hitsPerCast)) +
                              spirit->castsPerSecond * std::max(1.0, spirit->hitsPerCast));
        }
        berserkLife = cycles ? lifeCycle(defences, buildingLoad, life.buildUp, load, life.duration).second : lifeSwing(defences, load);
        life.building = buildingLife;
        life.berserk = berserkLife;
        life.known = true;
        life.maxLife = defences.maxLife;
        life.berserkLoad = load;
        hysteriaRage = lifeRage(build, defences, berserkLife, berserkCtx) * rageMult;
    }
    drain -= hysteriaRage;
    const bool always = build.config.flag("always berserk");
    double duration = drain > 0.0 ? maxRage / drain : 0.0;   // 0: never ends
    double spiritShare = 1.0;   // the share of Berserk the Spirit attacks in
    if (spirit && !disarmed && drain > 0.0 && db.sum(ModType::Base, {"SeethingSpiritDuration"}, berserkCtx) > 0.0) {
        const SpiritArrival a = spiritArrival(maxRage, drain, useCost * spirit->castsPerSecond - spiritRage, arrivalSeconds(berserkUses));
        duration = a.duration;
        spiritShare = a.share;
    }
    // Rage Infusion with Ritual of Offering (owner, ruling 13): Disarmed for Berserk's first seconds only; then you attack
    // too, and your uses cost Rage. The share of Berserk you attack in scales your own Berserk DPS.
    double armedShare = disarmed ? 0.0 : 1.0;
    const double disarmedFor = disarmed ? db.sum(ModType::Base, {"DisarmedFor"}, berserkCtx) : 0.0;
    double armedDrain = drain;
    if (disarmedFor > 0.0 && !(drain > 0.0 && maxRage / drain <= disarmedFor)) {
        armedDrain = drain + useCost * armedUses;
        const double left = maxRage - disarmedFor * drain;
        if (armedDrain > 0.0) {
            duration = disarmedFor + left / armedDrain;
            armedShare = (duration - disarmedFor) / duration;
        } else {
            duration = 0.0;
            armedShare = 1.0;   // armed for ever after the first seconds
        }
        berserkUses = armedUses * armedShare;
    }
    // Rage Infusion's Rage gained, from 5 s in. ASSUMED: you enter Berserk with time to spare when that is what holds it.
    std::optional<BerserkLength> fromTown;
    if (const LateRage late = lateRage(db, lifeCtx); late.from > 0.0) {
        const double scaled = (ranged ? rangedRage * berserkUses : 0.0) + (spiritRage + hysteriaRage) / rageMult;
        const bool arrives = spirit && !disarmed && db.sum(ModType::Base, {"SeethingSpiritDuration"}, berserkCtx) > 0.0;
        const BerserkDrain d{drain, spirit ? useCost * spirit->castsPerSecond - spiritRage : 0.0, scaled * (late.mult - rageMult),
                             disarmed ? useCost * armedUses : 0.0, arrives ? arrivalSeconds(berserkUses) : 0.0};
        BerserkLength length = lateBerserk(maxRage, d, late.from, disarmed);
        const bool natural = !db.flag("BerserkNoDrain", berserkCtx) && db.sum(ModType::Base, {"BerserkDrain"}, berserkCtx) > 0.0;
        if (!disarmed && !natural && d.net - d.lateGain <= 0.0) {
            fromTown = length;
            length = {0.0, 1.0, 1.0, 1.0};
        }
        duration = length.duration;
        spiritShare = length.spiritShare;
        armedShare = length.armedShare;
        armedDrain = d.net - d.lateGain + d.lateCost;
        if (disarmed) berserkUses = armedUses * armedShare;
        const double mult = std::lerp(rageMult, late.mult, length.lateShare);   // over the whole of it
        drain -= scaled * (mult - rageMult);
        spiritRage *= mult / rageMult;
        hysteriaRage *= mult / rageMult;
    }
    // Nothing in use fills Rage, but Berserk would never end: a Melee Attack you have beside it starts it once (owner, 2026-12-31).
    const bool started = !always && gained <= 0.0 && duration <= 0.0;
    if (started)
        for (const auto& starter : build.berserkStarters) {
            const BuildState s = withRage(*starter, maxRage / 2.0, false);
            if (const double v = rageFrom(s, mainSkillDpsOnce(s)) * rageMult; v > gained) {
                gained = v;
                buildUp = maxRage / gained;
                rageSkill = s.main.name;
            }
        }
    if (swinging) {   // the next round's Life swings across both parts at these lengths
        life.buildUp = always ? 0.0 : buildUp;
        life.duration = always ? 0.0 : duration;
    }
    double uptime = 0.0;
    if (always || (gained > 0.0 && duration <= 0.0)) uptime = 1.0;
    else if (gained > 0.0) uptime = duration / (duration + buildUp);

    // Rage Infusion (owner, ruling 12): "Rage gained recently" is the last 4 s: the build-up's gain and Berserk's own.
    // ASSUMED: Berserk's stacks come only from what Berserk gains (Growing Anger, Hysteria), none carried over.
    constexpr double kRecently = 4.0;
    const bool readsRecent = std::ranges::any_of(db.mods(), [](const Mod& m) { return m.per && m.per->var == "rage gained recently"; });
    SkillDpsResult buildingPass = building;
    if (readsRecent || swinging) {
        // Each part's Rage gained recently, and its Life: the average Missing Life (sealed Life counts, as for "Life
        // lost") and the Life consumed in the last 4 s (Crimson King; self-damage is not consumed, ruling 15).
        auto recent = [&](BuildState s, double perSec, const LifeSwing& life, const LifeSwing& other, double seconds, double otherSeconds) {
            if (readsRecent) s.config.vars["rage gained recently"] = perSec * kRecently;
            if (swinging) {
                for (const char* var : {"missing life", "life lost"})
                    if (!build.config.var(var)) s.config.vars[var] = life.missingPercent;
                s.config.vars[kLowLifeEntries] = build.config.varOr(kLowLifeEntries, life.enteredShare);
                if (!build.config.var("life consumed recently") && defences.maxLife > 0.0)
                    s.config.vars["life consumed recently"] =
                        recentAcrossCycle(life.consumedPerSecond, always ? 0.0 : seconds, other.consumedPerSecond, always ? 0.0 : otherSeconds) /
                        defences.maxLife * 100.0;
                lostLifeRecently(s.config, build.config, life, other, always ? 0.0 : seconds);
                lifeStates(s.config, build, life);
            }
            return s;
        };
        const double berserkGain = spiritRage + hysteriaRage;
        buildingPass = mainSkillDpsOnce(recent(withRage(build, maxRage / 2.0, false), gained, buildingLife, berserkLife, buildUp, duration));
        playerBerserk = mainSkillDpsOnce(recent(withRage(build, 2.0 * maxRage, true), berserkGain, berserkLife, buildingLife, duration, buildUp));
        if (spirit) spirit = mainSkillDpsOnce(recent(withRage(*build.seethingSpirit, 2.0 * maxRage, true), berserkGain, berserkLife, buildingLife, duration, buildUp));
    }
    auto parts = std::make_shared<BerserkParts>();
    double comboWithSpirit = 1.0;
    if (spirit && armedShare >= 1.0) {   // the Spirit continues your combo (sharedCombo); you are alone until it comes
        const ComboShares cs = sharedCombo(playerBerserk.combo, spirit->combo);
        comboWithSpirit = cs.you;
        scaleHits(playerBerserk, 1.0 - spiritShare * (1.0 - cs.you));
        scaleHits(*spirit, cs.spirit);
        if (cs.you != 1.0 || cs.spirit != 1.0)
            playerBerserk.breakdown.add("Combo", std::format("Combo shared with the Seething Spirit: your combo damage x{:.3f}, its x{:.3f}", cs.you, cs.spirit));
    }
    parts->buildUp = std::make_shared<const SkillDpsResult>(buildingPass);
    parts->berserk = std::make_shared<const SkillDpsResult>(playerBerserk);
    if (spirit) parts->spirit = std::make_shared<const SkillDpsResult>(*spirit);
    if (burst) parts->burst = std::make_shared<const SkillDpsResult>(*burst);
    if (armedShare < 1.0) scaleDps(playerBerserk, armedShare);
    if (spirit && spiritShare < 1.0) scaleDps(*spirit, spiritShare);
    SkillDpsResult r = uptime >= 1.0 ? playerBerserk
                       : uptime <= 0.0 ? buildingPass
                                       : mixResults({{uptime, 1.0, &playerBerserk}, {1.0 - uptime, 1.0, &buildingPass}});
    for (Defences::Loss& l : r.defences.losses)   // your own uses over the build-up and Berserk
        if (l.need == "Cast" || l.need == "Use") {
            const double uses = r.castsPerSecond * (l.need == "Use" ? r.usedShare : 1.0);
            l.every = uses > 0.0 ? 1.0 / uses : 0.0;
        }
    if (burst) {
        r.burstCooldown = inBerserk.burstCooldown;
        r.burstRawCooldown = inBerserk.burstRawCooldown;
        r.burstSelfTriggers = sustained;
        r.burstCritCooldown = inBerserk.burstCritCooldown;
        r.burstsPerSecond = uptime > 0.0 ? bursts : 0.0;
        r.burstDps = uptime * burst->dps;
        auto shown = std::make_shared<SkillDpsResult>(*burst);
        scaleDps(*shown, uptime);
        shown->breakdown.add("DPS", std::format("Burst: {:.3g} a second while Berserk, Berserk up {:.1f}% of the time: {:.4g} DPS over the time",
                                                bursts, uptime * 100.0, shown->dps));
        r.burst = std::move(shown);
        r.dps += r.burstDps;
        r.uncappedDps += uptime * burst->uncappedDps;
    }
    if (spirit) {
        r.seethingSpiritDps = uptime * spirit->dps;
        spiritToll(r.defences, db, berserkCtx, build.seethingSpirit->main.tags, *spirit, uptime * spiritShare);
        auto shown = std::make_shared<SkillDpsResult>(*spirit);
        scaleDps(*shown, uptime);
        // Its own group on its Sheet (owner, ruling 14): the skill it casts and its rates.
        const double outFor = db.sum(ModType::Base, {"SeethingSpiritDuration"}, berserkCtx);
        shown->sheet.insert(shown->sheet.begin(),
                            {{"Seething Spirit", "Skill cast", build.seethingSpirit->main.name, {}},
                             {"Seething Spirit", "Casts a second", std::format("{:.3f}", spirit->castsPerSecond), {{"While Berserk", ""}}},
                             {"Seething Spirit", "Out",
                              disarmed || outFor <= 0.0 ? std::string("The whole of Berserk")
                                                        : std::format("From {:.2f} s into Berserk ({:g} s after each use of your skill)",
                                                                      (1.0 - spiritShare) * duration, outFor),
                              {}},
                             {"Seething Spirit", "Berserk uptime", SheetRows::pct(uptime * 100.0), {}},
                             {"Seething Spirit", "DPS while Berserk", std::format("{:.4g}", spirit->dps), {}}});
        shown->breakdown.add("DPS", std::format("Seething Spirit: casts {} {:.3g} a second while Berserk, Berserk up {:.1f}% of the time: {:.4g} "
                                                "DPS over the time",
                                                build.seethingSpirit->main.name, spirit->castsPerSecond, uptime * 100.0, shown->dps));
        r.seethingSpirit = std::move(shown);
        r.seethingSpiritSkill = build.seethingSpirit->main.name;
        r.dps += r.seethingSpiritDps;
        r.uncappedDps += uptime * spirit->uncappedDps;
        if (disarmed)
            r.breakdown.add("DPS", std::format("Disarmed while Berserk (Ritual of Offering): you attack {:.1f}% of Berserk", armedShare * 100.0));
    }
    r.maxRage = maxRage;
    r.rageBuildUp = buildUp;
    r.berserkDuration = always ? 0.0 : duration;
    r.berserkUptime = uptime;
    parts->uptime = uptime;
    parts->maxRage = maxRage;
    parts->buildUpSeconds = uptime >= 1.0 ? 0.0 : buildUp;
    parts->berserkSeconds = r.berserkDuration;
    parts->armedShare = armedShare;
    if (swinging) {
        parts->buildUpLife = std::make_shared<const LifeLoad>(buildingLoad);
        parts->berserkLife = std::make_shared<const LifeLoad>(life.berserkLoad);
        parts->buildUpMissing = buildingLife.missingPercent;
        parts->berserkMissing = berserkLife.missingPercent;
    }
    parts->spiritShare = spirit ? spiritShare : 0.0;
    if (fromTown && !always) r.berserkFromTown = coldBerserk(*parts, *fromTown, buildUp, comboWithSpirit);
    r.berserkParts = std::move(parts);
    if (!trigger.empty()) r.breakdown.add("DPS", std::format("Burst is triggered by {} ({:.3g} hits a second while Berserk)", trigger, hits));
    const std::string lasts = always ? std::string("Config \"always berserk\"")
                              : duration <= 0.0 ? std::string("it never ends") : std::format("lasts {:.2f} s", duration);
    if (burst)
        r.breakdown.add("DPS", std::format("Berserk: up {:.1f}% of the time ({}; build-up {:.2f} s at {:.3g} Rage a second); Burst {:.3g} a "
                                           "second while Berserk ({:.3f} s cooldown), {:.4g} per hit ({:.1f}% crit), {:.4g} DPS over the time",
                                           uptime * 100.0, lasts, buildUp, gained, r.burstsPerSecond, r.burstCooldown, burst->averageHit,
                                           burst->critChance * 100.0, r.burstDps));
    else
        r.breakdown.add("DPS", std::format("Berserk: up {:.1f}% of the time ({}; build-up {:.2f} s at {:.3g} Rage a second)", uptime * 100.0,
                                           lasts, buildUp, gained));
    berserkTraits(r, gained, anyUse, spirit ? &*spirit : nullptr);
    // The Sheet's Berserk group (owner, Anger ruling 13).
    auto row = [&](const std::string& name, const std::string& value, std::vector<SheetSource> sources = {}) {
        r.sheet.push_back({"Berserk", name, value, std::move(sources)});
    };
    row("Max Rage", std::format("{:g}", maxRage));
    row("Rage while Berserk", std::format("{:g}", 2.0 * maxRage), {{"Twice Max Rage (Berserk)", ""}});
    row("Rage build-up", gained > 0.0 ? std::format("{:.2f} s", buildUp) : std::string("none"),
        {{"Rage a second", std::format("{:.3g}", gained)},
         {rageSkill.empty() ? std::string("No Melee Attack in use") : "From " + rageSkill + "'s uses", ""}});
    if (started && gained > 0.0) r.sheet.back().sources.push_back({"Only to start Berserk, which then never ends", ""});
    std::vector<SheetSource> drainSources{{"Net Rage drain a second", std::format("{:.3g}", std::max(0.0, drain))}};
    if (fromTown && fromTown->duration > 0.0)
        drainSources.push_back({"Entered from 0 Rage and attacking on, it lasts", std::format("{:.2f} s", fromTown->duration)});
    if (hysteriaRage > 0.0) drainSources.push_back({"Rage from Life lost and consumed (Hysteria)", std::format("-{:.3g} a second", hysteriaRage)});
    if (disarmedFor > 0.0 && armedShare > 0.0)
        drainSources.push_back({std::format("Disarmed for the first {:g} s, then", disarmedFor), std::format("{:.3g} a second", std::max(0.0, armedDrain))});
    if (spiritRage > 0.0) drainSources.push_back({"Rage from the Seething Spirit's casts", std::format("-{:.3g} a second", spiritRage)});
    if (useCost > 0.0)
        drainSources.push_back({std::format("{:g} Rage for each use of {}", useCost, rageSkill.empty() ? std::string("a Melee Attack") : rageSkill),
                                std::format("{:.3g} a second", berserkUses)});
    row("Berserk duration", always || duration <= 0.0 ? std::string("Always Up") : std::format("{:.2f} s", duration), std::move(drainSources));
    row("Berserk uptime", SheetRows::pct(uptime * 100.0));
    if (swinging) missingLifeRows(r, buildingLife, berserkLife);
    if (spirit)
        row("Seething Spirit", std::format("{:.3f} casts a second", spirit->castsPerSecond),
            {{"Casts " + build.seethingSpirit->main.name + " while Berserk", ""},
             {disarmed ? std::string("You are Disarmed while Berserk") : std::string("You attack too while Berserk"), ""}});
    if (burst) burstRows(r, build, r.burstsPerSecond, hits, onCrit, trigger);
    return r;
}

static SkillDpsResult mainSkillDpsAt(const BuildState& build);

// Numbed coming and going on a trigger's beat (owner, 2026-11-25; CalcContext::numbCycle): the DPS, after the damage cap,
// averaged over the counts the dummy holds. The first pass holds the count held the longest; its other numbers are kept.
// Spell Combo skills (Serpent Beam; owner, 2026-12-08: it works as the attack Combos do, comboAttack in Attacks.cpp):
// Starter 1, Starter 2 and the Finisher over and over. Each stage is a pass of its own with its stage flags set (its
// "Combo Finisher" lines, the Finisher's -33% additional Cast Speed) and its card part's damage, and the passes are mixed
// by the time each takes. Each Starter gains 1 Combo Point (+ "Combo Points gained from Combo Starters"); the Finisher
// consumes them all, x(1 + Combo Finisher Amplification x points). Twin Blaze's Fire Snake recasts the Finisher (a
// repeat, as Soaring's) and Barrage's extra beams hit the dummy in full, the Snake's recast firing them too (owner).
// ASSUMED: each stage hits the dummy once (Starter 2's refractions and Serpent Bind's spread need other enemies).
// "+N Combo Finisher charge" casts the Finisher N more times with the same points, as in the attack Combos.
// Cast by Tangles (owner's four clips, 2026-12-29): all Tangles move one combo on, a stage a cast, and the Finisher takes no
// longer than a Starter: its -33% additional Cast Speed does not reach them (76 video frames a combo, 26 a cast).
// "The time before Combo Sequence resets is fixed at 0.3s" (Dual Kismet: Peerless): a Tangle's cast that comes later than that
// starts over, so a lone Tangle at 2.37 casts/s cast nothing but Starter 1; without the line no cast came too late.
// ASSUMED: the Tangles' casts are spaced evenly (two that fall close together lose the combo as well), and the line does
// nothing to a combo cast by hand.
constexpr double kComboResetSlack = 0.08;   // s: casts 22 video frames apart kept the 0.3 s combo, 25.3 did not

// The stage's lines about Cast Speed do not count for a Tangle.
static void dropFinisherCastSpeed(BuildState& b) {
    for (Mod& m : b.mods.mutableMods())
        if (m.stat == "CastSpeed" && std::ranges::any_of(m.conditions, [](const auto& c) { return c.flag == "combo finisher"; })) m.value = 0.0;
}

// Only Starter 1, over and over: a lone Tangle too slow for the fixed reset.
static SkillDpsResult lostCombo(const SkillDpsResult& starter, const std::string& name, double bound, double gap, double reset) {
    SkillDpsResult out = mixResults({{1.0, bound, &starter}});
    out.components = {{name, out.dps, true}};
    out.breakdown.add("Combo", std::format("The Tangles cast every {:.3f} s and the combo resets after {:g} s: only {} is cast", gap, reset, name));
    return out;
}

// Serpent Bind (tlidb hover, "+30% additional damage taken from this skill for 2s"), from Starter 1: on every stage that lands
// within its 2 s. ASSUMED: Starter 1's own hit has the last combo's, and each stage lands as its cast ends.
static std::vector<double> serpentBind(const std::vector<double>& times, double cycle) {
    constexpr double kTaken = 1.30, kSeconds = 2.0;
    std::vector<double> out(times.size(), 1.0);
    double since = 0.0;   // s from Starter 1's hit to this stage's
    for (std::size_t i = 0; i < times.size(); ++i) {
        since += i > 0 ? times[i] : 0.0;
        if ((i == 0 ? cycle : since) <= kSeconds + 1e-9) out[i] = kTaken;
    }
    return out;
}

static bool isSpellCombo(const BuildState& build) {
    const MainSkill& s = build.main;
    if (!(s.tags & bit(SkillTag::Combo)) || !(s.tags & bit(SkillTag::Spell)) || !s.attackComponents.empty()) return false;
    return std::ranges::any_of(s.spellParts, [](const MainSkill::SpellPart& p) { return p.name == "combo finisher"; });
}

// Serpent Beam: Torrent (Noble), "The Combo Finisher of the supported skill can burst" (owner, 2026-12-08): the Starters
// never burst. By hand, Starter 1, Starter 2, then the Finisher, which spends a full Spell Burst and is cast Max Spell
// Burst + 1 times, each cast by Spell Burst (its "cast by Spell Burst" lines). With Burst Activation every trigger casts both
// Starters, as plain casts, and the Finisher's whole burst (the owner's clips: the 40% additional damage for skills cast
// by Spell Burst reached the Finishers only). Its triggers come 2 frames (1/30 s) later than burstTiming's whole-frame
// charge: 68, 57 and 62 frames for charges of 2.195, 1.83 and 2.00 s in the owner's clips, where Ice Lances' 1.32 s
// came every 40. The owner's reading: Burst Activation tries to trigger the skill every frame while Spell Burst is full,
// so it casts Starter 1, then Starter 2, then the Finisher, which spends the charge; charging starts again a frame per
// Starter later. By hand the burst takes one Finisher cast time more (a hand burst takes two cast times, spellBurstTiming
// in SpellBurst.cpp).
struct FinisherBursts {
    double cycle = 0.0;        // s from one Starter 1 to the next, on average
    double multiplier = 1.0;   // the Finisher's damage a cycle over one plain cast
    double every = 1.0;        // Finishers a burst
    double casts = 0.0, scale = 1.0, recharge = 0.0, chargeSpeed = 0.0;
    double finishers = 1.0;    // Finisher casts a cycle
};

TOB_NOINLINE static FinisherBursts finisherBursts(const BuildState& finisher, double cycle, double finisherTime, int starters, int charges) {
    FinisherBursts out;
    out.cycle = cycle;
    out.finishers = charges;
    BuildState probe = finisher;
    probe.mods.add(calc::builtin("CanActivateSpellBurst", ModType::Flag, 1.0, "The Combo Finisher can burst"));
    const SkillDpsResult p = mainSkillDpsOnce(probe);
    if (p.spellBurstsPerSecond <= 0.0 || p.spellBurstCasts < 1.0 || p.spellBurstRecharge <= 0.0 || cycle <= 0.0) return out;
    out.casts = p.spellBurstCasts;
    out.scale = p.spellBurstScale;
    out.recharge = p.spellBurstRecharge;
    out.chargeSpeed = p.spellBurstChargeSpeed;
    if (finisher.main.triggerCanBurst) {
        // ASSUMED: an extra Finisher charge is a burst of its own, at the next full Spell Burst.
        out.cycle = charges * p.spellBurstRecharge + starters / 30.0;
        out.multiplier = out.casts * out.scale;
        out.every = 1.0 / charges;
        out.finishers = charges * out.casts;
    } else {
        // Charging starts again at the burst, which holds the next Starter back by a Finisher cast time; the first
        // Finisher after a full charge bursts.
        out.every = std::max(1.0, std::ceil((p.spellBurstRecharge - finisherTime) / cycle - 1e-9));
        // ASSUMED: of a combo's Finisher charges one bursts, the others are plain casts.
        out.multiplier = (charges - 1.0 + (out.every - 1.0 + out.casts * out.scale) / out.every) / charges;
        out.finishers = charges - 1.0 + (out.every - 1.0 + out.casts) / out.every;
        out.cycle = cycle + finisherTime / out.every;
    }
    return out;
}

// Serpent Beam: Inferno: "+5% additional Hit Damage for Combo Finishers for each time the supported skill casts a Combo Finisher
// recently. Stacks up to 5 time(s) (multiplies)": the Finisher worked out at the Finishers of the last 4 s, a count between two whole
// ones at each for its share of the time. Config sets the count. ASSUMED: every Tangle's Finishers and those by Spell Burst count; Twin
// Blaze's Fire Snake's do not (the skill does not cast them).
constexpr const char* kFinishersRecently = "time the supported skill casts a combo finisher recently";

static bool readsRecentFinishers(const BuildState& build) {
    return !build.config.var(kFinishersRecently) &&
           std::ranges::any_of(build.mods.mods(), [](const Mod& m) { return m.per && m.per->var == kFinishersRecently; });
}

TOB_NOINLINE static SkillDpsResult withRecentFinishers(BuildState finisher, double perSecond) {
    const double count = perSecond * constants::kRecentlySeconds, whole = std::floor(count + 1e-9), part = std::max(0.0, count - whole);
    auto at = [&](double n) {
        finisher.config.vars[kFinishersRecently] = n;
        return mainSkillDpsOnce(finisher);
    };
    SkillDpsResult r = at(whole);
    if (part > 1e-9) blendResults(r, at(whole + 1.0), part);
    r.breakdown.add("Combo", std::format("Combo Finishers cast in the last 4 s: {:.3g}", count));
    return r;
}

TOB_NOINLINE static SkillDpsResult spellCombo(const BuildState& build) {
    std::vector<const MainSkill::SpellPart*> stages;
    int starters = 0;
    for (const MainSkill::SpellPart& p : build.main.spellParts)
        if (p.name.starts_with("combo starter") || p.name == "combo finisher") {
            stages.push_back(&p);
            starters += p.name.starts_with("combo starter") ? 1 : 0;
        }
    const EvalContext ctx{build.main.tags, 0, &build.config, build.main.name, nullptr};
    const double points = starters * (1.0 + build.mods.sum(ModType::Base, {"ComboPointsPerStarter"}, ctx));
    std::vector<SkillDpsResult> results;
    std::vector<double> times, factors;
    std::optional<BuildState> burstingFinisher, countedFinisher;
    std::size_t finisherAt = 0;
    const bool tangled = build.main.spellTangle || build.main.clockworkCore;
    const double reset = build.mods.sum(ModType::Base, {"ComboSequenceReset"}, ctx);
    int charges = 1 + std::max(0, static_cast<int>(build.mods.sum(ModType::Base, {"ComboFinisherCharges"}, ctx)));
    if (build.main.triggerCanBurst && reset > 0.0) charges = 1;   // a full Spell Burst takes longer: the combo has reset by then
    for (const MainSkill::SpellPart* p : stages) {
        const bool starter = p->name.starts_with("combo starter");
        BuildState b = build;
        b.config.flags[starter ? "combo starter" : "combo finisher"] = true;
        b.config.flags[p->name] = true;
        b.config.vars.try_emplace("combo points consumed", points);
        b.config.vars.try_emplace("additional beams", std::max(0.0, build.mods.sum(ModType::Base, {"Beams"}, ctx)));
        b.main.baseMin = p->min;
        b.main.baseMax = p->max;
        double factor = 1.0;
        if (tangled) dropFinisherCastSpeed(b);
        if (!starter) {
            const EvalContext fctx{b.main.tags, 0, &b.config, b.main.name, nullptr};
            if (const double amp = b.mods.sum(ModType::Base, {"ComboFinisherAmplification"}, fctx) * points; amp != 0.0)
                b.mods.add(calc::builtin("HitDamage", ModType::Additional, amp, "Combo Finisher Amplification"));
            factor = (1.0 + b.mods.sum(ModType::Base, {"ComboFinisherRepeat"}, fctx)) *
                     (1.0 + std::max(0.0, b.mods.sum(ModType::Base, {"FinisherExtraBeams"}, fctx)) / 100.0);
            finisherAt = results.size();
            if (b.mods.flag("FinisherCanBurst", fctx)) burstingFinisher = b;
            if (readsRecentFinishers(b)) countedFinisher = b;
        }
        results.push_back(mainSkillDpsOnce(b));
        times.push_back(results.back().castsPerSecond > 0.0 ? 1.0 / results.back().castsPerSecond : 0.0);
        factors.push_back(factor);
    }
    double total = (charges - 1.0) * times[finisherAt];
    for (double t : times) total += t;
    if (total <= 0.0) return results.front();
    const double tangles = tangled ? std::max(1.0, results.front().tangles) : 1.0;
    const bool bind = build.mods.flag("SerpentBind", ctx);
    if (const double gap = times.front() / tangles; tangled && reset > 0.0 && gap > reset + kComboResetSlack)
        return lostCombo(results.front(), stages.front()->name, bind ? serpentBind({gap}, gap).front() : 1.0, gap, reset);
    FinisherBursts bursts;
    bursts.cycle = total;
    bursts.finishers = charges;
    if (burstingFinisher) {
        bursts = finisherBursts(*burstingFinisher, total, times[finisherAt], starters, charges);
        factors[finisherAt] *= bursts.multiplier;
    }
    if (countedFinisher)
        results[finisherAt] = withRecentFinishers(std::move(*countedFinisher), bursts.finishers / bursts.cycle * results[finisherAt].tangles);
    if (bind) {
        std::vector<double> apart = times;
        for (double& t : apart) t /= tangles;
        const std::vector<double> bound = serpentBind(apart, bursts.cycle / tangles);
        for (std::size_t i = 0; i < factors.size(); ++i) factors[i] *= bound[i];
    }
    std::vector<MixPart> parts;
    auto share = [&](std::size_t i) { return (i == finisherAt ? charges : 1) * times[i] / bursts.cycle; };
    for (std::size_t i = 0; i < results.size(); ++i) parts.push_back({share(i), factors[i], &results[i]});
    SkillDpsResult out = mixResults(parts);
    out.comboFinishersPerSecond = bursts.finishers / bursts.cycle * results[finisherAt].tangles;
    out.spellBurstsPerSecond = 0.0;
    out.castsPerBurst = 0.0;
    out.spellBurstScale = 1.0;
    if (bursts.casts >= 1.0) {
        out.spellBurstsPerSecond = 1.0 / (bursts.cycle * bursts.every);
        out.spellBurstCasts = bursts.casts;
        out.spellBurstRecharge = bursts.recharge;
        out.spellBurstChargeSpeed = bursts.chargeSpeed;
        out.breakdown.add("Spell Burst", std::format("The Combo Finisher bursts: every {:g} Finisher(s), {:g} casts by Spell Burst at x{:.3f}; "
                                                     "a combo every {:.3f} s ({:.3f} s recharge)",
                                                     bursts.every, bursts.casts, bursts.scale, bursts.cycle, bursts.recharge));
    }
    out.components.clear();
    for (std::size_t i = 0; i < results.size(); ++i) {
        const double dps = share(i) * factors[i] * results[i].dps;
        out.components.push_back({stages[i]->name, dps, true});
        out.breakdown.add("Combo", std::format("{}: {:.3f} s, {:.4g} per cast x{:g}{} -> {:.4g} DPS", stages[i]->name, times[i],
                                               results[i].averageHit * results[i].hitsPerCast, factors[i],
                                               stages[i]->name == "combo finisher" ? std::format(", {:g} points consumed", points) : "",
                                               dps));
    }
    return out;
}

static SkillDpsResult mainSkillDpsRolled(const BuildState& build);

// Centralized Loading (owner, 2026-12-23): a chance of +2 Projectile Quantity for a cast, never a part of a projectile: the
// skill worked out with and without them, averaged by the chance. The Dummy rolls it on each use. Config "centralized loading
// projectiles" (1 / 0) holds one of the two.
static SkillDpsResult mainSkillDpsOnce(const BuildState& build) {
    constexpr const char* kVar = "centralized loading projectiles";
    const TagMask tags = build.main.tags;
    const double chance = build.config.var(kVar) || !(tags & bit(SkillTag::Projectile))
                              ? 0.0
                              : std::clamp(build.mods.sum(ModType::Base, {"CentralizedLoadingChance"},
                                                          EvalContext{tags, 0, &build.config, build.main.name, nullptr}) / 100.0, 0.0, 1.0);
    if (chance <= 0.0) return mainSkillDpsRolled(build);
    BuildState at = build;
    at.config.vars[kVar] = 0.0;
    const SkillDpsResult without = mainSkillDpsRolled(at);
    at.config.vars[kVar] = 1.0;
    const SkillDpsResult with = mainSkillDpsRolled(at);
    SkillDpsResult out = mixResults({{1.0 - chance, 1.0, &without}, {chance, 1.0, &with}});
    out.cappedWindows = (1.0 - chance) * without.cappedWindows + chance * with.cappedWindows;
    out.breakdown.add("Projectiles", std::format("Centralized Loading: +2 Projectile Quantity on {:.1f}% of casts: {:.4g} DPS with them, {:.4g} without",
                                                 chance * 100.0, with.dps, without.dps));
    // A roll on one use holds for the next (the Dummy counts a success from the next use): 1.5 uses reaches that one alone.
    if (out.castsPerSecond > 0.0)
        out.chanceStates.push_back({kVar, "Centralized Loading: +2 Projectiles", "Buffs", "", chance, 0.0, out.castsPerSecond, chance, 1.0,
                                    1.5 / out.castsPerSecond, 0.0, true, "use"});
    return out;
}

static SkillDpsResult mainSkillDpsRolled(const BuildState& build) {
    if (isSpellCombo(build) && !build.config.flag("combo starter") && !build.config.flag("combo finisher")) {
        SkillDpsResult r = spellCombo(build);
        // Tiger's Chain: "for each Combo Finisher cast recently", known only once the whole combo is timed.
        const std::string recent = calc::kCombosRecently;
        if (build.config.var(recent) || std::ranges::none_of(build.mods.mods(), [&](const Mod& m) { return m.per && m.per->var == recent; })) return r;
        BuildState at = build;
        at.config.vars[recent] = r.comboFinishersPerSecond * constants::kRecentlySeconds;
        return spellCombo(at);
    }
    SkillDpsResult r = mainSkillDpsAt(build);
    if (r.numbedCycle.steps.empty()) return r;
    const std::vector<std::pair<double, double>> shares = calc::numbedShares(r.numbedCycle);
    std::vector<SkillDpsResult> passes;
    passes.reserve(shares.size());
    std::size_t longest = 0;
    for (std::size_t i = 1; i < shares.size(); ++i)
        if (shares[i].second > shares[longest].second) longest = i;
    for (std::size_t i = 0; i < shares.size(); ++i) {
        if (i == longest) {
            passes.push_back(r);
            continue;
        }
        BuildState at = build;
        at.config.vars["numbed stacks"] = shares[i].first;
        passes.push_back(mainSkillDpsAt(at));
    }
    std::vector<MixPart> parts{{shares[longest].second, 1.0, &passes[longest]}};
    for (std::size_t i = 0; i < shares.size(); ++i)
        if (i != longest) parts.push_back({shares[i].second, 1.0, &passes[i]});
    SkillDpsResult out = mixResults(parts);
    out.cappedWindows = 0.0;
    for (std::size_t i = 0; i < shares.size(); ++i) out.cappedWindows += shares[i].second * passes[i].cappedWindows;
    out.breakdown.add("DPS", std::format("Numbed coming and going: {:.4g} DPS, against {:.4g} with {:.3g} stacks all the time", out.dps, r.dps,
                                         shares[longest].first));
    return out;
}

namespace {
// Ice Focus' storm (its canvas, 2026-12-23): what its Glacial Spikes spend and how often they come. Shattered Ice: "+100%
// additional Focus Pts consumed". Permafrost: the Cast Speed bonuses, up to +150%, shorten the time between Spikes.
struct FocusStorm {
    double cost = 0.0, interval = 0.0;
};
FocusStorm focusStorm(const BuildState::FocusStrike& f, const EvalContext& ctx) {
    const ModDB& db = f.state->mods;
    FocusStorm storm{f.cost, f.minInterval};
    if (f.trigger != "storm") return storm;
    storm.cost *= db.more({"FocusPtsConsumed"}, ctx);
    if (const double cap = db.sum(ModType::Base, {"FocusIntervalCastSpeed"}, ctx); cap > 0.0) {
        const double speed = (1.0 + db.sum(ModType::Increased, {"CastSpeed", "Speed"}, ctx) / 100.0) * db.more({"CastSpeed", "Speed"}, ctx);
        storm.interval /= std::clamp(speed, 0.1, 1.0 + cap / 100.0);
    }
    return storm;
}

// Frigid Wind: "+5% additional damage every second while the Ice Storm lasts. Stacks up to 5": the storm starts at 100 Pts
// and ends at 0, so with less gained than spent it lasts 100 / (spent - gained) seconds; its whole seconds, averaged over its
// Spikes, up to `most`. ASSUMED: a storm that gains as much as it spends never ends.
double stormSeconds(double gained, double spent, double most) {
    if (gained >= spent - 1e-9) return most;
    const double lasts = 100.0 / (spent - gained);
    constexpr int kSteps = 1000;
    double total = 0.0;
    for (int i = 0; i < kSteps; ++i) total += std::min(most, std::floor((i + 0.5) / kSteps * lasts));
    return total / kSteps;
}

// What one Focus skill's strikes add to the skill whose hits feed them.
struct FocusRun {
    double dps = 0.0;
    bool idle = false;                 // this skill's hits or casts cannot feed it; another skill's might
    BuildState::PublishedNumbed numbed;   // Thunder Focus: Tremor: the Numbed stacks its strikes keep up
    std::vector<std::string> lines;    // for the breakdown
};

// Focus skills (Build.cpp; owner, 2026-11-03): Focus Pts gained a second x (1 + Focus Speed) x its additional bonuses
// (tlidb manual), spent on strikes, which come no faster than what sets them off. Their DPS is added to the main
// skill's, as Cold Pulse's. The main skill's hits are the hits counted. Thunder Focus: Config "metres moved per
// second" or "constantly moving" (none when unset: the dummy fight stands still). Not modelled yet (owner, 2026-12-09): the
// Mobility skill cast every 4 s (Leap Attack) moves the character too, and that movement should feed it.
// `r`: the feeding skill's result. `numbed`: the stacks the other Focus skills' strikes keep up.
FocusRun focusRun(const BuildState& build, const SkillDpsResult& r, const BuildState::FocusStrike& f,
                  const std::vector<BuildState::PublishedNumbed>& numbed) {
    FocusRun run;
    const double hitsPerSecond = r.castsPerSecond * r.hitsPerCast;
    const TagMask mainTags = build.main.tags;
    BuildState own = *f.state;
    for (const auto& n : numbed)
        if (n.skill != f.name) own.fullDpsNumbed.push_back(n);
    const EvalContext ctx{own.main.tags, 0, &own.config, own.main.name, nullptr};
    double speed = (1.0 + own.mods.sum(ModType::Increased, {"FocusSpeed"}, ctx) / 100.0) * own.mods.more({"FocusSpeed"}, ctx);
    // Ice Focus: "For every 1% Focus Speed, +1% Focus Pts gained, up to +200%". ASSUMED: the cap holds the whole bonus.
    if (f.gainCap > 0.0) speed = std::min(speed, 1.0 + f.gainCap);
    double gains = 0.0;   // gains a second
    if (f.gain == "melee hit") gains = (mainTags & bit(SkillTag::Melee)) ? std::min(hitsPerSecond, 1.0 / f.per) : 0.0;
    else if (f.gain == "frostbitten hit") {
        // ASSUMED: the main skill's damage keeps the gain going while the dummy is Frostbitten (by it or anything else).
        const bool frostbitten = r.frostbiteRating > 0.0 || build.config.flag("frostbitten") ||
                                 std::ranges::find(build.externalAilments, "Frostbite") != build.externalAilments.end();
        gains = frostbitten && r.dps > 0.0 ? (hitsPerSecond > 0.0 ? std::min(hitsPerSecond, 1.0 / f.per) : 1.0 / f.per) : 0.0;
    } else if (f.gain == "time") gains = 1.0 / f.per;
    else if (f.gain == "moving") gains = r.metresPerSecond / f.per;
    // Flame Focus: 15 Pts per Ignite inflicted (the main skill's hits x its Ignite chance).
    else if (f.gain == "ignite") gains = hitsPerSecond * r.igniteChance;
    // Focus Pts for enemies defeated (Grandmaster's Hands), Config "enemies defeated per second" (0 on the dummy).
    const double defeats = build.config.varOr("enemies defeated per second", 0.0);
    double pts = f.pts * gains;   // a second, before Focus Speed
    for (const Mod& m : own.mods.mods())
        if (m.stat == "FocusPtsOnDefeat" && own.mods.applies(m, ctx))
            pts += m.value * (m.group.empty() ? defeats : std::min(defeats, 1.0 / std::stod(m.group)));
    // "+30 Focus Pts required to trigger the supported skill" (owner, 2026-11-03): what a strike that spends them
    // all spends (Acuteness, Thunder, Flint's Flame Focus); Ice's and Corrosion's spends are their own.
    const FocusStorm storm = focusStorm(f, ctx);
    double cost = storm.cost;
    if (f.trigger == "melee hit" || f.trigger == "attack" || f.trigger == "hit")
        cost = std::max(1.0, cost + own.mods.sum(ModType::Base, {"FocusPtsRequired"}, ctx));
    auto rate = [&](double gainSpeed) {
        double strikes = pts * gainSpeed / cost;
        if (f.trigger == "melee hit" || f.trigger == "hit") strikes = std::min(strikes, hitsPerSecond);
        else if (f.trigger == "cast") strikes = std::min(strikes, r.castsPerSecond);
        else if (f.trigger == "attack")
            strikes = (mainTags & bit(SkillTag::Attack)) && !(mainTags & bit(SkillTag::Mobility)) ? std::min(strikes, r.castsPerSecond) : 0.0;
        else if (f.trigger == "defeat") strikes = std::min(strikes, defeats);
        if (storm.interval > 0.0) strikes = std::min(strikes, 1.0 / storm.interval);
        return strikes;
    };
    const double ptsPerSecond = pts * speed;
    const double strikes = rate(speed);
    if (strikes <= 0.0) {
        run.lines.push_back(std::format("{}: no strikes ({:.3g} Focus Pts a second)", f.name, ptsPerSecond));
        const bool byHits = f.gain == "melee hit" || f.gain == "frostbitten hit" || f.gain == "ignite";
        run.idle = f.trigger != "defeat" && (gains <= 0.0 ? byHits : pts > 0.0);
        return run;
    }
    // The strike's own vars: Pts gained in the last 4 s, Pts one strike spends.
    auto strikeDps = [&](double count, double gained, bool transcendent) {
        BuildState triggered = own;
        triggered.config.vars["triggered casts per second"] = count;
        // Exemption Thunderhell (owner, 2026-11-06): "per recent hit with Thunder Focus", the strikes of the last 4 s, with no cap.
        if (f.name.find("Thunder Focus") != std::string::npos)
            triggered.config.vars.try_emplace("recent hit with thunder focus", count * constants::kRecentlySeconds);
        triggered.config.vars.try_emplace("focus pts gained recently", gained * constants::kRecentlySeconds);
        triggered.config.vars.try_emplace("focus pts consumed", cost);
        // ASSUMED: evenly spread defeats, and each Focus skill's strikes take their own.
        if (defeats > 0.0 && count > 0.0) triggered.config.vars.try_emplace("enemies defeated a focus strike", defeats / count);
        if (f.trigger == "storm") {
            double most = 0.0;   // Frigid Wind's stacks
            for (const Mod& m : own.mods.mods())
                if (m.per && m.per->var == "ice storm seconds") most = std::max(most, m.per->maxSteps.value_or(0.0));
            if (most > 0.0) triggered.config.vars.try_emplace("ice storm seconds", stormSeconds(gained, cost / storm.interval, most));
        }
        triggered.config.flags["transcendence"] = transcendent;
        return calculateMainOnly(triggered);
    };
    SkillDpsResult strike = strikeDps(strikes, ptsPerSecond, false);
    double dps = strike.dps, shown = strikes;
    auto ownNumbed = [&](const SkillDpsResult& of) {
        const bool tremor = std::ranges::any_of(own.mods.mods(), [&](const Mod& m) { return m.stat == "NumbedPerFocus" && m.skillScope == f.name; });
        if (!tremor || of.ownNumbStacks <= 0.0) return BuildState::PublishedNumbed{};
        return BuildState::PublishedNumbed{f.name, of.ownNumbStacks, of.ownNumbPerStack, of.ownNumbHitStacks, of.ownNumbLightningOnly,
                                           of.ownNumbInflictsPerSecond, of.ownNumbCycle};
    };
    run.numbed = ownNumbed(strike);
    // Mortal's Reverie (owner, 2026-11-03: its roll sets the Pts): Transcendence lasts D s per N Pts this skill
    // spends, so it is up u = D x spent a second / N of the time, and while up Focus Speed (and the strikes) rise:
    // u = D/N x cost x ((1 - u) S0 + u S1), solved for u. In it each strike has a chance to come again for free:
    // the line's chance plus its share of the Focus Speed bonus. The DPS is the two states' blend.
    double per = 0.0, duration = 0.0, retrigger = 0.0, retriggerShare = 0.0;
    for (const Mod& m : own.mods.mods()) {
        if (!own.mods.applies(m, ctx)) continue;
        if (m.stat == "TranscendencePer" && m.value > 0.0) {
            per = m.value;
            duration = std::stod(m.group);
        } else if (m.stat == "TranscendenceRetrigger") {
            retrigger += m.value / 100.0;
            retriggerShare = std::stod(m.group) / 100.0;
        }
    }
    if (per > 0.0 && duration > 0.0) {
        BuildState inside = own;
        inside.config.flags["transcendence"] = true;
        const EvalContext insideCtx{inside.main.tags, 0, &inside.config, inside.main.name, nullptr};
        const double inc = inside.mods.sum(ModType::Increased, {"FocusSpeed"}, insideCtx);
        double insideSpeed = (1.0 + inc / 100.0) * inside.mods.more({"FocusSpeed"}, insideCtx);
        if (f.gainCap > 0.0) insideSpeed = std::min(insideSpeed, 1.0 + f.gainCap);
        const double s1 = rate(insideSpeed);
        const double k = duration / per * cost;
        const double denominator = 1.0 - k * (s1 - strikes);
        const double uptime = denominator > 0.0 ? std::clamp(k * strikes / denominator, 0.0, 1.0) : 1.0;
        const double again = std::clamp(retrigger + retriggerShare * inc / 100.0, 0.0, 1.0);
        const SkillDpsResult boosted = strikeDps(s1 * (1.0 + again), pts * insideSpeed, true);
        dps = (1.0 - uptime) * strike.dps + uptime * boosted.dps;
        shown = (1.0 - uptime) * strikes + uptime * s1 * (1.0 + again);
        if (const BuildState::PublishedNumbed in = ownNumbed(boosted); in.stacks > 0.0) {
            const double stacks = (1.0 - uptime) * run.numbed.stacks + uptime * in.stacks;
            const double inflicts = (1.0 - uptime) * run.numbed.inflictsPerSecond + uptime * in.inflictsPerSecond;
            run.numbed = in;
            run.numbed.stacks = stacks;
            run.numbed.inflictsPerSecond = inflicts;
        }
        run.lines.push_back(std::format("{}: Transcendence up {:.0f}% ({:g} s per {:g} Pts spent), {:.3g} strikes a "
                                           "second in it ({:.0f}% come again)", f.name, uptime * 100.0, duration, per,
                                           s1 * (1.0 + again), again * 100.0));
    }
    run.dps = dps;
    run.lines.push_back(std::format("{}: {:.3g} Focus Pts a second, {:.3g} strikes a second, {:.4g} per hit, {:.4g} DPS",
                                       f.name, ptsPerSecond, shown, strike.averageHit, dps));
    return run;
}
} // namespace

// The skill's own damage, with Gemma's Cold Pulse: all but the Focus skills' strikes.
static SkillDpsResult withoutFocus(const BuildState& build) {
    SkillDpsResult r = magusGrowthAveraged(build);
    if (build.magi.vigilantPlain && build.main.minions.troops > 1) {
        const SkillDpsResult merged = r;
        const SkillDpsResult plain = magusGrowthAveraged(*build.magi.vigilantPlain);
        const double t = build.main.minions.troops;
        blendShares(r, {{1.0 / t, merged}, {(t - 1.0) / t, plain}});
        if (r.vigilant) r.vigilant->plainDps = plain.dps * (t - 1.0) / t;   // the Dummy: what is left while Reconjuring
        r.breakdown.add("Troops", std::format("Only 1 of {:g} Spirit Magi is Merged: the others {:.4g} DPS as plain Magi", t, plain.dps));
    }
    // Gemma's Cold Pulse (Build.cpp): its own hits, added on top. ASSUMED: left out of the damage cap (a few hundred
    // million at most against the cap's 15T).
    if (build.coldPulse) {
        const SkillDpsResult pulse = calculateMainOnly(*build.coldPulse);
        r.coldPulseDps = pulse.dps;
        r.dps += pulse.dps;
        r.uncappedDps += pulse.dps;
        calc::traitStat(r, "Cold Pulses a second", std::format("{:.3g}", pulse.castsPerSecond));
        r.breakdown.add("DPS", std::format("Cold Pulse: {:.3g} a second, {:.4g} per hit ({:.1f}% crit), {:.4g} DPS",
                                           pulse.castsPerSecond, pulse.averageHit, pulse.critChance * 100.0, pulse.dps));
    }
    return r;
}

static SkillDpsResult mainSkillDpsAt(const BuildState& build) {
    SkillDpsResult r = withoutFocus(build);
    if (build.focusStrikes.empty()) return r;
    std::vector<FocusRun> runs;
    auto strike = [&](const std::vector<BuildState::PublishedNumbed>& numbed) {
        runs.clear();
        for (const BuildState::FocusStrike& f : build.focusStrikes) runs.push_back(focusRun(build, r, f, numbed));
    };
    strike({});
    // Thunder Focus: Tremor (owner, 2026-11-10: its stacks land on the hits that consume Focus): they are on the enemy for the
    // feeding skill and the other Focus skills too, as a Full DPS skill's own Numbed is. ASSUMED: one round, so the strikes
    // of the first are counted.
    std::vector<BuildState::PublishedNumbed> numbed;
    for (const FocusRun& run : runs)
        if (run.numbed.stacks > 0.0) numbed.push_back(run.numbed);
    if (!numbed.empty()) {
        BuildState with = build;
        with.fullDpsNumbed.insert(with.fullDpsNumbed.end(), numbed.begin(), numbed.end());
        r = withoutFocus(with);
        strike(numbed);
    }
    r.focusNumbed = std::move(numbed);
    for (std::size_t i = 0; i < runs.size(); ++i) {
        const FocusRun& run = runs[i];
        r.focusDps += run.dps;
        r.dps += run.dps;
        r.uncappedDps += run.dps;
        if (run.idle) r.idleFocus.push_back(build.focusStrikes[i].name);
        for (const std::string& l : run.lines) r.breakdown.add("DPS", l);
    }
    return r;
}

} // namespace tob
