// The player's buffs and stacks: Warcry, Fervor, Blur, Aggression, Hasten, Ferocity, Mystic Spread, skill
// buffs.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"
#include "SkillUse.h"
#include "tob/Defence.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <map>
#include <vector>

namespace tob::calc {

// Enemies a Warcry affects: the enemy count plus "+N to the minimum number of enemies affected by Warcry" (owner,
// 2026-10-30); each line's own stack cap still applies. Config var "enemies affected by warcry" overrides it.
void CalcContext::warcry() {
    if (!cfg.var("enemies affected by warcry")) cfg.vars["enemies affected by warcry"] = *cfg.var("enemy count") + base("WarcryMinEnemies");
    // "Doubles Max Warcry Skill Effects" (The Brave: Formless): each per-enemy Warcry line's stack cap doubles (owner,
    // 2026-11-01: 8 -> 16, reached on the dummy through the minimum number of enemies affected).
    if (flagSet("DoubleMaxWarcryStacks"))
        for (Mod& m : db.mutableMods()) {
            if (!m.per || m.per->var != "enemies affected by warcry") continue;
            if (m.per->maxStacks) *m.per->maxStacks *= 2.0;
            if (m.per->maxSteps) *m.per->maxSteps *= 2.0;
            if (m.per->limit) *m.per->limit *= 2.0;
        }
}

// Focused Slash: Tranquility (owner, 2026-12-07): "While standing still, Fervor's bonus to the supported skill additionally
// +X% every 0.1s, up to 10 time(s)": the dummy run stands still, so its stacks sit at max; a Cold Start gains one every
// interval from the first hit. Config var "tranquility stacks" sets them.
void CalcContext::tranquility() {
    for (const Mod& m : db.mods()) {
        if (m.stat != "FervorExtraEffect" || !m.per || m.per->var != "tranquility stacks" || !db.applies(m, ctx)) continue;
        const double most = m.per->maxSteps.value_or(10.0);
        const double held = std::clamp(cfg.varOr("tranquility stacks", most), 0.0, most);
        cfg.vars["tranquility stacks"] = held;
        const double interval = m.group.empty() ? 0.0 : std::stod(m.group);
        r.coldRamps.push_back({"tranquility stacks", "Tranquility", held, most, interval > 0.0 ? 1.0 / interval : 0.0, 1.0});
        return;
    }
}

// Focused Shot's distance bonus (owner, 2026-12-07): full at 4 m from the dummy or more, evenly less to none at 0 m.
// Focused Shot: Snipe's Critical Strike Rating "against distant enemies" the same, with or without Fervor (owner,
// 2026-12-08); `fervorOn` adds the Fervor lines too.
void CalcContext::fervorDistance(bool fervorOn) {
    const double share = std::clamp(cfg.varOr("metres from the dummy", 4.0) / 4.0, 0.0, 1.0);
    std::vector<Mod> add;
    for (const Mod& m : db.mods())
        if ((fervorOn && m.stat == "FervorDistanceDamage") || (!fervorOn && m.stat == "DistanceCritRating")) {
            Mod d = m;
            d.stat = fervorOn ? "Damage" : "CritRating";
            if (!fervorOn) d.type = ModType::Increased;
            d.value = m.value * share;
            add.push_back(std::move(d));
        }
    for (Mod& d : add) db.add(std::move(d));
}

// Ghost Slaughter's corroded line: at Low Life all Fervor Rating becomes Life, once an interval. A build that is always at Low Life
// (Config's or sealed) does it all fight long and holds what comes back in between; another only when hits bring it there
// (HitSurvival.cpp), which leaves the DPS alone. Returns the Rating held on average. ASSUMED: "% Life" is of Max Life.
double CalcContext::fervorToLife(double rating, double perSecond) {
    std::vector<Mod> given;
    for (const Mod& m : db.mods()) {
        if (m.stat != "FervorToLife" || rating <= 0.0 || !db.applies(m, ctx)) continue;
        double taken = rating;
        const bool low = cfg.flag("low life");
        if (low) taken = takeEvery(std::stod(m.group), perSecond > 0.0 ? perSecond : 1e9, cfg.var("fervor rating").has_value(), rating, base("FervorGainWait"));
        given.push_back(builtin("Restore", ModType::Base, m.value * taken, m.source));
        given.back().group = std::format("life|max|{}|{}", low ? "Time" : "Low", m.group);
    }
    if (given.empty()) return rating;
    defenceMods.insert(defenceMods.end(), given.begin(), given.end());
    db.add(given);
    laterDefences();   // Context.cpp
    return rating;
}

// Fervor (owner, confirmed): +2% Critical Strike Rating per point of Fervor Rating, max 100 and no decay
// by default, so a dummy sits at max. Fervor Effect scales this and every "Fervor gains an additional
// base effect" line, but not lines that only count Fervor Rating.
// "Has 80 point(s) of fixed Fervor Rating": the rating stays at that value whatever the Config says, when the build
// has Fervor or a way to gain it; on its own it gives none (owner, 2026-10-30). ASSUMED: with two such lines the
// highest holds.
// Only "Have Fervor" / "Gains Fervor ..." lines (FervorSource) or the Config give Fervor; "Gains N Fervor Rating when
// ... hits" (FervorRatingGain, e.g. Attack Focus) adds Rating once Fervor is had, never Fervor itself (owner, 2026-12-09).
void CalcContext::fervor() {
    fervorDistance(false);
    std::optional<double> fixedFervor;
    for (const Mod& m : db.mods())
        if (m.stat == "FixedFervorRating" && db.applies(m, ctx)) fixedFervor = std::max(fixedFervor.value_or(0.0), m.value);
    // "Loses Fervor at Low Life" takes nothing from a build that stays at Low Life (owner, 2026-12-30; ModParserRaw.cpp).
    if (flagSet("FervorSource") || cfg.flag("fervor")) {
        // A fixed rating holds whatever the Config says, past the usual max of 100 (owner, 2026-10-31: Unmatched Valor's 130).
        double rating = fixedFervor ? *fixedFervor : std::clamp(cfg.varOr("fervor rating", 100.0), 0.0, 100.0);
        double perHit = 0.0;
        for (const Mod& m : db.mods())
            if (m.stat == "FervorRatingGain" && !m.group.empty() && db.applies(m, ctx)) perHit += std::stod(m.group);
        const double gained = perHit * cfg.varOr("hits per second", 0.0);
        rating = devourFervor(rating, gained, fixedFervor.has_value());   // NewGod.cpp
        if (!fixedFervor) rating = fervorToLife(rating, gained);
        cfg.vars["fervor rating"] = rating;
        cfg.flags["fervor"] = rating > 0;
        // Cold Start (owner, 2026-11-09): Fervor builds up from 0 in combat to the rating held, at "Gains N Fervor Rating
        // when ... hits" for each hit, unless a fixed rating holds it. ASSUMED: each source's hits are the main skill's
        // (the first pass's hits a second); a source with no number in it gives the rating at the first hit.
        if (!fixedFervor) r.coldRamps.push_back({"fervor rating", "Fervor Rating", rating, 100.0, gained, 10.0});
        tranquility();
        fervorDistance(true);
        Mod m = builtin("CritRating", ModType::Increased, 2.0, "Fervor");
        m.per = perVar("fervor rating");
        m.effectStat = "FervorBaseEffect";
        db.add(m);
    } else {
        cfg.vars["fervor rating"] = 0.0;
    }

    // "For every N m moved recently" lines (owner): with Config "moved recently" they are fully on, at their stack cap,
    // whatever the distance (a Mobility Skill covers it in a moment). Config var "metres moved recently" sets a distance.
    if (!cfg.var("metres moved recently"))
        cfg.vars["metres moved recently"] = cfg.flag("moved recently") ? std::numeric_limits<double>::max() / 4.0 : 0.0;
    // Beams (owner, 2026-11-03): one beam hits the dummy; "+N Beams" counts only for lines that read it.
    if (!cfg.var("additional beams")) cfg.vars["additional beams"] = std::max(0.0, base("Beams"));
}

namespace {
// Blur's average Rating with gains at random, `gains` a second: a gain `lockout` s or more after the last one puts it
// back to 100 (Valerie's refresh; else only once Blur has run out after `lasts` s), "Blur N s after losing Blur" brings it
// back `regainAfter` s after an end. `cycle` gets the average seconds between Blur coming back.
double randomBlurAverage(double gains, double lockout, double lasts, double decay, double regainAfter, double& cycle) {
    if (gains <= 0.0) return 0.0;
    const double area = kMaxBlurRating * lasts - decay * lasts * lasts / 2.0;   // a Blur run to its end
    double sumArea = 0.0, sumT = 0.0;
    constexpr int kSteps = 4000;
    for (int i = 0; i < kSteps; ++i) {   // the wait past the lockout, by its quantiles
        const double t = lockout - std::log(1.0 - (i + 0.5) / kSteps) / gains;
        if (t <= lasts) {
            sumArea += kMaxBlurRating * t - decay * t * t / 2.0;
            sumT += t;
        } else {
            sumArea += area;
            sumT += std::min(t, lasts + regainAfter);
        }
    }
    cycle = sumT / kSteps;
    return sumArea / sumT;
}

} // namespace

// Obscure: Blur Rating a second from the enemy hits you evade or avoid (Config "seconds between enemy hits"; none by default), at
// most one an interval. ASSUMED: against the lower of the Attack and Spell chances, and while Blur is up, as other Rating gains.
double CalcContext::blurFromAvoiding() {
    const Defences& d = r.defences;
    if (d.enemyHitEvery <= 0.0) return 0.0;
    const double missed = std::min(1.0 - (1.0 - d.evadeChance) * (1.0 - d.avoidChance), 1.0 - (1.0 - d.spellEvadeChance) * (1.0 - d.spellAvoidChance));
    double rating = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "BlurRatingOnAvoid" && db.applies(m, ctx)) rating += m.value / 100.0 * kMaxBlurRating * std::min(missed / d.enemyHitEvery, 1.0 / std::stod(m.group));
    return rating;
}

// Blur (tlidb manual): gaining it gives 100 Blur Rating, which drops 10 a second, and Blur ends at 0. Gaining Blur
// again while it is active does nothing; only Valerie's Night Stroll's "Refreshes Blur upon gaining Blur" sets it
// back to 100 (owner). The rating counts at its time average:
// - a source that keeps firing (Damage Over Time, Shadow hits, "Has Blur"): Blur runs 100 -> 0 over 10 s and is
//   gained again at once, 50 on average, ending every 10 s;
// - with Valerie's refresh as well: back to 100 every refresh interval, so 100 - 10 x interval / 2. A refresh counts
//   as losing and gaining Blur (owner), so "after Blur ends" lines trigger on every refresh;
// - "Gains Blur for N s after losing Blur" alone: a 10 + N s cycle, 500 / (10 + N) on average.
// ASSUMED: those sources fire at least once per refresh interval on the dummy, and lines "while Blur is active"
// count fully even with a gap of N s per cycle. Config var "blur rating" overrides the average. Blur's own effect
// is defensive; Blur Effect scales "Blur gains an additional effect" lines only (confirmed).
void CalcContext::blur() {
    // "+50% chance to gain Blur when Reaping" is a source while the build reaps (owner, 2026-11-03).
    bool steady = flagSet("BlurSource");
    bool source = steady || (flagSet("BlurSourceReaping") && hasReaping);
    double regainAfter = std::numeric_limits<double>::infinity();
    for (const Mod& m : db.mods())
        if (m.stat == "BlurRegainAfterLoss" && db.applies(m, ctx)) regainAfter = std::min(regainAfter, m.value);
    double refresh = std::numeric_limits<double>::infinity();
    for (const Mod& m : db.mods())
        if (m.stat == "BlurRefreshInterval" && db.applies(m, ctx)) refresh = std::min(refresh, m.value);
    // Rating gained every second offsets the decay; at the decay rate or more Blur never ends (owner, 2026-11-01).
    const double decay = std::max(0.0, kBlurDecayPerSecond - base("BlurRatingPerSecond") - blurFromAvoiding());
    double lasts = decay > 0.0 ? kMaxBlurRating / decay : std::numeric_limits<double>::infinity();
    // The New God devours Blur every 4 s (NewGod.cpp), a loss like its end: a source that keeps firing gives it back at once.
    const double devoured = steady || !cfg.var("reaps per second") ? devourPeriod() : 0.0;
    if (devoured > 0.0) lasts = std::min(lasts, devoured);
    // "Gains Blur when Energy Shield starts to Charge": at each start (DefenceStates.cpp), the first one after Blur has run out, or
    // each one with Valerie's refresh. ASSUMED: the starts come evenly.
    if (const double starts = flagSet("BlurOnShieldCharge") && !source ? shieldChargeStartsEvery() : 0.0; starts > 0.0) {
        if (!std::isfinite(lasts) || std::max(refresh, starts) < lasts) {
            source = steady = true;
            if (std::isfinite(refresh)) refresh = std::max(refresh, starts);
        }
        if (!source) regainAfter = std::min(regainAfter, starts * std::ceil(lasts / starts - 1e-9) - lasts);
    }
    double average = 0.0, cycle = 0.0;   // cycle: seconds between Blur ending (or being refreshed)
    bool refreshed = false;
    if (source && !std::isfinite(lasts)) {
        average = kMaxBlurRating;   // never ends
    } else if (source && std::isfinite(refresh)) {
        refreshed = true;
        cycle = std::min(refresh, lasts);
        average = kMaxBlurRating - decay * cycle / 2.0;
    } else if (!std::isfinite(lasts)) {
        average = 0.0;   // nothing gives Blur
    } else if (source || std::isfinite(regainAfter)) {
        cycle = lasts + (source ? 0.0 : regainAfter);
        if (devoured > 0.0 && !source) {   // back N s after a devouring, until the next one
            cycle = devoured * (std::floor(regainAfter / devoured) + 1.0);
            lasts = cycle - regainAfter;
        }
        average = (kMaxBlurRating - (std::isfinite(lasts) ? decay * lasts / 2.0 : 0.0)) * lasts / cycle;
    }
    // Reaping alone gains Blur now and then (owner, 2026-12-05: Fire Swordsman's reaps alone let Blur drop): reaps a second
    // (the first pass's) x the chance. A gain while Blur is up refreshes it to 100 through Valerie's Night Stroll once its
    // interval has passed (owner); otherwise Blur runs out and the next gain, or "Blur N s after losing Blur", brings it
    // back. This pass takes random gains; the reaps' own timing (Ailments.cpp blurOnReaps) replaces it in the passes
    // after (Config vars "blur rating" and "blur cycle").
    double chance = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "BlurSourceReaping" && db.applies(m, ctx)) chance = std::max(chance, m.value);
    bool random = false;
    if (!steady && source && std::isfinite(lasts) && cfg.var("reaps per second")) {
        random = true;
        refreshed = std::isfinite(refresh) && refresh < lasts;
        average = randomBlurAverage(cfg.varOr("reaps per second", 0.0) * chance, refreshed ? refresh : lasts, lasts, decay,
                                    regainAfter, cycle);
        if (!cfg.var("blur rating") && chance > 0.0) {
            cfg.flags["blur from reaps"] = true;
            cfg.vars["blur gain chance"] = chance;
            cfg.vars["blur refresh interval"] = refreshed ? refresh : 0.0;
            cfg.vars["blur regain after"] = std::isfinite(regainAfter) ? regainAfter : -1.0;
            cfg.vars["blur decay"] = decay;
        }
        if (const auto c = cfg.var("blur cycle")) cycle = *c;
    }
    const bool configured = cfg.var("blur rating").has_value();
    double rating = std::clamp(cfg.varOr("blur rating", average), 0.0, kMaxBlurRating);
    // "Has 100 point(s) of fixed Blur Rating": that rating whatever the Config says, past the max, with a Blur source.
    double fixedBlur = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "FixedBlurRating" && db.applies(m, ctx)) fixedBlur = std::max(fixedBlur, m.value);
    if (source && fixedBlur > 0.0) {
        rating = fixedBlur;
        cycle = 0.0;
    }
    cfg.vars["blur rating"] = rating;
    cfg.flags["blur"] = rating > 0;
    countJumps();   // Context.cpp
    blurDefences();
    r.blurRating = rating;
    r.blurCycle = rating > 0 ? cycle : 0.0;
    r.blurRefreshed = rating > 0 && refreshed;
    // The Dummy steps the rating along its cycle (Config "blur rating" at each moment) unless the Config sets it.
    // Random gains have no fixed cycle to step: the Dummy holds the average.
    // The Dummy also holds it with a gap after each devouring (its cycle steps a Blur that runs out).
    const bool gap = devoured > 0.0 && !source;
    r.blurDecay = !configured && !random && !gap && rating > 0 && cycle > 0.0 ? decay : 0.0;
    // Lich's Stab In The Back (owner, 2026-11-03: it depends on how Blur comes back): a Main Skill cast while Blur is
    // active spends it for +30% additional damage. A source on hit, on damage over time or always ("Has Blur") gives
    // it back at once, so every cast has it. ASSUMED: so do the other sources (a Terra cast, Reaping, moving, a fixed
    // rating). With only "Gains Blur for N s after losing Blur", it is back N s after a cast and the next cast takes
    // it: one cast in ceil(N x casts a second). Blur's average rating is left as worked out above.
    if (const double stab = base("StabInTheBack"); stab > 0.0) {
        const double casts = cfg.varOr("casts per second", 0.0);   // from the first pass
        double share = 0.0;
        if (source || fixedBlur > 0.0) share = 1.0;
        else if (std::isfinite(regainAfter) && casts > 0.0) share = 1.0 / std::max(1.0, std::ceil(regainAfter * casts - 1e-9));
        if (share > 0.0) db.add(builtin("Damage", ModType::Additional, stab * share, "Stab In The Back"));
        r.breakdown.add("Buffs", std::format("Stab In The Back: +{:g}% additional damage on {:.0f}% of casts (Blur spent "
                                             "and regained)", stab, share * 100.0));
    }
    // "+25% additional damage for 3 s after Blur ends": up its duration out of every cycle.
    std::vector<Mod> added;   // db.add may move the mods the loop reads
    for (const Mod& m : db.mods()) {
        if (m.stat != "BlurEndDamage" || !db.applies(m, ctx)) continue;
        const double uptime = cycle > 0.0 ? std::min(1.0, std::stod(m.group) / cycle) : 0.0;
        added.push_back(builtin("Damage", ModType::Additional, m.value * uptime, m.source));
    }
    db.add(added);
    movementFrom("blur", cycle > 0.0 ? 1.0 / cycle : 0.0);
    if (rating > 0)
        r.breakdown.add("Buffs", std::format("Blur: {:.0f} Rating on average, {} every {:g} s", rating,
                                             refreshed ? "refreshed (lost and gained)" : "ends", cycle));
}

// Night Feather Entanglement (Witch of the Night): one stack per active Tangle, max 2.
// The defences were worked out before Blur was known: again with it, when a line reads it ("[Stealth Stab] -15% additional
// damage taken while Blur is active", issue #11) and for the damage its Rating avoids.
void CalcContext::blurDefences() {
    if (!cfg.flag("blur")) return;
    defenceFlags.insert("blur");
    laterDefences();   // Context.cpp
}

void CalcContext::nightFeather() {
    if (tangled && flagSet("NightFeatherSource")) {
        constexpr double max = 2.0;
        const double stacks = std::min(max, r.tangles);
        cfg.vars["night feather"] = stacks;
        cfg.flags["night feather"] = stacks > 0;
        cfg.flags["night feather at max"] = stacks >= max;
        Mod dmg = builtin("Damage", ModType::Additional, 7.0, "Night Feather Entanglement");
        dmg.requiredTags = bit(SkillTag::Tangle);
        dmg.per = perVar("night feather");
        dmg.effectStat = "NightFeatherEffect";
        db.add(dmg);
        Mod cdr = builtin("CooldownRecoverySpeed", ModType::Increased, 3.0, "Night Feather Entanglement");
        cdr.per = perVar("night feather");
        cdr.effectStat = "NightFeatherEffect";
        db.add(cdr);
    }
}

void CalcContext::playerBuffs() {
    // Spell Aggression: additionally +7% cast speed and spell damage, scaled by its effect.
    if (flagSet("GainSpellAggression") || cfg.flag("spell aggression")) {
        cfg.flags["spell aggression"] = true;
        Mod speed = builtin("CastSpeed", ModType::Additional, 7.0, "Spell Aggression");
        speed.effectStat = "SpellAggressionEffect";
        db.add(speed);
        Mod dmg = builtin("Damage", ModType::Additional, 7.0, "Spell Aggression");
        dmg.requiredTags = bit(SkillTag::Spell);
        dmg.effectStat = "SpellAggressionEffect";
        db.add(dmg);
    }
    // Attack Aggression (tlidb hover): additionally +5% Attack Speed and Attack Damage, and +10% Movement Speed (the
    // sheet's Movement Speed Bonus row; tester's report, 2026-12-07), scaled by its effect.
    // "25% chance to gain Attack Aggression on defeat": its share of the time, at the Config's enemies defeated a second. ASSUMED: 4 s,
    // what the lines that name a duration give.
    constexpr double kAggressionSeconds = 4.0;
    const bool aggression = flagSet("GainAttackAggression") || cfg.flag("attack aggression");
    const double held = aggression ? 1.0 : std::min(1.0, base("AttackAggressionOnDefeat") / 100.0 * cfg.varOr("enemies defeated per second", 0.0) * kAggressionSeconds);
    if (held > 0.0) {
        if (held >= 1.0) cfg.flags["attack aggression"] = true;
        Mod move = builtin("MovementSpeed", ModType::Increased, 10.0 * held, "Attack Aggression");
        move.effectStat = "AttackAggressionEffect";
        db.add(move);
        defenceMods.push_back(move);
        laterDefences();   // Context.cpp
        Mod speed = builtin("AttackSpeed", ModType::Additional, 5.0 * held, "Attack Aggression");
        speed.effectStat = "AttackAggressionEffect";
        db.add(speed);
        Mod dmg = builtin("Damage", ModType::Additional, 5.0 * held, "Attack Aggression");
        dmg.requiredTags = bit(SkillTag::Attack);
        dmg.effectStat = "AttackAggressionEffect";
        db.add(dmg);
    }
    if (cfg.flag("attack aggression") || cfg.flag("spell aggression")) cfg.flags["attack or spell aggression"] = true;
    if (stalker)
        db.add(builtin("MultistrikeExtraDamage", ModType::Additional, kStalkerDamagePerStack * stalkerStacks, "Stalker"));
    // Torment (Spacetime Cutting, owner 2026-10-30): a stack each time Damage Over Time is dealt, so at max.
    // Also gained when Reaping, while the build reaps; Torment Effect scales it and its "gains an additional effect"
    // lines (tlidb, owner 2026-11-01).
    if (flagSet("TormentSource") || (flagSet("TormentOnReap") && base("ReapSource") > 0.0)) {
        cfg.flags["torment"] = true;
        Mod torment = builtin("DotDamage", ModType::Additional, kTormentPerStack * kTormentMaxStacks, "Torment");
        torment.effectStat = "TormentEffect";
        db.add(torment);
    }
}

// Hasten (tlidb "Quickness"): additionally +8% attack and cast speed, and Movement Speed (a player's sheet from the owner,
// 2026-12-26: Quickness x1.08 in Movement Speed Additional Bonus).
void CalcContext::hasten() {
    if (flagSet("Hasten") || cfg.flag("hasten")) {   // scaled by "+X% Hasten Effect"
        cfg.flags.try_emplace("hasten", true);         // "... when having Hasten"
        for (const char* stat : {"CastSpeed", "AttackSpeed", "MovementSpeed"}) {
            Mod m = builtin(stat, ModType::Additional, 8.0, "Hasten");
            m.effectStat = "HastenEffect";
            db.add(m);
        }
    }
}

// Stealth (tlidb hover): "+4% Movement Speed and +4% Mobility Skill Cooldown Recovery Speed per stack for 6s. Stacks up to 10
// times", from a follower's Spiral Strike as it inflicts Wilt. ASSUMED: at max while the follower has Wilt to inflict, none
// without; Config "stealth stacks" sets it.
void CalcContext::stealth() {
    const bool wilts = std::ranges::find(build.externalAilments, "Wilt") != build.externalAilments.end();
    const double most = 10.0 + base("MaxStealth"), stacks = std::clamp(cfg.varOr("stealth stacks", wilts ? most : 0.0), 0.0, most);
    cfg.vars.try_emplace("stealth stacks", stacks);
    if (stacks <= 0.0) return;
    const std::string source = std::format("Stealth ({:g} stacks)", stacks);
    db.add(builtin("MovementSpeed", ModType::Increased, 4.0 * stacks, source));
    Mod recovery = builtin("CooldownRecoverySpeed", ModType::Increased, 4.0 * stacks, source);
    recovery.requiredTags = bit(SkillTag::Mobility);
    db.add(std::move(recovery));
}

// Repentance and Profane (tlidb hovers), buffs on the player.
// Repentance: "+4% additional Erosion Damage (multiplies) for each stack of Repentance. Stacks up to 4 time(s). Lasts
// 8s"; Portrait of a Fallen Saintess gives a stack whenever a Blessing is gained, and "+N Max Repentance Stacks" raises
// the 4. ASSUMED: held at max while the build gains a Blessing (a gain every few seconds keeps 8 s stacks up), unless
// the Config's "stack of repentance" says otherwise (capped at the max).
// Profane: "Additionally increases Wilt and Deterioration Duration by 7%. Additionally increases Erosion Damage by 7%
// for 10s", gained when inflicting Wilt or Deterioration. ASSUMED: up all fight while this skill can inflict either.
void CalcContext::repentanceAndProfane() {
    if (flagSet("RepentanceSource")) {
        const double max = 4.0 + base("MaxRepentanceStacks");
        const bool gains = cfg.varOr("focus blessing", 0.0) > 0.0 || cfg.varOr("agility blessing", 0.0) > 0.0 ||
                           cfg.varOr("tenacity blessing", 0.0) > 0.0;
        const double stacks = std::clamp(cfg.varOr("stack of repentance", gains ? max : 0.0), 0.0, max);
        cfg.vars["stack of repentance"] = stacks;
        r.breakdown.add("Buffs", std::format("Repentance: {:g} of {:g} stacks", stacks, max));
    }
    if (flagSet("ProfaneSource") && !cfg.flag("profane") &&
        (base("DeteriorationChance") > 0.0 || groupSum("AilmentChance", "wilt") > 0.0)) {
        cfg.flags["profane"] = true;
        r.breakdown.add("Buffs", "Profane: up (the skill inflicts Wilt or Deterioration)");
    }
    // "Has Profane" (gear): always up, unless the Config switches it off.
    if (flagSet("HasProfane") && !cfg.flags.contains("profane")) {
        cfg.flags["profane"] = true;
        r.breakdown.add("Buffs", "Profane: up (always)");
    }
    // You have Profane once, however many things give it.
    if (flagSet("HasProfane")) {
        std::set<std::string> seen;
        std::erase_if(db.mutableMods(), [&](const Mod& m) {
            if (m.effectStat != "ProfaneEffect") return false;
            return !seen.insert(m.stat + "|" + m.group).second;
        });
    }
}

// Ferocity (tlidb): +10% additional Physical Damage.
void CalcContext::ferocity() {
    if (flagSet("Ferocity")) {
        Mod m = builtin("Damage", ModType::Additional, kFerocityPhysical, "Ferocity");
        m.damageTypes = bit(DamageType::Physical);
        db.add(m);
    }
    // Projectile Amplification (follower): +1.4% additional projectile damage per stack (multiplies). Read only with a follower
    // that gives it, so the Config lists it only then.
    if (build.followerAmplification && cfg.varOr("projectile amplification", 0.0) > 0) {
        Mod m = builtin("Damage", ModType::Additional, 1.4, "Projectile Amplification");
        m.requiredTags = bit(SkillTag::Projectile);
        m.per = perVar("projectile amplification", /*multiplies=*/true);
        db.add(m);
        m.requiredTags |= bit(SkillTag::Minion);   // "This unit and nearby allies": your Minions too (owner, 2026-12-31)
        db.add(m);
    }
}

// Feline Stimulant (Kitty Express) and Pure Heart (Azure Gunslinger), tlidb: "+5% additional Attack Damage for each
// stack (multiplies)", Feline up to 3 stacks and Pure Heart up to 5, plus "+N Max ... stacks". At max on the dummy
// (owner, 2026-10-31: the player keeps everything up). "when having Feline Stimulant" lines hold with it.
// Config "pure heart stacks" sets Pure Heart's stacks, max by default (owner, 2026-12-04); "feline stimulant stacks" sets
// Feline Stimulant's, max when something triggers the main skill, else 0 (owner, 2026-12-05; LoadContext::mainTriggers).
// Escapist's Firepower Coverage throws bombs on its own: those throws trigger the Main Skill for Kitty Express (owner,
// 2026-12-05, FUNKIE's Hammer of Ash), so its stacks stay at max.
// Leap Attack (owner, 2026-12-23): the leap that consumes a Demolisher Charge gains its buff once for each enemy hit, 5 for an
// Elite, and takes it itself; the leaps of the next 2 s have it too. ASSUMED: leaps inside the buff add no bonuses of their
// own, and the 2 s take your Skill Effect Duration. The bonuses are increased, so the average over the leaps is exact; the
// consuming leap always has them whole. The rate is the first pass's (until then every leap has them).
void CalcContext::leapBuff() {
    constexpr double kLeapBuffSeconds = 2.0;
    const double damage = base("LeapBuffDamage"), area = base("LeapBuffArea"), interval = base("DemolisherInterval");
    if (damage <= 0.0 || interval <= 0.0) return;
    const double bonuses = std::min(base("LeapBuffMax"), cfg.varOr("enemy count", kEliteEnemyCount));
    double share = 1.0;
    if (castsPerSecond && *castsPerSecond > 0.0) {
        const double consuming = demolisherShare(interval / demolisherSpeed(), 1.0 / *castsPerSecond, false, 0.0);
        share = std::min(1.0, consuming * (1.0 + std::floor(characterDuration(kLeapBuffSeconds) * *castsPerSecond + 1e-9)));
    }
    auto give = [&](const char* stat, double value, bool consuming) {
        Mod m = builtin(stat, ModType::Increased, value, "Leap Attack's buff");
        m.skillScope = s.name;
        if (consuming) m.conditions.push_back({"consuming demolisher charge"});
        db.add(std::move(m));
    };
    give("Damage", damage * bonuses * share, false);
    give("Damage", damage * bonuses * (1.0 - share), true);
    give("SkillArea", area * bonuses * share, false);
    r.breakdown.add("Buffs", std::format("Leap Attack's buff: {:g} bonuses (+{:g}% damage) on {:.0f}% of leaps", bonuses, damage * bonuses, share * 100.0));
}

// Valkyrie's Hymn (Valkyrie's Night Patrol; tlidb hover): "+4% additional Elemental Damage to Attack Skills for each stack of
// Valkyrie's Hymn (multiplies). Stacks up to 4 time(s). Lasts 8s", a stack for every 2% Max Mana consumed. Sustained casts keep
// it at max (owner, 2026-12-04, for its max-stack bonus), but only while something consumes Mana (issue 86: all Mana sealed):
// with none unsealed, or every skill you use free, it has no stacks. Config "valkyrie's hymn stacks" sets the count.
bool CalcContext::consumesMana() {
    if (const auto set = build.config.var("mana consumed recently")) return *set > 0.0;
    if (unsealedMana() <= 0.0) return false;
    if (flagSet("MysticMercurySource")) {   // Rosa's Mercury cycle: known from the first pass
        const auto spent = cfg.var("mana consumed per second");
        if (!spent || *spent > 0.0) return true;
    } else if ((skillUsed(s) && skillCostPerCast() > 0.0) || currentManaSpentPerSecond(1.0) > 0.0) {
        return true;
    }
    return cfg.flag("another skill costs mana") && !flagSet("NoManaCost") && lifeCostShare() < 1.0;
}

void CalcContext::valkyriesHymn() {
    if (base("ValkyriesHymnSource") <= 0.0 && !cfg.var("valkyrie's hymn stacks")) return;
    constexpr double kHymnMax = 4.0, kHymnDamage = 4.0;
    const double most = kHymnMax + base("MaxValkyriesHymn");
    const double held = std::clamp(cfg.varOr("valkyrie's hymn stacks", consumesMana() ? most : 0.0), 0.0, most);
    cfg.vars["valkyrie's hymn stacks"] = held;
    cfg.flags["having max valkyrie's hymn"] = held >= most;   // "Upon reaching Max Valkyrie's Hymn Stacks" (ModParserPreprocess.cpp)
    r.breakdown.add("Buffs", std::format("Valkyrie's Hymn: {:g} of {:g} stacks", held, most));
    if (held <= 0.0) return;
    Mod m = builtin("Damage", ModType::Additional, (std::pow(1.0 + kHymnDamage / 100.0, held) - 1.0) * 100.0, "Valkyrie's Hymn");
    m.damageTypes = bit(DamageType::Fire) | bit(DamageType::Cold) | bit(DamageType::Lightning);
    m.requiredTags = bit(SkillTag::Attack);
    db.add(std::move(m));
}

// Buffs by turns (Kaleidoscope) for the Dummy, which steps through them; the calculation averages them (ModDB::more).
static void buffTurns(CalcContext& c) {
    if (c.cfg.vars.contains("buff turn")) return;
    for (const Mod& m : c.db.mods())
        if (m.turns > 1 && m.turnSeconds > 0.0) {
            const auto name = m.source.rfind(": ");
            c.addChanceState({"buff turn", name == std::string::npos ? m.source : m.source.substr(name + 2), "Buffs", "", 0.0,
                              static_cast<double>(m.turns), 1.0 / m.turnSeconds, 1.0, 1.0, m.turnSeconds, 0.0, false, "turns"});
            return;
        }
}

void CalcContext::stackBuffs() {
    buffTurns(*this);
    struct StackBuff {
        const char* source;
        const char* maxStat;
        double baseMax;
        const char* name;
        const char* configVar;   // the Config value that sets the stacks, or empty
    };
    for (const StackBuff& buff : {StackBuff{"FelineStimulantSource", "MaxFelineStimulant", 3.0, "Feline Stimulant", "feline stimulant stacks"},
                                  StackBuff{"PureHeartSource", "MaxPureHeart", 5.0, "Pure Heart", "pure heart stacks"}}) {
        if (!flagSet(buff.source)) continue;
        const double max = buff.baseMax + base(buff.maxStat);
        // Pure Heart comes from Attack Mobility skills: none by default with none equipped (owner, 2026-12-26).
        // Feline Stimulant comes from triggering the main skill: none with nothing that does (owner, 2026-12-05).
        const bool given = buff.source == std::string_view("PureHeartSource") ? build.attackMobility : build.mainTriggered;
        const double usual = given ? max : 0.0;
        const double stacks = *buff.configVar ? std::clamp(cfg.varOr(buff.configVar, usual), 0.0, max) : max;
        if (stacks <= 0.0) continue;
        const std::string name = buff.name;
        if (name == "Feline Stimulant") {
            cfg.flags["feline stimulant"] = true;
            cfg.flags["feline stimulant at max"] = stacks >= max;
        }
        // Azure Gunslinger's "-8% additional damage taken when Pure Heart is active" (tester's report, 2026-12-07).
        if (name == "Pure Heart") {
            cfg.flags.try_emplace("pure heart is active", true);
            if (cfg.flag("pure heart is active")) defenceFlag("pure heart is active");   // Context.cpp
        }
        Mod m = builtin("Damage", ModType::Additional, (std::pow(1.05, stacks) - 1.0) * 100.0,
                        std::format("{} ({:g} stacks, multiplying)", name, stacks));
        m.requiredTags = bit(SkillTag::Attack);
        db.add(m);
    }
}

// Cruelty's buff (and Precise: Cruelty's): "+40% chance to gain 5 stack(s) of buffs when hitting an Elite", "2.5% additional
// Aura Effect per stack of the buff for 4 s. Stacks up to 40 time(s)". The game shows no count; the stacks held come from
// the chance to gain them and the attack rate (owner, 2026-11-09): stacks gained a use x uses a second x each stack's
// duration, up to the max. The dummy counts as an Elite. ASSUMED: one roll for each use of the skill (not each hit or
// Shadow), each stack timed on its own. The uses a second come from the first pass; in the first pass the stacks are at
// max. Config "<aura> stacks" ("cruelty stacks") sets them.
void CalcContext::auraBuffStacks() {
    struct Stacks {
        double perStack = 0.0, max = 0.0, duration = 0.0, gain = 0.0, perProc = 0.0;
    };
    std::map<std::string, Stacks> auras;
    for (const Mod& m : db.mods()) {
        if (!m.stat.starts_with("AuraBuff")) continue;
        Stacks& a = auras[m.skillScope];
        if (m.stat == "AuraBuffPerStack") a.perStack += m.value;
        else if (m.stat == "AuraBuffMaxStacks") a.max = std::max(a.max, m.value);
        else if (m.stat == "AuraBuffDuration") a.duration = std::max(a.duration, m.value);
        else if (m.stat == "AuraBuffGain" && m.value > a.gain) {
            a.gain = m.value;
            a.perProc = m.group.empty() ? 0.0 : std::stod(m.group);
        }
    }
    // Seething Silhouette's Berserk: your uses and the Spirit's casts together (SkillDps.cpp, "aura stack uses").
    const std::optional<double> uses = cfg.var("aura stack uses") ? cfg.var("aura stack uses") : cfg.var("casts per second");
    for (const auto& [aura, a] : auras) {
        if (a.perStack <= 0.0 || a.max <= 0.0) continue;
        std::string key = aura;
        std::ranges::transform(key, key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        double stacks = a.max;
        const auto set = cfg.var(key + " stacks");
        if (set) stacks = std::clamp(*set, 0.0, a.max);
        else if (uses) stacks = std::min(a.max, a.gain * *uses * a.duration);
        Mod m = builtin("AuraEffect", ModType::Additional, a.perStack * stacks,
                        std::format("{} ({:.1f} of {:g} stacks: {:g} gained a use, {:.2f} uses a second, {:g} s each)", aura,
                                    stacks, a.max, a.gain, uses.value_or(0.0), a.duration));
        m.skillScope = aura;
        db.add(m);
        // Cold Start (owner, 2026-11-09, ruling 2): from 0, at the stacks gained a second, to the stacks held.
        r.coldRamps.push_back({key + " stacks", aura + " stacks", stacks, a.max, uses ? a.gain * *uses : 0.0, 1.0});
        // The Dummy rolls them (owner, 2026-11-10): each use rolls the chance for perProc stacks of `duration` s each.
        // ASSUMED: at the max, a success adds none (the count is capped, each stack keeping its own time).
        if (!set && uses && *uses > 0.0 && a.perProc > 0.0 && a.duration > 0.0)
            addChanceState({key + " stacks", aura + " stacks", "Buffs", "", stacks, a.max, *uses,
                            std::clamp(a.gain / a.perProc, 0.0, 1.0), a.perProc, a.duration, 0.0, false, "use"});
    }
}

// Mystic Spread (tlidb): "+14% additional Spell Damage for 8s, stacks up to 4 time(s)", each stack timed on its own;
// the stacks multiply (owner, 2026-10-31: the buff's tooltip says "(multiplies)"): 1.14^stacks. Ishtar's Arcane Circle
// (Origin Tartarus) grants 1 per cast. It has a cooldown, so it cannot Spell Burst itself (tlidb's Spell Burst hover): its
// "50% chance ... for each stack of Spell Burst this unit consumes" is rolled on the bursts of the follower's other
// skills (owner, 2026-12-30). So the stacks held are those gained in the last 8 s, up to the max: averaged over where the
// circle's casts and the bursts fall in those 8 s, and over the rolls. It fits the two things known: a player's 5 to 6
// stacks (2 Max Spell Burst, Cooldown Reduction, max 6: 5.3 here), and +3 keeping the 4-stack max (owner, 2026-10-28).
// ASSUMED: the follower recharges in 2 s, as the player does, and bursts at once; you stay in the circle, always up; at
// the max a new stack replaces the oldest. Config "mystic spread stacks" sets the stacks.
namespace {
constexpr double kMysticSpreadSeconds = 8.0, kMysticSpreadPerStack = 1.14, kArcaneCircleCooldown = 6.0;

struct MysticStacks {
    double held = 0.0, factor = 1.0;
    double full = 0.0;   // share of the time at the max
};

MysticStacks mysticStacks(double max, double castEvery, int perBurst, double chance) {
    // Uses `every` s apart in the 8 s: the whole number, or one more for the rest's share of the time.
    const auto inWindow = [](double every) {
        const double uses = kMysticSpreadSeconds / every, whole = std::floor(uses + 1e-9);
        const double more = std::max(0.0, uses - whole);
        return std::array<std::pair<int, double>, 2>{{{static_cast<int>(whole), 1.0 - more}, {static_cast<int>(whole) + 1, more}}};
    };
    MysticStacks out{0.0, 0.0};
    for (const auto& [casts, castShare] : inWindow(castEvery))
        for (const auto& [bursts, burstShare] : inWindow(kSpellBurstRechargeSeconds)) {
            const int rolls = bursts * perBurst;
            std::vector<double> gained(static_cast<std::size_t>(rolls) + 1, 0.0);   // the chance of each number of successes
            gained[0] = 1.0;
            for (int roll = 1; roll <= rolls; ++roll)
                for (int k = roll; k >= 0; --k) {
                    const auto at = static_cast<std::size_t>(k);
                    gained[at] = gained[at] * (1.0 - chance) + (k > 0 ? gained[at - 1] * chance : 0.0);
                }
            for (int k = 0; k <= rolls; ++k) {
                const double p = castShare * burstShare * gained[static_cast<std::size_t>(k)], stacks = std::min(max, static_cast<double>(casts + k));
                out.held += p * stacks;
                if (stacks >= max) out.full += p;
                out.factor += p * std::pow(kMysticSpreadPerStack, stacks);
            }
        }
    return out;
}
} // namespace

// Spell Torrent: "Triggers a Lv. 1 Arcane Circle for allies when their Mystic Spread reaches the limit. Interval: 2s" (owner,
// 2027-01-02: counted): 1.4% additional Spell Damage for each enemy that enters, up to 15 (tlidb), the dummy as 5. ASSUMED: up while
// the stacks are full, not its 6 s longer; no Empower Effect. Your own Arcane Circle is the same buff: only the stronger counts.
void CalcContext::spellTorrent(double full) {
    if (!flagSet("MysticSpreadCircle") || full <= 0.0) return;
    constexpr double kPerEnemy = 1.4, kMostEnemies = 15.0;
    Mod m = builtin("Damage", ModType::Additional, kPerEnemy * full, "Arcane Circle (Spell Torrent)");
    m.requiredTags = bit(SkillTag::Spell);
    m.per = PerStat{};
    m.per->var = "enemy count";
    m.per->maxSteps = kMostEnemies;
    double own = 0.0;
    for (const Mod& o : db.mods())
        if (o.stat == "Damage" && o.type == ModType::Additional && o.source.find("Arcane Circle") != std::string::npos &&
            !o.source.starts_with("Follower") && !(o.requiredTags & bit(SkillTag::Minion)) && db.applies(o, ctx))
            own += db.effectiveValue(o, ctx);
    Mod minions = m;   // "for allies": your Minions too, as Mystic Spread
    minions.requiredTags |= bit(SkillTag::Minion);
    if (own > 0.0) {   // what it adds on top of a weaker one of your own
        const double torrent = db.effectiveValue(m, ctx);
        m.per.reset();
        m.value = std::max(0.0, (1.0 + torrent / 100.0) / (1.0 + own / 100.0) - 1.0) * 100.0;
    }
    if (m.value > 0.0) db.add(m);
    db.add(minions);
}

void CalcContext::mysticSpread() {
    if (!flagSet("MysticSpread")) return;
    const double max = 4.0 + base("MaxMysticSpread");
    MysticStacks stacks;
    if (const auto set = cfg.var("mystic spread stacks")) {
        stacks.held = std::clamp(*set, 0.0, max);
        stacks.factor = std::pow(kMysticSpreadPerStack, stacks.held);
        stacks.full = stacks.held >= max ? 1.0 : 0.0;
    } else {
        const bool bursts = cfg.varOr("follower spell burst", 1.0) > 0.0;   // it has a skill that can burst
        const int perBurst = bursts ? static_cast<int>(std::clamp(cfg.varOr("follower max spell burst", 0.0), 0.0, 50.0)) : 0;
        stacks = mysticStacks(max, std::max(0.1, cfg.varOr("follower arcane circle interval", kArcaneCircleCooldown)), perBurst,
                              std::clamp(cfg.varOr("follower mystic spread chance", 0.5), 0.0, 1.0));
    }
    Mod m = builtin("Damage", ModType::Additional, (stacks.factor - 1.0) * 100.0,
                    std::format("Mystic Spread ({:.2f} stacks, multiplying)", stacks.held));
    m.requiredTags = bit(SkillTag::Spell);
    db.add(m);
    m.requiredTags |= bit(SkillTag::Minion);   // "to allies": your Minions too (owner, 2026-12-31). ASSUMED: with your stacks
    db.add(m);
    spellTorrent(stacks.full);
}

// Terra (tlidb manual, owner 2026-10-28). One Terra at a time; a recast replaces it, so the player recasts as each
// Terra ends and it is always up. A cast consumes all Terra Charge stacks; each adds the card's bonus ("+26% additional
// damage for every Terra Charge consumed", the bonuses adding up) for that Terra's whole duration. Stacks restored
// during one Terra: a restore takes base / (1 + Terra Charge Recovery Speed bonuses) (Kingly Armor sets the speed
// instead). The Terra is recast as it ends, or once its charges are full if later (owner, 2026-12-23); skills with no stated
// duration (eruption skills) are recast at full charges. Config "terra charges consumed" sets the count.
//
// Selena (owner, 2026-10-28): Activation Medium: Terra recasts the Terra as soon as the charges are full, and builds
// with The Cycle I Resist cast that way too; a recast before the Terra ends reaps part of its remaining duration.
// Config "terra recast interval" sets the seconds between casts. Layered Hem adds Max Spell Burst to the max charges
// (up to its cap); The Cycle I Resist adds a share of Crit Rating bonuses to Terra Skill Duration; Artificial Moon
// makes each consumed charge worth its value instead of the card's. ASSUMED: a recast is never sooner than the
// card's Cooldown. Lonely Ensemble's Crimson Shades: one per N Max Spell Burst, up to the cap, each a copy of the
// Terra with the charge bonus and less damage (owner); ASSUMED all are up and on the dummy (needs a dummy test).
void CalcContext::skillBuffStacks() {
    // Berserking Blade's Skill Area buff has stacks of its own, apart from a support's buff on the skill (Willpower): at max, a
    // stack a hit on an Elite, as the dummy is. Berserking Blade: Sweep doubles the limit.
    if (const Mod* area = db.findOverride("AreaBuffMaxStacks", ctx)) {
        const double limit = area->value * db.more({"AreaBuffMaxStacks"}, ctx);
        for (Mod& m : db.mutableMods())
            if (m.stat == "SkillArea" && m.per && m.per->var == "skill buff stacks") m.per->var = "skill area buff stacks";
        if (!cfg.var("skill area buff stacks")) cfg.vars["skill area buff stacks"] = limit;
        const double held = cfg.varOr("skill area buff stacks", 0.0);
        r.coldRamps.push_back({"skill area buff stacks", s.name + " Skill Area stacks", held, std::max(held, limit), cfg.varOr("hits per second", 0.0), 1.0});
    }
    // A skill's own buff stacks (Wilt Spike) sit at max while it keeps hitting (owner).
    // Arrow Einherjar's Advancement raises its Sentries' limit ("+5 buff stack upper limit").
    const Mod* most = db.findOverride("SkillBuffMaxStacks", ctx);
    if (most && !cfg.var("skill buff stacks")) cfg.vars["skill buff stacks"] = most->value + base("SkillBuffMaxStacksBonus");
    // Cold Start (owner, 2026-11-09, ruling 2): from 0 at the card's gain (a stack a hit, a use, or every N s) to the
    // stacks held. With no gain on the card, at the first hit, as Pre-buffed.
    if (most && !most->group.empty()) {
        const double held = cfg.varOr("skill buff stacks", 0.0);
        double gain = 0.0;
        if (most->group == "hit") gain = cfg.varOr("hits per second", 0.0);
        else if (most->group == "use") gain = cfg.varOr("casts per second", 0.0);
        else if (const double every = std::stod(most->group); every > 0.0) gain = 1.0 / every;
        r.coldRamps.push_back({"skill buff stacks", s.name + " buff stacks", held, std::max(held, most->value), gain, 1.0});
    }
    // Languish changes the buff's effect: the card's per-stack damage bonus no longer applies (owner).
    if (flagSet("SkillBuffReplaced"))
        std::erase_if(db.mutableMods(), [](const Mod& m) {
            return m.stat == "Damage" && m.per && m.per->var == "skill buff stacks";
        });
}

// Buffs gained on Critical Strike for N s (Mod::critBuffSeconds, ModDB::effectiveValue): the calculation holds each at
// its chance of a crit within its duration, or (with an interval) at its mean stack count. The Dummy rolls them on the
// crits (owner, 2026-11-10): one state per duration (and interval), all on the same crits. Config "crit buff up <s>" /
// "crit buff stacks <s>|<interval>" set them. ASSUMED: these crits are rolled apart from the hits' own crit damage.
void CalcContext::critBuffStates() {
    const auto chance = cfg.var("crit chance"), hits = critRolls(cfg);   // one crit roll a use and source
    const bool rates = chance && hits && *hits > 0.0;   // not in the first pass: the buffs are up there
    const double p = rates ? std::clamp(*chance, 0.0, 1.0) : 0.0;
    std::map<std::string, ChanceState> states;
    for (const Mod& m : db.mods()) {
        if (!rates || m.critBuffSeconds <= 0.0 || !db.applies(m, ctx)) continue;
        const bool stacking = m.critBuffInterval > 0.0;
        const std::string var = stacking ? std::format("crit buff stacks {:g}|{:g}", m.critBuffSeconds, m.critBuffInterval)
                                         : std::format("crit buff up {:g}", m.critBuffSeconds);
        if (states.contains(var) || cfg.var(var)) continue;
        ChanceState c{var, "", "Buffs", "crit"};
        c.event = "crit";
        c.eventsPerSecond = *hits;
        c.chance = p;
        c.seconds = m.critBuffSeconds;
        if (stacking) {
            const double h = 1.0 / *hits, k = std::max(1.0, std::ceil(m.critBuffInterval / h - 1e-9));
            c.label = std::format("On crit stacks ({:g} s, every {:g} s)", m.critBuffSeconds, m.critBuffInterval);
            c.held = p > 0.0 ? m.critBuffSeconds / (h * (k - 1.0 + 1.0 / p)) : 0.0;
            c.max = std::ceil(m.critBuffSeconds / m.critBuffInterval - 1e-9);
            c.interval = m.critBuffInterval;
        } else {
            c.label = std::format("On crit ({:g} s)", m.critBuffSeconds);
            c.held = 1.0 - std::pow(1.0 - p, *hits * m.critBuffSeconds);
            c.onOff = true;
        }
        states.emplace(var, std::move(c));
    }
    // A buff gained when casting for N s (Mod::castBuffSeconds): up from each use for N s (ruling 3), on the run's uses.
    // A Pactspirit effect up for N s out of a fixed cooldown (Mod::timedCooldown): from the first hit, on its cooldown.
    const double casts = cfg.varOr("casts per second", 0.0);
    const double scale = cfg.varOr("skill effect duration scale", 1.0);
    for (const Mod& m : db.mods()) {
        if (!db.applies(m, ctx)) continue;
        if (m.castBuffSeconds > 0.0 && casts > 0.0 && casts * m.castBuffSeconds < 1.0) {
            const std::string var = std::format("cast buff up {:g}", m.castBuffSeconds);
            if (states.contains(var) || cfg.var(var)) continue;
            ChanceState c{var, std::format("Buff on cast ({:g} s)", m.castBuffSeconds), "Buffs", ""};
            c.held = casts * m.castBuffSeconds;
            c.eventsPerSecond = casts;
            c.chance = 1.0;
            c.seconds = m.castBuffSeconds;
            c.onOff = true;
            c.event = "use";
            states.emplace(var, std::move(c));
        } else if (m.timedCooldown > 0.0 && m.source.starts_with("Miraculous Gain: ")) {
            // A Miraculous Gain pick (Blessings.cpp miraculousStates): one of the Gains' picks, rolled per Gain.
            const std::string var = m.source + " up";
            const double gains = miraculousGains();
            if (gains <= 0.0 || states.contains(var) || cfg.var(var)) continue;
            ChanceState c{var, m.source, "Buffs", "miraculous gain"};
            c.chance = std::min(1.0, 1.0 / (m.timedCooldown * gains));
            c.held = 1.0 - std::pow(1.0 - c.chance, gains * m.timedSeconds * scale);
            c.eventsPerSecond = gains;
            c.seconds = m.timedSeconds * scale;
            c.onOff = true;
            c.event = "pick";
            states.emplace(var, std::move(c));
        } else if (m.timedCooldown > 0.0 && m.timedSeconds * scale < m.timedCooldown) {
            const std::string var = std::format("timed effect up {:g}|{:g}", m.timedSeconds, m.timedCooldown);
            if (states.contains(var) || cfg.var(var)) continue;
            ChanceState c{var, m.source.empty() ? std::format("Timed effect ({:g} s)", m.timedSeconds) : m.source, "Buffs", ""};
            c.held = m.timedSeconds * scale / m.timedCooldown;
            c.eventsPerSecond = 1.0 / m.timedCooldown;
            c.chance = 1.0;
            c.seconds = m.timedSeconds * scale;
            c.onOff = true;
            states.emplace(var, std::move(c));
        }
    }
    for (auto& [var, c] : states) addChanceState(std::move(c));
}

} // namespace tob::calc
