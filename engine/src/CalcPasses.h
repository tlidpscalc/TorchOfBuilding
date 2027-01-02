#pragma once
// What the calculation's files share besides the state of one calculation (CalcContext.h): the passes over the whole
// calculation, the families' free functions and small helpers. A file that uses only these includes this header, and an
// edit to CalcContext does not rebuild it (2026-12-22).

#include "tob/Constants.h"
#include "tob/SkillDps.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

namespace tob::calc {

using namespace constants;

// Iris's Vigilant Breeze (tlidb hover; owner, 2026-11-07): Breeze is +16% additional damage a stack, the stacks adding. Spirit
// Magi regenerate 4% of Max Life a second (owner). Reconjuring's own rate is written nowhere (owner, 2026-11-07): worked out from
// the owner's clip, a fit over 81 frames heals 34.1% a second in all and drains 16.05% (20 less the 4), so Reconjuring adds 30%.
constexpr double kBreezeDamage = 16.0, kMagusLifeRegen = 4.0, kReconjuringHeal = 30.0;

// A Multistrike attack's damage multiplier at a Multistrike Count: the increments add, 1 + count x increment (owner,
// 2026-11-22, from the game's manual, "the second attack receives the bonus once, the third twice", and dummy clips: at
// 209% the hits of a chain read 1 : 3.1 : 5.3 : 7.4). The increment itself is the sum of its sources times the
// additional increments.
// Metres of a circle whose area grows to `area` times its base (tlidb's Area manual: "Skill Area = Base Skill Area x ...", so the
// radius grows by the square root; owner, 2026-12-30, from the Thunderbolt Overload clips: +54% reached x1.24).
inline double radiusForArea(double base, double area) { return base * std::sqrt(std::max(0.0, area)); }

inline double multistrikeMultiplier(double increment, double count) { return 1.0 + increment * count; }

// Damage bonuses of `percent` together: never below none, so penalties past -100% (Alchemist's Dirge with little else) leave no
// damage, not negative damage. A hair above 0, since some shares divide by it.
inline double bonusFactor(double percent) { return std::max(1e-9, 1.0 + percent / 100.0); }

// The chance of each of the three elements where one is picked at random and the bigger share less often: Law of Trinity (shares
// of the flat damage) and The Three Saints (of the levels). By 1 / (1 + share)^4 (the owner's formula), a third each at equal
// amounts. ASSUMED: it fits the owner's five counted clips (2026-12-23; the lowest element 60 of 81 at levels 3/3/0, 78 of 106
// at 7/7/0, 73 of 112 at 7/7/1; with Trinity 77 of 123 at a 10% share, and an element at 95% 4 of 113), it is not a known
// formula. They rule out (1 - share) / 2 and powers of (1 - share).
inline std::array<double, 3> elementPicks(const std::array<double, 3>& amounts) {
    constexpr int kPickPower = 4;
    const double total = amounts[0] + amounts[1] + amounts[2];
    std::array<double, 3> picks{1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0};
    if (total <= 0.0) return picks;
    for (std::size_t i = 0; i < 3; ++i) picks[i] = 1.0 / std::pow(1.0 + amounts[i] / total, kPickPower);
    const double weights = picks[0] + picks[1] + picks[2];
    for (double& pick : picks) pick /= weights;
    return picks;
}

inline Mod builtin(std::string stat, ModType type, double value, std::string source) {
    Mod m;
    m.stat = std::move(stat);
    m.type = type;
    m.value = value;
    m.source = std::move(source);
    return m;
}

inline PerStat perVar(std::string var, bool multiplies = false) {
    PerStat p;
    p.var = std::move(var);
    p.multiplies = multiplies;
    return p;
}

// Passes over the whole calculation (SkillDps.cpp unless named), shared with the family files.
SkillDpsResult calculateFiring(const BuildState& build);
void chargeStartRates(SkillDpsResult& r, const BuildState& build);   // mechanics/DefenceStates.cpp
// What takes your Life or Energy Shield, for the "Regained in the last 8s" lines (Context.cpp poolsMissing): the first pass's
// own costs and lines, and Seething Silhouette's Life swing.
inline constexpr const char* kLifeRegainTriggered = "triggered life regain in the last 8s";
inline constexpr const char* kShieldRegainTriggered = "triggered shield regain in the last 8s";
inline constexpr const char* kFirstPassLifeLost = "first pass life lost";
inline constexpr const char* kFirstPassShieldLost = "first pass energy shield lost";
inline constexpr const char* kSwingLosesLife = "life swing loses life";
inline constexpr const char* kNoHitDamage = "the skill deals no hit damage";
void scaleDps(SkillDpsResult& r, double share);
// A weighted mix of passes: rates by `share`, DPS figures by share x factor (a damage multiplier the pass leaves out).
struct MixPart {
    double share;
    double factor;
    const SkillDpsResult* result;
};
SkillDpsResult mixResults(const std::vector<MixPart>& parts);
// Each count a Numbed cycle holds, and its share of the time, most stacks first (Ailments.cpp).
std::vector<std::pair<double, double>> numbedShares(const BuildState::NumbedCycle& c);
// Life swinging under self-damage and Life costs, with Regain giving it back (LifeSwing.cpp). Life points; shares in %.
struct LifeLoad {
    double selfDamageShare = 0.0, selfDamageInterval = 0.0;   // % of current Life, every interval (s)
    double casts = 0.0;                                       // uses a second
    double perCastFlat = 0.0, perCastShare = 0.0;             // a flat Life cost, and % of current Life, each use
    double spiritCasts = 0.0;                                 // the Seething Spirit's casts a second (they cost your Life)
    double spiritPerCastFlat = 0.0, spiritPerCastShare = 0.0; // the same costs for each of its casts
    double perSecondShare = 0.0;                              // % of current Life a second
    bool regains = true;                                      // Regain comes (your hits, or Split Form's passive Regain)
    double spiritDelay = 0.0;                                 // the Spirit's casts begin this long into the part (s)
    double restoreShare = 0.0, restoreEvery = 0.0;            // % of the missing Life restored, every interval (s)
    const Defences* rates = nullptr;                          // its `losses` and `restores` of Life as well, each at its `every`
    double lowBelow = 35.0, lowWindow = 0.0;                  // Low Life is under this %; LifeSwing::enteredShare's seconds
};
struct LifeSwing {
    double missingPercent = 0.0;       // average Missing Life, % of Max Life (sealed Life counts as missing)
    double averageLife = 0.0;          // average current Life
    double consumedPerSecond = 0.0;    // Life consumed a second (costs; not self-damage)
    double selfDamagePerSecond = 0.0;  // Life taken by self-damage a second
    double lowShare = 0.0;             // share of the time at Low Life (under 35% of Max Life)
    double fullShare = 0.0;            // share of the time at Full Life (95% of Max Life or more)
    double enteredShare = 0.0;         // share of the time within LifeLoad::lowWindow of falling into Low Life
};
LifeSwing lifeSwing(const Defences& d, const LifeLoad& load);
// The Berserk cycle's two parts, one after the other, as one swing: {build-up, Berserk}.
std::pair<LifeSwing, LifeSwing> lifeCycle(const Defences& d, const LifeLoad& a, double secondsA, const LifeLoad& b, double secondsB);
// The same swing over a dummy run (the Dummy tab), from full Life at the start of `a`: Life at the end of each frame
// (`fps` a second). `a` lasts `secondsA`, then `b` `secondsB`, over and over; a part of 0 s is skipped.
// `firstA`: the first `a`'s length (Rage starts at 90, so the first build-up is short).
std::vector<double> lifeTimeline(const Defences& d, const LifeLoad& a, double secondsA, const LifeLoad& b, double secondsB,
                                 double seconds, int fps, double firstA);
SkillDpsResult calculateMainOnly(const BuildState& build);
SkillDpsResult calculateWithCastShares(const BuildState& build);
void blendShares(SkillDpsResult& r, const std::vector<std::pair<double, SkillDpsResult>>& parts);
SkillDpsResult calculateMagazine(const BuildState& build);   // Magazine.cpp
SkillDpsResult calculateUncapped(const BuildState& build);   // Vendetta.cpp
SkillDpsResult magusGrowthAveraged(const BuildState& build);   // Magi.cpp

// Free functions of the family files.
double skillLevelDamage(const MainSkill& s);   // Hit.cpp
// An ailment taken off every `every` s and put back by a hit at this chance: how often it is not back in time, and its share of the time up.
double notPutBack(double hitsPerSecond, double chance, double every);   // Ailments.cpp
double putBackShare(double hitsPerSecond, double chance, double every);   // Ailments.cpp
std::pair<double, double> trinityHit(const DamageByType& raw, const std::array<double, kDamageTypeCount>& typeHit,
                                     const std::array<double, kDamageTypeCount>& typeCrit, double mult);   // Hit.cpp
double nourishedShare(double usesPerSecond, double interval, int gain, int maxStacks, double loss, double perStack, double* averageStacks = nullptr);   // Magi.cpp
double demolisherShare(double restore, double cycle, bool checkAtRelease, double gainEvery = 0.0);   // Sentries.cpp
// `shown`: takes the figures of the Scent Bottles' Elixirs (traitStat).
std::vector<Mod> elixirEffects(const BuildState& build, Config& cfg, Breakdown& breakdown, SkillDpsResult* shown = nullptr);   // Elixirs.cpp
// A figure of the hero trait's own, for the results panel and the Sheet; one of the same name is replaced. HeroTraits.cpp.
void traitStat(SkillDpsResult& r, const std::string& name, const std::string& value, std::vector<SheetSource> sources = {});
std::string traitPercent(double share);     // 0.273 -> "27.3%"
std::string traitSeconds(double seconds);   // "4.00 s"
void finishTraitStats(SkillDpsResult& r);   // into the Sheet, when the calculation is done
// A Curse's duration and cooldown with their bonuses, and Preparation's and its Activation Medium's "every N s" (0: none).
struct CurseTimes {
    double lasts = 0.0, cooldown = 0.0, prepare = 0.0, every = 0.0;
};
CurseTimes curseTimes(const BuildState& build, const BuildState::CurseTiming& t);   // SkillDps.cpp

inline constexpr auto characterOnly = [](const Mod& m) { return m.skillScope.empty(); };

// The burst fires on the first cast after the recharge completes; a cast landing exactly as it completes bursts
// (owner, 2026-10-30).
inline constexpr auto burstsFor = [](double recharge, double casts) {
    return casts > 0.0 ? casts / std::max(1.0, std::ceil(recharge * casts - 1e-9)) : 0.0;
};

// Counts.cpp: the next pass's "recently" counts from this one's rates.
void primeCounts(BuildState& again, const SkillDpsResult& prev);
inline constexpr const char* kCombosRecently = "combo finisher cast recently";   // Tiger's Chain
bool readsPrimedCount(const Mod& m);   // a line that reads one of them

} // namespace tob::calc
