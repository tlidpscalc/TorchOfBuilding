// Legendary lines with their own mechanics: The Three Saints, Sage's Insight, Ralph's Dreadcrest.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"
#include "DpsOnly.h"
#include "tob/Defence.h"

#include <format>

namespace tob::calc {

// The Three Saints (tlidb hover; owner, 2026-11-05): each Fire, Cold and Lightning Skill Level, up to 9 each, multiplies that
// element's Spell Hit Damage. A Spell's hit is forcibly converted to one element at random, the lower levels picked more
// often and all equally when the levels are equal. The chances are Law of Trinity's, on the three levels
// (elementPicks, CalcPasses.h; owner, 2026-12-23). ASSUMED: levels from resistance count whole.
void CalcContext::saintsPicks() {
    saints = flagSet("SaintsConversion") && (s.tags & bit(SkillTag::Spell));
    saintsPick = std::array<std::pair<DamageType, double>, 3>{{{DamageType::Fire, 1.0 / 3.0}, {DamageType::Cold, 1.0 / 3.0}, {DamageType::Lightning, 1.0 / 3.0}}};
}

void CalcContext::threeSaints() {
    constexpr int kMaxSaintsLevels = 9;
    const SkillTag tags[] = {SkillTag::Fire, SkillTag::Cold, SkillTag::Lightning};
    const double effective[] = {r.defences.fire.effective, r.defences.cold.effective, r.defences.lightning.effective};
    const double step = base("SaintsLevelPerResistance");
    double levels[3] = {};
    std::vector<SheetSource> sources[3];
    for (int i = 0; i < 3; ++i) {
        if (step > 0.0) levels[i] = std::floor(std::max(0.0, effective[i]) / step + 1e-9);
        if (levels[i] > 0.0)
            sources[i].push_back({std::format("{:.4g}% Effective Resistance, 1 for every {:g}%", effective[i], step), std::format("{:+g}", levels[i])});
        for (const Mod& m : db.mods()) {
            if (m.stat != "SkillLevel" || m.type != ModType::Base || !((m.requiredTags | m.anyTags) & bit(tags[i]))) continue;
            EvalContext own = ctx;
            own.skillTags = m.requiredTags | m.anyTags;
            own.skillName = m.skillScope;
            if (!db.applies(m, own)) continue;
            const double value = db.effectiveValue(m, own);
            levels[i] += value;
            if (!tDpsOnly) sources[i].push_back({m.source, std::format("{:+.4g}", value)});
        }
        levels[i] = std::max(0.0, levels[i]);
    }
    const std::array<double, 3> picks = elementPicks({levels[0], levels[1], levels[2]});
    r.gearStats.clear();
    for (int i = 0; i < 3; ++i) {
        saintsPick[i].second = picks[i];
        if (!tDpsOnly)
            r.gearStats.push_back({kSaintsGroup, std::format("{} Skill Levels", toString(saintsPick[i].first)),
                                   std::format("{:g} / {}, picked {:.1f}%", levels[i], kMaxSaintsLevels, picks[i] * 100.0), std::move(sources[i])});
    }
    for (int i = 0; i < 3; ++i) {
        Mod m = builtin("HitDamage", ModType::Additional,
                        (std::pow(1.0 + base("SaintsDamage") / 100.0, std::min(levels[i], static_cast<double>(kMaxSaintsLevels))) - 1.0) * 100.0,
                        "The Three Saints");
        m.damageTypes = bit(saintsPick[i].first);
        m.requiredTags = bit(SkillTag::Spell);
        db.add(m);
        r.breakdown.add("Additional damage", std::format("The Three Saints: {} at {:g} levels, picked {:.1f}% of the time",
                                                         toString(saintsPick[i].first), levels[i], saintsPick[i].second * 100.0));
    }
}

// Sage's Insight (owner, 2026-11-05): each line whose type the Spell deals cuts its three other types, so a skill
// dealing Fire and Cold cuts Fire once, Cold once, Lightning and Erosion twice. Cuts, read as Penetration. The Spell is
// yours: a troop skill's hits are its troops'.
void CalcContext::sagesInsight() {
    if (!(s.tags & (bit(SkillTag::SyntheticTroop) | bit(SkillTag::SpiritMagus)))) {
        EvalContext anyType = ctx;
        anyType.damageTypes = kElementalMask | bit(DamageType::Erosion);
        std::vector<Mod> cuts;
        for (const Mod& m : db.mods())
            if (m.stat == "SpellHitResistanceCut" && db.applies(m, anyType))
                for (DamageType t : kAllDamageTypeList)
                    if (damageTypeMaskFromString(m.group) == bit(t) && skillDeals(t)) {
                        Mod cut = builtin("Penetration", ModType::Base, m.value, m.source);
                        cut.damageTypes = m.damageTypes;
                        cut.group = kEnemyDebuffGroup;
                        cuts.push_back(std::move(cut));
                    }
        for (Mod& cut : cuts) db.add(std::move(cut));
    }
    // Broken Dream reads this for its Cold Infiltration.
    cfg.flags["cursed by biting cold"] = cfg.flag("cursed") && std::ranges::find(build.curses, "Biting Cold") != build.curses.end();
    // Ralph's Dreadcrest (tlidb hover; owner, 2026-11-05): Laceration's stacks add, +8% additional Physical Damage each, and its
    // Effect counts each stack of Trauma, which follows "+N Trauma limit". ASSUMED: 30 stacks while the build inflicts Trauma,
    // Config "laceration stacks" sets them; Trauma at its limit until the ailments are worked out.
    if (flagSet("LacerationSource") && groupSum("AilmentChance", "trauma") > 0.0 && !flagSet("CannotInflictTrauma")) {
        constexpr double kLacerationDamage = 8.0, kMaxLaceration = 30.0;
        const double trauma = cfg.varOr("trauma stacks", 1.0 + groupSum("AilmentLimit", "trauma"));
        const double effect = 1.0 + base("LacerationEffectPerTrauma") / 100.0 * trauma;
        Mod m = builtin("Damage", ModType::Additional, kLacerationDamage * cfg.varOr("laceration stacks", kMaxLaceration) * effect, "Laceration");
        m.damageTypes = bit(DamageType::Physical);
        db.add(m);
        // Its 50 True Damage a second is damage you take (tlidb hover; owner, 2026-12-26). The Config's own setting wins.
        if (m.value > 0.0) {
            cfg.flags.try_emplace("taken damage recently", true);
            defenceFlag("taken damage recently");
        }
    }
    // So is every other damage your own lines deal you.
    if (damagesYou(db, ctx)) {
        cfg.flags.try_emplace("taken damage recently", true);
        defenceFlag("taken damage recently");
    }
}

} // namespace tob::calc
