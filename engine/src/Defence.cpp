#include "tob/Defence.h"
#include "tob/SkillDps.h"
#include "tob/Constants.h"
#include "Reach.h"

#include <algorithm>
#include <array>
#include <limits>
#include <sstream>
#include <cctype>
#include <cmath>
#include <format>
#include <string>

namespace tob {

namespace {

// tlidb: players have 50 Max Life and 40 Max Mana, +13 and +5 for every level gained.
constexpr double kBaseLife = 50.0, kLifePerLevel = 13.0;
constexpr double kBaseMana = 40.0, kManaPerLevel = 5.0;
constexpr double kEvasionPerLevel = 2.0;
// tlidb Armor, Evade, Resistance and Block.
constexpr double kArmorCap = 0.8, kArmorNonPhysicalRate = 60.0, kArmorLevelCap = 90.0;
constexpr double kEvadeCap = 0.75;
constexpr double kSpellEvasionShare = 0.6;   // owner: spells reduce your Evasion by 40% by default
constexpr double kAvoidPerBlurRating = 0.25;   // % (tlidb)
constexpr double kShieldChargePerSecond = 0.2;   // of Max Energy Shield (tlidb), as HitSurvival.cpp plays it
constexpr double kAvoidCap = 0.6;            // tlidb Chance to Avoid Damage
constexpr double kDeflectionPerStack = 0.06, kBaseMaxDeflection = 4.0;   // tlidb Deflection
constexpr double kTransferLineCap = 0.6, kTransferCap = 0.9;   // tlidb Damage Transfer
constexpr double kBaseMaxResistance = 60.0, kMaxResistanceCap = 90.0;
constexpr double kBaseBlockRatio = 30.0, kBaseMaxBlockRatio = 60.0, kBlockRatioCap = 80.0, kBlockChanceCap = 100.0;
constexpr double kRegainCap = 30.0, kBaseRegainInterval = 0.5;   // tlidb Regain
constexpr double kDefaultEnemyLevel = 90.0;
constexpr double kInjuryBufferCap = 80.0;       // tlidb Injury Buffer
constexpr double kDefaultFightSeconds = 60.0;   // ASSUMED
// Enemy crits. No source gives a monster's own crit chance (tlidb, tli-dps-calc's monster table; looked 2026-12-22): 5%,
// as the owner has it (2026-12-25), unless the Config says otherwise. 150% damage: "All units", tlidb Critical Strike.
constexpr double kDefaultEnemyCritChance = 5.0, kDefaultEnemyCritDamage = 100.0 + constants::kBaseCritDamagePct;

// A monster's Accuracy at levels 1-90 (680 from 90 on): tli-dps-calc's monster table, from its CC0 data
// (data/derived/npc-reference.json, https://github.com/SheF1k/tli-dps-calc; 2026-12-02). It spans tlidb's 130-680.
constexpr std::array<double, 90> kMonsterAccuracy = {
    130, 140, 150, 160, 170, 180, 180, 180, 180, 200, 200, 200, 200, 220, 220, 220, 220, 250, 250, 250,
    250, 270, 270, 270, 270, 290, 290, 290, 290, 320, 320, 320, 320, 350, 350, 350, 350, 370, 370, 370,
    370, 390, 390, 390, 390, 420, 420, 420, 420, 440, 440, 440, 440, 460, 460, 460, 460, 490, 490, 490,
    490, 510, 510, 510, 510, 530, 530, 530, 530, 560, 560, 560, 560, 580, 580, 580, 580, 600, 600, 600,
    600, 630, 630, 630, 630, 660, 660, 660, 660, 680};

double monsterAccuracy(double level) {
    const int whole = std::clamp(static_cast<int>(std::lround(level)), 1, static_cast<int>(kMonsterAccuracy.size()));
    return kMonsterAccuracy[static_cast<std::size_t>(whole - 1)];
}

double scaled(const ModDB& db, const char* stat, double base, const EvalContext& ctx) {
    return (base + db.sum(ModType::Base, {stat}, ctx)) * (1.0 + db.sum(ModType::Increased, {stat}, ctx) / 100.0) *
           db.more({stat}, ctx);
}

// The Config with the three attributes and their sum ("per 40 stats", owner 2026-11-06) set where it leaves them unset.
Config withAttributes(const ModDB& db, Config config) {
    const EvalContext plain{0, 0, &config, "", nullptr};
    double sum = 0.0;
    for (const auto& [var, stat] : {std::pair{"strength", "Strength"}, {"dexterity", "Dexterity"}, {"intelligence", "Intelligence"}}) {
        const double value = std::floor(scaled(db, stat, 0.0, plain));   // whole numbers (owner, 2026-12-07)
        sum += value;
        if (!config.var(var)) config.vars[var] = value;
    }
    if (!config.var("stats")) config.vars["stats"] = sum;
    return config;
}

// How often the enemy's hits crit, and what a crit multiplies the hit by after Critical Strike Damage Mitigation, which
// takes its % (up to 100%) off the damage above a normal hit (tlidb). A Netherrealm map adds Rating (100 a point of
// chance, as yours) and Critical Strike Damage.
void setEnemyCrits(Defences& d, const ModDB& db, const EvalContext& ctx) {
    const Config& config = *ctx.config;
    d.enemyCritChance = db.flag("EnemyGuaranteedCrit", ctx)
                            ? 1.0
                            : std::clamp((config.varOr("enemy critical strike chance", kDefaultEnemyCritChance) +
                                          db.sum(ModType::Base, {"EnemyCritRating"}, ctx) / 100.0) / 100.0, 0.0, 1.0);
    const double extra = std::max(0.0, (config.varOr("enemy critical strike damage", kDefaultEnemyCritDamage) +
                                        db.sum(ModType::Base, {"EnemyCritDamage"}, ctx)) / 100.0 - 1.0);
    const double mitigation = std::clamp(db.sum(ModType::Base, {"CritDamageMitigation"}, ctx) / 100.0, 0.0, 1.0);
    d.enemyCritMultiplier = 1.0 + extra * (1.0 - mitigation);
}

} // namespace

// Nearby is within 6 m, Proximity within 4 m (owner, 2026-10-28): assumed unless the Config switches say the player
// stands further away; out of Nearby is out of Proximity too. Enemies inside a Solar Ring / Corona count as within 3 m
// (owner).
void setReach(Config& config, const ModDB& db) {
    if (!config.flag("enemy outside the solar ring") &&
        std::any_of(db.mods().begin(), db.mods().end(), [](const Mod& m) { return m.stat == "SolarRing"; })) {
        config.flags["not nearby the enemy"] = false;
        config.flags["not in proximity of the enemy"] = false;
    }
    // With a line that is whole within 1 m ("closeness to the enemy") and none that grows with the distance, you stand at 1 m
    // unless Config says otherwise (owner, 2026-12-26).
    const auto reads = [&](auto&& test) { return std::ranges::any_of(db.mods(), test); };
    if (!config.var("metres from the dummy") && !config.flag("distant") && !config.flag("not nearby the enemy") &&
        !config.flag("not in proximity of the enemy") && reads([](const Mod& m) { return m.per && m.per->var == "closeness to the enemy"; }) &&
        !reads([](const Mod& m) {
            return (m.per && m.per->var == "metres from the dummy") || m.stat == "FervorDistanceDamage" || m.stat == "DistanceCritRating" ||
                   m.stat == "StormSource";
        }))
        config.vars["metres from the dummy"] = 1.0;
    // Distant is 6 m away (tlidb's hover), so the distance says it (owner, 2026-12-26). Builds saved with the old "Enemy is
    // Distant" switch, or "Farther than 6 m", and no distance stand right there.
    if (!config.flags.contains("distant")) config.flags["distant"] = false;
    if (!config.var("metres from the dummy") && (config.flag("distant") || config.flag("not nearby the enemy")))
        config.vars["metres from the dummy"] = constants::kDistantMetres;
    config.flags["distant"] = config.varOr("metres from the dummy", 0.0) >= constants::kDistantMetres - 1e-9;
    // A distance set (the Config tab's Position box, owner 2026-12-09) says both, unless their own switches do.
    if (const auto metres = config.var("metres from the dummy")) {
        for (const auto& [flag, reach] : {std::pair{"not nearby the enemy", 6.0}, {"not in proximity of the enemy", 4.0}})
            if (!config.flags.contains(flag)) config.flags[flag] = *metres > reach + 1e-9;
    }
    if (config.flag("not nearby the enemy")) config.flags["not in proximity of the enemy"] = true;
    config.vars["closeness to the enemy"] =
        config.flag("not in proximity of the enemy") ? 0.0 : std::clamp((4.0 - config.varOr("metres from the dummy", 4.0)) / 3.0, 0.0, 1.0);
}

std::vector<std::string> namedCompensationStats(const std::string& skillName) {
    // Lines naming the skill ("for Steadfast") carry its lower-cased name in the stat. An item naming an aura works
    // for its Precise version too (owner), so "Precise: Steadfast" also reads the "steadfast" lines.
    std::string lower = skillName;
    std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower.starts_with("precise: ")) lower.erase(0, 9);
    std::vector<std::string> stats{"SealedManaCompensationFor:" + lower};
    // "for Spirit Magus Skills": the "Summon ... Magus" skills (owner).
    if (lower.starts_with("summon ") && lower.ends_with(" magus")) stats.push_back("SealedManaCompensationFor:spirit magus");
    return stats;
}

double sealedManaCompensation(const ModDB& db, const std::string& skillName, const EvalContext& skillCtx) {
    double total = db.sum(ModType::Increased, {"SealedManaCompensation"}, skillCtx);
    for (const std::string& stat : namedCompensationStats(skillName)) total += db.sum(ModType::Increased, {stat}, skillCtx);
    return total;
}

// Life Regeneration (tlidb: Life Restoration Over Time; no base rate for you): "% Life per second" of Max Life plus flat
// Life a second, times Life Regeneration Speed (increased, then each additional), as the Spirit Magi read it (owner,
// 2026-11-07). Minion lines are not yours. ASSUMED: no base regeneration.
double lifeRegeneration(const ModDB& db, const EvalContext& ctx, double maxLife) {
    if (db.flag("CannotRestoreLife", ctx)) return 0.0;
    double pct = 0.0, flat = 0.0, inc = 0.0, more = 1.0;
    for (const Mod& m : db.mods()) {
        if (m.stat != "LifeRegenPct" && m.stat != "LifeRegenFlat" && m.stat != "LifeRegenSpeed") continue;
        if ((m.requiredTags & bit(SkillTag::Minion)) || !db.applies(m, ctx)) continue;
        const double v = db.effectiveValue(m, ctx);
        if (m.stat == "LifeRegenPct") pct += v;
        else if (m.stat == "LifeRegenFlat") flat += v;
        else if (m.type == ModType::Increased) inc += v;
        else if (m.type == ModType::Additional) more *= 1.0 + v / 100.0;
    }
    return std::max(0.0, (pct / 100.0 * maxLife + flat) * (1.0 + inc / 100.0) * more);
}

double Defences::ShieldCharge::speedAt(double owned) const {
    double out = speed;
    for (const double atFull : perOwned) out *= std::max(0.0, 1.0 + atFull * std::clamp(owned, 0.0, 1.0) / 100.0);
    return out;
}

void setFightRates(Defences& d, const std::function<double(std::string_view)>& perSecond) {
    // The interval, then the next one.
    auto every = [&](const std::string& need, double interval) {
        const double rate = perSecond(need);
        return rate > 0.0 ? std::max(1e-3, interval + 1.0 / rate) : 0.0;
    };
    Defences::ShieldCharge& charge = d.shieldCharge;
    charge.startEvery = 0.0;
    for (const Defences::ShieldCharge::Start& start : charge.starts)
        if (const double s = start.need == "Time" ? start.interval : every(start.need, start.interval); s > 0.0)
            charge.startEvery = charge.startEvery > 0.0 ? std::min(charge.startEvery, s) : s;
    for (Defences::Restore& r : d.restores) r.every = r.need == "Time" ? r.interval : every(r.need, r.interval);
    for (Defences::Loss& l : d.losses) l.every = l.need == "Time" ? l.interval : every(l.need, l.interval);
}

// A restore or loss from a skill's own card or its support, whose need is "Terra" or "Link": it counts while you use that skill, so it
// is asked as that skill; you stand in your Terra (owner, 2026-11-07, Thornfield: Retribution). Written as one each second.
static bool ownSkills(const Mod& m, const ModDB& db, EvalContext ctx, std::string& need) {
    if (need == "Terra" || need == "Link") {
        ctx.skillName = m.skillScope;
        need = "Time";
    }
    return db.applies(m, ctx);
}

// Damage of a type your own gear deals you all the time, as that type's Damage Over Time (resistance and damage-taken lines; no
// Armor, ASSUMED for Void Orbs too). Trauma comes with your Critical Strikes: 4 s each, at most one (tlidb). ASSUMED: the line's
// number is its damage a second, as Base Damage is. Wilt: a stack every so many s, each for 1.5 s, up to 30.
static void addOwnDamage(Defences& d, const ModDB& db, const EvalContext& ctx) {
    constexpr double kTick = 0.1, kWiltSeconds = 1.5, kMaxWilt = 30.0;
    for (const Mod& m : db.mods()) {
        const bool trauma = m.stat == "OwnTrauma", wilt = m.stat == "OwnWilt";
        if ((!trauma && !wilt && m.stat != "OwnVoidOrbs") || !db.applies(m, ctx)) continue;
        const std::string ailment = trauma ? "Trauma" : wilt ? "Wilt" : "";
        if (!ailment.empty() && (db.flag("ImmuneTo" + ailment, ctx) || db.flag("ImmuneTo" + ailment + "Damage", ctx))) continue;
        double lasts = (wilt ? d.erosionEhp : d.physicalEhp).dotEhp;
        for (const auto& [name, ehp] : d.ailmentEhp)
            if (name == ailment) lasts = ehp;
        if (lasts <= 0.0) continue;
        const double stacks = wilt ? std::min(kMaxWilt, kWiltSeconds / std::max(0.01, std::stod(m.group))) : 1.0;
        d.losses.push_back({Defences::Loss::Pool::Damage, Defences::Loss::Of::Flat, m.value * stacks * kTick * d.ehpPool / lasts,
                            trauma ? "OwnTrauma" : "Time", kTick, trauma ? 0.0 : kTick});
    }
}

bool damagesYou(const ModDB& db, EvalContext ctx) {
    for (const Mod& m : db.mods()) {
        const bool own = m.stat == "SelfDamageCurrentLife" || m.stat == "OwnTrauma" || m.stat == "OwnWilt" || m.stat == "OwnVoidOrbs";
        const bool terra = m.stat == "PoolLoss" && m.group.starts_with("damage|") && m.group.find("|Terra|") != std::string::npos;
        if (!own && !terra && !(m.stat == "PoolLoss" && m.group.starts_with("damage|") &&
                                (m.group.find("|Time|") != std::string::npos || m.group.find("|Cast|") != std::string::npos))) continue;
        const std::string name = ctx.skillName;
        if (terra) ctx.skillName = m.skillScope;
        const bool on = m.value > 0.0 && db.applies(m, ctx);
        ctx.skillName = name;
        if (on) return true;
    }
    return false;
}

void setLosses(Defences& d, const ModDB& db, const EvalContext& ctx) {
    using Loss = Defences::Loss;
    d.losses.clear();
    for (const Mod& m : db.mods()) {
        if (m.stat == "SelfDamageCurrentLife" && !m.group.empty() && db.applies(m, ctx))   // Ritual of Offering
            d.losses.push_back({Loss::Pool::Life, Loss::Of::Current, m.value, "Time", std::stod(m.group), 0.0});
        if (m.stat != "PoolLoss") continue;
        const auto a = m.group.find('|'), b = m.group.find('|', a + 1), c = m.group.find('|', b + 1);
        std::string need = m.group.substr(b + 1, c - b - 1);
        if (!ownSkills(m, db, ctx, need)) continue;
        const std::string pool = m.group.substr(0, a), of = m.group.substr(a + 1, b - a - 1);
        d.losses.push_back({pool == "life" ? Loss::Pool::Life : pool == "shield" ? Loss::Pool::Shield : pool == "mana" ? Loss::Pool::Mana : Loss::Pool::Damage,
                            of == "max" ? Loss::Of::Max : of == "current" ? Loss::Of::Current : of == "pools" ? Loss::Of::MaxPools : Loss::Of::Flat,
                            db.effectiveValue(m, ctx), need, std::stod(m.group.substr(c + 1)), 0.0});
    }
    if (d.physicalEhp.dotEhp > 0.0) addOwnDamage(d, db, ctx);   // else calculateDefences, once it knows them
}

static double lostPerSecond(const Defences& d, Defences::Loss::Pool pool, double max, double current) {
    double out = 0.0;
    for (const Defences::Loss& l : d.losses)
        if (l.pool == pool && l.every > 0.0)
            out += (l.of == Defences::Loss::Of::Flat ? l.amount : l.amount / 100.0 * (l.of == Defences::Loss::Of::Max ? max : current)) / l.every;
    return out;
}
double Defences::lostAtFull(Loss::Pool pool) const {
    // Strange Snow needs Full Life, 95% (tlidb Life): sealed past 5% you never are.
    if (pool == Loss::Pool::Life && unsealedLife < 0.95 * maxLife) return 0.0;
    double share = 0.0;
    for (const Loss& l : losses)
        if (l.pool == pool && l.need == "Full") share = std::max(share, l.amount / 100.0);
    return std::min(share, 1.0);
}
double Defences::lifeLoss(double left) const { return lostPerSecond(*this, Loss::Pool::Life, maxLife, unsealedLife * left); }
double Defences::shieldLoss(double left) const { return lostPerSecond(*this, Loss::Pool::Shield, maxEnergyShield, maxEnergyShield * left); }

double Defences::manaLoss() const { return lostPerSecond(*this, Loss::Pool::Mana, maxMana, unsealedMana); }

void setRestores(Defences& d, const ModDB& db, const EvalContext& ctx) {
    using Restore = Defences::Restore;
    d.restores.clear();
    for (const Mod& m : db.mods()) {
        if ((m.stat != "Restore" && m.stat != "NumbedLifeRestore") || (m.requiredTags & bit(SkillTag::Minion))) continue;
        if (m.stat == "NumbedLifeRestore" && !db.applies(m, ctx)) continue;
        const double amount = db.effectiveValue(m, ctx);
        if (amount <= 0.0 || m.group.empty()) continue;
        if (m.stat == "NumbedLifeRestore") {   // Backup Power: "3% Missing Life and Energy Shield", its group the interval
            for (const Restore::Pool pool : {Restore::Pool::Life, Restore::Pool::Shield})
                d.restores.push_back({pool, Restore::Of::Missing, amount, "Numbed", std::stod(m.group), 0.0});
            continue;
        }
        const auto a = m.group.find('|'), b = m.group.find('|', a + 1), c = m.group.find('|', b + 1);
        const std::string pool = m.group.substr(0, a), of = m.group.substr(a + 1, b - a - 1);
        std::string need = m.group.substr(b + 1, c - b - 1);
        if (!ownSkills(m, db, ctx, need)) continue;
        d.restores.push_back({pool == "life" ? Restore::Pool::Life : pool == "shield" ? Restore::Pool::Shield : Restore::Pool::Mana,
                              of == "max" ? Restore::Of::Max : of == "missing" ? Restore::Of::Missing : Restore::Of::Flat, amount, need,
                              std::stod(m.group.substr(c + 1)), 0.0});
    }
}

namespace {
double restoredPerSecond(const Defences& d, Defences::Restore::Pool pool, double max, double missing) {
    double out = 0.0;
    for (const Defences::Restore& r : d.restores) {
        if (r.pool != pool || r.every <= 0.0) continue;
        out += (r.of == Defences::Restore::Of::Flat ? r.amount : r.amount / 100.0 * (r.of == Defences::Restore::Of::Max ? max : missing)) / r.every;
    }
    return out;
}
} // namespace

double Defences::manaRestored() const { return restoredPerSecond(*this, Restore::Pool::Mana, maxMana, 0.0); }

double regainSeconds(double interval) { return std::max(1.0 / constants::kFramesPerSecond, interval); }

// Missing Life counts what is sealed (tlidb Life Regain).
double Defences::lifeRecovery(double missing) const {
    if (cannotRestoreLife) return 0.0;
    const double gone = sealedLife + unsealedLife * missing;
    const bool regains = maxLife > 0.0 && (maxLife - gone) / maxLife * 100.0 < lifeRegainBelow;
    const double regain = regains ? (lifeRegain + lifeRegainAsRestoration) / 100.0 *
                                        (gone + (lifeRegainFromShield ? maxEnergyShield * missing : 0.0)) / regainSeconds(lifeRegainInterval)
                                  : 0.0;
    return lifeRegenPerSecond + regain + restoredPerSecond(*this, Restore::Pool::Life, maxLife, gone);
}

double Defences::shieldRecovery(double missing) const {
    if (maxEnergyShield <= 0.0) return 0.0;
    const double gone = maxEnergyShield * missing;
    return (shieldRegain + shieldRegainAsRestoration) / 100.0 *
               (gone + (shieldRegainFromLife ? sealedLife + unsealedLife * missing : 0.0)) / regainSeconds(shieldRegainInterval) +
           restoredPerSecond(*this, Restore::Pool::Shield, maxEnergyShield, gone);
}

void setShieldCharge(Defences& d, const ModDB& db, const EvalContext& ctx) {
    static const std::string kOwned = "energy shield currently";
    d.energyShieldChargeSpeedMultiplier = std::max(0.0, scaled(db, "EnergyShieldChargeSpeed", 1.0, ctx));
    d.energyShieldChargeIntervalMultiplier = std::max(0.0, scaled(db, "EnergyShieldChargeInterval", 1.0, ctx));
    Defences::ShieldCharge& c = d.shieldCharge = {};
    Config config = *ctx.config;
    EvalContext at = ctx;
    at.config = &config;
    config.vars[kOwned] = 0.0;
    c.speed = std::max(0.0, scaled(db, "EnergyShieldChargeSpeed", 1.0, at));
    config.vars[kOwned] = 100.0;
    for (const auto& line : db.contributions(ModType::Additional, {"EnergyShieldChargeSpeed"}, at))
        if (line.mod->per && line.mod->per->var == kOwned) c.perOwned.push_back(line.value);
    c.startsOnLow = db.flag("ShieldChargeOnLow", ctx);
    c.firmBelow = std::clamp(db.sum(ModType::Base, {"ShieldChargeFirmBelow"}, ctx) / 100.0, 0.0, 1.0);
    for (const Mod& m : db.mods()) {
        if (m.stat == "ShieldChargeFirm" && db.applies(m, ctx)) c.firmSeconds = std::max(c.firmSeconds, m.value);
        if (m.stat == "ShieldChargeStart" && db.applies(m, ctx)) c.starts.push_back({m.group, m.value});
    }
    c.startsOnBlock = db.flag("ShieldChargeOnBlock", ctx);
}

double shieldFromMana(double maxMana, const Mod& line, double percent) {
    const double share = maxMana * percent / 100.0;
    return line.group.empty() ? share : std::min(share, std::stod(line.group));
}

// Magister's Dirge loses 40% of Energy Shield each time it is full, Witch's Cauldron all of it: the seconds until it is full again,
// at the Charge Speed on the way (0: nothing takes it). ASSUMED: it goes on charging, and no hit takes more.
static double fullShieldEvery(const ModDB& db, const EvalContext& ctx) {
    double lost = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "PoolLoss" && m.group.starts_with("shield|max|Full") && db.applies(m, ctx)) lost = std::max(lost, m.value / 100.0);
    Defences d;
    setShieldCharge(d, db, ctx);
    return lost > 0.0 ? lost / (kShieldChargePerSecond * std::max(1e-9, d.shieldCharge.speedAt(1.0 - lost / 2.0))) : 0.0;
}

// "-36% Ignite Effect received", and Numbed, Paralysis, Slow and Weaken alike: that much weaker on you, Ignite's Scorch too, and at
// -100% you are immune. "Effects of Control Effects received +50%" is for every crowd control effect and adds to an effect's own
// line (owner, 2026-12-25).
double Defences::received(std::string_view effect) const {
    const auto at = std::ranges::find(effectsReceived, effect, &EffectReceived::effect);
    return at == effectsReceived.end() ? 1.0 : at->share;
}

static void setEffectsReceived(Defences& d, const ModDB& db, const EvalContext& ctx) {
    static constexpr std::pair<const char*, bool> kEffects[] = {   // crowd control (tlidb) or not
        {"Ignite", false}, {"Numbed", false}, {"Frostbite", true}, {"Weaken", true}, {"Blinding", true}, {"Paralysis", true}, {"Slow", true}, {"Crowd Control", false}};
    d.effectsReceived.clear();
    auto percent = [&](std::string name) {
        std::ranges::transform(name, name.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        double sum = 0.0;
        for (const Mod& m : db.mods())
            if ((m.stat == "EffectReceived" || (m.stat == "EffectReceivedAtHalfBlock" && d.attackBlock >= 50.0 && d.spellBlock >= 50.0)) && m.group == name && db.applies(m, ctx))
                sum += db.effectiveValue(m, ctx);
        return sum;
    };
    const double all = percent("crowd control");
    for (const auto& [name, control] : kEffects) {
        const double own = percent(name), total = own + (control ? all : 0.0);
        if (own != 0.0 || total != 0.0) d.effectsReceived.push_back({name, std::max(0.0, 1.0 + total / 100.0), own != 0.0});
    }
}

// The ailments kept off you, for the Main tab: no ailment on you is worked out.
void setAilmentAvoidance(Defences& d, const ModDB& db, const EvalContext& ctx) {
    d.immunities.clear();
    const double avoidance = db.sum(ModType::Base, {"AvoidElementalAilments"}, ctx) +
                             db.sum(ModType::Base, {"AvoidElementalAilmentsPerErosion"}, ctx) * std::max(0.0, d.erosion.effective);
    d.ailmentAvoidance = std::clamp(avoidance, 0.0, 100.0);
    d.excessAilmentAvoidance = std::max(0.0, avoidance - 100.0);
    static constexpr std::pair<const char*, const char*> kImmunities[] = {
        {"ImmuneToElementalAilments", "Elemental Ailments"}, {"ImmuneToIgnite", "Ignite"}, {"ImmuneToFrostbite", "Frostbite"},
        {"ImmuneToFreeze", "Freeze"}, {"ImmuneToNumbed", "Numbed"}, {"ImmuneToTrauma", "Trauma"}, {"ImmuneToWilt", "Wilt"},
        {"ImmuneToIgniteDamage", "Ignite Damage"}, {"ImmuneToTraumaDamage", "Trauma Damage"}, {"ImmuneToWiltDamage", "Wilt Damage"},
        {"ImmuneToCrowdControl", "Crowd Control"}, {"ImmuneToWeaken", "Weaken"}, {"ImmuneToBlinding", "Blinding"},
        {"ImmuneToBlindingAndWeaken", "Blinding and Weaken"}, {"ImmuneToParalysis", "Paralysis"}, {"ImmuneToSlow", "Slow"},
        {"ImmuneToParalysisAndSlow", "Paralysis and Slow"}, {"ImmuneToTaunt", "Taunt"}, {"ImmuneToCurses", "Curses"}};
    setEffectsReceived(d, db, ctx);
    for (const auto& [flag, name] : kImmunities)
        if (db.flag(flag, ctx) || d.received(name) <= 0.0) d.immunities.push_back(name);
    // Precise: Harmony and Purify, for a while after each cast of their Restoration Skill.
    for (const Mod& m : db.mods()) {
        EvalContext own = ctx;
        own.skillName = m.skillScope;
        if (m.stat == "ImmuneAfterCast" && db.applies(m, own))
            d.immunities.push_back(std::format("{} (for {:g} s after {})", m.group, m.value, m.skillScope.empty() ? "a Restoration Skill" : m.skillScope));
    }
}

std::string resistanceText(const Defences::Resistance& res) {
    std::string text = std::format("{:.0f}%", res.effective);
    if (res.total > res.effective) text += std::format(" ({:.0f}%)", res.total);
    return text;
}

// Barrier (Defence.h). Its Shield takes "+25% Barrier Shield" and "Adds 0.5% of Armor to Barrier Shield"; ASSUMED: "+8% Barrier
// Absorption Rate" adds points to the 50%, and "additional Barrier Shield while the skill lasts" is left out.
static void setBarrier(Defences& d, const ModDB& db, const Config& config, const EvalContext& ctx) {
    constexpr double kShare = 0.2;
    // Webbed Arcane Headscarf: "creates a Barrier that absorbs 63% damage". ASSUMED: in place of the 50%.
    double kAbsorbs = 50.0;
    for (const Mod& m : db.mods())
        if (m.stat == "BarrierAbsorbs" && db.applies(m, ctx)) kAbsorbs = std::max(kAbsorbs, m.value);
    if (!config.flag("barrier is active") || db.flag("BarrierAbsorbsNothing", ctx)) return;   // on with a source of it (load/Config.cpp)
    d.barrierShield = std::max(0.0, (kShare * (d.maxLife + d.maxEnergyShield) + d.armor * db.sum(ModType::Base, {"ArmorToBarrier"}, ctx) / 100.0) *
                                        (1.0 + db.sum(ModType::Increased, {"BarrierShield"}, ctx) / 100.0) * db.more({"BarrierShield"}, ctx));
    d.barrierEvery = d.barrierBreaks = d.barrierBreaksBelow = 0.0;
    for (const Mod& m : db.mods()) {
        if (m.stat == "BarrierSource" && !m.group.empty() && db.applies(m, ctx))
            d.barrierEvery = d.barrierEvery > 0.0 ? std::min(d.barrierEvery, std::stod(m.group)) : std::stod(m.group);
        if (m.stat == "BarrierBreaks" && db.applies(m, ctx)) d.barrierBreaks = m.value, d.barrierBreaksBelow = std::stod(m.group);
    }
    d.barrierAbsorption = std::clamp(kAbsorbs + db.sum(ModType::Base, {"BarrierAbsorption"}, ctx), 0.0, 100.0) / 100.0;
}

// Stoneskin (tlidb: "Absorbs 70% damage taken. Cannot absorb Damage Over Time", 1,500 at level 20, for 6 s every 6 s). ASSUMED: it
// takes its share before a Barrier does, after your mitigation; a cast makes it whole again; up for less than all of the
// time, its amount counts for that share.
static void setStoneskin(Defences& d, const ModDB& db, const EvalContext& ctx) {
    d.stoneskin = std::max(0.0, db.sum(ModType::Base, {"StoneskinShield"}, ctx));
    d.stoneskinEvery = std::max(0.0, db.sum(ModType::Base, {"StoneskinEvery"}, ctx));
    for (const Mod& m : db.mods())
        if (m.stat == "StoneskinAbsorption" && db.applies(m, ctx)) d.stoneskinAbsorption = std::clamp(std::stod(m.group) / 100.0, 0.0, 1.0);
}

static std::vector<double> numbers(const std::string& group) {   // "1|2.5|..."
    std::vector<double> out;
    std::istringstream in(group);
    for (std::string part; std::getline(in, part, '|');) out.push_back(std::stod(part));
    return out;
}

static void setRestorationSkills(Defences& d, const ModDB& db, const EvalContext& ctx) {
    for (const Mod& m : db.mods()) {
        if (m.stat != "RestorationHeal" || !db.applies(m, ctx)) continue;
        const std::size_t last = m.group.rfind('|');   // then the Activation Medium's name
        const std::vector<double> part = numbers(m.group.substr(0, last));
        d.restorationSkills.push_back({m.source, part.at(0) > 0.0 ? m.value : m.value / 100.0 * d.maxLife, part.at(1), part.at(2), part.at(3), part.at(4),
                                       part.at(5), part.at(6) > 0.0, part.at(7),
                                       static_cast<RestorationTrigger::On>(static_cast<int>(part.at(8))), part.at(9), m.group.substr(last + 1),
                                       part.at(10), part.at(11)});
    }
}

// What HitSurvival.cpp plays hit by hit: Stasis Vault's delay, and what a hit that would kill you sets off.
static void setFatalSaves(Defences& d, const ModDB& db, const EvalContext& ctx) {
    for (const Mod& m : db.mods()) {
        if (m.stat == "TakenLessLeavingLow" && db.applies(m, ctx)) {
            d.leaveLowLess = m.value;
            d.leaveLowSeconds = std::stod(m.group);
        }
        if ((m.stat != "HitsHeld" && m.stat != "FatalSave") || !db.applies(m, ctx)) continue;
        const std::vector<double> part = numbers(m.group);
        if (m.stat == "HitsHeld") {
            d.held = std::clamp(m.value / 100.0, 0.0, 1.0);
            d.heldTaken = part.at(0) / 100.0;
            d.heldSeconds = part.at(1);
        } else {
            d.fatalSaves.push_back({m.value, part.at(0), part.at(1) > 0.0, part.at(2), part.at(3), part.at(4),
                                    part.size() > 6 ? part[5] : 0.0, part.size() > 6 ? part[6] : 0.0});
        }
    }
}

// Temporary Life (tlidb Life: "extra Life, taken first when you take damage, and counted in current and Max Life"). Vessel of
// Sin's follows the unsealed Life at full, for its share of the time, as other buffs after a cast. Elixir of Immortality's
// comes from the Life restored in the last 4 s at Full Life, where all of it is excess. ASSUMED: Regeneration counts as
// restored, "Current Life" leaves the sealed part out, and what follows Max Life elsewhere does not see it.
static void setTemporaryLife(Defences& d, const ModDB& db, const EvalContext& ctx) {
    for (const Mod& m : db.mods()) {
        if (m.stat == "TemporaryLife" && db.applies(m, ctx)) {
            d.temporaryLife += std::max(0.0, d.unsealedLife) * db.effectiveValue(m, ctx) / 100.0;
            d.temporaryLifeEvery = std::stod(m.group);
        }
        if (m.stat == "ExcessToTemporaryLife" && db.applies(m, ctx))
            d.temporaryLife += std::min(d.maxLife * std::stod(m.group) / 100.0, constants::kRecentlySeconds * d.lifeRecovery(0.0) * m.value / 100.0);
    }
    d.ehpPool += d.temporaryLife;
}

// Hits transferred to a Minion (Defences::transfers), the lines adding up. ASSUMED: after your mitigation, and there is always a
// Minion alive to take it. One naming a Magus (Nature's Party's Rock Magus) needs it out; ASSUMED always with Nourishment, and
// 20% with two of them out too.
static void setTransfers(Defences& d, const BuildState& build, const EvalContext& ctx) {
    double total = 0.0;
    for (const Mod& m : build.mods.mods()) {
        if (m.stat != "TakenToMinion") continue;
        if (!m.group.empty() && std::ranges::find(build.summons, m.group, &BuildState::Summon::name) == build.summons.end()) continue;
        EvalContext own = ctx;
        own.skillName = m.skillScope;   // a support's: its skill's Minions take it from you
        if (!build.mods.applies(m, own)) continue;
        const double share = std::clamp(build.mods.effectiveValue(m, own) / 100.0, 0.0, kTransferLineCap);
        d.transfers.push_back({m.group.empty() ? m.skillScope : m.group, share});
        total += share;
    }
    d.toMinion = std::min(total, kTransferCap);
    if (total > kTransferCap)
        for (Defences::Transfer& t : d.transfers) t.share *= kTransferCap / total;
}

void scaleHitsTaken(Defences& d, double factor) {
    if (factor <= 0.0) return;
    for (Defences::TypeEhp* e : {&d.physicalEhp, &d.fireEhp, &d.coldEhp, &d.lightningEhp, &d.erosionEhp}) {
        e->taken *= factor;
        for (double* hit : {&e->maxHit, &e->maxCritHit, &e->averageHit, &e->attackEhp, &e->spellEhp}) *hit /= factor;
    }
}

// Deflection (tlidb): 6% less damage taken a stack, up to 4, all used up by the next hit; stacks of one source add (owner,
// 2026-12-25, for Fortitude). Its sources, and what keeps a hit from using it up, by the time between two enemy hits; with
// that unset, only "Gains max stacks of Deflection on Evade" is known: a hit that lands meets them when the one before it was
// evaded. Averages only: the biggest hit survived is without them.
struct Deflection {
    double max = 0.0;
    bool onEvade = false;
    double gain = 0.0;     // stacks between two hits
    double kept = 0.0;     // the hits a second that do not use it up (Falling Stars, "consumes 10 stacks of Agility Blessing instead")
    double keeps = 0.0;    // Into the Night: the share of it still there at the next hit
    double without = 1.0;  // Born in the Breeze's "-24% additional damage taken when without Deflection"
    double every = 0.0;    // s between two enemy hits; 0: unset

    // The stacks a hit that lands meets on average, and the chance that it meets any.
    std::pair<double, double> met(double evade) const {
        const double landed = every > 0.0 ? (1.0 - evade) / every : 0.0;
        const double stays = std::max(keeps, landed > 0.0 ? std::min(1.0, kept / landed) : 0.0);
        double stacks = 0.0, any = 0.0;
        for (int hit = 0; hit < 400; ++hit) {
            stacks = std::min(max, evade * (onEvade ? max : stacks) + (1.0 - evade) * stays * stacks + gain);
            any = std::min(1.0, evade * (onEvade ? 1.0 : any) + (1.0 - evade) * stays * any + std::min(1.0, gain));
        }
        return {stacks, any};
    }
    // What it leaves of a hit that `without` is already in.
    double leaves(double evade) const {
        const auto [stacks, any] = met(evade);
        return without > 0.0 ? ((1.0 - any) * without + any - std::min(any, kDeflectionPerStack * stacks)) / without : 1.0;
    }
};

static Deflection deflectionOf(const ModDB& db, const EvalContext& ctx, double every) {
    Deflection out;
    out.max = kBaseMaxDeflection + db.sum(ModType::Base, {"MaxDeflection"}, ctx);
    out.onEvade = db.flag("DeflectionOnEvade", ctx);
    out.without = db.more({"TakenWithoutDeflection"}, ctx);
    out.every = every;
    if (every <= 0.0) return out;
    out.gain = every * db.sum(ModType::Base, {"DeflectionGain"}, ctx);   // mechanics/DefenceUses.cpp
    out.kept = db.sum(ModType::Base, {"DeflectionKept"}, ctx);
    if (every > constants::kRecentlySeconds && db.flag("DeflectionWhenCalm", ctx)) out.gain = out.max;
    for (const Mod& m : db.mods()) {
        if (m.stat != "DeflectionWhenHit" && m.stat != "DeflectionLasts") continue;
        if (!db.applies(m, ctx)) continue;
        if (m.stat == "DeflectionLasts") out.keeps = std::max(0.0, 1.0 - every / m.value);   // ASSUMED: the last gain is that old on average
        else if (every <= constants::kRecentlySeconds) out.gain += m.value * std::floor(every / std::stod(m.group) + 1e-9);
    }
    return out;
}

// "-36% Wilt Damage taken": what you live through of an ailment's own damage, as that type's over time. ASSUMED: "+/-X%" lines without
// "additional" add up.
static void ailmentDamage(Defences& d, const ModDB& db, const EvalContext& ctx) {
    d.ailmentEhp.clear();
    for (const auto& [name, of] : {std::pair{"Ignite", &d.fireEhp}, {"Trauma", &d.physicalEhp}, {"Wilt", &d.erosionEhp}}) {
        double plain = 1.0, more = name == std::string_view("Ignite") ? d.received("Ignite") : 1.0;
        for (const Mod& m : db.mods()) {
            if (m.stat != "AilmentDamageTaken" || m.group.front() != std::tolower(name[0]) || !db.applies(m, ctx)) continue;
            const double value = db.effectiveValue(m, ctx) / 100.0;
            if (m.type == ModType::Additional) more *= 1.0 + value;
            else plain += value;
        }
        const double lines = std::max(0.0, plain) * std::max(0.0, more);
        if (lines != 1.0) d.ailmentEhp.push_back({name, lines > 0.0 ? of->dotEhp / lines : std::numeric_limits<double>::infinity()});
    }
}

Defences calculateDefences(const BuildState& build) {
    Defences d;
    const ModDB& db = build.mods;
    // "+1% Evasion per 24 Dexterity" (Marksman): the attributes after their bonuses, as the DPS reads them
    // (Context.cpp); they read 0 here before (Killer_Sage_forking's sheet, 2026-11-11).
    Config config = withAttributes(db, build.config);
    setReach(config, db);
    if (!config.var("enemies nearby"))   // as the DPS counts them (Context.cpp)
        config.vars["enemies nearby"] = config.flag("not nearby the enemy")
                                            ? 0.0
                                            : config.varOr("enemy count", config.flag("not fighting an elite") ? 1.0 : constants::kEliteEnemyCount);
    // Lone Walker's "+2% Aura Effect per +3% Sealed Mana Compensation" is asked as each aura (its effect scope): that
    // aura's own compensation, as the DPS reads it (Context.cpp). Without it the line scaled no aura's defences.
    if (const auto spent = config.var("mana consumed per second"); spent && !config.var("mana consumed recently"))   // the first pass's
        config.vars["mana consumed recently"] = *spent * constants::kRecentlySeconds;
    const VarResolver resolver = [&](const std::string& name, const EvalContext& c) -> std::optional<double> {
        if (name == "max spell burst") return std::floor(db.sum(ModType::Base, {"MaxSpellBurst"}, c));   // "when Spell Burst is charging"
        if (name != "sealed mana compensation") return std::nullopt;
        for (const BuildState::SealedSkill& sealed : build.sealedSkills)
            if (sealed.name == c.skillName) {
                EvalContext skillCtx = c;
                skillCtx.skillTags = sealed.tags;
                return sealedManaCompensation(db, sealed.name, skillCtx);
            }
        return db.sum(ModType::Increased, {"SealedManaCompensation"}, c);
    };
    const EvalContext ctx{0, 0, &config, "", &resolver};
    const double levels = std::max(0, build.characterLevel - 1);
    d.strength = config.varOr("strength", 0.0);
    d.dexterity = config.varOr("dexterity", 0.0);
    d.intelligence = config.varOr("intelligence", 0.0);
    d.movementSpeed = config.varOr("movement speed", db.sum(ModType::Increased, {"MovementSpeed"}, ctx));

    d.maxLife = scaled(db, "MaxLife", kBaseLife + kLifePerLevel * levels, ctx);
    if (const Mod* set = db.findOverride("MaxLife", ctx)) d.maxLife = set->value;   // Shell, Unwavering Fortress
    d.maxMana = scaled(db, "MaxMana", kBaseMana + kManaPerLevel * levels, ctx);
    const bool shielded = !db.flag("EnergyShieldFixedZero", ctx) && (scaled(db, "MaxEnergyShield", 0.0, ctx) > 0.0 ||
                          db.sum(ModType::Base, {"LifeToEnergyShield", "ManaToEnergyShield", "SealedManaToEnergyShield", "SealedLifeToEnergyShield"}, ctx) > 0.0);
    d.shieldFullEvery = shielded ? fullShieldEvery(db, ctx) : 0.0;
    for (const Mod& m : db.mods())   // Witch's Cauldron, for its share of the time
        if (m.stat == "FullShieldMana" && d.shieldFullEvery > 0.0 && db.applies(m, ctx))
            d.maxMana *= 1.0 + m.value / 100.0 * std::min(1.0, std::stod(m.group) / d.shieldFullEvery);
    // Off The Beaten Track: every support's Mana Multiplier is this % instead of its card's.
    const double fixedMultiplier = db.sum(ModType::Base, {"FixedSupportManaMultiplier"}, ctx);

    for (const BuildState::SealedSkill& s : build.sealedSkills) {
        const EvalContext skillCtx{s.tags, 0, &config, s.name, nullptr};
        double multiplier = 1.0;
        for (double m : s.supportMultipliers) multiplier *= fixedMultiplier > 0.0 ? fixedMultiplier / 100.0 : m;
        const std::vector<std::string> named = namedCompensationStats(s.name);
        const double increased = sealedManaCompensation(db, s.name, skillCtx);
        const double more = named.size() > 1 ? db.more({"SealedManaCompensation", named[0], named[1]}, skillCtx)
                                             : db.more({"SealedManaCompensation", named[0]}, skillCtx);
        const double compensation = (1.0 + increased / 100.0) * more;
        const double percent = compensation > 0.0 ? s.sealedPct * multiplier / compensation : 0.0;
        const bool life = db.sum(ModType::Base, {"SealsLife"}, skillCtx) > 0.0;
        d.seals.push_back({s.name, percent, life});
        (life ? d.sealedLifePercent : d.sealedManaPercent) += percent;
    }
    // Seals from gear (Law of Greed), each source its own row.
    for (const auto& [stat, life] : {std::pair{"GearSealsMana", false}, {"GearSealsLife", true}})
        for (const auto& c : db.contributions(ModType::Base, {stat}, ctx)) {
            d.seals.push_back({c.mod->source, c.value, life});
            (life ? d.sealedLifePercent : d.sealedManaPercent) += c.value;
        }
    // A support's seal (Moon Strike: Lunar Eclipse), scoped to its skill but sealing the character's Mana. ASSUMED: as a
    // gear seal, Sealed Mana Compensation does not lower it.
    for (const Mod& m : db.mods())
        if (m.stat == "SupportSealsMana") {
            d.seals.push_back({m.source, m.value, false});
            d.sealedManaPercent += m.value;
        }
    d.manaSealNeeded = d.sealedManaPercent;
    d.lifeSealNeeded = d.sealedLifePercent;
    d.sealedManaPercent = std::min(d.sealedManaPercent, 100.0);
    d.sealedLifePercent = std::min(d.sealedLifePercent, 100.0);
    d.sealedMana = d.maxMana * d.sealedManaPercent / 100.0;
    d.sealedLife = d.maxLife * d.sealedLifePercent / 100.0;
    d.unsealedMana = d.maxMana - d.sealedMana;
    d.unsealedLife = d.maxLife - d.sealedLife;

    // "Adds 20% of Max Life to Energy Shield" and Ward's "Adds 13% of Sealed Mana/Life as Energy Shield": shares of
    // the final values, added after Energy Shield's own scaling (ASSUMED for Ward).
    double lossStacks = 1.0;
    for (const Mod& m : db.mods())
        if (m.stat == "ShieldPerFullLoss" && d.shieldFullEvery > 0.0 && db.applies(m, ctx))   // a stack for the 4 s of "recently"
            lossStacks *= std::pow(1.0 + m.value / 100.0, std::min(std::stod(m.group), constants::kRecentlySeconds / d.shieldFullEvery));
    d.maxEnergyShield = scaled(db, "MaxEnergyShield", 0.0, ctx) * lossStacks +
                        d.maxLife * db.sum(ModType::Base, {"LifeToEnergyShield"}, ctx) / 100.0 +
                        d.sealedMana * db.sum(ModType::Base, {"SealedManaToEnergyShield"}, ctx) / 100.0 +
                        d.sealedLife * db.sum(ModType::Base, {"SealedLifeToEnergyShield"}, ctx) / 100.0;
    // "Adds 100% of Max Mana as Energy Shield, up to 2000" (Cold Breath). ASSUMED: after its scaling too.
    for (const auto& c : db.contributions(ModType::Base, {"ManaToEnergyShield"}, ctx)) d.maxEnergyShield += shieldFromMana(d.maxMana, *c.mod, c.value);
    // No Loose Ends: "Your Max Energy Shield is fixed at 0" (GRosa2_Mana, 2026-12-05).
    if (db.flag("EnergyShieldFixedZero", ctx)) d.maxEnergyShield = 0.0;

    // Armor and Evasion against the attacker in Config.
    const double enemyLevel = build.config.varOr("enemy level", kDefaultEnemyLevel);
    const double accuracy = build.config.varOr("enemy accuracy", monsterAccuracy(enemyLevel));
    d.armor = std::max(0.0, scaled(db, "Armor", 0.0, ctx));
    // The 80% cap comes after the non-Physical share (owner): high enough Armor reaches it against both.
    const double armorShare = d.armor / (0.9 * d.armor + 3000.0 + 300.0 * std::min(enemyLevel, kArmorLevelCap));
    d.armorReduction = std::min(kArmorCap, armorShare);
    d.armorReductionNonPhysical = std::min(
        kArmorCap, armorShare * (kArmorNonPhysicalRate + db.sum(ModType::Base, {"ArmorNonPhysicalRate"}, ctx)) / 100.0);
    d.evasion = db.flag("EvasionFixedZero", ctx) ? 0.0 : std::max(0.0, scaled(db, "Evasion", kEvasionPerLevel * levels, ctx));
    // "+3% Evade Upper limit" (Silent Monologue) adds to the 75%; Hidden Mastery's "Unable to evade".
    Config evading = config;   // Piece for the Crown asks for the Evasion (Extremity's)
    evading.vars.try_emplace("evasion", d.evasion);
    const EvalContext evadeCtx{0, 0, &evading, "", nullptr};
    const double evadeCap =
        db.flag("CannotEvade", ctx) ? 0.0 : std::clamp(kEvadeCap + db.sum(ModType::Base, {"MaxEvade"}, evadeCtx) / 100.0, 0.0, 1.0);
    auto evade = [&](double evasion) {
        return accuracy > 0.0
                   ? std::clamp(1.0 - accuracy * 1.15 / (accuracy + 0.5 * std::pow(evasion, 0.75)), 0.0, evadeCap)
                   : 0.0;
    };
    d.evadeChance = evade(d.evasion);
    const bool noSpellPenalty = db.sum(ModType::Base, {"NoSpellEvasionPenalty"}, ctx) > 0.0;
    d.spellEvadeChance = evade(d.evasion * (noSpellPenalty ? 1.0 : kSpellEvasionShare) * db.more({"SpellEvasion"}, ctx));
    // "Lucky Evading": rolled twice, the better one kept. ASSUMED: each roll at the capped chance, as Block's.
    if (db.flag("EvasionLucky", evadeCtx))
        for (double* chance : {&d.evadeChance, &d.spellEvadeChance}) *chance = 1.0 - (1.0 - *chance) * (1.0 - *chance);
    // A Netherrealm map's "Unlucky Evasion": rolled twice, the worse one kept, as Unlucky crits are.
    if (db.flag("EvasionUnlucky", ctx)) {
        d.evadeChance *= d.evadeChance;
        d.spellEvadeChance *= d.spellEvadeChance;
    }
    // ASSUMED: "+4% chance to avoid Spell Damage" adds to it against spells, under the same 60%.
    // Blur (tlidb /cn/Tip: "each point of Blur Rating is +0.25% chance to avoid damage"), at its average Rating. ASSUMED: under
    // the same 60%, and a fixed Rating past 100 gives its points too.
    if (!db.flag("CannotAvoidDamage", ctx)) {
        const double blur = config.flag("blur") ? kAvoidPerBlurRating * config.varOr("blur rating", 0.0) : 0.0;
        const double lines = db.sum(ModType::Base, {"AvoidDamage"}, ctx);
        d.avoidChance = std::clamp((lines + blur) / 100.0, 0.0, kAvoidCap);
        d.blurAvoid = d.avoidChance - std::clamp(lines / 100.0, 0.0, kAvoidCap);
        d.spellAvoidChance = std::clamp((lines + blur + db.sum(ModType::Base, {"AvoidSpellDamage"}, ctx)) / 100.0, 0.0, kAvoidCap);
    }

    // "0.5% Elemental Resistance per 3000 Armor" reads the Armor and Evasion above.
    Config withDefences = config;
    if (!withDefences.var("armor")) withDefences.vars["armor"] = d.armor;
    if (!withDefences.var("evasion")) withDefences.vars["evasion"] = d.evasion;
    const EvalContext resistCtx{0, 0, &withDefences, "", nullptr};
    auto resistance = [&](const char* kind) {
        Defences::Resistance r;
        const std::string stat = std::string(kind) + "Resistance";
        const Mod* fixed = db.findOverride(stat, resistCtx);
        r.total = fixed ? fixed->value : db.sum(ModType::Base, {stat}, resistCtx);
        r.max = std::min(kMaxResistanceCap, kBaseMaxResistance + db.sum(ModType::Base, {"Max" + std::string(kind) + "Resistance"}, ctx));
        r.effective = std::min(r.total, r.max);
        return r;
    };
    d.fire = resistance("Fire");
    d.cold = resistance("Cold");
    d.lightning = resistance("Lightning");
    d.erosion = resistance("Erosion");
    // One For All: Cold and Lightning Resistance gain a share of Fire's. ASSUMED: of the lines' total, past the max too (where
    // the game means what applies it writes "effective"). A keystone's: the lines on Max Fire Resistance reach their max too.
    const double fireShare = d.fire.total * db.sum(ModType::Base, {"FireResistanceToColdLightning"}, resistCtx) / 100.0;
    const double maxShare = db.sum(ModType::Base, {"MaxFireResistance"}, ctx) * db.sum(ModType::Base, {"MaxFireResistanceToColdLightning"}, ctx) / 100.0;
    for (auto* res : {&d.cold, &d.lightning}) {
        res->total += fireShare;
        res->max = std::min(kMaxResistanceCap, res->max + maxShare);
        res->effective = std::min(res->total, res->max);
    }

    // Dual wielding's +30% Attack Block (SkillDps adds it for the calculation; Build.cpp sets the switch from the weapons),
    // unless Twinblade Onslaught replaces it.
    const bool dualWielding = build.config.flag("dual wielding");
    const double dualWield = dualWielding && !db.flag("NoDualWieldBlock", ctx) ? constants::kDualWieldAttackBlock : 0.0;
    // Regain, and Twinblade Onslaught's share of it as Restoration Over Time.
    const double toRestoration = std::clamp(db.sum(ModType::Base, {"RegainToRestoration"}, ctx), 0.0, 100.0) / 100.0;
    // "Double Life Regain". ASSUMED: the 30% cap comes after it.
    d.cannotRestoreLife = db.flag("CannotRestoreLife", ctx);
    // Full Load doubles both for a share of the time (load/CastEffects.cpp): the average, each part under the cap.
    const double doubled = std::clamp(db.sum(ModType::Base, {"RegainDoubled"}, ctx) / 100.0, 0.0, 1.0);
    auto regain = [&](const char* stat) {
        double value = db.sum(ModType::Base, {stat}, ctx) * db.more({stat}, ctx);
        // Alloy Covenant, United Stand: a share of the troops' Regain.
        if (const double share = db.sum(ModType::Base, {"TroopRegainToYou"}, ctx); share > 0.0) {
            const EvalContext troop{bit(SkillTag::Minion) | bit(SkillTag::SyntheticTroop), 0, &config, "", nullptr};
            const EvalContext you{0, 0, &config, "", nullptr};
            value += share / 100.0 * std::max(0.0, db.sum(ModType::Base, {stat}, troop) - db.sum(ModType::Base, {stat}, you));
        }
        return (1.0 - doubled) * std::clamp(value, 0.0, kRegainCap) + doubled * std::clamp(2.0 * value, 0.0, kRegainCap);
    };
    const double lifeRegain = d.cannotRestoreLife ? 0.0 : regain("LifeRegain");
    const double shieldRegain = regain("ShieldRegain");
    if (const double below = db.sum(ModType::Base, {"LifeRegainBelow"}, ctx); below > 0.0) d.lifeRegainBelow = below;
    d.lifeRegainFromShield = db.flag("LifeRegainFromShield", ctx);
    d.shieldRegainFromLife = db.flag("ShieldRegainFromLife", ctx);
    d.lifeRegain = lifeRegain * (1.0 - toRestoration);
    d.shieldRegain = shieldRegain * (1.0 - toRestoration);
    d.lifeRegainAsRestoration = lifeRegain * toRestoration;
    d.shieldRegainAsRestoration = shieldRegain * toRestoration;
    d.lifeRegainInterval = kBaseRegainInterval * db.more({"RegainInterval", "LifeRegainInterval"}, ctx);
    d.shieldRegainInterval = kBaseRegainInterval * db.more({"RegainInterval", "ShieldRegainInterval"}, ctx);
    // Ancestral Hate: the additional bonuses to Energy Shield's interval on Life's too, "up to -65%": those to both intervals
    // ("-50% additional Regain Interval") count a second time (a player's sheet, owner 2026-12-26: Life 0.028 s, "Hero Memories
    // x0.42" with Rebirth's -50% and the Druid's -16%).
    if (const double most = db.sum(ModType::Base, {"ShieldIntervalToLife"}, ctx); most > 0.0)
        d.lifeRegainInterval *= std::max(1.0 - most / 100.0, db.more({"RegainInterval", "ShieldRegainInterval"}, ctx));
    d.lifeRegenPerSecond = lifeRegeneration(db, ctx, d.maxLife);
    d.attackBlock = std::clamp(db.sum(ModType::Base, {"AttackBlock"}, ctx) + dualWield, 0.0, kBlockChanceCap);
    if (db.flag("CannotBlockAttacks", ctx)) d.attackBlock = 0.0;   // Arcane Shield
    // "100% of Attack Block Chance bonuses also applies to Spell Block Chance" (The Brave, Prophecy of Revelation): the
    // Attack Block lines, not dual wielding's.
    d.spellBlock = std::clamp(db.sum(ModType::Base, {"SpellBlock"}, ctx) +
                                  db.sum(ModType::Base, {"AttackBlock"}, ctx) * db.sum(ModType::Base, {"AttackBlockToSpell"}, ctx) / 100.0,
                              0.0, kBlockChanceCap);
    const double maxRatio = std::min(kBlockRatioCap, kBaseMaxBlockRatio + db.sum(ModType::Base, {"MaxBlockRatio"}, ctx));
    withDefences.vars.try_emplace("life lost", d.sealedLifePercent);
    const EvalContext blockCtx{0, 0, &withDefences, "", &resolver};
    const double ratioLines = kBaseBlockRatio + db.sum(ModType::Base, {"BlockRatio"}, blockCtx);
    const Mod* setRatio = db.findOverride("BlockRatio", ctx);   // Last Stand
    auto ratio = [&](bool equal) { return std::clamp(setRatio ? setRatio->value : ratioLines + (equal ? db.sum(ModType::Base, {"BlockRatioWhenEqual"}, ctx) : 0.0), 0.0, maxRatio); };
    // Gargoyle Horn: additional Block Chance, after the lines and dual wielding's.
    for (double* chance : {&d.attackBlock, &d.spellBlock}) *chance = std::clamp(*chance * db.more({"BlockChance"}, ctx), 0.0, kBlockChanceCap);
    // Castling: chance and ratio change places, so a block is rare and big or often and small, the same on average. ASSUMED: the
    // Block Ratio limit still holds for what becomes the chance, not for the ratio; both chances are then equal.
    if (db.flag("BlockChanceIsRatio", ctx)) {
        d.blockRatio = d.attackBlock;
        d.spellBlockRatio = d.spellBlock;
        d.attackBlock = d.spellBlock = ratio(true);
    }
    // Crosser: "Block Lucky when Tenacity Blessing is active": the block chance is rolled twice (owner, 2026-12-23). ASSUMED: up,
    // since blocking itself gives the Blessing; Config "tenacity blessing" at 0 turns it off.
    d.blockLucky = db.sum(ModType::Base, {"BlockLucky"}, ctx) > 0.0 && config.varOr("tenacity blessing", 1.0) > 0.0;
    // Cause Without Effect: the higher of the two chances is Lucky while they differ; +30% Block Ratio while they are equal.
    const bool equalBlock = std::abs(d.attackBlock - d.spellBlock) < 1e-9;
    const bool higherLucky = !equalBlock && db.sum(ModType::Base, {"HigherBlockLucky"}, ctx) > 0.0;
    d.attackBlockLucky = d.blockLucky || (higherLucky && d.attackBlock > d.spellBlock);
    d.spellBlockLucky = d.blockLucky || (higherLucky && d.spellBlock > d.attackBlock);
    if (!db.flag("BlockChanceIsRatio", ctx)) d.blockRatio = d.spellBlockRatio = ratio(equalBlock);

    // EHP. Lines that read the character's defences ("when having at least 50000 Armor") see the values above.
    Config cfg = config;
    for (const auto& [var, value] : {std::pair{"armor", d.armor}, {"evasion", d.evasion}, {"max life", d.maxLife},
                                     {"max mana", d.maxMana}, {"max energy shield", d.maxEnergyShield},
                                     {"block ratio", ratio(equalBlock)}, {"max spell burst", std::floor(db.sum(ModType::Base, {"MaxSpellBurst"}, ctx))}, {"sum of all stats", d.strength + d.dexterity + d.intelligence}})
        if (!cfg.var(var)) cfg.vars[var] = value;
    const EvalContext ectx{0, 0, &cfg, "", nullptr};

    setLosses(d, db, ectx);
    // "At Full Energy Shield, loses 40%", "Consumes 20% of Max Life ... when at Full Life": the hit meets what is always there, the pool
    // just after it. ASSUMED.
    const double keptLife = d.unsealedLife - d.lostAtFull(Defences::Loss::Pool::Life) * d.maxLife;
    const double keptShield = d.maxEnergyShield * (1.0 - d.lostAtFull(Defences::Loss::Pool::Shield));
    // "Monsters deal +15% additional damage to Life" / "... to Energy Shield" (a Netherrealm map's): that pool goes as much faster.
    const double life = std::max(0.0, keptLife) / db.more({"MonsterDamageToLife"}, ectx);
    const double shield = std::max(0.0, keptShield) / db.more({"MonsterDamageToShield"}, ectx);
    const double bypass = std::clamp(db.sum(ModType::Base, {"EnergyShieldBypass"}, ectx) / 100.0, 0.0, 1.0);
    const double beforeMana = bypass > 0.0 ? std::min(life / bypass, life + shield) : life + shield;
    const double manaFirst = std::clamp(db.sum(ModType::Base, {"ManaBeforeLife"}, ectx) / 100.0, 0.0, 1.0);
    d.energyShieldBypass = bypass;
    d.manaBeforeLife = manaFirst;
    // "+20%" and "+5% Injury Buffer" are 25% (owner's in-game test, 2026-12-22); a Kismet pair fixes it at 0.
    d.injuryBuffer = std::clamp(db.sum(ModType::Base, {"InjuryBuffer"}, ectx), 0.0, kInjuryBufferCap);
    if (const Mod* set = db.findOverride("InjuryBuffer", ectx)) d.injuryBuffer = std::clamp(set->value, 0.0, kInjuryBufferCap);
    d.enemyHitEvery = std::max(0.0, build.config.varOr("seconds between enemy hits", 0.0));
    if (const double fight = build.config.varOr("fight duration", 0.0); d.enemyHitEvery > 0.0)
        d.enemyFightSeconds = fight > 0.0 ? fight : kDefaultFightSeconds;
    setEnemyCrits(d, db, ectx);
    setBarrier(d, db, build.config, ectx);
    setStoneskin(d, db, ectx);
    setFatalSaves(d, db, ectx);
    setRestorationSkills(d, db, ectx);
    setTransfers(d, build, ectx);
    d.temporaryMana = db.sum(ModType::Base, {"TemporaryMana"}, ectx);   // DefenceStates.cpp
    const double mana = std::max(0.0, d.unsealedMana) + d.temporaryMana;
    d.ehpPool = manaFirst >= 1.0 ? beforeMana + mana
                                 : std::min(beforeMana / (1.0 - manaFirst), beforeMana + mana);

    // Bulwark (Unwavering Fortress; tlidb's Chinese page: "every 10 s, gains protection equal to 1.5% of Armor, absorbing 100% of
    // the non-True Damage taken; gained again, it is refreshed"): a pool in front of all the others. It stays until
    // spent and takes damage over time too (owner, 2026-12-25). ASSUMED: it takes damage after its mitigation, and a new one
    // replaces what is left.
    for (const Mod& m : db.mods()) {
        if (m.stat != "BulwarkFromArmor" || !db.applies(m, ectx)) continue;
        d.bulwark = std::max(d.bulwark, d.armor * m.value / 100.0);
        d.bulwarkEvery = std::stod(m.group);
    }
    d.ehpPool += d.bulwark;

    d.missingPoolsRestoreOnBlock = std::clamp(db.sum(ModType::Base, {"MissingPoolsRestoreOnBlock"}, ectx), 0.0, 100.0);

    setAilmentAvoidance(d, db, ectx);
    setShieldCharge(d, db, ectx);
    setRestores(d, db, ectx);
    setFightRates(d, [](std::string_view need) { return need == "Hit" ? std::numeric_limits<double>::infinity() : 0.0; });
    setTemporaryLife(d, db, ectx);

    d.manaRegenSpeedMultiplier = std::max(0.0, scaled(db, "ManaRegenSpeed", 1.0, ectx));

    d.currentPoolsLossOnCast = std::clamp(db.sum(ModType::Base, {"CurrentPoolsLossOnCast"}, ectx), 0.0, 100.0);

    enum Type { Physical, Fire, Cold, Lightning, Erosion, kTypes };
    static constexpr const char* kNames[kTypes] = {"physical", "fire", "cold", "lightning", "erosion"};
    static constexpr DamageType kDamage[kTypes] = {DamageType::Physical, DamageType::Fire, DamageType::Cold,
                                                   DamageType::Lightning, DamageType::Erosion};
    const double resistances[kTypes] = {0.0, d.fire.effective, d.cold.effective, d.lightning.effective, d.erosion.effective};

    // Damage taken per 1 damage of type u, after mitigation: hits meet Armor, damage over time does not.
    // Counted as Max Resistance (Frost Shield: up its share of the time) and, on average only, Reactive Rainbow's chance at each hit.
    const double asMax = std::clamp(db.sum(ModType::Base, {"MaxResistanceAsEffective"}, ectx) / 100.0, 0.0, 1.0);
    const double rainbow = std::clamp(d.excessAilmentAvoidance * db.sum(ModType::Base, {"MaxResistancePerExcessAvoidance"}, ectx) / 100.0, 0.0, 1.0);
    const double maxResistances[kTypes] = {0.0, d.fire.max, d.cold.max, d.lightning.max, d.erosion.max};
    auto mitigated = [&](int u, bool hit, bool average) {
        EvalContext tctx = ectx;
        tctx.damageTypes = bit(kDamage[u]);
        const double armor = !hit ? 0.0 : u == Physical ? d.armorReduction : d.armorReductionNonPhysical;
        const char* specific = hit ? "IncomingHitDamage" : "IncomingDotDamage";
        const double plain = 1.0 + db.sum(ModType::Increased, {"IncomingDamage", specific}, tctx) / 100.0;
        const char* origin = hit ? "OriginHitMitigation" : "OriginDotMitigation";
        const double originMitigation = std::clamp(db.sum(ModType::Base, {origin}, tctx), 0.0, 50.0) / 100.0;
        const double chance = average && u != Erosion ? 1.0 - (1.0 - asMax) * (1.0 - rainbow) : asMax;
        const double resistance = resistances[u] + chance * (maxResistances[u] - resistances[u]) - (u == Physical ? 0.0 : db.sum(ModType::Base, {"MonsterPenetration"}, tctx));   // a Netherrealm map's
        return (1.0 - armor) * (1.0 - resistance / 100.0) * std::max(0.0, plain) *
               db.more({"IncomingDamage", "TakenWithoutDeflection", specific}, tctx) * (1.0 - originMitigation) * (hit ? 1.0 - d.toMinion : 1.0);
    };
    // Where 1 damage of type t goes: "Converts X% of Physical Damage taken to Fire Damage". Over 100% in total is
    // scaled down to 100%.
    auto shares = [&](int t) {
        std::array<double, kTypes> to{};
        for (const Mod& m : db.mods()) {
            if (m.stat != "TakenConversion" || !db.applies(m, ectx)) continue;
            const auto arrow = m.group.find('>');
            if (arrow == std::string::npos || m.group.substr(0, arrow) != kNames[t]) continue;
            const std::string target = m.group.substr(arrow + 1);
            const double v = db.effectiveValue(m, ectx) / 100.0;
            if (target == "random elemental")
                for (int u : {Fire, Cold, Lightning}) to[u] += v / 3.0;
            else
                for (int u = 0; u < kTypes; ++u)
                    if (target == kNames[u]) to[u] += v;
        }
        double moved = 0.0;
        for (double v : to) moved += v;
        if (moved > 1.0)
            for (double& v : to) v /= moved;
        to[t] += std::max(0.0, 1.0 - moved);
        return to;
    };
    auto taken = [&](int t, bool hit, bool average) {
        const auto to = shares(t);
        double sum = 0.0;
        for (int u = 0; u < kTypes; ++u)
            if (to[u] > 0.0) sum += to[u] * mitigated(u, hit, average);
        return sum;
    };
    auto blocked = [](double percent, bool lucky) {   // the chance a hit is blocked
        const double miss = 1.0 - percent / 100.0;
        return 1.0 - (lucky ? miss * miss : miss);
    };
    // What a block takes off on average: the Block Ratio, and "Has a 10% chance to avoid Blocked damage" of the rest. ASSUMED:
    // a chance of its own, outside Chance to Avoid Damage's 60%.
    d.blockedAvoidChance = std::clamp(db.sum(ModType::Base, {"AvoidBlockedDamage"}, ectx) / 100.0, 0.0, 1.0);
    // Gargoyle Horn gives a share of it back as True Damage. ASSUMED: of what the block took off after the rest of your mitigation,
    // several blocks' side by side; "mitigated" is not said to be more.
    const double back = std::clamp(db.sum(ModType::Base, {"BlockedTakenBack"}, ectx) / 100.0, 0.0, 1.0);
    auto blockTakes = [&](double percent) { return (1.0 - (1.0 - percent / 100.0) * (1.0 - d.blockedAvoidChance)) * (1.0 - back); };
    // Master Escapist's 0.5 s longer is not counted.
    const Deflection deflection = deflectionOf(db, ectx, d.enemyHitEvery);
    d.deflectionMax = deflection.max;
    if (deflection.onEvade) d.deflectionLess = std::min(1.0, kDeflectionPerStack * deflection.max);
    d.deflectionHeld = deflection.met(d.evadeChance).first;
    d.deflectedHits = d.enemyHitEvery > 0.0 ? deflection.leaves(0.0) : 1.0;
    const double attackAvoid = (1.0 - d.evadeChance) * (1.0 - d.avoidChance) * (1.0 - blocked(d.attackBlock, d.attackBlockLucky) * blockTakes(d.blockRatio)) *
                               deflection.leaves(d.evadeChance);
    const double spellAvoid = (1.0 - d.spellEvadeChance) * (1.0 - d.spellAvoidChance) *
                              (1.0 - blocked(d.spellBlock, d.spellBlockLucky) * blockTakes(d.spellBlockRatio)) * deflection.leaves(d.spellEvadeChance);
    // The biggest normal hit and the biggest one that crits, whatever the chance (the Main tab's button picks, owner
    // 2026-12-22); many hits take the average.
    const double critAverage = 1.0 + d.enemyCritChance * (d.enemyCritMultiplier - 1.0);
    auto ehp = [&](int t) {
        Defences::TypeEhp e;
        e.taken = taken(t, true, false);
        const double usual = e.taken > 0.0 ? taken(t, true, true) / e.taken : 1.0;   // an average hit against the biggest one's
        e.maxHit = e.taken > 0.0 ? d.withBarrier(d.ehpPool) / e.taken : std::numeric_limits<double>::infinity();
        e.maxCritHit = e.maxHit / d.enemyCritMultiplier;
        e.averageHit = e.maxHit / critAverage;
        e.attackEhp = attackAvoid * usual > 0.0 ? e.maxHit / critAverage / (attackAvoid * usual) : std::numeric_limits<double>::infinity();
        e.spellEhp = spellAvoid * usual > 0.0 ? e.maxHit / critAverage / (spellAvoid * usual) : std::numeric_limits<double>::infinity();
        const double dot = taken(t, false, true);
        e.dotEhp = dot > 0.0 ? d.ehpPool / dot : std::numeric_limits<double>::infinity();
        return e;
    };
    d.physicalEhp = ehp(Physical);
    d.fireEhp = ehp(Fire);
    d.coldEhp = ehp(Cold);
    d.lightningEhp = ehp(Lightning);
    d.erosionEhp = ehp(Erosion);
    ailmentDamage(d, db, ectx);
    addOwnDamage(d, db, ectx);
    return d;
}

std::pair<double, double> Defences::restorationOnBlock(double lifeHeadroom, double shieldHeadroom) const {
    const double share = missingPoolsRestoreOnBlock / 100.0;
    return {std::clamp(lifeHeadroom, 0.0, std::max(0.0, unsealedLife)) * share,
            std::clamp(shieldHeadroom, 0.0, std::max(0.0, maxEnergyShield)) * share};
}

std::pair<double, double> Defences::poolLossOnCast(double currentLife, double currentShield) const {
    const double share = currentPoolsLossOnCast / 100.0;
    return {std::clamp(currentLife, 0.0, std::max(0.0, unsealedLife)) * share,
            std::clamp(currentShield, 0.0, std::max(0.0, maxEnergyShield)) * share};
}

// A moved-from one keeps an object of its own, so its `defences` can still be read and assigned.
OwnDefences::OwnDefences() : own_(std::make_unique<Defences>()), defences(*own_) {}
OwnDefences::OwnDefences(const OwnDefences& other) : own_(std::make_unique<Defences>(other.defences)), defences(*own_) {}
OwnDefences::OwnDefences(OwnDefences&& other) : own_(std::make_unique<Defences>(std::move(other.defences))), defences(*own_) {}
OwnDefences& OwnDefences::operator=(const OwnDefences& other) {
    defences = other.defences;
    return *this;
}
OwnDefences& OwnDefences::operator=(OwnDefences&& other) {
    defences = std::move(other.defences);
    return *this;
}
OwnDefences::~OwnDefences() = default;

} // namespace tob
