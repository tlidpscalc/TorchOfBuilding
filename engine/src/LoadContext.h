#pragma once
// The state of loading one build. loadBuild (Build.cpp) makes a LoadContext from the build file and runs its steps in
// order (LoadContext::run), one source at a time. Each step is a member function in its source's file under load/;
// the members below are the values the steps share, grouped by the file of the step that sets them. A step sees
// every line and Config value the steps before it loaded (skills last: their levels count every "+X Skill Level"
// mod): docs/engine/load-pipeline.md lists what each step reads and writes.

#include "NoInline.h"
#include "ParserRegex.h"
#include "tob/Build.h"
#include "tob/GameData.h"

#include "tob/ModParser.h"
#include "tob/Talents.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <functional>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <stdexcept>

namespace tob::load {

// Every line of a build is asked by each of these patterns on every load, and most cannot match it (ParserRegex.h).
using parser::Re;
using parser::rxMatch;
using parser::rxReplace;
using parser::rxSearch;

constexpr int kBaseSkillLevel = 20;
// Canvas (Noble/Magnificent) supports: separate additional damage by star level 1..5 (confirmed).
constexpr double kCanvasStarDamage[] = {0.0, 0.0, 4.0, 8.0, 14.0, 20.0};

// Each Origin and the summon skill that gives it; while you have it the Config flag kOriginFlag + its name is on.
inline constexpr std::pair<const char*, const char*> kOriginSummons[] = {{"thunder", "Summon Thunder Magus"},
    {"fire", "Summon Fire Magus"}, {"ice", "Summon Frost Magus"}, {"rock", "Summon Rock Magus"}, {"erosion", "Summon Erosion Magus"}};
inline constexpr const char* kOriginFlag = "affected by origin of ";

struct LineOptions {
    std::string scope;          // skill the mods are limited to (empty = global)
    double multiplier = 1.0;    // talent points
    std::string effectStat;     // e.g. AuraEffect, CurseEffect
    std::string effectScope;
    std::string condition;      // a flag every mod also needs (a skill triggered "while standing still")
    int minions = 1;            // a Module's max minions, for Weakness Infiltration's per-minion debuff (game bug)
};

// StrongestCopy.cpp: a skill's effects on average, by stat; the share of the time an effect renewed every `renewed` s is up.
using Effects = std::map<std::string, double>;
double strongerBy(const Effects& a, const Effects& b);
double upShare(double lasts, double renewed);

struct CommandBurst {
    double amount, interval;
    std::string skill;   // the skill whose cast gives it
};

// Build.cpp: the helpers the steps share.
void addLine(BuildState& b, const std::string& text, const std::string& source, const LineOptions& o = {});
void addLines(BuildState& b, const nlohmann::json& lines, const std::string& source, const LineOptions& o = {});
void ailmentsTakeTheirOwnLine(BuildState& b, std::size_t first);
void alliesToo(BuildState& b, std::size_t first);   // Follower.cpp
// j[key] read in place (an empty array when missing); j must outlive the reference, so pass a named json, never a
// temporary (a range-for over arr(tmp(), ...) would read a destroyed object).
const nlohmann::json& arr(const nlohmann::json& j, const char* key);
const nlohmann::json& obj(const nlohmann::json& j, const char* key);   // the same, an empty object when missing
TagMask cardTags(const nlohmann::json& card);
// A slot's skill tags with those its supports give or take ("becomes a Channeled Skill"; Skills.cpp).
TagMask slotTags(const GameData& data, const nlohmann::json& card, const nlohmann::json& supports);
bool playersOwn(const std::string& name, const nlohmann::json& card);   // Skills.cpp: a skill a hero of any kind can slot
nlohmann::json levelText(const nlohmann::json& card, int level);
// The build as read with the base trait switched off: its picks moved out of `traits.nodes` (Hero.cpp). `build` itself
// when it is on; else `copy`, filled.
const nlohmann::json* withPicksOff(const GameData& data, const nlohmann::json& build, nlohmann::json& copy);
bool slotUsed(const nlohmann::json& slot);   // Skills.cpp: you use the slotted skill yourself
bool firstCore(BuildState& b, const std::string& name, const std::string& source, bool report = true);
// "<Aura> gains an additional (base) effect: <line>": kept for the Aura's own lines; false for any other line.
bool auraExtra(BuildState& b, const GameData& data, const std::string& line, const std::string& source);

// "110.0%" -> 1.1, "50%" -> 50.
inline constexpr auto percentStat = [](const nlohmann::json* card, const char* key, double fallback) {
    if (!card || !card->contains("stats") || !(*card)["stats"].contains(key)) return fallback;
    try { return std::stod((*card)["stats"][key].get<std::string>()); } catch (...) { return fallback; }
};

struct LoadContext {
    LoadContext(const GameData& d, const nlohmann::json& j, BuildState& out) : data(d), build(j), b(out) {}
    void run();   // Build.cpp: the steps, in order

    struct EmpowerBuff {
        std::string name;
        TagMask tags;
        nlohmann::json lines;
        double duration, cooldown;
        std::string condition;   // a gear trigger's ("while standing still")
        bool warcry = false;     // a Warcry's buff ("Casts the skill and lets out a Warcry:")
        bool triggered = false;  // given by a line, not slotted
        bool fixedTimes = false;    // its duration is a line's own ("for 5s"), not the skill's (Twin Cities)
        double minInterval = 0.0;   // a gear trigger's cooldown or interval: the buff comes back no sooner
        double cooldownFloor = 0.0, cooldownCeiling = 0.0;   // the card's limits (cooldownLimits)
        // Harmonious Field: "+33% additional Empower Effect for this skill for every 1 channeled stack" and "+3s
        // duration" when channelled to max (owner, 2026-10-30: always to max, 5 + Max Channeled Stacks).
        double effectPerStack = 0.0, durationAtMax = 0.0;
        double afflictionPerSecond = 0.0;   // what the skill's own Damage Over Time inflicts (Black Hole)
        // Cast by hand (owner, 2026-11-10: not by an Activation Medium, a trigger or Preparation), and its card's Cast Speed
        // (casts a second; 0: no cast animation, cast_animation_owner.json).
        bool handCast = false;
        double cardCastSpeed = 0.0;
        std::string medium;   // the Activation Medium in its first support slot, if any (SkillDps renews event Media)
        double restoresLife = 0.0, restoresWithin = 0.0;   // Resurrection Warcry's "Restores 1160 Life within 4s"
        RestorationTrigger restoresOn;
        double costsLife = 0.0;   // Bull's Rage: "Mana Cost 15%", "This skill costs Life instead of Mana"
        bool defensive = false;   // a Defensive skill's defensive effect and its supports' lines (readDefensive)
        std::size_t ownLines = 0;   // a Defensive skill's: how many of `lines` are its card's, the rest its supports'
        bool allies = false;        // its Euphoria is for allies, so your Minions have it too (Thunderlight Bond, Archery Bond)
    };

    // StrongestCopy.cpp: one place a skill's effect comes from.
    struct SkillCopy {
        std::string kind, family;   // "curse", "aura", "focus", "origin"; a skill and its Precise version are one family
        std::string name;           // as its supports and lines name it
        std::string source;         // its lines' source
        std::string effectStat;     // only its lines this scales (empty: all of them)
        bool slotted = false;
        bool keepsSupports = false;   // they serve the skill's own damage too
        double share = 1.0;           // of the time it is up
        std::vector<Condition> conditions;   // a line's own ("when at Full Mana")
        std::string lost;                    // what to say when an item's copy wins
    };
    std::vector<SkillCopy> copies;
    std::vector<BuildState::CurseTiming> slottedCurses;   // those a line gives too
    std::map<std::string, double> buffsUp;   // each Empower, Warcry and Defensive buff's share of the time, by skill
    struct BuffTimes {
        double duration, cycle, uptime;
    };
    BuffTimes buffTimes(const EmpowerBuff& buff, const ModDB& mods) const;   // Skills.cpp
    void dropCopy(const SkillCopy& copy, const std::string& why);
    void strongestOf(std::vector<SkillCopy>& group);
    void strongestDews();
    void strongestCopies();
    void strongestBuffs();
    bool switchedOff(const std::string& condition) const;   // Skills.cpp: a gear trigger's condition does not hold
    static void defensiveLines(BuildState& to, const EmpowerBuff& buff, double share);

    struct FocusPassive {
        nlohmann::json slot;
        int level;
        BuildState::FocusStrike strike;
    };

    const GameData& data;
    const nlohmann::json& build;   // the build file
    BuildState& b;   // the build being loaded: loadBuild's own, which it returns

    // --- Filled.cpp -----------------------------------------------------------------------------------------
    void filledValues();

    // --- Config.cpp -----------------------------------------------------------------------------------------
    nlohmann::json cfg;
    void readConfig();
    void enemyConfig();
    void extraLines();
    void ignitedSelf();
    void forcedMovement();
    void situationFlags();
    void recentlyLines();
    void dualWielding();
    void shielded();
    void lifeAndManaStates();
    void supportSlotEnergy();

    // --- Gear.cpp -------------------------------------------------------------------------------------------
    double energy{};
    const nlohmann::json& wornItems = arr(build, "items");
    // Each worn item's own gear defences, by slot (gearSlotDefence).
    struct GearDefence {
        std::string source;
        double energyShield = 0.0, energyShieldPct = 0.0, armor = 0.0, armorPct = 0.0, evasion = 0.0, evasionPct = 0.0, unused = 0.0;
    };
    std::map<std::string, GearDefence> gearDefence;
    void weaponConditions();
    void wornGear();
    void gearSlotDefence();
    void fixedWeaponStats();
    void realmBeyondReach();
    void grantedDews();

    // --- Skills.cpp -----------------------------------------------------------------------------------------
    nlohmann::json skills;
    std::string realMain;
    std::vector<EmpowerBuff> empowerBuffs;
    int auras = 0;
    std::vector<FocusPassive> focusPassives;
    bool aurasSet{};
    std::vector<CommandBurst> commandBursts;   // "Gains 19.5 Command" in a Euphoria: once per cycle (owner, 2026-11-03)
    void skillSlots();
    void focusInActiveSlots();
    void greyedSupports();
    void wrongWeaponSkills();
    void realMainSkill();
    void gearCurses();
    void auraAllies();
    void triggeredSkills();
    void gainedDefensive();
    void triggeredCurseTiming(const std::string& name, const nlohmann::json& card, int level, double cooldown);
    void activeSkillCards();
    void leavesOnEnemy(const nlohmann::json& card, const std::string& name, int level, TagMask tags);
    // Another copy of the active skill `name` gives its effects (its buff, curse, Origin, the debuff on its card): they
    // apply once (owner, 2026-12-22). A buff or curse skill's stronger copy counts (withCopiesNamed's "effects_from"). For the
    // rest the main skill's own copy counts in its pass, else the one with the plain name.
    bool effectsElsewhere(const std::string& name) const {
        if (skills.value("all_copies", false)) return false;   // withCopiesNamed is weighing them
        if (const auto from = skills.find("effects_from"); from != skills.end())
            if (const auto it = from->find(std::string(baseSkillName(name))); it != from->end()) return *it != name;
        return name != b.main.name &&
               (baseSkillName(name).size() < name.size() || baseSkillName(b.main.name) == baseSkillName(name));
    }
    void mainSkillTags();
    void elixirSkills();
    void passiveSkills();
    void auraCount();
    Mod warcryHeal(const EmpowerBuff& buff, double cycle, const EvalContext& ctx) const;
    void empowerUptime();
    // CastEffects.cpp: what a cast gives for a few seconds, averaged; called by empowerUptime with each buff's cycle.
    void ownCastEffects(const EmpowerBuff& buff, double uptime, double cycle);
    void guardBarriers();
    void barrierOnDefensive(const std::string& name, double cycle);
    void countAtShare(const std::string& flag, double share);
    void anyCastEffects(double empowerCycle, double empowerOrDefensiveCycle);
    bool inPassiveSlot(const std::string& name) const;
    void focusStrikeSkills();
    void fullBurstTrigger();
    void burstTriggerAtSpeed();
    void mainTriggers();
    void channeledSkillUses();
    void spellBurstSkillUses();
    void fullDpsNumbed();
    void otherSkillsHits();
    void otherUsedTags();
    void ownHits();
    void offshootRating();
    void activatedSupports();
    void centralizedLoading();
    void lockOn();
    void frostTerraSources();
    void shadowSwampSources();
    void intervalMedium();
    void handMobilitySkill();
    void otherSentries();
    void stillAttackWillpower(nlohmann::json& supports);
    void instructions();
    EmpowerBuff readEmpower(const nlohmann::json& card, int level, const std::string& name, TagMask tags);
    EmpowerBuff readDefensive(const nlohmann::json& card, int level, const std::string& name, TagMask tags,
                              const nlohmann::json& supports);
    void dropEffectLines(nlohmann::json& text, const nlohmann::json& card, int level, const std::string& name, TagMask tags,
                         const nlohmann::json& supports);
    void miraculousGainSkills();   // Skills.cpp
    double preparedEvery(TagMask tags, const nlohmann::json& slot) const;   // Skills.cpp
    void handCastOf(EmpowerBuff& buff, const nlohmann::json& card, const nlohmann::json& supports);

    // --- Talents.cpp ----------------------------------------------------------------------------------------
    void talentTrees();

    // --- Hero.cpp -------------------------------------------------------------------------------------------
    void heroTraits();
    void heroMemories();
    void alternateSpacetime();
    void specialAmmoSlots();
    void coldPulseTrait();
    void rehansAnger();
    void seethingSpirit();   // called from rehansAnger
    void berserkStarters();   // and this
    std::shared_ptr<const BuildState> usesOnly(const std::string& name) const;

    // --- Slates.cpp -----------------------------------------------------------------------------------------
    void divinitySlates();

    // --- Pactspirits.cpp ------------------------------------------------------------------------------------
    void pactspiritLines();

    // --- Follower.cpp ---------------------------------------------------------------------------------------
    void followerLines();

    // --- Minions.cpp ----------------------------------------------------------------------------------------
    void bond();
    void syntheticTroops();
    void minionStats();
    void mergingStream();
    void spiritMagusTypes();   // Config "spirit magus types": the kinds of Spirit Magus summoned
    void naturesPartyNumbed();
    void magiOnTheMap();
    int troops(const nlohmann::json& card, int count);
};

} // namespace tob::load
