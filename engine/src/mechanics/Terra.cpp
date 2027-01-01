// Terra skills and eruptions.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"

namespace tob::calc {

// Icemirror's Mirrored Shade (owner, 2026-12-07): a stack every N s while standing on a Terra Skill, 3 at most by default
// plus "+N to Max Mirrored Shade Stacks". You stand on a Terra while the build uses a Terra Skill, unless Config "standing on a
// terra" says otherwise (owner, 2026-12-26), and then hold the most; Config "mirrored shade stacks" sets the count, and a Cold Start builds them up. Its lines read "while having
// Mirrored Shade" and "when Mirrored Shade reaches max stacks".
// ASSUMED: standing on the Terra the whole fight (the Terra is up whenever the skill is recast before it ends).
void CalcContext::mirroredShade() {
    // The gain line's "while standing on a Terra Skill" is this step's own condition, so its parsed flag is not asked.
    double interval = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "MirroredShadeInterval") interval = interval > 0.0 ? std::min(interval, m.value) : m.value;
    if (interval <= 0.0) return;
    const double most = 3.0 + base("MaxMirroredShadeStacks");
    const bool onTerra = cfg.flag("standing on a terra");
    const double held = std::clamp(cfg.varOr("mirrored shade stacks", onTerra ? most : 0.0), 0.0, most);
    cfg.vars["mirrored shade stacks"] = held;
    cfg.flags.try_emplace("having mirrored shade", held >= 1.0);
    cfg.flags.try_emplace("mirrored shade at max", held >= most);
    if (onTerra) r.coldRamps.push_back({"mirrored shade stacks", "Mirrored Shade", held, most, 1.0 / interval, 1.0});
    r.breakdown.add("Buffs", std::format("Mirrored Shade: {:g} of {:g} stacks", held, most));
}

// Ice Lances: Permafrost (owner, 2026-12-07): a Lv. 20 Frost Terra under the dummy every N s (its Frostbite counts as
// another skill's, load/Skills.cpp frostTerraSources), lasting 6 s x (1 + its +X% additional Duration). "Can be stacked,
// with the number of stacks equal to the Frost Terra Quantity": as many Frost Terras as are up at once, its max 1 plus
// any Terra Quantity lines (owner: likely 1 in the game now; modelled in case). Config "frost terra stacks" sets them.
// ASSUMED: no other Skill Effect Duration reaches the triggered Terra; its own Persistent damage is not counted (the
// engine counts no triggered skill's damage yet).
void CalcContext::frostTerraOnEnemy() {
    // Read by the skill they name, not by situations: this runs before the situation flags are settled.
    double interval = 0.0, duration = 0.0, quantity = 0.0;
    bool stacks = false;
    for (const Mod& m : db.mods()) {
        if (!m.skillScope.empty() && m.skillScope != s.name) continue;
        if (m.stat == "PermafrostInterval") interval = interval > 0.0 ? std::min(interval, m.value) : m.value;
        if (m.stat == "PermafrostDuration") duration += m.value;
        if (m.stat == "TerraQuantity") quantity += m.value;
        if (m.stat == "FrostTerraStacks") stacks = true;
    }
    if (interval <= 0.0) return;
    cfg.flags.try_emplace("enemy on a frost terra", true);
    constexpr double kFrostTerraSeconds = 6.0;
    const double lasts = kFrostTerraSeconds * (1.0 + duration / 100.0);
    const double most = 1.0 + std::max(0.0, quantity);
    const double up = stacks ? std::min(most, lasts / interval) : 1.0;
    cfg.vars.try_emplace("frost terra stacks", std::max(1.0, up));
    r.breakdown.add("Enemy debuffs", std::format("Permafrost: a Frost Terra every {:g} s lasting {:.2f} s, {:.2f} on the dummy",
                                                 interval, lasts, *cfg.var("frost terra stacks")));
}

// Shadow Swamp (owner, 2026-12-07): the Swamp moves only when a Shadow Shot hits (hand-cast or Splatter's), at most once
// every 0.5 s (Shadow Shot's card), also when it is already under the dummy; each move is another explosion, a full hit
// (CalcContext::shadowSwampHits). Splatter fires a volley every 0.2 s, one Shadow Shot of it hitting the dummy. With
// Still Water the Swamp follows you and never moves. Overlapping Waves counts the Shadow Shot hits of the last 4 s.
// ASSUMED: a slotted Shadow Shot lands one hit every 0.5 s (enough to move the Swamp each time). Config "shadow swamp
// moves per second" and "shadow shot hits recently" set them.
void CalcContext::shadowSwampMoves() {
    if (!s.swampMoves) return;
    constexpr double kMoveInterval = 0.5, kHandShotsPerSecond = 2.0, kRecentlySeconds = 4.0;
    double splatter = 0.0;
    for (const Mod& m : db.mods()) {   // read by the skill they name, as frostTerraOnEnemy
        if (!m.skillScope.empty() && m.skillScope != s.name) continue;
        if (m.stat == "SplatterInterval" && m.value > 0.0) splatter = 1.0 / m.value;
        if (m.stat == "StillWater") swampStillWater = true;
    }
    const double shots = splatter + (cfg.flag("shadow shot slotted") ? kHandShotsPerSecond : 0.0);
    cfg.vars.try_emplace("shadow swamp moves per second", swampStillWater ? 0.0 : std::min(shots, 1.0 / kMoveInterval));
    cfg.vars.try_emplace("shadow shot hits recently", shots * kRecentlySeconds);
    swampMoveRate = swampStillWater ? 0.0 : std::max(0.0, cfg.varOr("shadow swamp moves per second", 0.0));
    splatterRate = splatter;
    r.breakdown.add("Terra", std::format("Swamp Terra: {:.3g} moves per second{}, {:.3g} Shadow Shot hits in the last 4 s",
                                         swampMoveRate, swampStillWater ? " (Still Water: never moves)" : "",
                                         cfg.varOr("shadow shot hits recently", 0.0)));
}

// The move bonus (the card's +26% per Terra Charge the cast used, plus Gushing Spring's, added together) on the Swamp's
// own damage over time while it moves or with Still Water; the move explosions and Splatter's Shadow Shots (Shadow
// Shot's card damage at the Swamp's level, scaled by the Swamp's lines, at Splatter's -90%) as hits per second, not
// repeated by Tangles. ASSUMED: Splatter's shots take no Projectile-only lines, and the Dummy tab leaves both out.
void CalcContext::shadowSwampHits() {
    if (!s.swampMoves) return;
    const double perCharge = base("SwampMoveDotPerCharge"), flat = base("SwampMoveDot");
    if ((swampMoveRate > 0.0 || swampStillWater) && perCharge + flat > 0.0) {
        const double bonus = perCharge * cfg.varOr("terra charges consumed", 0.0) + flat;
        db.add(builtin("SkillDotDamage", ModType::Additional, bonus, "Swamp Terra movement"));
        r.breakdown.add("Damage over time", std::format("Swamp Terra movement: {:+.4g}% additional", bonus));
    }
    const double tangles = std::max(1.0, r.tangles);
    if (swampMoveRate > 0.0) {
        extraDamage += swampMoveRate / tangles;
        extraHits += swampMoveRate / tangles;
        extraAilmentHits += swampMoveRate / tangles;
        r.breakdown.add("DPS", std::format("Swamp Terra moves: {:.3g} explosions per second", swampMoveRate));
    }
    if (splatterRate > 0.0 && s.shadowShotMax > 0.0 && baseAvg > 0.0) {
        const double share = std::max(0.0, 1.0 + base("SplatterDamage") / 100.0);
        const double shot = overBase(rollAverage(s.shadowShotMin + addedMin, s.shadowShotMax + addedMax, hitCtx)) * share;   // over the explosion
        extraDamage += splatterRate * shot / tangles;
        extraHits += splatterRate / tangles;
        extraAilmentHits += splatterRate * share / tangles;
        r.breakdown.add("DPS", std::format("Splatter: {:.3g} Shadow Shots per second, {:.3g}x the explosion each",
                                           splatterRate, shot));
    }
}

void CalcContext::terra() {
    double maxCharges = s.terra.chargeMax + base("TerraChargeMax");
    if (const Mod* cap = db.findOverride("TerraChargeFromSpellBurst", ctx))
        maxCharges += std::min(base("MaxSpellBurst"), cap->value);
    maxCharges = std::max(0.0, maxCharges);
    double speed = 1.0 + db.sum(ModType::Increased, {"TerraChargeSpeed"}, ctx) / 100.0;
    if (const Mod* set = db.findOverride("TerraChargeSpeed", ctx)) speed = db.effectiveValue(*set, ctx) / 100.0;
    const double restore = speed > 0.0 ? s.terra.chargeRestore / speed : 0.0;
    const double critRatingPct = base("TerraDurationFromCritRating") / 100.0 * db.sum(ModType::Increased, {"CritRating"}, ctx);
    const double duration = s.terra.duration *
                            std::max(0.0, 1.0 + (db.sum(ModType::Increased, {"SkillEffectDuration"}, ctx) + critRatingPct) / 100.0) *
                            db.more({"SkillEffectDuration"}, ctx);
    const double reapPct = base("TerraRecastReap");
    const double recovery = (1.0 + db.sum(ModType::Increased, {"CooldownRecoverySpeed"}, ctx) / 100.0) *
                            db.more({"CooldownRecoverySpeed"}, ctx);
    double cooldown = recovery > 0.0 ? s.cardCooldown / recovery : s.cardCooldown;
    if (s.cooldownFloor > 0.0) cooldown = std::max(cooldown, s.cooldownFloor);   // the card's limits
    if (s.cooldownCeiling > 0.0) cooldown = std::min(cooldown, s.cooldownCeiling);
    // Config "cast terra at full charges" (owner, 2026-11-05) casts every Terra skill that way.
    const double batter = base("HailMaryBatter");   // Haunting Abomination: Hail Mary leaves no Terra to wait for
    const bool castAtFull = cfg.flag("cast terra at full charges") || flagSet("TerraMedium") || reapPct > 0.0 || duration <= 0.0 || batter > 0.0;
    // Swift Action's Charges a cast gives: the next full cast waits for the rest alone, by hand no sooner than
    // the attack allows (ASSUMED: its speed outside Multistrike); Activation Medium: Terra waits for no attack.
    const double onCast = std::min(maxCharges, base("TerraChargeOnCast"));
    // Never cast with charges missing (owner, 2026-12-23: "always assume that the terra skills are cast at an interval where the
    // terra charges are maxed out"): as the Terra ends, or once they are full when that comes later.
    const double soonest = castAtFull ? cooldown : std::max(cooldown, duration);
    double recast = std::max(soonest, (maxCharges - onCast) * restore);
    if ((onCast > 0.0 && castAtFull) || batter > 0.0) {
        const bool attack = (s.tags & bit(SkillTag::Attack)) && !build.weapons.empty();
        double hands = 0.0;   // `weapons` is not filled yet
        for (const WeaponStats& w : build.weapons) hands += w.attackSpeed / static_cast<double>(build.weapons.size());
        const double rate = flagSet("TerraMedium") ? constants::kMaxActionsPerSecond : attack ? hands * (1.0 + db.sum(ModType::Increased, {"AttackSpeed", "Speed"}, ctx) / 100.0) *
                                         db.more({"AttackSpeed", "Speed"}, ctx)
                                   : r.castsPerSecond;
        if (rate > 0.0) recast = std::max(recast, 1.0 / rate);
    }
    recast = std::max(1e-3, cfg.varOr("terra recast interval", recast));
    terraCastRate = 1.0 / recast;
    double consumed = maxCharges;
    // Still Water (owner, 2026-12-07): each cast puts the Swamp's move bonus at its max, every Terra Charge's.
    if (restore > 0.0 && !flagSet("StillWater")) consumed = std::min(maxCharges, std::floor(recast / restore + onCast + 1e-9));
    // Crimson Gash (tlidb hover; owner, 2026-11-05): consuming charges gives Gash for 3 s, each stack -40% Terra Charge Recovery
    // Speed and +12% additional Terra Skill Damage (multiplies), so the charges restored and the stacks settle over the casts.
    // Stacks add and each keeps its own timer; at 8 a new stack replaces the oldest (owner, 2026-11-05).
    // Below 0 the speed makes a charge take longer. ASSUMED: base x (1 + what is below 0), so -320% is 4.2 times as long; the
    // cast that consumes the charges has the stacks, and the Terra deals their bonus for the 3 s.
    const Mod* gashLine = nullptr;
    for (const Mod& m : db.mods())
        if (m.stat == "GashPerTerraCharge" && db.applies(m, ctx)) gashLine = &m;
    if (gashLine && restore > 0.0 && !db.findOverride("TerraChargeSpeed", ctx)) {
        constexpr double kGashSeconds = 3.0, kGashStacks = 8.0, kGashSpeed = 40.0, kGashDamage = 12.0;
        constexpr int kSettle = 32, kAverage = 32;
        const double perCharges = std::stod(gashLine->group), bonuses = db.sum(ModType::Increased, {"TerraChargeSpeed"}, ctx);
        auto stacksFrom = [&](double charges) { return std::floor(charges / perCharges + 1e-9) * gashLine->value; };
        auto chargeTime = [&](std::size_t stacks) {
            if (stacks == 0) return restore;
            const double bonus = bonuses - kGashSpeed * static_cast<double>(stacks);
            return bonus >= 0.0 ? s.terra.chargeRestore / (1.0 + bonus / 100.0) : s.terra.chargeRestore * (1.0 - bonus / 100.0);
        };
        const bool fixedGap = cfg.var("terra recast interval").has_value();
        std::vector<double> timers;   // each stack's seconds left, the oldest first
        double gained = stacksFrom(cfg.varOr("terra charges consumed", maxCharges));
        double totalCharges = 0.0, totalRecast = 0.0, totalWeighted = 0.0, totalStacks = 0.0;
        for (int i = 0; i < kSettle + kAverage; ++i) {
            for (double k = 0; k < gained; ++k) timers.push_back(kGashSeconds);
            if (timers.size() > static_cast<std::size_t>(kGashStacks))
                timers.erase(timers.begin(), timers.end() - static_cast<std::ptrdiff_t>(kGashStacks));
            const std::size_t held = timers.size();
            // To the next cast, in steps between stacks running out.
            double now = 0.0, restored = onCast, weighted = 0.0;
            for (;;) {
                const auto next = std::ranges::find_if(timers, [&](double left) { return left > now + 1e-9; });
                const std::size_t stacks = static_cast<std::size_t>(timers.end() - next);
                const double each = chargeTime(stacks);
                const double target = fixedGap ? recast : std::max(soonest, now + std::max(0.0, maxCharges - restored) * each);
                const double end = stacks > 0 ? std::min(*next, target) : target;
                restored = std::min(maxCharges, restored + (end - now) / each);
                const double terraUp = duration > 0.0 ? std::max(0.0, std::min(end, duration) - now) : end - now;
                weighted += terraUp * std::pow(1.0 + kGashDamage / 100.0, static_cast<double>(stacks));
                now = end;
                if (now >= target - 1e-9) break;
            }
            const double gap = std::max(now, 1e-3);
            const double charges = std::floor(restored + 1e-9);
            std::erase_if(timers, [&](double& left) { left -= gap; return left <= 1e-9; });
            if (i >= kSettle) {
                totalCharges += charges;
                totalRecast += gap;
                const double up = duration > 0.0 ? std::min(now, duration) : now;   // the Terra's own time
                totalWeighted += up > 0.0 ? weighted / up : 1.0;
                totalStacks += static_cast<double>(held);
            }
            gained = stacksFrom(cfg.varOr("terra charges consumed", charges));
        }
        consumed = totalCharges / kAverage;
        recast = totalRecast / kAverage;
        terraCastRate = 1.0 / recast;
        Mod gash = builtin("Damage", ModType::Additional, (totalWeighted / kAverage - 1.0) * 100.0, "Gash");
        gash.requiredTags = bit(SkillTag::Terra);
        db.add(gash);
        r.breakdown.add("Terra", std::format("Gash: {:.1f} stacks after each cast, for {:g} s", totalStacks / kAverage, kGashSeconds));
    }
    terraLasts = duration > 0.0 ? std::min(duration, recast) : recast;
    // Charges that take longer to fill than the Terra lasts leave the dummy without one until the next cast. ASSUMED: "+N Max
    // Terra Quantity" keeps that many older ones up.
    if (const double up = duration * (1.0 + std::max(0.0, base("TerraQuantity"))) / recast; duration > 0.0 && batter <= 0.0 && up < 1.0 - 1e-9) {
        db.add(builtin("Damage", ModType::Additional, (up - 1.0) * 100.0, "No Terra between casts"));
        r.breakdown.add("Terra", std::format("The Terra is up {:.0f}% of the time", up * 100.0));
    }
    if (!cfg.var("terra charges consumed")) cfg.vars["terra charges consumed"] = consumed;
    r.breakdown.add("Terra", std::format("{:g} max Terra Charge, one restored every {:.3g} s{}, cast every {:.3g} s: {:g} "
                                         "consumed per cast",
                                         maxCharges, restore,
                                         duration > 0.0 ? std::format(", Terra lasts {:.3g} s", duration) : std::string(),
                                         recast, cfg.varOr("terra charges consumed", 0.0)));
    // Degeneration: a chance of one more Wilt for each of this skill's Terras up at once.
    if (const double each = base("ExtraWiltPerTerra"); each > 0.0) {
        const double up = std::min(1.0 + std::max(0.0, base("TerraQuantity")), duration > 0.0 ? duration / recast : 1.0);
        Mod more = builtin("AilmentExtraStacks", ModType::Base, each / 100.0 * up, "Degeneration");
        more.group = "wilt";
        db.add(more);
    }
    // Burst of Agony: Affliction on each of the Terra's ticks, one a second (owner, 2026-12-10), scaled by the Attack Speed
    // bonuses.
    if (const double perTick = base("TerraTickAffliction"); perTick > 0.0) {
        const double each = perTick * (1.0 + db.sum(ModType::Increased, {"AttackSpeed", "Speed"}, ctx) / 100.0) *
                            db.more({"AttackSpeed", "Speed"}, ctx);
        db.add(builtin("AfflictionPerSecond", ModType::Base, each, "Burst of Agony"));
        r.breakdown.add("Terra", std::format("Burst of Agony: {:.3g} Affliction a tick, one tick a second", each));
    }
    if (onCast > 0.0) r.breakdown.add("Terra", std::format("{:g} Terra Charge gained per cast", onCast));
    if (const Mod* moon = db.findOverride("TerraChargeBonus", ctx)) {
        const double perCharge = moon->value;
        for (Mod& m : db.mutableMods())
            if (m.per && m.per->var == "terra charges consumed" && m.source == "Skill: " + s.name) m.value = perCharge;
        r.breakdown.add("Terra", std::format("Artificial Moon: {:g}% additional damage per Terra Charge consumed", perCharge));
    }
    if (reapPct > 0.0 && duration > recast) {
        const double seconds = reapPct / 100.0 * (duration - recast);
        Mod reap = builtin("ReapSource", ModType::Base, seconds, "The Cycle I Resist");
        reap.group = "terracast|";
        db.add(reap);
    }
    const Mod* per = db.findOverride("CrimsonShadePer", ctx);
    const Mod* most = db.findOverride("CrimsonShadeMax", ctx);
    if (per && most && per->value > 0.0) {
        const double shades = std::min(most->value, std::floor(base("MaxSpellBurst") / per->value));
        const Mod* less = db.findOverride("CrimsonShadeDamage", ctx);
        const double each = 1.0 + (less ? less->value : 0.0) / 100.0;
        if (shades > 0.0) {
            db.add(builtin("Damage", ModType::Additional, shades * each * 100.0, "Crimson Shades"));
            traitStat(r, "Crimson Shades", std::format("{:g}", shades), {{"Each one's damage", std::format("x{:.2f}", each)}});
            r.breakdown.add("Terra", std::format("{:g} Crimson Shades, each a copy of the Terra at x{:.2f}", shades, each));
        }
    }
}

// Haunting Abomination: Misdeeds (its card): "+14% additional damage for every 1s the expansion lasts", and the Terra "expands
// gradually over its duration, gaining +20% additional Skill Area every 1 second, up to +120%": 6 whole seconds at most, averaged
// over one Terra's time. Config "terra expansion seconds" sets the average. ASSUMED: a recast starts the expansion again.
void CalcContext::terraExpansion() {
    constexpr double kExpansionSeconds = 6.0;   // +120% at +20% a second
    if (terraLasts <= 0.0) return;
    double seconds = 0.0;
    for (double k = 1.0; k <= kExpansionSeconds; ++k) seconds += std::max(0.0, terraLasts - k) / terraLasts;   // the share past second k
    seconds = cfg.vars.try_emplace("terra expansion seconds", seconds).first->second;
    r.breakdown.add("Terra", std::format("The Terra expands for {:.3g} s on average", seconds));
}

double CalcContext::batters() { return 1.0 + std::max(0.0, cfg.varOr("terra charges consumed", 0.0)); }

// Flame Jet: Scorched Earth (owner's clips, 2027-01-01): each Fire Bomb leaves a small Flame Terra for 1.5 s, and all of them add
// up. With 2 bombs every 0.49 s (6.1 Terras at once) they dealt 59 a second beside the Flame Terra's 281: 3.4% of it each.
// ASSUMED: Skill Effect Duration lengthens them as it does the Flame Terra.
void CalcContext::smallFlameTerras() {
    constexpr double kShare = 0.034;
    const double seconds = base("SmallFlameTerra");
    if (seconds <= 0.0) return;
    const double lasts = seconds * std::max(0.0, 1.0 + db.sum(ModType::Increased, {"SkillEffectDuration"}, ctx) / 100.0) * db.more({"SkillEffectDuration"}, ctx);
    double bombs = std::max(0.0, base("EruptedFireBombs"));
    for (const auto& e : s.extraHits)
        if (e.name == "Fire Bomb") bombs += e.count;
    const double up = bombs * r.castsPerSecond * lasts;
    db.add(builtin("SkillDotDamage", ModType::Additional, kShare * up * 100.0, "Small Flame Terras"));
    r.breakdown.add("Damage over time", std::format("Small Flame Terras: {:.3g} at once, {:+.3g}% of the Flame Terra's damage", up, kShare * up * 100.0));
}

// Eruptions: the Terra hits every interval, shortened by Cast Speed (plain only, like Immolating World, unless the
// card says additional Cast Speed applies too); the recasts themselves deal no hit (the Terra does the damage).
// Barrage skills (Fallen Star) also take Barrage Wave Interval (owner); Nether Grasp's interval is fixed (owner).
void CalcContext::eruptions() {
    // Haunting Abomination: Hail Mary (owner, 2026-12-23): no damage at intervals; a cast launches 1 Batter plus 1 for every
    // Terra Charge consumed, 0.3 s apart, each a hit at the line's additional Hit Damage. ASSUMED: all of them hit the dummy,
    // and the next cast does not wait for them.
    if (base("HailMaryBatter") > 0.0) {
        r.castsPerSecond = terraCastRate;
        r.breakdown.add("Terra", std::format("Hail Mary: {:.3g} casts a second, {:.3g} Batters each", terraCastRate, batters()));
        return;
    }
    if (s.terra.eruptionInterval > 0.0) {
        // Flame Jet (owner, 2026-12-02): "Eruption Interval" bonuses x (1 + bonus); Scorched Earth fixes it against Cast Speed.
        const bool fixed = s.terra.eruptionFixed || flagSet("EruptionNoCastSpeed");
        const double speedFactor = fixed ? 1.0 : (1.0 + castInc / 100.0) * (s.terra.eruptionMoreCastSpeed ? castMore : 1.0);
        double interval = s.terra.eruptionInterval * std::max(0.0, 1.0 + db.sum(ModType::Increased, {"EruptionInterval"}, ctx) / 100.0);
        if (s.tags & bit(SkillTag::Barrage))
            interval *= std::max(0.0, 1.0 + db.sum(ModType::Increased, {"BarrageWaveInterval"}, ctx) / 100.0);
        r.castsPerSecond = interval > 0.0 ? std::min(kMaxActionsPerSecond, speedFactor / interval) : kMaxActionsPerSecond;
        r.breakdown.add("Speed", std::format("Erupts every {:.3g} s{}: {:.3g} per second", interval,
                                             fixed ? "" : ", shortened by Cast Speed", r.castsPerSecond));
        smallFlameTerras();
    }
}


// Frost Terra: Winter's Bite (owner, 2026-12-08): the dummy on the Terra takes +13% additional Cold Damage, that effect
// additionally +85% for each Terra Charge the cast consumed (13 x 1.85 at 1), up to 4; all your Cold Damage takes it, and
// Frost Terra loses its own per-Charge damage. ASSUMED: worked out from another main skill, Frost Terra consumes its 1
// Charge each cast.
void CalcContext::winterBite() {
    for (const Mod& m : db.mods()) {
        if (m.stat != "WinterBiteTaken" || m.value <= 0.0) continue;
        const size_t bar = m.group.find('|');
        const double perCharge = std::stod(m.group.substr(0, bar));
        const double maxStacks = std::stod(m.group.substr(bar + 1));
        const bool own = m.skillScope == s.name;
        const double consumed = std::clamp(own ? cfg.varOr("terra charges consumed", 1.0) : 1.0, 0.0, maxStacks);
        Mod taken = builtin("DamageTaken", ModType::Additional, m.value * (1.0 + perCharge / 100.0 * consumed), "Winter's Bite");
        taken.damageTypes = bit(DamageType::Cold);
        if (own)
            for (Mod& d : db.mutableMods())
                if (d.per && d.per->var == "terra charges consumed" && d.source == "Skill: " + s.name) d.value = 0.0;
        const double value = taken.value;
        db.add(std::move(taken));   // `m` may point into moved storage from here
        r.breakdown.add("Enemy debuffs", std::format("Winter's Bite: {:g} Terra Charge consumed, +{:.2f}% additional Cold Damage taken",
                                                     consumed, value));
        break;
    }
}

// Storm Field: Conduction (owner, 2026-12-08): "+4 to the max targets" raises the Currents' cap (8 to 12) and each target
// is worth the line's bonus instead of 3% (6.2%: +12.4% with the dummy and you).
void CalcContext::stormCurrents() {
    const double boost = base("CurrentsTargetBoost"), more = base("CurrentsMaxTargets");
    if (boost <= 0.0 && more <= 0.0) return;
    for (Mod& m : db.mutableMods()) {
        if (!m.per || m.per->var != "currents targets" || m.stat != "HitDamage") continue;
        if (boost > 0.0) m.value = boost;
        if (more > 0.0 && m.per->maxSteps) m.per->maxSteps = *m.per->maxSteps + more;
    }
}

} // namespace tob::calc
