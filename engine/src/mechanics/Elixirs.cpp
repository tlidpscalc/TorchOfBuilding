// Elixir skills (Sage).
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "Barrier.h"
#include "CalcContext.h"
#include "CastAverage.h"
#include "DpsOnly.h"
#include "Restoration.h"
#include "SheetRows.h"

namespace tob::calc {

// "+20% Cooldown Recovery Speed for Restoration Skills" (Strayed Healer's Waistguard): a Tonic's cooldown.
static double restoringCooldown(double cooldown, bool restores, const ModDB& db, const EvalContext& ctx) {
    return restores ? cooldown / std::max(0.01, 1.0 + db.sum(ModType::Increased, {"RestorationCooldownRecovery"}, ctx) / 100.0) : cooldown;
}

// What a Tonic restores a second that cannot be removed: at full Life or Mana all of it is excess (owner, 2026-12-30: Sage's base
// trait, "The Restoration Effect from Elixir Skills cannot be removed"). A recast takes the place of the restoration under way.
// Read by Elixir of Immortality only (Defence.cpp, DefenceStates.cpp).
static void tonicExcess(const BuildState::ElixirSkill& e, double casts, const ModDB& db, const EvalContext& ectx, double effect, double seconds,
                        std::vector<Mod>& out) {
    if (casts <= 0.0 || db.flag("NoRestorationSkills", ectx)) return;
    const double perSecond = effect / std::max(1.0 / casts, seconds);
    for (const auto& [stat, amount] : {std::pair{"TonicMana", e.restoresMana / 100.0}, {"TonicManaFlat", e.restoresManaFlat}})
        if (amount > 0.0) out.push_back(builtin(stat, ModType::Base, amount * perSecond, e.name));
    if (!db.flag("RestorationSticky", ectx)) return;
    for (const auto& [stat, amount] : {std::pair{"TonicExcessLife", e.restoresLife}, {"TonicExcessMana", e.restoresMana}, {"TonicExcessManaFlat", e.restoresManaFlat}})
        if (amount > 0.0) out.push_back(builtin(stat, ModType::Base, amount * perSecond, e.name));
}

// Elixir skills (Sage, owner 2026-10-28). Each Elixir gains its Charging Progress per second in full (15 make a charge)
// and is cast whenever a charge is ready (Perpetual Motion), no faster than its cooldown; a recast refreshes the
// duration, so its Elixir Effect is up min(1, casts/s x duration) of the time. Elixir Skill Effect scales everything an
// Elixir gives, its Ingredients' base effects included. Husk adds progress on Critical Strike (the main skill's crits,
// from the second pass). Pungent Stimulant Salt's prepared skill is the only installed Curse (owner). Returns the
// effects averaged over time; sets the "elixir skills cast recently" var.
// ASSUMED: the time-averaged value stands in for an effect that is on and off; Husk's crits count up to one per
// interval; "the bonus applied to Max Life or Max Mana" is the larger of their Increased bonuses; the "Skill Effect Bonus
// applied to Elixir Skills" shared with the prepared Curse is the Scent Bottle Elixir's whole multiplier above 1, as
// Increased Curse Effect, while that Elixir is up.
std::vector<Mod> elixirEffects(const BuildState& build, Config& cfg, Breakdown& breakdown, SkillDpsResult* shown) {
    std::vector<Mod> out;
    if (shown) shown->elixirRows.clear();
    if (build.elixirs.empty()) return out;
    const ModDB& db = build.mods;
    const EvalContext character{0, 0, &cfg, "", nullptr};
    const bool sage = std::ranges::any_of(build.elixirs, [](const auto& e) { return e.scentBottle || e.specialBottle; });
    double totalCasts = 0.0, bottleScale = 1.0, bottleUptime = 0.0, downtime = 1.0;
    std::vector<double> casts;
    for (const auto& e : build.elixirs) {
        const EvalContext ectx{e.tags, 0, &cfg, e.name, nullptr};
        double progress = db.sum(ModType::Base, {"ElixirChargingProgress"}, ectx);
        // Every Elixir Skill's card: "Defeating a Normal/Magic/Rare/Boss enemy grants 1/3/6/100 Charging Progress". ASSUMED: Normal ones.
        if (const double defeats = cfg.varOr("enemies defeated per second", 0.0); defeats > 0.0) {
            progress += defeats;
            breakdown.add("Buffs", std::format("{}: +{:g} Charging Progress per second (enemies defeated)", e.name, defeats));
        }
        // Tumbleweed Seed (owner, 2026-12-07): progress for every N m moved, at most once an interval; nothing while
        // standing still. Config "constantly moving" moves the whole fight at the Movement Speed (6.5 m/s base);
        // "metres moved per second" sets the pace. From the second pass on it is the first one's pace, which counts attributes and
        // buffs: neither is known yet here.
        if (e.moveProgress > 0.0 && e.moveMetres > 0.0) {
            const double pace = cfg.varOr("first pass metres per second", movePace(cfg, db, character));
            double steps = pace / e.moveMetres;
            if (e.moveInterval > 0.0) steps = std::min(steps, 1.0 / e.moveInterval);
            progress += e.moveProgress * steps;
            if (steps > 0.0)
                breakdown.add("Buffs", std::format("{}: Tumbleweed Seed, {:.2f} m/s moved, +{:g} Charging Progress per {:g} m",
                                                   e.name, pace, e.moveProgress, e.moveMetres));
        }
        if (e.huskProgress > 0.0) {
            const double crits = critRolls(cfg).value_or(0.0) * cfg.varOr("crit chance", 0.0);
            progress += e.huskProgress * std::min(e.huskInterval > 0.0 ? 1.0 / e.huskInterval : crits, crits);
        }
        // Sword Lily Leaf (owner, 2026-12-31: as Husk): your own Reaps of the first pass, at most one an interval, a "Reap 2
        // times" once. ASSUMED: a follower's Reaps give nothing; the Reaps count up to one per interval however they fall.
        if (e.leafProgress > 0.0) {
            const double reaps = cfg.varOr("reap moments per second", 0.0);
            const double gains = e.leafInterval > 0.0 ? std::min(1.0 / e.leafInterval, reaps) : reaps;
            progress += e.leafProgress * gains;
            if (gains > 0.0)
                breakdown.add("Buffs", std::format("{}: Sword Lily Leaf, +{:g} Charging Progress per Reaping, {:.2f} a second",
                                                   e.name, e.leafProgress, gains));
        }
        for (const auto& c : db.contributions(ModType::Base, {"ElixirChargingProgress"}, ectx))
            breakdown.add("Buffs", std::format("{}: +{:g} Charging Progress per second ({})", e.name, c.value, c.mod->source));
        if (e.huskProgress > 0.0)
            breakdown.add("Buffs", std::format("{}: Husk, +{:g} Charging Progress per Critical Strike, one per {:g} s",
                                               e.name, e.huskProgress, e.huskInterval));
        // Medicinal Buildup (owner, 2026-11-11): each cast gives back that share of a full charge, so a cast needs the rest.
        const double refund = std::clamp(db.sum(ModType::Base, {"ElixirChargeRefund"}, ectx) / 100.0, 0.0, 0.95);
        double rate = progress / (15.0 * (1.0 - refund));
        if (refund > 0.0)
            breakdown.add("Buffs", std::format("{}: each cast gives back {:g}% of a charge", e.name, refund * 100.0));
        if (e.cooldown > 0.0) rate = std::min(rate, 1.0 / restoringCooldown(e.cooldown, e.restoresLife + e.restoresMana + e.restoresManaFlat > 0.0, db, ectx));
        casts.push_back(rate);
        totalCasts += rate;
    }
    if (!cfg.var("elixir skills cast recently")) cfg.vars["elixir skills cast recently"] = totalCasts * constants::kRecentlySeconds;
    // "if you have cast an Elixir Skill recently" (owner, 2026-11-06): on while one gets cast, or the Config
    // counts some.
    if (!cfg.flags.contains("cast an elixir skill recently"))
        cfg.flags["cast an elixir skill recently"] = cfg.varOr("elixir skills cast recently", totalCasts) > 0.0;
    const double lifeBonus = std::max(db.sum(ModType::Increased, {"MaxLife"}, character),
                                      db.sum(ModType::Increased, {"MaxMana"}, character));
    for (std::size_t i = 0; i < build.elixirs.size(); ++i) {
        const auto& e = build.elixirs[i];
        const EvalContext ectx{e.tags, 0, &cfg, e.name, nullptr};
        const double duration = e.duration *
                                (1.0 + db.sum(ModType::Increased, {"SkillEffectDuration", "ElixirDuration"}, ectx) / 100.0) *
                                db.more({"SkillEffectDuration", "ElixirDuration"}, ectx);
        const double uptime = std::min(1.0, casts[i] * duration);
        double increased = 0.0, more = 1.0;
        SheetStat bonus{"Not on the in-game sheet", "Elixir Skill Effect: " + e.name, "", {}}, additional = bonus;   // a player's request, 2026-12-31
        additional.name = "Additional " + bonus.name;
        for (const Mod& m : db.mods()) {
            if (!db.applies(m, ectx)) continue;
            if (m.stat == "ElixirEffectFromLife") {
                const double given = std::min(m.group.empty() ? 1e9 : std::stod(m.group), m.value / 100.0 * lifeBonus);
                increased += given;
                bonus.sources.push_back({m.source, std::format("{:+.4g}%", given)});
                continue;
            }
            if (m.stat != "ElixirEffect") continue;
            if (m.group == "bottle" && !e.scentBottle && !e.specialBottle) continue;   // "from any Scent Bottle"
            double v = db.effectiveValue(m, ectx);
            if (m.group.starts_with("max|") && static_cast<double>(build.elixirs.size()) > std::stod(m.group.substr(4))) continue;
            if (m.group.starts_with("after|")) {
                const std::string rest = m.group.substr(6);
                const double n = std::stod(rest.substr(0, rest.find('|'))), t = std::stod(rest.substr(rest.find('|') + 1));
                v *= std::min(1.0, t * totalCasts / n);
            }
            if (m.type == ModType::Increased) {
                increased += v;
                bonus.sources.push_back({m.source, std::format("{:+.4g}%", v)});
            } else if (m.type == ModType::Additional) {
                more *= 1.0 + v / 100.0;
                additional.sources.push_back({m.source, std::format("{:+.4g}% additional", v)});
            }
        }
        if (shown && !tDpsOnly) {
            bonus.value = SheetRows::pct(increased);
            additional.value = SheetRows::pct((more - 1.0) * 100.0);
            shown->elixirRows.push_back(std::move(bonus));
            shown->elixirRows.push_back(std::move(additional));
        }
        const double scale = (1.0 + increased / 100.0) * more;
        // A Tonic: "This skill's Restoration Effect and Duration are also affected by Elixir Effect and Duration" (tlidb).
        // ASSUMED: the bonuses add up, one charge at most without lines for more, and it starts the fight with all of them.
        auto sum = [&](ModType type, const char* stat) { return db.sum(type, {stat}, ectx) / 100.0; };
        const double effect = 1.0 + increased / 100.0 + sum(ModType::Increased, "RestorationEffect");
        const double restores = effect * more * db.more({"RestorationEffect"}, ectx);
        const double lasts = 1.0 + (db.sum(ModType::Increased, {"SkillEffectDuration", "ElixirDuration", "RestorationDuration"}, ectx)) / 100.0;
        const double within = db.flag("RestorationInstant", ectx) ? 0.0 : e.restoresWithin * std::max(0.0, lasts) * db.more({"SkillEffectDuration", "ElixirDuration"}, ectx);
        tonicExcess(e, casts[i], db, ectx, restores, within, out);
        if (e.restoresLife > 0.0 && !db.flag("NoRestorationSkills", ectx)) {
            RestorationHeal heal{e.name, e.restoresLife * restores};
            heal.seconds = within;
            heal.every = casts[i] > 0.0 ? 1.0 / casts[i] : 0.0;
            for (const Mod& m : db.mods())
                if (m.stat == "SevereChargingProgress" && db.applies(m, ectx)) {
                    heal.severeCharge += m.value / (15.0 * (1.0 - std::clamp(db.sum(ModType::Base, {"ElixirChargeRefund"}, ectx) / 100.0, 0.0, 0.95)));
                    heal.severeEvery = std::stod(m.group);
                }
            heal.charges = 1.0 + db.sum(ModType::Base, {"MaxRestorationCharges"}, ectx);
            heal.trigger = e.restoresOn;
            heal.cooldown = std::max(restoringCooldown(e.cooldown, true, db, ectx), db.sum(ModType::Base, {"PrepareInterval"}, ectx));
            heal.atLowLife = effect > 0.0 ? 1.0 + sum(ModType::Increased, "RestorationEffectAtLow") / effect : 1.0;
            heal.sticky = db.flag("RestorationSticky", ectx);
            heal.moreTaken = db.sum(ModType::Base, {"RestorationMoreTaken"}, ectx);
            out.push_back(heal.mod());
        }
        breakdown.add("Buffs", std::format("{}: {:.2f} casts/s, lasts {:.2f} s, up {:.0f}% of the time, Elixir Skill Effect "
                                           "+{:.1f}% x{:.3f} additional = x{:.3f}{}", e.name, casts[i], duration,
                                           uptime * 100.0, increased, more, scale, e.scentBottle ? " (Basic Scent Bottle)" : e.specialBottle ? " (Special Scent Bottle)" : ""));
        // Every Elixir of a Sage's, not the Scent Bottles' alone: one at 100% read as if more charge could do nothing, while the
        // others were still short of it (a player's report, 2026-12-31). Another hero's Tonic is no trait's.
        if (shown && sage)
            traitStat(*shown, e.name + " uptime", traitPercent(uptime),
                      {{"Casts a second", std::format("{:.3g}", casts[i])}, {"Lasts", traitSeconds(duration)},
                       {"Elixir Skill Effect", std::format("x{:.3f}", scale)}});
        for (Mod m : e.effects) {
            // Razor Leaf's copy for your minions: given to them, your own copy is theirs already.
            if (m.stat == "CritHitDamage" && (m.requiredTags & bit(SkillTag::Minion)) && db.flag("ElixirsToMinions", character)) continue;
            if (m.stat == "ElixirTakenLess") {   // Resilient Moss: the limit on the scaled effect, then its share of the time
                m.value = -std::min(std::stod(m.group), m.value * scale) * uptime;
                m.stat = "IncomingDamage";
                m.type = ModType::Additional;
                m.group.clear();
                if (db.flag("ElixirsToMinions", character)) m.requiredTags |= bit(SkillTag::Minion);
                out.push_back(std::move(m));
                continue;
            }
            // An on/off effect given as a percent of the time: no Elixir Skill Effect.
            m.value *= m.stat == "InflictAllInfiltrations" ? uptime : scale * uptime;
            if (db.flag("ElixirsToMinions", character)) m.requiredTags |= bit(SkillTag::Minion);
            out.push_back(std::move(m));
        }
        for (Mod m : e.fixedEffects) {   // "not affected by the effects of Elixir Skills": up with the Elixir, unscaled
            m.value *= uptime;
            if (db.flag("ElixirsToMinions", character)) m.requiredTags |= bit(SkillTag::Minion);
            out.push_back(std::move(m));
        }
        if (e.sporeValue > 0.0) {
            const double stacks = std::min(e.sporeStacks, casts[i] * e.sporeDuration);
            Mod m = builtin("DamageTaken", ModType::Additional, e.sporeValue * scale * stacks, "Scattered Spore");
            breakdown.add("Enemy damage taken", std::format("Scattered Spore: {:.2f} stacks of +{:g}% additional damage taken, "
                                                            "x{:.3f} Elixir Skill Effect", stacks, e.sporeValue, scale));
            out.push_back(std::move(m));
        }
        if (e.scentBottle) {
            bottleScale = scale;
            bottleUptime = uptime;
        }
        downtime *= 1.0 - uptime;
    }
    // Mad Doctor's Silver-Plated Lung: Injury Buffer from each Elixir's cast, falling to 0. ASSUMED: the casts come evenly.
    for (const Mod& m : db.mods()) {
        if (m.stat != "CastEffect" || !m.group.ends_with("|elixir") || !db.applies(m, character) || totalCasts <= 0.0) continue;
        Mod given = m;
        given.stat = m.group.substr(0, m.group.find('|'));
        given.value *= castAverage(std::stod(m.group.substr(given.stat.size() + 1)), m.group.find("|fades|") != std::string::npos, 1.0 / totalCasts);
        given.group.clear();
        out.push_back(std::move(given));
    }
    // "While an Elixir Skill is active": on when one is up at least half of the time (ASSUMED).
    if (!cfg.flags.contains("elixir skill active")) cfg.flags["elixir skill active"] = downtime <= 0.5;
    // Pungent Stimulant Salt's Empower share: its own multiplier on each installed Empower skill's effect (owner,
    // 2026-10-30). ASSUMED, like the Curse share: prepared while the Scent Bottle Elixir is up, whichever skill the
    // random pick takes.
    for (const Mod& share : db.mods()) {
        if (share.stat != "PreparedEffectShare" || !share.group.starts_with("empower|") || !db.applies(share, character)) continue;
        bool prepares = false;
        for (const Mod& m : db.mods()) prepares = prepares || (m.stat == "PreparesSkill" && db.applies(m, character));
        if (!prepares || bottleUptime <= 0.0) break;
        const double cap = std::stod(share.group.substr(8));
        const double bonus = std::min(cap, share.value / 100.0 * (bottleScale - 1.0) * 100.0);
        for (const std::string& empower : build.installedEmpowers) {
            Mod m = builtin("EmpowerEffect", ModType::Additional, bonus * bottleUptime, "Pungent Stimulant Salt");
            m.skillScope = empower;
            breakdown.add("Buffs", std::format("Pungent Stimulant Salt: {} prepared, +{:.1f}% additional Empower Effect ({:g}% of the "
                                               "Scent Bottle's +{:.1f}%, up to +{:g}%)", empower, bonus * bottleUptime,
                                               share.value, (bottleScale - 1.0) * 100.0, cap));
            out.push_back(std::move(m));
        }
    }
    for (const Mod& share : db.mods()) {
        if (share.stat != "PreparedEffectShare" || !share.group.starts_with("curse|") || !db.applies(share, character)) continue;
        bool prepares = false;
        for (const Mod& m : db.mods()) prepares = prepares || (m.stat == "PreparesSkill" && db.applies(m, character));
        if (!prepares || bottleUptime <= 0.0) break;
        const double cap = std::stod(share.group.substr(6));
        const double bonus = std::min(cap, share.value / 100.0 * (bottleScale - 1.0) * 100.0);
        // Only the installed Curse it prepares, not gear-triggered ones (owner, 2026-10-29: Mia's ring's Timid).
        for (const std::string& curse : build.installedCurses) {
            Mod m = builtin("CurseEffect", ModType::Increased, bonus * bottleUptime, "Pungent Stimulant Salt");
            m.skillScope = curse;
            breakdown.add("Buffs", std::format("Pungent Stimulant Salt: {} prepared, +{:.1f}% Curse Effect ({:g}% of the Scent "
                                               "Bottle's +{:.1f}%, up to +{:g}%)", curse, bonus * bottleUptime, share.value,
                                               (bottleScale - 1.0) * 100.0, cap));
            out.push_back(std::move(m));
        }
    }
    return out;
}

void CalcContext::applyElixirs() {
    elixirs = elixirEffects(build, cfg, r.breakdown, &r);
    for (const Mod& m : elixirs) db.add(m);
}

} // namespace tob::calc
