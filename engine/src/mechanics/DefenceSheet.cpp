// The Sheet's defensive part, for every build: Defense, Barrier and Recovery (owner, 2026-12-29: what is defensive goes here, also
// where the damage reads it). The last step of CalcContext::run (SkillDps.cpp), so the values are the finished defences'; the
// sources are the lines the defences read. Rows at 0 are left out.

#include "Barrier.h"
#include "CalcContext.h"
#include "NoInline.h"
#include "SheetRows.h"
#include "tob/Defence.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <tuple>

namespace tob::calc {

namespace {
const char* const kDamage = "Damage";
const char* const kDefense = "Defense";
const char* const kBarrier = "Barrier";
const char* const kRecovery = "Recovery";

std::string num(double v) { return std::format("{:.0f}", v); }
std::string seconds(double v) { return std::format("{:.3g} s", v); }

// A stat scaled as Defence.cpp's: (level base + flat) x (1 + increased) x each additional. The level base is what is
// left of the total once the lines are taken out. The row lists the flat part; bonusRows the rest.
SheetStat& scaledRow(SheetRows& w, const char* name, const char* stat, double total, const char* baseLabel, const ModDB& lines, const EvalContext& dc) {
    SheetStat& row = w.add(kDefense, name, num(total));
    if (const Mod* set = lines.findOverride(stat, dc)) {
        row.sources.push_back({set->source, num(set->value)});
        return row;
    }
    const double flat = lines.sum(ModType::Base, {stat}, dc), inc = lines.sum(ModType::Increased, {stat}, dc);
    const double scale = (1.0 + inc / 100.0) * lines.more({stat}, dc);
    if (const double levelBase = scale > 0.0 ? total / scale - flat : 0.0; baseLabel && levelBase > 0.5) row.sources.push_back({baseLabel, num(levelBase)});
    w.sources(row, lines, ModType::Base, {stat}, dc, false);
    return row;
}

// Its increased and additional lines, each a row of its own under the total as in game (a player's request, 2026-12-31).
void bonusRows(SheetRows& w, const std::string& name, const char* stat, const ModDB& lines, const EvalContext& dc) {
    if (lines.findOverride(stat, dc)) return;
    w.bonus(kDefense, name + " Bonus", lines, ModType::Increased, {stat}, dc);
    w.additional(kDefense, "Additional " + name + " Bonus", lines, {stat}, dc);
}

// Drops the rows from `first` on that hold nothing.
void dropZeros(std::vector<SheetStat>& rows, std::size_t first) {
    std::erase_if(rows, [&, i = std::size_t{0}](const SheetStat& row) mutable {
        return i++ >= first && (row.value == "0" || row.value == "-0" || row.value == "0%" || row.value == "-0%");
    });
}
} // namespace

// In the in-game Defense tab's order: resistances; Armor, Evasion, Block; Life, Energy Shield, Mana. Where a damage line reads one
// that the Config sets, the Config's value.
TOB_NOINLINE void CalcContext::defenseRows(SheetRows& w, const Defences& d, const ModDB& lines, const EvalContext& dc) {
    for (const auto& [kind, res] : {std::pair{"Fire", &d.fire}, {"Cold", &d.cold}, {"Lightning", &d.lightning}, {"Erosion", &d.erosion}}) {
        SheetStat& row = w.add(kDefense, std::string(kind) + " Resistance", resistanceText(*res));
        w.sources(row, lines, ModType::Base, {std::string(kind) + "Resistance"}, dc, true);
        row.sources.push_back({"Max Resistance", std::format("{:.0f}%", res->max)});
    }
    auto configured = [&](SheetStat& row, const char* var, double total) {
        if (const double read = cfg.varOr(var, total); std::abs(read - total) > 0.5 && appliedLineReadsVar(var)) {
            row.value = num(read);
            row.sources.push_back({"Set in Config", num(read)});
        }
    };
    configured(scaledRow(w, "Total Armor", "Armor", d.armor, nullptr, lines, dc), "armor", d.armor);
    bonusRows(w, "Armor", "Armor", lines, dc);
    w.add(kDefense, "Armor Physical Damage Mitigation", SheetRows::pct(d.armorReduction * 100.0));
    w.add(kDefense, "Armor Non-Physical Damage Mitigation", SheetRows::pct(d.armorReductionNonPhysical * 100.0));
    configured(scaledRow(w, "Total Evasion", "Evasion", d.evasion, "Character level", lines, dc), "evasion", d.evasion);
    bonusRows(w, "Evasion", "Evasion", lines, dc);
    w.add(kDefense, "Attack Evasion Rate", SheetRows::pct(d.evadeChance * 100.0));
    w.add(kDefense, "Spell Evasion Chance", SheetRows::pct(d.spellEvadeChance * 100.0));
    blockRows(w, d, lines, dc);
    // Temporary Life and Mana are counted in the max (owner, 2026-12-30).
    auto withTemporary = [&](const char* name, const char* stat, double max, double temporary, const char* source) -> SheetStat& {
        SheetStat& row = scaledRow(w, name, stat, max - temporary, "Character level", lines, dc);
        if (temporary > 0.0) {
            row.value = num(max);
            row.sources.push_back({source, std::format("{:+.0f}", temporary)});
        }
        return row;
    };
    configured(withTemporary("Total Life", "MaxLife", d.maxLife, d.temporaryLife, "Temporary Life"), "max life", d.maxLife);
    bonusRows(w, "Max Life", "MaxLife", lines, dc);
    w.add(kDefense, "Sealed Life", num(d.sealedLife));
    SheetStat& shield = scaledRow(w, "Total Energy Shield", "MaxEnergyShield", d.maxEnergyShield, nullptr, lines, dc);
    for (const auto& [stat, from, label] : {std::tuple{"LifeToEnergyShield", d.maxLife, "of Max Life"},
                                            {"SealedManaToEnergyShield", d.sealedMana, "of Sealed Mana"},
                                            {"SealedLifeToEnergyShield", d.sealedLife, "of Sealed Life"}})
        for (const auto& x : lines.contributions(ModType::Base, {stat}, dc))
            shield.sources.push_back({x.mod->source, std::format("{:+.0f} ({:g}% {})", from * x.value / 100.0, x.value, label)});
    for (const auto& x : lines.contributions(ModType::Base, {"ManaToEnergyShield"}, dc))
        shield.sources.push_back({x.mod->source, std::format("{:+.0f} ({:g}% of Max Mana)", shieldFromMana(d.maxMana, *x.mod, x.value), x.value)});
    configured(shield, "max energy shield", d.maxEnergyShield);
    bonusRows(w, "Max Energy Shield", "MaxEnergyShield", lines, dc);
    configured(withTemporary("Total Mana", "MaxMana", d.maxMana, d.temporaryMana, "Temporary Mana"), "max mana", d.maxMana);
    bonusRows(w, "Max Mana", "MaxMana", lines, dc);
    w.add(kDefense, "Temporary Mana", num(d.temporaryMana));
    w.add(kDefense, "Sealed Mana", num(d.sealedMana));
    if (d.manaBeforeLife > 0.0) {
        SheetStat& row = w.add(kDefense, "Damage taken from Mana before Life", SheetRows::pct(d.manaBeforeLife * 100.0));
        w.sources(row, lines, ModType::Base, {"ManaBeforeLife"}, dc, true);
        row.sources.push_back({"Mana left to take it", num(d.unsealedMana)});
    }
    w.add(kDefense, "Effective HP before mitigation", num(d.ehpPool));
    hitsTaken(w, d, lines, dc);
}

// What is left of a hit of each type after everything that lowers it but evading, avoiding and blocking (TypeEhp::taken; a
// player's request, 2026-12-31). Its parts are listed when all of it stays its type.
TOB_NOINLINE void CalcContext::hitsTaken(SheetRows& w, const Defences& d, const ModDB& lines, const EvalContext& dc) {
    static const Defences::Resistance kNone{};
    for (const auto& [type, e, res] : {std::tuple{"Physical", &d.physicalEhp, &kNone}, {"Fire", &d.fireEhp, &d.fire}, {"Cold", &d.coldEhp, &d.cold},
                                       {"Lightning", &d.lightningEhp, &d.lightning}, {"Erosion", &d.erosionEhp, &d.erosion}}) {
        SheetStat& row = w.add(kDefense, std::string(res == &d.erosion ? "Damage taken from an " : "Damage taken from a ") + type + " hit", SheetRows::pct(e->taken * 100.0));
        const std::string from = normalizeText(type) + ">";
        double moved = 0.0;
        for (const auto& x : lines.contributions(ModType::Base, {"TakenConversion"}, dc))
            if (x.mod->group.starts_with(from)) moved += x.value;
        if (moved > 0.0) {
            row.sources.push_back({"Taken as other damage types", SheetRows::pct(std::min(moved, 100.0))});
            continue;
        }
        const bool physical = res == &kNone;
        const double armor = 1.0 - (physical ? d.armorReduction : d.armorReductionNonPhysical), left = physical ? 1.0 : 1.0 - res->effective / 100.0;
        if (armor < 1.0) row.sources.push_back({"Armor", std::format("x{:.3f}", armor)});
        if (left != 1.0) row.sources.push_back({std::string(type) + " Resistance", std::format("x{:.3f}", left)});
        const double toMinion = 1.0 - d.toMinion;
        if (toMinion < 1.0) row.sources.push_back({"Transferred to a Minion", std::format("x{:.3f}", toMinion)});
        if (const double rest = armor * left * toMinion > 0.0 ? e->taken / (armor * left * toMinion) : 1.0; std::abs(rest - 1.0) > 5e-4)
            row.sources.push_back({"Lines that change damage taken", std::format("x{:.3f}", rest)});
    }
}

TOB_NOINLINE void CalcContext::blockRows(SheetRows& w, const Defences& d, const ModDB& lines, const EvalContext& dc) {
    {
        SheetStat& row = w.add(kDefense, "Damage Avoidance Chance", SheetRows::pct(d.avoidChance * 100.0));
        w.sources(row, lines, ModType::Base, {"AvoidDamage"}, dc, true);
        if (d.blurAvoid > 0.0) row.sources.push_back({"Blur", std::format("{:+.4g}%", d.blurAvoid * 100.0)});
    }
    if (d.spellAvoidChance != d.avoidChance) {
        SheetStat& row = w.add(kDefense, "Spell Damage Avoidance Chance", SheetRows::pct(d.spellAvoidChance * 100.0));
        w.sources(row, lines, ModType::Base, {"AvoidDamage", "AvoidSpellDamage"}, dc, true);
        if (d.blurAvoid > 0.0) row.sources.push_back({"Blur", std::format("{:+.4g}%", d.blurAvoid * 100.0)});
    }
    for (const auto& [name, stat, chance] : {std::tuple{"Attack Block Chance", "AttackBlock", d.attackBlock}, {"Spell Block Chance", "SpellBlock", d.spellBlock}}) {
        SheetStat& row = w.add(kDefense, name, SheetRows::pct(chance));
        w.sources(row, lines, ModType::Base, {stat}, dc, true);
        w.sources(row, lines, ModType::Additional, {"BlockChance"}, dc, true);
    }
    // Without any Block the base ratio says nothing, unless a line reads it.
    if (const bool read = appliedLineReadsVar("block ratio"); read || d.attackBlock > 0.0 || d.spellBlock > 0.0) {
        SheetStat& row = w.add(kDefense, "Damage Block Ratio", SheetRows::pct(read ? cfg.varOr("block ratio", d.blockRatio) : d.blockRatio));
        row.sources.push_back({"Base ratio", "30%"});
        w.sources(row, lines, ModType::Base, {"BlockRatio"}, dc, true);
    }
    for (const auto& [name, stat] : {std::pair{"Damage Taken", "IncomingDamage"}, {"Hit Damage Taken", "IncomingHitDamage"}, {"Damage Over Time Taken", "IncomingDotDamage"}}) {
        w.bonus(kDefense, name, lines, ModType::Increased, {stat}, dc);
        w.additional(kDefense, std::string("Additional ") + name, lines, {stat}, dc);
    }
    {
        SheetStat& row = w.add(kDefense, "Injury Buffer", SheetRows::pct(d.injuryBuffer));
        w.sources(row, lines, ModType::Base, {"InjuryBuffer"}, dc, true);
    }
    w.add(kDefense, "Bulwark", num(d.bulwark));
    w.add(kDefense, "Stoneskin", num(d.stoneskin));
    w.add(kDefense, "Elemental Shield", num(d.elementalShield));
    w.add(kDefense, "Temporary Life", num(d.temporaryLife));
}

// What the Barrier holds, absorbs and comes from.
TOB_NOINLINE void CalcContext::barrierRows(SheetRows& w, SkillDpsResult& out, const ModDB& lines, const EvalContext& dc) {
    const Defences& d = out.defences;
    if (d.barrierShield <= 0.0) return;
    const double inc = lines.sum(ModType::Increased, {"BarrierShield"}, dc), more = lines.more({"BarrierShield"}, dc);
    const double life = kBarrierShare * d.maxLife, shield = kBarrierShare * d.maxEnergyShield;
    double armor = 0.0;
    {
        SheetStat& row = w.add(kBarrier, "Barrier Shield", num(d.barrierShield));
        row.sources.push_back({"20% of Max Life", std::format("{:+.0f}", life)});
        if (shield >= 0.5) row.sources.push_back({"20% of Max Energy Shield", std::format("{:+.0f}", shield)});
        for (const auto& x : lines.contributions(ModType::Base, {"ArmorToBarrier"}, dc)) {
            armor += d.armor * x.value / 100.0;
            row.sources.push_back({x.mod->source, std::format("{:+.0f} ({:g}% of Armor)", d.armor * x.value / 100.0, x.value)});
        }
        if (inc != 0.0) row.sources.push_back({"Barrier Shield Bonus", std::format("{:+.4g}%", inc)});
        if (more != 1.0) row.sources.push_back({"Barrier Shield Additional Bonus", std::format("x{:.3f}", more)});
    }
    out.breakdown.add("Defences", std::format("Barrier: ({:.0f} from Life + {:.0f} from Energy Shield + {:.0f} from Armor) x{:.3f} x{:.3f} = {:.0f}",
                                              life, shield, armor, 1.0 + inc / 100.0, more, d.barrierShield));
    w.bonus(kBarrier, "Barrier Shield Bonus", lines, ModType::Increased, {"BarrierShield"}, dc);
    w.additional(kBarrier, "Barrier Shield Additional Bonus", lines, {"BarrierShield"}, dc);
    if (d.barrierAbsorption > 0.0) {
        SheetStat& row = w.add(kBarrier, "Barrier Absorption Rate", SheetRows::pct(d.barrierAbsorption * 100.0));
        const double added = lines.sum(ModType::Base, {"BarrierAbsorption"}, dc);
        row.sources.push_back({"Base ratio", SheetRows::pct(d.barrierAbsorption * 100.0 - added)});
        w.sources(row, lines, ModType::Base, {"BarrierAbsorption"}, dc, true);
        w.add(kBarrier, "Effective HP from the Barrier", num(d.withBarrier(d.ehpPool) - Defences::behind(d.ehpPool, d.stoneskin, d.stoneskinAbsorption)));
    }
    // Each source with how often it can give one; nothing beside one that comes from something the build is not known to do.
    std::vector<std::pair<std::string, double>> from = burstPace.from;
    const BarrierGains gains = barrierGains(lines, *dc.config, dc, d.enemyHitEvery > 0.0 ? 1.0 / d.enemyHitEvery : 0.0);
    if (s.barrierShare <= 0.0) from = gains.from;
    for (const Mod& m : lines.mods())
        if ((m.stat == "BarrierSource" || m.stat == "BarrierOnDefeat") && lines.applies(m, dc) &&
            std::ranges::none_of(from, [&](const auto& f) { return f.first == m.source; }))
            from.emplace_back(m.source, 0.0);
    if (!from.empty()) {
        SheetStat& row = w.add(kBarrier, "Barrier sources", std::format("{}", from.size()));
        for (const auto& [source, every] : from) row.sources.push_back({source, every > 0.0 ? "every " + seconds(every) : ""});
    }
    if (s.barrierShare <= 0.0 && !gains.none()) w.add(kBarrier, "Barrier gained again after", seconds(gains.shortest()));
}

// Damage: what sets Barrier Burst's hit and casts (owner, 2026-12-29: an offensive skill's rows stand with the damage).
TOB_NOINLINE void CalcContext::barrierBurstRows(SheetRows& w, const ModDB& lines) {
    const BarrierBurstPace& p = burstPace;
    if (r.defences.barrierShield <= 0.0) {
        w.add(kDamage, "Barrier Burst is limited by", "Nothing gives you a Barrier");
        return;
    }
    {
        SheetStat& row = w.add(kDamage, "Barrier Burst base damage", num(s.barrierShare * r.defences.barrierShield));
        row.sources.push_back({"Share of the Barrier", SheetRows::pct(s.barrierShare * 100.0)});
    }
    if (p.every > 0.0) {
        w.add(kDamage, "Time between Barriers", seconds(p.every));
        SheetStat& casts = w.add(kDamage, "Barrier Burst casts per Barrier", std::format("{:g}", std::min(p.finds, p.charges)));
        casts.sources.push_back({"Charges held", std::format("{:g}", p.charges)});
        casts.sources.push_back({"Damages taken before the Barrier goes", std::format("{:g}", p.finds)});
    }
    if (p.damaged > 0.0) w.add(kDamage, "Damages taken per second", std::format("{:.3g} /s", p.damaged));
    {
        SheetStat& row = w.add(kDamage, "Barrier Burst Max Charges", std::format("{:g}", p.charges));
        row.sources.push_back({"Base", "1"});
        w.sources(row, lines, ModType::Base, {"MaxCharges"}, ctx, false);
    }
    if (p.cooldown > 0.0) {
        SheetStat& row = w.add(kDamage, "Barrier Burst cooldown", seconds(p.cooldown));
        row.sources.push_back({"Base", seconds(p.baseCooldown)});
        row.sources.push_back({"Cooldown Recovery Speed", std::format("x{:.3f}", p.baseCooldown / p.cooldown)});
    }
    if (!p.limit.empty()) w.add(kDamage, "Barrier Burst is limited by", p.limit);
}

TOB_NOINLINE void CalcContext::recoveryRows(SheetRows& w, const Defences& d, const ModDB& lines, const EvalContext& dc) {
    for (const auto& [name, stat, own, value, shown, interval] :
         {std::tuple{"Life Regain", "LifeRegain", "LifeRegainInterval", d.lifeRegain + d.lifeRegainAsRestoration, d.lifeRegainOnSheet, d.lifeRegainInterval},
          {"Energy Shield Regain", "ShieldRegain", "ShieldRegainInterval", d.shieldRegain + d.shieldRegainAsRestoration, d.shieldRegainOnSheet, d.shieldRegainInterval}}) {
        if (value <= 0.0 && shown >= 0.0) continue;
        SheetStat& row = w.add(kRecovery, name, SheetRows::pct(shown));
        w.sources(row, lines, ModType::Base, {stat}, dc, true);
        // As the game's row, without what doubles it: said here instead.
        if (value > std::max(0.0, shown) + 1e-9) row.sources.push_back({"Each Regain gives, doubled", SheetRows::pct(value)});
        SheetStat& every = w.add(kRecovery, std::string(name) + " Interval", seconds(interval));
        w.sources(every, lines, ModType::Additional, {"RegainInterval", own}, dc, true);
    }
    {
        SheetStat& row = w.add(kRecovery, "Life Regeneration per Second", num(d.lifeRegenPerSecond));
        w.sources(row, lines, ModType::Base, {"LifeRegenFlat"}, dc, false);
        w.sources(row, lines, ModType::Base, {"LifeRegenPct"}, dc, true);
        w.sources(row, lines, ModType::Increased, {"LifeRegenSpeed"}, dc, true);
        w.sources(row, lines, ModType::Additional, {"LifeRegenSpeed"}, dc, true);
    }
    if (d.maxEnergyShield > 0.0) {
        w.add(kRecovery, "Energy Shield Charge per Second", num(d.maxEnergyShield * 0.2 * d.shieldCharge.speedAt(0.0)));
        w.add(kRecovery, "Energy Shield Charge starts after", seconds(2.0 * d.energyShieldChargeIntervalMultiplier));
        for (const auto& [label, stat, multiplier] : {
                 std::tuple{"Energy Shield Charge Speed Multiplier", "EnergyShieldChargeSpeed", d.energyShieldChargeSpeedMultiplier},
                 std::tuple{"Energy Shield Charge Interval Multiplier", "EnergyShieldChargeInterval", d.energyShieldChargeIntervalMultiplier}}) {
            if (multiplier == 1.0) continue;
            auto& row = w.add(kRecovery, label, std::format("{:g}%", multiplier * 100.0));
            w.sources(row, lines, ModType::Increased, {stat}, dc, true);
            w.sources(row, lines, ModType::Additional, {stat}, dc, true);
        }
    }
    if (d.missingPoolsRestoreOnBlock > 0.0) {
        auto& row = w.add(kRecovery, "Missing Life and Energy Shield restored on block", SheetRows::pct(d.missingPoolsRestoreOnBlock));
        w.sources(row, lines, ModType::Base, {"MissingPoolsRestoreOnBlock"}, dc, true);
    }
    if (d.currentPoolsLossOnCast > 0.0) {
        auto& row = w.add(kRecovery, "Current Life and Energy Shield lost per cast", SheetRows::pct(d.currentPoolsLossOnCast));
        w.sources(row, lines, ModType::Base, {"CurrentPoolsLossOnCast"}, dc, true);
    }
}

TOB_NOINLINE void CalcContext::defenceSheet(SkillDpsResult& out) {
    const BuildState later = defenceBuild();   // Context.cpp
    Config defCfg = later.config;
    for (const auto& [var, value] : {std::pair{"armor", out.defences.armor}, {"evasion", out.defences.evasion}, {"life lost", out.defences.sealedLifePercent}})
        defCfg.vars.try_emplace(var, value);
    const EvalContext dc{0, 0, &defCfg, "", &resolver};
    std::vector<SheetStat> rows;
    SheetRows w{rows};
    defenseRows(w, out.defences, later.mods, dc);
    dropZeros(rows, 0);
    const std::size_t first = rows.size();
    barrierRows(w, out, later.mods, dc);
    recoveryRows(w, out.defences, later.mods, dc);
    dropZeros(rows, first);
    if (s.barrierShare > 0.0) {   // after the last Damage row
        std::vector<SheetStat> burst;
        SheetRows b{burst};
        barrierBurstRows(b, later.mods);
        const auto last = std::find_if(out.sheet.rbegin(), out.sheet.rend(), [](const SheetStat& row) { return row.group == kDamage; });
        out.sheet.insert(last == out.sheet.rend() ? out.sheet.end() : last.base(), std::make_move_iterator(burst.begin()), std::make_move_iterator(burst.end()));
    }
    // After the damage groups, as the game's tabs: before Other.
    const auto at = std::ranges::find_if(out.sheet, [](const SheetStat& row) { return row.group == "Other" || row.group == "Not on the in-game sheet"; });
    out.sheet.insert(at, std::make_move_iterator(rows.begin()), std::make_move_iterator(rows.end()));
}

} // namespace tob::calc
