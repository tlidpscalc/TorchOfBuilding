// The character sheet: the totals the in-game sheet shows, each with every source behind it.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"
#include "SkillUse.h"
#include "SheetRows.h"
#include "DpsOnly.h"
#include "tob/Defence.h"

namespace tob::calc {

// A spell's damage ranges as the sheet shows them ("Total Spell Damage", "Lightning Spell Damage"): its base and added
// damage, per hit, with the skill level and main stat, then each type it ends as (conversion and gains) with the bonuses
// and additional bonuses of every type that portion has been, and its additional Min / Max Damage. Before crit and the
// enemy, as the attacks' ranges.
TOB_NOINLINE void CalcContext::spellSheetRanges() {
    r.sheetRanges = {};
    if (trinity > 0.0) return;   // one element a hit, not a range of each
    const double lo = s.baseMin * perHitBase + addedMin, hi = s.baseMax * perHitBase + addedMax;
    const double common = skillLevelDamageMultiplier(s.level) * (1.0 + mainStatPerPoint * mainStat / 100.0);
    DamageByType unit{};
    unit[index(s.damageType)] = {lo, hi};
    for (DamageType t : kAllDamageTypeList)
        if (t != s.damageType) unit[index(t)] = addedTo(t);   // flat damage of the other types
    for (const DamagePortion& p : withGained(applyConversions(unit, conversions))) {
        EvalContext hc = ctx, oc = ctx;
        hc.damageTypes = p.history;
        oc.damageTypes = bit(p.origin);
        const double scale = common * (1.0 + db.sum(ModType::Increased, {"Damage", "HitDamage"}, hc) / 100.0) *
                             db.more({"Damage", "HitDamage"}, hc);
        const double pLo = p.damage.min * scale * db.more({"MinDamage"}, oc);
        DamageRange& d = r.sheetRanges[index(p.type)];
        d.min += pLo;
        d.max += std::max(pLo, p.damage.max * scale * db.more({"MaxDamage"}, oc));
    }
}

CalcContext::ManaRates CalcContext::manaRates(const Defences& d, double uses, double hits) {
    // Base flat Mana regeneration: the in-game Mana help.
    const double speed = std::max(0.0, 1.0 + db.sum(ModType::Increased, {"ManaRegenSpeed"}, character) / 100.0) * db.more({"ManaRegenSpeed"}, character);
    ManaRates out{(7.0 + db.sum(ModType::Base, {"ManaRegenFlat"}, character)) * speed, (1.75 + db.sum(ModType::Base, {"ManaRegenPct"}, character)) * speed};
    // A cap from the event rate and each source's interval. For compound skills the Config can supply eligible player events.
    const bool spellSkill = (s.tags & bit(SkillTag::Spell)) != 0;
    for (const Mod& m : db.mods()) {
        const bool onHit = m.stat == "ManaRestoreOnHit", onUse = m.stat == "ManaRestoreOnUse";
        if (!onHit && !onUse && m.stat != "ManaRestoreOnSpellUsePct") continue;
        if (!db.applies(m, character) || (!onHit && !onUse && !spellSkill)) continue;
        const double rate = onHit ? cfg.varOr("eligible mana restoration hits per second", hits)
                                  : cfg.varOr("eligible mana restoration uses per second", onUse && !skillUsed(s) ? 0.0 : uses);
        const double amount = db.effectiveValue(m, character) * std::clamp(rate, 0.0, 1.0 / std::stod(m.group));
        (onHit || onUse ? out.restoreFlat : out.restorePct) += amount;
    }
    for (const Defences::Restore& m : d.restores)
        if (m.pool == Defences::Restore::Pool::Mana && m.every > 0.0 && m.of != Defences::Restore::Of::Missing)
            (m.of == Defences::Restore::Of::Flat ? out.restoreFlat : out.restorePct) += m.amount / m.every;
    return out;
}

void CalcContext::manaRecoverySheet(SkillDpsResult& out) {
    if (flagSet("MysticMercurySource")) return;   // Unsullied Blade only restores Mana through Realm of Mercury.
    // Each row only when a line in use changes it, as the sheet's other rows.
    const auto changed = [&](ModType type, std::string_view stat) { return !db.contributions(type, {stat}, character).empty(); };
    const bool faster = changed(ModType::Increased, "ManaRegenSpeed") || changed(ModType::Additional, "ManaRegenSpeed");
    const bool direct = !s.neverByHand && !sentry && !channelled && !(s.tags & (bit(SkillTag::Summon) | bit(SkillTag::Minion)));
    const ManaRates rates = manaRates(out.defences, direct ? std::max(0.0, out.castsPerSecond - triggeredMainCasts(false)) : 0.0,
                                      direct && out.averageHit > 0.0 ? out.castsPerSecond * out.hitsPerCast : 0.0);
    const auto [flat, percent, restoreFlat, restorePct] = rates;
    if (faster || changed(ModType::Base, "ManaRegenFlat"))
        out.sheet.push_back({"Mana", "Flat Mana Regeneration per Second", std::format("{:.6g}", flat), {}});
    if (faster || changed(ModType::Base, "ManaRegenPct"))
        out.sheet.push_back({"Mana", "Mana Regeneration % per Second", std::format("{:.6g}%", percent), {}});
    out.defences.manaRecovery = flat + restoreFlat + (percent + restorePct) / 100.0 * out.defences.maxMana;
    // An attack's rate is not known where the costs are worked out on the first pass.
    out.defences.manaSpent = build.config.var("mana consumed recently") ? out.manaConsumedPerSecond : manaSpentPerSecond(out.castsPerSecond);
    out.defences.manaSpent += out.defences.manaLoss();
    if (restoreFlat > 0.0)
        out.sheet.push_back({"Mana", "Potential Mana Restoration per Second", std::format("{:.6g}", restoreFlat), {}});
    if (restorePct > 0.0)
        out.sheet.push_back({"Mana", "Potential Mana Restoration % per Second", std::format("{:.6g}%", restorePct), {}});
}

// --- Character sheet: the totals the in-game sheet shows, each with every source behind it -------------
// Filled from the same sums the DPS uses (with the engine's buffs and debuffs), for the main skill. Called at
// both exits, once crit and speed are known.
TOB_NOINLINE void CalcContext::fillSheet() {
    if (tDpsOnly) return;   // DpsOnly.h
    // Groups and order as the in-game sheet's tabs (owner's screenshots, 2026-10-26): Overall, Damage, Defense,
    // Other; then what the engine uses that the sheet does not show.
    const bool spell = (s.tags & bit(SkillTag::Spell)) != 0;
    const std::string kind = spell ? "Spell" : "Attack";
    const char* speedStat = spell ? "CastSpeed" : "AttackSpeed";
    const std::string speedName = spell ? "Cast Speed" : "Attack Speed";
    auto typedCtx = [&](DamageType t) {
        EvalContext c = ctx;
        c.damageTypes = bit(t);
        return c;
    };
    const EvalContext typed = typedCtx(s.damageType);
    // The damage types the skill deals: its own, converted to and gained as.
    std::vector<DamageType> types{s.damageType};
    auto addType = [&types](DamageType t) {
        if (std::find(types.begin(), types.end(), t) == types.end()) types.push_back(t);
    };
    for (const Conversion& c : conversions) addType(c.to);
    for (const Mod& m : db.mods())
        if (m.stat == "GainAs" && db.applies(m, ctx))
            if (const auto to = damageTypeMaskFromString(m.group.substr(m.group.find('>') + 1)))
                for (DamageType t : kAllDamageTypeList)
                    if (*to == bit(t)) addType(t);

    using Filter = std::function<bool(const Mod&)>;
    const Filter generic = [](const Mod& m) { return m.damageTypes == 0; };
    auto ofType = [](DamageType t) -> Filter { return [t](const Mod& m) { return (m.damageTypes & bit(t)) != 0; }; };
    auto num = [](double v, int decimals) { return std::format("{:.{}f}", v, decimals); };
    // Like the sheet: "534%", "119883%", "17.5%".
    auto pctText = [](double v) { return std::abs(v) >= 1000.0 ? std::format("{:.0f}%", v) : std::format("{:.4g}%", v); };
    // Like the sheet's damage ranges: "20.3M".
    auto compact = [](double v) {
        static const std::pair<double, const char*> kUnits[] = {{1e12, "T"}, {1e9, "B"}, {1e6, "M"}, {1e3, "K"}};
        for (const auto& [unit, suffix] : kUnits)
            if (std::abs(v) >= unit) return std::format("{:.1f}{}", v / unit, suffix);
        return std::format("{:.0f}", v);
    };
    auto add = [&](const std::string& group, const std::string& name, const std::string& value) -> SheetStat& {
        r.sheet.push_back({group, name, value, {}});
        return r.sheet.back();
    };
    SheetRows w{r.sheet};   // the sections in functions of their own (below)
    // Lists the sources and returns the total of their values (Base and Increased add).
    auto sources = [&](SheetStat& row, ModType type, std::initializer_list<std::string_view> stats, const EvalContext& c,
                       bool percent, const Filter& only = {}) {
        double total = 0.0;
        for (const auto& x : db.contributions(type, stats, c)) {
            if (only && !only(*x.mod)) continue;
            total += x.value;
            std::string v = type == ModType::Increased ? std::format("{:+.4g}%", x.value)
                            : type == ModType::Base     ? (percent ? std::format("{:+.4g}%", x.value) : std::format("{:+.4g}", x.value))
                                                        : std::format("{:+.4g}% additional", x.value);
            // Sources that add up before multiplying (a special bucket like Tangle Damage Enhancement, or one line's
            // parts) name their bucket, so a subtotal adds them instead of multiplying (ModDB::more).
            if ((type == ModType::Additional || type == ModType::Bucket) && !x.mod->group.empty() &&
                !(x.mod->per && x.mod->per->multiplies))
                v += " (" + x.mod->group + ")";
            row.sources.push_back({x.mod->source, std::move(v)});
        }
        return total;
    };
    // A percentage the sheet shows as one bonus: the sum of its Increased (or Base) sources.
    auto bonusRow = [&](const std::string& group, const std::string& name, ModType type,
                        std::initializer_list<std::string_view> stats, const EvalContext& c, const Filter& only = {}) {
        SheetStat& row = add(group, name, "");
        row.value = pctText(sources(row, type, stats, c, true, only));
    };
    // An additional bonus: the product of its Additional and Bucket sources, shown as a percentage like the sheet.
    auto additionalRow = [&](const std::string& group, const std::string& name, std::initializer_list<std::string_view> stats,
                             const EvalContext& c, const Filter& only = {}) {
        SheetStat& row = add(group, name, pctText((db.more(stats, c, only) - 1.0) * 100.0));
        sources(row, ModType::Additional, stats, c, true, only);
        sources(row, ModType::Bucket, stats, c, true, only);
    };

    // Overall.
    add("Overall", kind + " DPS", std::format("{:.4g}", r.dps));
    add("Overall", "Main skill", std::format("{} (level {})", s.name, s.level));
    sheetAttributeRows(w, sheetAttributes(db, dealtContexts(ctx), s.mainStats));
    const std::size_t firstOptional = r.sheet.size();

    // Damage.
    bonusRow("Damage", "Damage Bonus", ModType::Increased, {"Damage", "HitDamage"}, typed, generic);
    // Every damage type, not only the skill's own (Law of Trinity hits with each element); rows at 0 are left out below.
    for (DamageType t : kAllDamageTypeList)
        bonusRow("Damage", std::format("{} Damage Bonus", toString(t)), ModType::Increased, {"Damage", "HitDamage"},
                 typedCtx(t), ofType(t));
    additionalRow("Damage", "Additional Damage Bonus", {"Damage", "HitDamage"}, typed, generic);
    // The main stats' +0.5% a point is on this row (owner's sheet, 2026-11-22: 33% at 0 Strength and Dexterity, 47% at 10
    // each for Gale Slash: 1.33 x 1.10).
    if (const double points = mainStatPoints(s.mainStats); points > 0.0 && mainStatPerPoint > 0.0) {
        SheetStat& row = r.sheet.back();
        const double main = 1.0 + mainStatPerPoint * points / 100.0;
        row.value = pctText((db.more({"Damage", "HitDamage"}, typed, generic) * main - 1.0) * 100.0);
        row.sources.push_back({std::format("Main stats ({:.0f})", points), std::format("+{:g}% additional", (main - 1.0) * 100.0)});
    }
    for (DamageType t : kAllDamageTypeList) {
        additionalRow("Damage", std::format("Additional {} Damage", toString(t)), {"Damage", "HitDamage"}, typedCtx(t), ofType(t));
        // Law of Trinity's 5x is on the sheet's Elemental rows (owner's sheet, 2026-10-31: Trinity's +20% and Mystic
        // Mercury's +25% read +650%).
        if (trinity > 0.0 && t != DamageType::Physical && t != DamageType::Erosion) {
            SheetStat& row = r.sheet.back();
            row.value = pctText((db.more({"Damage", "HitDamage"}, typedCtx(t), ofType(t)) * trinity - 1.0) * 100.0);
            row.sources.push_back({"Law of Trinity", std::format("x{:g}", trinity)});
        }
    }
    if (spell && !(s.tags & bit(SkillTag::Attack))) {
        // As the game's sheet: the whole hit, then each type it deals (Killer_Sage_forking's sheet, 2026-11-11).
        spellSheetRanges();
        double totalLo = 0.0, totalHi = 0.0;
        for (const DamageRange& d : r.sheetRanges) {
            totalLo += d.min;
            totalHi += d.max;
        }
        if (totalHi > 0.0) {
            const char* note = "before crit and the enemy, with bonuses and additional bonuses";
            add("Damage", "Total Spell Damage", std::format("{} - {}", compact(totalLo), compact(totalHi))).sources.push_back({"One hit", note});
            for (DamageType t : kAllDamageTypeList)
                if (const DamageRange& d = r.sheetRanges[index(t)]; d.max > 0.0)
                    add("Damage", std::format("{} Spell Damage", toString(t)), std::format("{} - {}", compact(d.min), compact(d.max)))
                        .sources.push_back({"One hit", note});
        }
    }
    if (s.tags & bit(SkillTag::Attack))
        for (DamageType t : kAllDamageTypeList) {
            const DamageRange& d = r.sheetRanges[index(t)];
            if (d.max <= 0.0) continue;
            // "You can only deal Cold Damage" (Extreme Coldness): the game's sheet leaves out the types that are lost
            // (owner's sheet, 2026-11-22: a 178 Physical sword shows Main-Hand Cold only).
            if (std::ranges::any_of(db.mods(), [&](const Mod& m) {
                    if (m.stat != "OnlyDealDamage" || !db.applies(m, ctx)) return false;
                    const auto only = damageTypeMaskFromString(m.group);
                    return only && !(bit(t) & *only);
                }))
                continue;
            SheetStat& row = add("Damage", std::format("{} Damage", toString(t)),
                                 std::format("{} - {}", compact(d.min), compact(d.max)));
            row.sources.push_back({"Main hand, at 100% weapon damage, with bonuses and additional bonuses", "before crit and the enemy"});
        }
    {
        SheetStat& row = add("Damage", "Projectile Quantity Bonus", "");
        row.value = num(sources(row, ModType::Base, {"ProjectileQuantity"}, ctx, false), 0);
    }
    {
        // The character's speed, as the game's sheet shows it: without the time spent on Mobility casts.
        // A triggered skill's sheet shows its hand-cast speed, not the trigger's rate (Mia's sheet, 2026-10-29).
        const double shown = triggerTiming ? std::min(kMaxActionsPerSecond, s.baseCastSpeed * (1.0 + castInc / 100.0) * castMore)
                             : (loopShare > 0.0 ? r.castsPerSecond / loopShare : r.castsPerSecond) * jumpFrameScale;
        SheetStat& row = add("Damage", spell ? "Spells cast per second" : "Attacks per second", num(shown, 2) + " /s");
        if (spell) row.sources.push_back({"Skill base", num(s.baseCastSpeed, 3) + " /s"});
        if (triggerTiming) row.sources.push_back({"Cast by Immolating World's trigger instead", num(r.castsPerSecond, 2) + " /s"});
        if (loopShare < 1.0)
            row.sources.push_back({"Time left after Mobility casts and channels", num(loopShare * 100.0, 1) + "%"});
        if (jumpFrameScale != 1.0 && !triggerTiming)
            row.sources.push_back({"Wrathful Vault's jumps in whole frames", num(shown / jumpFrameScale, 2) + " /s"});
    }
    // As the game's sheet: before Gale Slash's Mobility falloff (owner's shots, 2026-11-20); its speed row shows it.
    bonusRow("Damage", speedName + " Bonus", ModType::Increased, {speedStat, "Speed"}, ctx);
    additionalRow("Damage", speedName + " Additional Bonus", {speedStat, "Speed"}, ctx);
    if (s.tags & bit(SkillTag::Attack)) sheetMultistrike(w);
    {
        // Past the cap the game's sheet shows both: "100% (107%)" (as Vendetta's row).
        const bool over = r.critChanceUncapped > constants::kMaxCritChance && !flagSet("GuaranteedCrit") && !flagSet("CannotCrit");
        SheetStat& row = add("Damage", kind + " Critical Strike Chance",
                             num(r.critChance * 100.0, 2) + "%" + (over ? " (" + num(r.critChanceUncapped * 100.0, 2) + "%)" : ""));
        if (spell) row.sources.push_back({"Skill base rating", num(kBaseSpellCritRating, 0)});
        sources(row, ModType::Base, {"CritRating"}, ctx, false);
    }
    {
        SheetStat& row = add("Damage", kind + " Critical Strike Rating Bonus", "");
        row.value = pctText(sources(row, ModType::Increased, {"CritRating"}, ctx, true));
        sources(row, ModType::Additional, {"CritRating"}, ctx, true);
    }
    {
        SheetStat& row = add("Damage", kind + " Critical Strike Damage", num(r.critMultiplier * 100.0, 0) + "%");
        row.sources.push_back({"Base", num(100.0 + kBaseCritDamagePct, 0) + "%"});
        sources(row, ModType::Base, {"CritDamage"}, ctx, true);
        sources(row, ModType::Additional, {"CritHitDamage"}, ctx, true);
    }
    for (DamageType t : kAllDamageTypeList)
        if (t != DamageType::Physical)
            bonusRow("Damage", std::format("{} Penetration", toString(t)), ModType::Base, {"Penetration"}, typedCtx(t));
    bonusRow("Damage", "Armor DMG Mitigation Penetration", ModType::Base, {"ArmorPenetration"}, typed);
    bonusRow("Damage", "Double Damage Chance", ModType::Base, {"DoubleDamageChance"}, ctx);
    bonusRow("Damage", "Triple Damage Chance", ModType::Base, {"TripleDamageChance"}, ctx);   // rolled before Double Damage
    if ((s.tags & bit(SkillTag::SlashStrike)) || appliedLineReadsVar("steep strike chance"))
        bonusRow("Damage", "Steep Strike Chance", ModType::Base, {"SteepStrikeChance"}, ctx);
    {
        // Effects of the build's auras and curses, whichever skill they are on.
        EvalContext any = ctx;
        any.skillTags = ~TagMask{0};
        bonusRow("Damage", "Aura Effect", ModType::Increased, {"AuraEffect"}, any);
        bonusRow("Damage", "Curse Effect", ModType::Increased, {"CurseEffect"}, any);
    }
    if ((s.tags & bit(SkillTag::Projectile)) || appliedLineReadsVar("projectile speed") || appliesStat("ProjectileSpeedToDamage"))
        bonusRow("Damage", "Projectile Speed", ModType::Increased, {"ProjectileSpeed"}, ctx);
    if (flagSet("InflictFrostbite") || cfg.flag("frostbitten")) {
        // The sheet shows the uncapped total (owner); 120 still applies in combat.
        SheetStat& row = add("Damage", "Max Frostbite Rating", num(kBaseFrostbiteRating + base("FrostbiteRating"), 0));
        row.sources.push_back({"Base", num(kBaseFrostbiteRating, 0)});
        sources(row, ModType::Base, {"FrostbiteRating"}, ctx, false);
    }
    if (tangled) {
        SheetStat& row = add("Damage", "Max Tangle Quantity", num(r.tangles, 0));
        row.sources.push_back({"Base", num(kBaseMaxTangles, 0)});
        sources(row, ModType::Base, {"MaxTangle"}, ctx, false);
        // As tangleCount reads it: no limit with I Am the Ultimate One or on minions.
        if (!build.tanglesAlwaysAttach && !(flagSet("TangleOnMinions") && cfg.flag("has minions"))) {
            SheetStat& attach = add("Damage", "Additional Tangle Attach Quantity", "");
            attach.value = num(sources(attach, ModType::Base, {"TangleAttach"}, ctx, false), 0);
        }
    }

    // Defense and Other: only what a damage line reads.
    bool readsBlock = false, readsSealedMana = false;
    for (const Mod& m : db.mods())
        if (m.per && db.applies(m, ctx)) {
            readsBlock = readsBlock || m.per->var.find("block chance") != std::string::npos;
            readsSealedMana = readsSealedMana || m.per->var.find("sealed mana") != std::string::npos;
        }
    sheetDefense(w, readsBlock);
    sheetAdventure(w, readsSealedMana);
    sheetBattle(w);

    // Immolating World's trigger (Mia's dummy runs, 2026-10-29): its interval in frames, and how far the character's
    // own total Cast Speed is from the breakpoints either side. Frames for hand casts and attacks are untested.
    if (triggerTiming) {
        const BlessingTriggerTiming& t = *triggerTiming;
        const double perFrame = t.timer * kFramesPerSecond;   // frames = perFrame / speed, to the nearest frame
        SheetStat& row = add("Immolating World trigger", "Trigger interval",
                             std::format("{:.3f} s ({:g} frames), {:.2f} /s", t.frames / kFramesPerSecond, t.frames,
                                         r.castsPerSecond));
        row.sources.push_back({"Timer", std::format("{:g} s", t.timer)});
        row.sources.push_back({"Your total Cast Speed (supports' Cast Speed does not count)", std::format("x{:.3f}", t.speed)});
        row.sources.push_back({"Raw interval", std::format("{:.3f} s = {:.2f} frames", t.interval, t.interval * kFramesPerSecond)});
        row.sources.push_back({"Rounded to the nearest frame", std::format("{:g} frames of 1/{} s", t.frames, kFramesPerSecond)});
        SheetStat& next = add("Immolating World trigger", "Next breakpoint", "");
        if (t.frames <= 1.0) {
            next.value = "none (1 frame, the fastest)";
        } else {
            const double needed = perFrame / (t.frames - 0.5);
            const double incNeeded = (needed / triggerMore - 1.0) * 100.0 - triggerInc;
            next.value = std::format("x{:.3f} total Cast Speed (+{:.1f}%): {:g} frames, {:.2f} /s", needed,
                                     (needed / t.speed - 1.0) * 100.0, t.frames - 1.0,
                                     std::min(kMaxActionsPerSecond, kFramesPerSecond / (t.frames - 1.0)));
            next.sources.push_back({"As Cast Speed Bonus, with your additional unchanged", std::format("{:+.1f}%", incNeeded)});
        }
        const double below = perFrame / (t.frames + 0.5);
        next.sources.push_back({std::format("Below x{:.3f} it drops to {:g} frames", below, t.frames + 1.0),
                                std::format("{:.2f} /s, {:.1f}% Cast Speed to spare", kFramesPerSecond / (t.frames + 1.0),
                                            (t.speed / below - 1.0) * 100.0)});
    }

    // Used by the engine, not on the in-game sheet.
    const std::string engineOnly = "Not on the in-game sheet";
    additionalRow(engineOnly, "Enemy damage taken", {"DamageTaken", "HitDamageTaken"}, typed);
    if (!db.contributions(ModType::Additional, {"CritDamageTaken"}, ctx).empty())
        additionalRow(engineOnly, "Enemy Critical Strike Damage taken", {"CritDamageTaken"}, typed);
    if (!db.contributions(ModType::Additional, {"DotDamageTaken"}, ctx).empty())
        additionalRow(engineOnly, "Enemy Damage over Time taken", {"DotDamageTaken"}, typed);
    if (flagSet("InflictFrostbite") || cfg.flag("frostbitten"))
        bonusRow(engineOnly, "Frostbite Effect", ModType::Increased, {"FrostbiteEffect"}, typed);
    sheetEngineOnly(w, engineOnly);
    if (tenacity > 0) {
        SheetStat& row = add(engineOnly, "Max Tenacity Blessing", num(fixedMax ? fixedMax->value : maxTenacity + base("AdditionalTenacityBlessing"), 0));
        row.sources.push_back({"Base", num(kBaseMaxBlessings, 0)});
        sources(row, ModType::Base, {"MaxTenacityBlessing", "AdditionalTenacityBlessing"}, ctx, false);
    }
    if (focus > 0) {
        SheetStat& row = add(engineOnly, "Max Focus Blessing", num(fixedMax ? fixedMax->value : maxFocus + base("AdditionalFocusBlessing"), 0));
        row.sources.push_back({"Base", num(kBaseMaxBlessings, 0)});
        sources(row, ModType::Base, {"MaxFocusBlessing", "AdditionalFocusBlessing"}, ctx, false);
        if (flagSet("TenacityMaxBonusToFocus") && tenacityBonus != 0)
            row.sources.push_back({"Tenacity Blessing's max stack bonuses", num(tenacityBonus, 0)});
        if (flagSet("BiggestMaxBonusToFocus") && std::max(agilityBonus, tenacityBonus) != 0)
            row.sources.push_back({"The bigger of Agility's and Tenacity's max stack bonuses",
                                   num(std::max(agilityBonus, tenacityBonus), 0)});
    }
    if (agility > 0) {
        SheetStat& row = add(engineOnly, "Max Agility Blessing", num(fixedMax ? fixedMax->value : maxAgility + base("AdditionalAgilityBlessing"), 0));
        row.sources.push_back({"Base", num(kBaseMaxBlessings, 0)});
        sources(row, ModType::Base, {"MaxAgilityBlessing", "AdditionalAgilityBlessing"}, ctx, false);
    }
    sheetReadStats(w, engineOnly);
    if (spell || appliedLineReadsVar("max spell burst") || appliedLineReadsVar("spell burst charge speed")) {
        SheetStat& row = add(engineOnly, "Max Spell Burst", "");
        row.value = num(sources(row, ModType::Base, {"MaxSpellBurst"}, ctx, false), 0);
        bonusRow(engineOnly, "Spell Burst Charge Speed", ModType::Increased, {"SpellBurstChargeSpeed"}, ctx);
    }
    // Vendetta's Skill Area (owner, 2026-11-08: shown, no DPS effect): its own bonuses plus its share of your Skill Area
    // bonuses, up to the line's cap. ASSUMED: the share takes the Skill Area bonus the sheet sums (increased).
    // A Vendetta section (owner, 2026-11-08): its timing, crit (Feline Fury reads it), Incisive, area and radius.
    if (build.vendetta.cooldown > 0.0) {
        const EvalContext vendetta{bit(SkillTag::Attack) | bit(SkillTag::Melee) | bit(SkillTag::Area), 0, ctx.config, "Vendetta", nullptr};
        const std::string group = "Vendetta";
        {
            const bool endless = build.vendetta.endlessRepeats > 0;
            const double card = endless ? build.vendetta.endlessCooldown : build.vendetta.cooldown;
            const bool none = flagSet("VendettaNoCooldown");
            SheetStat& cd = add(group, "Cooldown", none ? std::string("none") : std::format("{:.2f} s", card / std::max(0.01, characterRecovery)));
            if (none) cd.sources.push_back({"Leisurely Stroll, with Hasten", ""});
            else {
                cd.sources.push_back({endless ? "Endless Vendetta's card" : "Vendetta's card", std::format("{:g} s", card)});
                cd.sources.push_back({"Cooldown Recovery Speed", std::format("x{:.3f}", characterRecovery)});
            }
            if (endless)
                add(group, "Endless Vendetta burst", std::format("{} casts in {:.2f} s", r.endlessCasts, r.endlessBurst))
                    .sources.push_back({"Endless Vendetta's card", std::format("{:+g}% additional Attack Speed, {:+g}% a repeat",
                                                                               build.vendetta.endlessStart, build.vendetta.endlessStep)});
            if (r.vendettaPhantoms > 0.0)
                add(group, "Phantom Vendettas per Vendetta", std::format("{:.3f}", r.vendettaPhantoms))
                    .sources.push_back({"Their triggered casts' damage", std::format("x{:.2f}", r.vendettaPhantomFactor)});
            SheetStat& cast = add(group, "Cast time", std::format("{:.3f} s", r.vendettaCastTime));
            cast.sources.push_back({"1 a second (its card's Cast Speed 1) x your Attack Speed bonuses", ""});
            add(group, "Cast every", std::format("{:.2f} s", r.vendettaInterval))
                .sources.push_back({"The longer of the cooldown and the cast time", ""});
            SheetStat& crit = add(group, "Critical Strike Chance",
                                  r.vendettaCrit > constants::kMaxCritChance
                                      ? std::format("{} ({})", pctText(constants::kMaxCritChance * 100.0), pctText(r.vendettaCrit * 100.0))
                                      : pctText(r.vendettaCrit * 100.0));
            crit.sources.push_back({"The main hand's rating with your Critical Strike Rating bonuses (an attack's)", ""});
            SheetStat& trig = add(group, "Main skill casts per Vendetta", std::format("{:.3f}", r.vendettaTriggers));
            trig.sources.push_back({"Base", "1"});
            if (r.vendettaTriggers > 1.0)
                trig.sources.push_back({"Feline Fury, from its Effective Critical Strike Chance", std::format("{:+.3f}", r.vendettaTriggers - 1.0)});
            if (r.vendettaExcessFactor > 1.0) {
                SheetStat& ex = add(group, "Excess crit damage (average)", std::format("x{:.3f}", r.vendettaExcessFactor));
                ex.sources.push_back({"Feline Fury, from its Excess Critical Strike Chance", ""});
            }
            add(group, "Triggered casts per second", std::format("{:.3f}", r.vendettaTriggers / std::max(0.01, r.vendettaInterval)));
            if (const auto up = cfg.var("incisive uptime"); up && flagSet("IncisiveSource"))
                add(group, "Incisive uptime", pctText(*up * 100.0)).sources.push_back({"Its duration / the time between Vendettas, at most 100%", ""});
        }
        SheetStat& row = add(group, "Vendetta Skill Area", "");
        double total = sources(row, ModType::Increased, {"VendettaArea"}, vendetta, true);
        const double area = db.sum(ModType::Increased, {"SkillArea"}, vendetta);
        for (const Mod& m : db.mods())
            if (m.stat == "VendettaAreaShare" && db.applies(m, vendetta)) {
                const double cap = m.group.empty() ? 1e9 : std::stod(m.group);
                const double shared = std::min(cap, m.value / 100.0 * area);
                total += shared;
                row.sources.push_back({m.source, std::format("{:+.4g}% ({:g}% of {:+.4g}% Skill Area, up to {:g}%)", shared, m.value, area, cap)});
            }
        row.value = pctText(total);
        // Its radius: the card's 9 m (owner) for Skill Area x (1 + bonuses) x additional (tlidb's Area manual).
        // Skill Area scales the radius directly (owner, 2026-11-08).
        if (build.vendetta.radius > 0.0) {
            const double scale = (1.0 + total / 100.0) * db.more({"VendettaArea"}, vendetta);
            SheetStat& radius = add(group, "Vendetta Radius", std::format("{:.2f} m", build.vendetta.radius * std::max(0.0, scale)));
            radius.sources.push_back({"Base (Vendetta's card)", std::format("{:g} m", build.vendetta.radius)});
            radius.sources.push_back({"Skill Area", std::format("x{:.3f}", scale)});
        }
    }
    // Skill levels: the skill's and each of its supports', the gem level and every "+X Skill Level" line that
    // reaches it, asked with the tags Build.cpp used (BuildState::skillLevelMakeup).
    auto levelRow = [&](const std::string& key, const std::string& label) {
        const auto made = build.skillLevelMakeup.find(key);
        const auto level = build.skillLevels.find(key);
        if (made == build.skillLevelMakeup.end() || level == build.skillLevels.end()) return;
        SheetStat& row = add(engineOnly, label, num(level->second, 0));
        row.sources.push_back({"Gem level", num(made->second.gem, 0)});
        if (made->second.fixed) {
            row.sources.push_back({"Level set by the gear line that gives it; Skill Level lines do not raise it", ""});
            return;
        }
        const EvalContext levelCtx{made->second.tags, 0, &build.config, "", nullptr};
        sources(row, ModType::Base, {"SkillLevel"}, levelCtx, false);
    };
    levelRow(s.name, "Skill Level: " + s.name);
    for (const auto& [key, level] : build.skillLevels)
        if (key.starts_with(s.name + "|")) levelRow(key, "Support Level: " + key.substr(s.name.size() + 1));

    // Only stats the build has: a row with nothing behind it (or only its base) is left out. Crit chance, crit
    // damage and casts per second always stay.
    std::vector<SheetStat> kept(r.sheet.begin(), r.sheet.begin() + static_cast<std::ptrdiff_t>(firstOptional));
    for (std::size_t i = firstOptional; i < r.sheet.size(); ++i) {
        const SheetStat& row = r.sheet[i];
        const bool always = row.name.ends_with("Critical Strike Chance") || row.name.ends_with("Critical Strike Damage") ||
                            row.name.ends_with("per second");
        // A percentage that sums to 0 is left out too (owner, 2026-10-31: no clutter for types a build does not use).
        const bool zero = row.value == "0%" || row.value == "-0%";
        if (always || (!zero && std::any_of(row.sources.begin(), row.sources.end(), [](const SheetSource& x) { return x.source != "Base"; })))
            kept.push_back(row);
    }
    r.sheet = std::move(kept);
}

// The attributes the Overall rows show, in the game's order: the skill's main stats, and every one a line in use reads
// ("per 10 Dexterity", "when Strength is greater than Dexterity"); lines on all three ("per 12 stats", the lowest or
// highest attribute, two attributes equal, Goddess of Knowledge's Dirge) show all three.
namespace {
// A line of `from` that applies to one of `asked` has a "per" or condition naming a var with `name` in it.
bool linesRead(const ModDB& from, const std::vector<EvalContext>& asked, std::string_view name) {
    return std::ranges::any_of(from.mods(), [&](const Mod& m) {
        const bool per = m.per && m.per->var.find(name) != std::string::npos;
        const bool condition = std::ranges::any_of(m.conditions, [&](const Condition& c) { return c.var.find(name) != std::string::npos; });
        return (per || condition) && std::ranges::any_of(asked, [&](const EvalContext& c) { return from.applies(m, c); });
    });
}

// The var is `name`, or one part of a sum ("cooldown recovery speed + skill effect duration").
bool namesVar(std::string_view var, std::string_view name) {
    for (std::size_t start = 0;;) {
        const std::size_t plus = var.find(" + ", start);
        if (var.substr(start, plus == std::string_view::npos ? std::string_view::npos : plus - start) == name) return true;
        if (plus == std::string_view::npos) return false;
        start = plus + 3;
    }
}

bool modReadsVar(const Mod& m, std::string_view name) {
    return (m.per && namesVar(m.per->var, name)) ||
           std::ranges::any_of(m.conditions, [&](const Condition& c) { return namesVar(c.var, name); });
}
} // namespace

bool CalcContext::appliedLineReadsVar(std::string_view name) {
    const std::vector<EvalContext> asked = dealtContexts(ctx);
    return std::ranges::any_of(db.mods(), [&](const Mod& m) {
        return modReadsVar(m, name) && std::ranges::any_of(asked, [&](const EvalContext& c) { return db.applies(m, c); });
    });
}

// The in-game sheet's Defense tab, in its order (resistances; Armor, Evasion, Block; Life, Energy Shield, Mana), each
// only when a line in use reads it. The values are the defences' (Defence.cpp) and the sources their lines, read as the
// defences read them (with the Armor and Evasion the resistance lines need); what a line reads is what the Config sets
// where it sets one.
TOB_NOINLINE void CalcContext::sheetDefense(SheetRows& w, bool readsBlock) {
    const std::string group = "Defense";
    const Defences& d = r.defences;
    Config defCfg = cfg;
    defCfg.vars.try_emplace("armor", d.armor);
    defCfg.vars.try_emplace("evasion", d.evasion);
    const EvalContext dc{0, 0, &defCfg, "", &resolver};
    auto num = [](double v) { return std::format("{:.0f}", v); };
    const bool identicalElemental = appliedLineReadsVar("types of elemental resistance with identical values");
    const bool identicalAll = appliedLineReadsVar("types of resistance with identical values");
    for (const auto& [kind, res] : {std::pair{"Fire", &d.fire}, {"Cold", &d.cold}, {"Lightning", &d.lightning}, {"Erosion", &d.erosion}}) {
        std::string var = std::string(kind) + " resistance";
        std::ranges::transform(var, var.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        const bool elemental = std::string_view(kind) != "Erosion";
        if (!appliedLineReadsVar(var) && !identicalAll && !(identicalElemental && elemental)) continue;
        SheetStat& row = w.add(group, std::string(kind) + " Resistance", resistanceText(*res));
        w.sources(row, db, ModType::Base, {std::string(kind) + "Resistance"}, dc, true);
        row.sources.push_back({"Max Resistance", std::format("{:.0f}%", res->max)});
    }
    // A stat scaled as Defence.cpp's: (level base + flat) x (1 + increased) x each additional. The level base is what is
    // left of the total once the lines are taken out.
    auto scaledRow = [&](const std::string& name, const char* stat, double total, const char* baseLabel) {
        SheetStat& row = w.add(group, name, num(total));
        const double flat = db.sum(ModType::Base, {stat}, dc), inc = db.sum(ModType::Increased, {stat}, dc);
        const double more = db.more({stat}, dc);
        const double levelBase = (1.0 + inc / 100.0) * more > 0.0 ? total / ((1.0 + inc / 100.0) * more) - flat : 0.0;
        if (baseLabel && levelBase > 0.5) row.sources.push_back({baseLabel, num(levelBase)});
        w.sources(row, db, ModType::Base, {stat}, dc, false);
        w.sources(row, db, ModType::Increased, {stat}, dc, true);
        w.sources(row, db, ModType::Additional, {stat}, dc, true);
        return &row;
    };
    // What the lines read, and the Config's value where it sets another.
    auto configured = [&](SheetStat* row, const char* var, double total) {
        if (const double read = cfg.varOr(var, total); std::abs(read - total) > 0.5) {
            row->value = num(read);
            row->sources.push_back({"Set in Config", num(read)});
        }
    };
    if (appliedLineReadsVar("armor")) configured(scaledRow("Total Armor", "Armor", d.armor, nullptr), "armor", d.armor);
    if (appliedLineReadsVar("evasion"))
        configured(scaledRow("Total Evasion", "Evasion", d.evasion, "Character level"), "evasion", d.evasion);
    if (d.missingPoolsRestoreOnBlock > 0.0) {
        auto& row = w.add(group, "Missing Life and Energy Shield restored on block", SheetRows::pct(d.missingPoolsRestoreOnBlock));
        w.sources(row, db, ModType::Base, {"MissingPoolsRestoreOnBlock"}, dc, true);
    }
    if (d.maxEnergyShield > 0.0) {
        for (const auto& [label, stat, multiplier] : {
                 std::tuple{"Energy Shield Charge Speed Multiplier", "EnergyShieldChargeSpeed", d.energyShieldChargeSpeedMultiplier},
                 std::tuple{"Energy Shield Charge Interval Multiplier", "EnergyShieldChargeInterval", d.energyShieldChargeIntervalMultiplier}}) {
            if (multiplier == 1.0) continue;
            auto& row = w.add(group, label, std::format("{:g}%", multiplier * 100.0));
            w.sources(row, db, ModType::Increased, {stat}, dc, true);
            w.sources(row, db, ModType::Additional, {stat}, dc, true);
        }
    }
    if (d.currentPoolsLossOnCast > 0.0) {
        auto& row = w.add(group, "Current Life and Energy Shield lost per cast", SheetRows::pct(d.currentPoolsLossOnCast));
        w.sources(row, db, ModType::Base, {"CurrentPoolsLossOnCast"}, dc, true);
    }
    if (readsBlock) {
        w.bonus(group, "Attack Block Chance", db, ModType::Base, {"AttackBlock"}, ctx);
        w.bonus(group, "Spell Block Chance", db, ModType::Base, {"SpellBlock"}, ctx);
    }
    if (appliedLineReadsVar("block ratio")) {
        SheetStat& row = w.add(group, "Damage Block Ratio", SheetRows::pct(cfg.varOr("block ratio", d.blockRatio)));
        row.sources.push_back({"Base ratio", "30%"});
        w.sources(row, db, ModType::Base, {"BlockRatio"}, ctx, true);
    }
    if (appliedLineReadsVar("max life") || appliedLineReadsVar("missing life"))
        configured(scaledRow("Total Life", "MaxLife", d.maxLife, "Character level"), "max life", d.maxLife);
    if (appliedLineReadsVar("max energy shield")) {
        SheetStat* row = scaledRow("Total Energy Shield", "MaxEnergyShield", d.maxEnergyShield, nullptr);
        for (const auto& [stat, from, label] : {std::tuple{"LifeToEnergyShield", d.maxLife, "of Max Life"},
                                                {"SealedManaToEnergyShield", d.sealedMana, "of Sealed Mana"},
                                                {"SealedLifeToEnergyShield", d.sealedLife, "of Sealed Life"}})
            for (const auto& x : db.contributions(ModType::Base, {stat}, dc))
                row->sources.push_back({x.mod->source, std::format("{:+.0f} ({:g}% {})", from * x.value / 100.0, x.value, label)});
        for (const auto& x : db.contributions(ModType::Base, {"ManaToEnergyShield"}, dc))
            row->sources.push_back({x.mod->source, std::format("{:+.0f} ({:g}% of Max Mana)", shieldFromMana(d.maxMana, *x.mod, x.value), x.value)});
        configured(row, "max energy shield", d.maxEnergyShield);
    }
    if (appliedLineReadsVar("max mana"))
        configured(scaledRow("Total Mana", "MaxMana", d.maxMana, "Character level"), "max mana", d.maxMana);
}

// Not on the in-game sheet: the other values lines in use read ("for every +1 Charge", "for every Jump", "per 4 Fervor
// Rating"), as the calculation reads them.
TOB_NOINLINE void CalcContext::sheetReadStats(SheetRows& w, const std::string& group) {
    auto value = [](double v) { return std::format("{:.4g}", v); };
    // Desperation's "for every 5% Life lost": sealed Life counts as lost (situationDefaults).
    if (appliedLineReadsVar("life lost")) {
        const double lost = cfg.varOr("life lost", 0.0);
        SheetStat& row = w.add(group, "Life lost", SheetRows::pct(lost));
        const bool sealed = std::abs(lost - r.defences.sealedLifePercent) < 1e-9;
        const bool cycle = cfg.flags.contains("berserk");   // berserkCycle sets each part's Life
        const bool swing = cfg.flag(kSwingLosesLife) && !build.lowLifeSet;
        row.sources.push_back({sealed ? "Sealed Life counts as lost" : cycle ? "Life swing of the Berserk cycle"
                                      : swing ? "Your average Life, with what takes and restores it" : "Set in Config",
                               SheetRows::pct(lost)});
    }
    // "for every +1 Charge" (a support's effect on its Empower skill): each skill's Max Charges, asked as that skill.
    std::vector<std::string> charged;
    for (const Mod& m : db.mods()) {
        if (!modReadsVar(m, "max charges")) continue;
        EvalContext c = ctx;
        if (!m.effectScope.empty()) c.skillName = m.effectScope;
        if ((db.applies(m, ctx) || db.applies(m, c)) && std::ranges::find(charged, c.skillName) == charged.end()) charged.push_back(c.skillName);
    }
    for (const std::string& skill : charged) {
        EvalContext c = ctx;
        c.skillName = skill;
        SheetStat& row = w.add(group, "Max Charges: " + skill, "");
        row.value = value(w.sources(row, db, ModType::Base, {"MaxCharges"}, c, false));
    }
    if (appliedLineReadsVar("jumps")) {
        SheetStat& row = w.add(group, "Jumps", value(cfg.varOr("jumps", jumps)));
        w.sources(row, db, ModType::Base, {"Jumps"}, ctx, false);
    }
    if (appliedLineReadsVar("knockback distance"))
        w.bonus(group, "Knockback Distance", db, ModType::Increased, {"KnockbackDistance"}, ctx);
    // Combat states: the value the calculation holds them at (Config sets each). A Berserk build's Rage is in its own
    // Berserk group (SkillDps.cpp).
    for (const auto& [var, label] : {std::pair{"fervor rating", "Fervor Rating"}, {"rage", "Rage"}, {"blur rating", "Blur Rating"}})
        if (appliedLineReadsVar(var) && !(std::string_view(var) == "rage" && cfg.flags.contains("berserk"))) {
            SheetStat& row = w.add(group, label, value(db.varValue(var, ctx)));
            row.sources.push_back({"As the calculation holds it (Config sets it)", ""});
        }
    const bool anyBlessing = appliedLineReadsVar("total blessing") || appliedLineReadsVar("highest blessing") ||
                             appliedLineReadsVar("stack of blessing") || appliedLineReadsVar("stack of any blessing");
    for (const auto& [var, label] : {std::pair{"focus blessing", "Focus Blessing stacks"}, {"agility blessing", "Agility Blessing stacks"},
                                     {"tenacity blessing", "Tenacity Blessing stacks"}})
        if (anyBlessing || appliedLineReadsVar(var)) {
            SheetStat& row = w.add(group, label, value(cfg.varOr(var, 0.0)));
            row.sources.push_back({"As the calculation holds it (Config sets it)", ""});
        }
}

std::vector<std::string> CalcContext::sheetAttributes(const ModDB& from, const std::vector<EvalContext>& asked,
                                                      const std::vector<std::string>& mainStats) {
    const bool all = linesRead(from, asked, "stats") || linesRead(from, asked, "of the lowest stat") ||
                     linesRead(from, asked, "of the highest stat") || linesRead(from, asked, "two attributes equal") ||
                     std::ranges::any_of(from.mods(), [&](const Mod& m) {
                         return m.stat == "LowestAttributeDamage" && std::ranges::any_of(asked, [&](const EvalContext& c) { return from.applies(m, c); });
                     });
    std::vector<std::string> out;
    for (const char* a : {"Strength", "Dexterity", "Intelligence"}) {
        std::string var = a;
        std::ranges::transform(var, var.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (all || std::ranges::find(mainStats, a) != mainStats.end() || linesRead(from, asked, var)) out.emplace_back(a);
    }
    return out;
}

// The attribute rows: your attribute (minions read yours too) with the lines behind it.
void CalcContext::sheetAttributeRows(SheetRows& w, const std::vector<std::string>& attributes) {
    for (const std::string& a : attributes) {
        SheetStat& row = w.add("Overall", a, std::format("{:.0f}", attribute(a)));
        w.sources(row, db, ModType::Base, {a}, ctx, false);
        w.sources(row, db, ModType::Increased, {a}, ctx, false);
    }
}

// The main skill's query, and one per damage type it deals: a typed line ("+8% additional Lightning Damage per 10
// Dexterity") applies when the skill deals that type (damageTypesDealt's "<type> damage dealt").
std::vector<EvalContext> CalcContext::dealtContexts(const EvalContext& base) {
    std::vector<EvalContext> asked{base};
    for (DamageType t : kAllDamageTypeList)
        if (cfg.varOr(normalizeText(toString(t)) + " damage dealt", 0.0) > 0.0) {
            asked.push_back(base);
            asked.back().damageTypes = bit(t);
        }
    return asked;
}

bool CalcContext::appliesStat(std::string_view stat) {
    return std::ranges::any_of(db.mods(), [&](const Mod& m) { return m.stat == stat && db.applies(m, ctx); });
}

bool CalcContext::appliedLineReads(std::string_view name) {
    return linesRead(db, dealtContexts(ctx), name);
}

// Multistrike (owner, 2026-11-22: after the speed rows), as multistrike() reads it: its chance, the increment, the counts
// a chain starts at, the extra attacks' speed and Cat Dive's max-count chance. Only when the skill Multistrikes.
TOB_NOINLINE void CalcContext::sheetMultistrike(SheetRows& w) {
    if (msChance <= 0.0) return;
    const std::string group = "Damage";
    {
        SheetStat& row = w.add(group, "Multistrike Chance", SheetRows::pct(msChance * 100.0));
        w.sources(row, db, ModType::Base, {"MultistrikeChance"}, ctx, true);
    }
    {
        // The increments add; an additional increment multiplies their sum (owner's sheet: talent +16 and slate +32 = 48%).
        SheetStat& row = w.add(group, "Multistrike Increment", SheetRows::pct(increment * 100.0));
        w.sources(row, db, ModType::Base, {"MultistrikeIncrement"}, ctx, true);
        w.sources(row, db, ModType::Additional, {"MultistrikeIncrement"}, ctx, true);
    }
    {
        SheetStat& row = w.add(group, "Initial Multistrike Count", "");
        row.value = std::format("{:.0f}", std::max(0.0, std::floor(w.sources(row, db, ModType::Base, {"MultistrikeInitialCount"}, ctx, false))));
    }
    {
        // The extra attacks' increased Attack Speed: the built-in +20% and the lines that add to it (extraTime).
        SheetStat& row = w.add(group, "Multistrike Attack Speed Bonus", "");
        row.sources.push_back({"Base", std::format("{:+g}%", kMultistrikeAttackSpeed)});
        row.value = SheetRows::pct(kMultistrikeAttackSpeed + w.sources(row, db, ModType::Base, {"MultistrikeAttackSpeed"}, ctx, true));
    }
    w.additional(group, "Multistrike Attack Speed Additional Bonus", db, {"MultistrikeAttackSpeed"}, ctx);
    if (const double per = base("MultistrikeMaxCountChance"); per > 0.0) {
        // Cat Dive: a chance a Movement Speed point that an extra attack deals the chain's last count's damage.
        SheetStat& row = w.add(group, "Max Multistrike Count Chance",
                               SheetRows::pct(std::clamp(per * movementSpeed / 100.0, 0.0, 1.0) * 100.0));
        for (const auto& x : db.contributions(ModType::Base, {"MultistrikeMaxCountChance"}, ctx))
            row.sources.push_back({x.mod->source, std::format("{:g}% for every 1% Movement Speed", x.value)});
        row.sources.push_back({"Movement Speed", SheetRows::pct(movementSpeed)});
    }
}

// The in-game sheet's Other tab, Adventure section, in its order. Each row only when a damage line reads it.
TOB_NOINLINE void CalcContext::sheetAdventure(SheetRows& w, bool readsSealedMana) {
    const std::string group = "Other";
    // Movement Speed: Cat Dive, Interest's and Wind Rhythm's shares, Rhythm's metres moved, "per % Movement Speed" lines.
    const bool rhythm = appliesStat("RhythmMoveDamage") && base("TriggerEvery") > 0.0 && cfg.flag("skill triggered") &&
                        !cfg.flag("standing still while attacking");
    if (rhythm || (msChance > 0.0 && base("MultistrikeMaxCountChance") > 0.0) || appliesStat("MovementSpeedAttackDamageShare") ||
        appliesStat("MovementSpeedAttackSpeedShare") || appliedLineReads("movement speed")) {
        w.bonus(group, "Movement Speed Bonus", db, ModType::Increased, {"MovementSpeed"}, ctx);
        w.additional(group, "Movement Speed Additional Bonus", db, {"MovementSpeed"}, ctx);
    }
    // They set the uptime of the character's timed buffs (a follower's skills have their own).
    if (std::ranges::any_of(build.buffUptimes, [](const BuildState::BuffUptime& u) { return !u.follower; })) {
        w.bonus(group, "Skill Effect Duration", db, ModType::Increased, {"SkillEffectDuration"}, ctx);
        w.bonus(group, "Cooldown Recovery Speed", db, ModType::Increased, {"CooldownRecoverySpeed"}, ctx);
    }
    // Skill Area: Rampage's share as Steep Strike damage, Undersea Ballad's Tide Effect, "per % Skill Area" lines.
    if (((s.tags & bit(SkillTag::SlashStrike)) && base("SkillAreaToSteepStrike") > 0.0) || appliesStat("UnderseaBallad") ||
        appliedLineReads("skill area")) {
        w.bonus(group, "Skill Area Bonus", db, ModType::Increased, {"SkillArea"}, ctx);
        w.additional(group, "Skill Area Additional Bonus", db, {"SkillArea"}, ctx);
    }
    if (readsSealedMana) w.bonus(group, "Sealed Mana Compensation", db, ModType::Increased, {"SealedManaCompensation"}, ctx);
}

// The Other tab's Battle section: the chance to inflict each damaging ailment (as the game's Frostbite Chance), and Max
// Sentry Quantity for a Sentry skill (the game lists its troop and Magus caps there).
TOB_NOINLINE void CalcContext::sheetBattle(SheetRows& w) {
    const std::string group = "Other";
    for (const auto& [name, label] : {std::pair{"ignite", "Ignite Chance"}, {"wilt", "Wilt Chance"}, {"trauma", "Trauma Chance"}}) {
        if (groupSum("AilmentChance", name) <= 0.0) continue;
        SheetStat& row = w.add(group, label, "");
        const std::string g = name;
        row.value = SheetRows::pct(w.sources(row, db, ModType::Base, {"AilmentChance"}, ctx, true, [&g](const Mod& m) { return m.group == g; }));
    }
    if (sentry) {
        const double card = std::max(1.0, s.sentry.baseQuantity);
        SheetStat& row = w.add(group, "Max Sentry Quantity", "");
        row.sources.push_back({"Base", std::format("{:g}", card)});
        row.value = std::format("{:g}", card + w.sources(row, db, ModType::Base, {"MaxSentryQuantity"}, ctx, false));
    } else if (appliedLineReadsVar("max sentry quantity bonus") || appliedLineReadsVar("max sentry quantity")) {
        // A line on another skill reads it ("+1 to Max Tangle Quantity for every +1 to Max Sentry Quantity"): the bonus.
        SheetStat& row = w.add(group, "Max Sentry Quantity Bonus", "");
        row.value = std::format("{:+g}", w.sources(row, db, ModType::Base, {"MaxSentryQuantity"}, ctx, false));
    }
}

// Not on the in-game sheet: the damage-over-time and ailment bonuses (with the contexts Ailments.cpp sums them in),
// Affliction, Reaping Recovery Speed and Numbed Effect. Each only when the build has the mechanic.
TOB_NOINLINE void CalcContext::sheetEngineOnly(SheetRows& w, const std::string& group) {
    // The ailments that deal damage here, and their types; ailments are not Spell damage (Ailments.cpp).
    EvalContext ailmentCtx = ctx;
    ailmentCtx.damageTypes = 0;
    ailmentCtx.skillTags &= ~bit(SkillTag::Spell);
    std::vector<const AilmentDef*> dealt;
    for (const AilmentDef& a : kAilments)
        if (std::ranges::any_of(r.ailments, [&](const AilmentDps& x) { return x.name == a.name; })) {
            dealt.push_back(&a);
            ailmentCtx.damageTypes |= bit(a.type);
        }
    if (s.dotPerSecond > 0.0 || !dealt.empty()) {
        EvalContext dotCtx = s.dotPerSecond > 0.0 ? ctx : ailmentCtx;
        dotCtx.damageTypes = (s.dotPerSecond > 0.0 ? bit(s.damageType) : 0) | ailmentCtx.damageTypes;
        w.bonus(group, "Damage over Time Bonus", db, ModType::Increased, {"DotDamage"}, dotCtx);
        w.additional(group, "Additional Damage over Time", db, {"DotDamage"}, dotCtx);
    }
    if (!dealt.empty()) {
        w.bonus(group, "Ailment Damage Bonus", db, ModType::Increased, {"AilmentDamage"}, ailmentCtx);
        w.additional(group, "Additional Ailment Damage", db, {"AilmentDamage"}, ailmentCtx);
        for (const AilmentDef* a : dealt) {
            EvalContext c = ailmentCtx;
            c.damageTypes = bit(a->type);
            std::string label = a->name;
            label[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(label[0])));
            w.bonus(group, label + " Damage Bonus", db, ModType::Increased, {a->damageStat}, c);
            w.additional(group, "Additional " + label + " Damage", db, {a->damageStat}, c);
        }
    }
    if (const double rate = base("AfflictionPerSecond"); rate > 0.0 || cfg.var("affliction")) {
        w.bonus(group, "Affliction Effect", db, ModType::Increased, {"AfflictionEffect"}, ctx);
        w.additional(group, "Additional Affliction Effect", db, {"AfflictionEffect"}, ctx);
        if (rate > 0.0) {
            SheetStat& row = w.add(group, "Affliction gained a second", "");
            row.value = std::format("{:g}", w.sources(row, db, ModType::Base, {"AfflictionPerSecond"}, ctx, false));
        }
    }
    if (hasReaping) {
        w.bonus(group, "Reaping Recovery Speed", db, ModType::Increased, {"ReapingRecoverySpeed"}, ctx);
        w.additional(group, "Reaping Recovery Speed Additional Bonus", db, {"ReapingRecoverySpeed"}, ctx);
    }
    if (ailments.contains("Numbed")) {
        w.bonus(group, "Numbed Effect", db, ModType::Increased, {"NumbedEffect"}, ctx);
        w.additional(group, "Additional Numbed Effect", db, {"NumbedEffect"}, ctx);
    }
    // Each Empower skill whose buff reaches the main skill, its effect as ModDB::effectScale reads it (the main skill's
    // context named after the Empower skill).
    std::vector<std::string> empowers;
    for (const Mod& m : db.mods())
        if (m.effectStat == "EmpowerEffect" && m.stat != m.effectStat && !m.effectScope.empty() && db.applies(m, ctx) &&
            std::ranges::find(empowers, m.effectScope) == empowers.end())
            empowers.push_back(m.effectScope);
    for (const std::string& skill : empowers) {
        EvalContext c = ctx;
        c.skillName = skill;
        c.damageTypes = 0;
        w.bonus(group, "Empower Effect: " + skill, db, ModType::Increased, {"EmpowerEffect"}, c);
        w.additional(group, "Additional Empower Effect: " + skill, db, {"EmpowerEffect"}, c);
    }
}

} // namespace tob::calc
