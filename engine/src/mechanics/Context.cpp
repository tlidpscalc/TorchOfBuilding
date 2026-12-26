// The machinery every step shares: the variable resolver, base and flag queries, the Config values read from the
// build (enemy counts, the player's stats and situation), attributes, timing.
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"
#include "Reach.h"
#include "tob/Defence.h"

#include <sstream>

namespace tob::calc {

// Enemy counts ("for each enemy affected / within 8 m / in Proximity"): the dummy alone, an Elite counting as 5
// (owner), or 1 with Config "not fighting an elite". ASSUMED: the dummy is in range of every such area. Config var
// "enemy count" overrides it.
void CalcContext::situationDefaults() {
    // "when the Main Skill has the Strength tag, but lacks both Dexterity and Intelligence tags" (owner, 2026-11-10): the
    // main skill's tags as written (condition "main skill tags +a -b -c", ModParserLine.cpp).
    for (const Mod& m : db.mods())
        for (const Condition& c : m.conditions) {
            if (!c.flag.starts_with("main skill tags ") || cfg.flags.contains(c.flag)) continue;
            bool holds = true;
            std::istringstream words(c.flag.substr(16));
            for (std::string w; words >> w;) {
                const auto tag = skillTagFromString(w.substr(1));
                const bool has = tag && (build.main.tags & bit(*tag));
                holds = holds && (w[0] == '+' ? has : !has);
            }
            cfg.flags[c.flag] = holds;
        }
    // Path of Flames: Spontaneous Combustion: any Reaping of yours, with the dummy on its Fire Terra.
    cfg.flags.try_emplace("reaped on a fire terra", std::ranges::any_of(db.mods(), [](const Mod& m) { return m.stat == "ReapSource"; }));
    if (!cfg.var("enemy count")) cfg.vars["enemy count"] = cfg.flag("not fighting an elite") ? 1.0 : kEliteEnemyCount;
    // Enemies counted "nearby" or "in proximity" are the enemy count while in range, none otherwise.
    setReach(cfg, db);
    if (!cfg.var("enemies nearby"))
        cfg.vars["enemies nearby"] = cfg.flag("not nearby the enemy") ? 0.0 : *cfg.var("enemy count");
    if (!cfg.var("enemies in proximity"))
        cfg.vars["enemies in proximity"] = cfg.flag("not in proximity of the enemy") ? 0.0 : *cfg.var("enemy count");

    // Max Life, Max Mana and Max Energy Shield for "for every 100 Max Mana" style lines; Config can override them.
    if (elixirs.empty()) {
        r.defences = calculateDefences(build);
    } else {
        BuildState withElixirs = build;   // the Elixir Effects' defences (Tenacity Dew's Max Elemental Resistance)
        for (const Mod& m : elixirs) withElixirs.mods.add(m);
        if (cfg.flag("elixir skill active") && !build.config.flags.contains("elixir skill active")) {
            defenceFlags.insert("elixir skill active");   // and in laterDefences
            withElixirs.config.flags["elixir skill active"] = true;
        }
        r.defences = calculateDefences(withElixirs);
    }
    for (const auto& [var, value] : {std::pair{"max life", r.defences.maxLife}, {"max mana", r.defences.maxMana},
                                     {"max energy shield", r.defences.maxEnergyShield},
                                     {"life sealed", r.defences.sealedLifePercent},
                                     {"mana sealed", r.defences.sealedManaPercent},
                                     {"sealed mana points", r.defences.sealedMana}})   // Lunar Eclipse's "every 100 Mana sealed"
        if (!cfg.var(var)) cfg.vars[var] = value;
    // "For every 1% Fire Resistance, ...": the uncapped total (owner, 2026-11-02).
    for (const auto& [var, res] : {std::pair{"fire resistance", &r.defences.fire}, {"cold resistance", &r.defences.cold},
                                   {"lightning resistance", &r.defences.lightning}, {"erosion resistance", &r.defences.erosion}})
        if (!cfg.var(var)) cfg.vars[var] = res->total;
    // Double Rainbow (owner, 2026-11-06): each pair of equal uncapped resistances is a step of "every 2 types", so three equal are 3.
    {
        auto steps = [&](std::initializer_list<const char*> kinds) {
            std::vector<double> values;
            for (const char* kind : kinds) values.push_back(cfg.varOr(kind, 0.0));
            double pairs = 0.0;
            for (std::size_t i = 0; i < values.size(); ++i)
                for (std::size_t j = i + 1; j < values.size(); ++j) pairs += std::abs(values[i] - values[j]) < 1e-9 ? 1.0 : 0.0;
            return 2.0 * pairs;
        };
        if (!cfg.var("types of elemental resistance with identical values"))
            cfg.vars["types of elemental resistance with identical values"] = steps({"fire resistance", "cold resistance", "lightning resistance"});
        if (!cfg.var("types of resistance with identical values"))
            cfg.vars["types of resistance with identical values"] = steps({"fire resistance", "cold resistance", "lightning resistance", "erosion resistance"});
    }
    // Desperation's "for every 5% Life lost": sealed Life counts as lost (owner, 2026-10-31), the rest assumed full;
    // Config "life lost" (%) sets it.
    if (!cfg.var("life lost")) cfg.vars["life lost"] = r.defences.sealedLifePercent;
    // Goddess of Deception's Divinity "when having both Sealed Mana and Life": on when both are sealed (in-game sheet
    // x1.10, owner's Selena 2 Test, 2026-12-05).
    if (!cfg.flags.contains("sealed mana and life"))
        cfg.flags["sealed mana and life"] = r.defences.sealedManaPercent > 0.0 && r.defences.sealedLifePercent > 0.0;
    // Storm Field's Currents: the dummy and you (owner); minions add more. Tidewell: the dummy sits at 5 Slow stacks.
    if (!cfg.var("currents targets")) cfg.vars["currents targets"] = 2.0;
    if (!cfg.var("slow stacks")) cfg.vars["slow stacks"] = 5.0;
    // Speed Phantom's Euphoria: a stack per enemy hit by a Remnant explosion; 1 Remnant by default (owner, 2026-11-02).
    if (!cfg.var("remnant stacks")) cfg.vars["remnant stacks"] = 1.0;
}

// The defences are worked out before the steps know their buffs (situationDefaults). A step that finds one a defence
// line needs (Blur, Pure Heart, Realm of Mercury) names its flag here, a line of its own goes in defenceMods; each time
// the defences are worked out again with all of them so far (tester's report, 2026-12-07: Cleanse Filth's "25% of
// damage is taken from Mana before Life" while Realm of Mercury is in effect, Pure Heart's "-8% additional damage
// taken"). Only when a build's line reads the flag: the Config's own setting wins.
void CalcContext::defenceFlag(const std::string& flag) {
    if (build.config.flags.contains(flag)) return;
    const bool reads = std::ranges::any_of(build.mods.mods(), [&](const Mod& m) {
        return std::ranges::any_of(m.conditions, [&](const Condition& c) { return c.flag == flag; });
    });
    if (reads && defenceFlags.insert(flag).second) laterDefences();
}

void CalcContext::laterDefences() {
    if (defenceFlags.empty() && defenceMods.empty() && !defenceStacks && !defenceLifeConsumed) return;
    BuildState later = build;
    for (const Mod& m : elixirs) later.mods.add(m);
    for (const Mod& m : defenceMods) later.mods.add(m);
    for (const std::string& f : defenceFlags) later.config.flags[f] = true;
    if (defenceFlags.contains("blur")) later.config.vars["blur rating"] = cfg.varOr("blur rating", 0.0);
    if (defenceStacks) {
        if (tenacity > 0.0) later.config.vars["tenacity blessing"] = tenacity;
        if (const auto shouted = cfg.var("enemies affected by warcry")) later.config.vars["enemies affected by warcry"] = *shouted;
        if (const auto sentries = cfg.var("sentries")) later.config.vars["sentries"] = *sentries;
        if (const auto max = cfg.var("max focus blessing")) later.config.vars["max focus blessing"] = *max;
    }
    if (defenceLifeConsumed)
        for (const char* var : {"life consumed recently", "life points consumed recently"})
            if (const auto consumed = cfg.var(var)) later.config.vars[var] = *consumed;
    r.defences = calculateDefences(later);
    r.defences.minionTenacity = minionTenacity;
    if (regenFromStacks) r.defences.lifeRegenPerSecond = lifeRegeneration(db, character, r.defences.maxLife);
    if (chargeKnown) shieldCharge();   // DefenceStates.cpp
}

// "if you have Regained in the last 8s" and "for each time you have Regained in the last 8s" (owner, 2026-12-04: on
// whenever Regain fires). Regain fires on a hit, at most once a Regain Interval (owner, 2026-11-10, as the Blessings'
// "upon Regaining"), or every interval with no hit ("Life Regain no longer requires a hit to activate", Split Form).
// ASSUMED: it needs some Life or Shield Regain; your own hits count, so a minion skill's regains only with Split Form;
// it needs something missing (poolsMissing). The hits are the first pass's ("hits per second"), every interval before them. The
// Config's own settings win.
//
// At full Life nothing is regained (owner's clip, 2026-12-26: a Berserking Blade run with Life full throughout hit as with
// the Druid's "+36% damage if you have Regained in the last 8s" off). Whether Life and Energy Shield are missing something: sealed
// Life counts as missing (owner, 2026-12-25), an enemy hits you, the Config or the Life swing says so, or your own costs and
// lines took some in the first pass (SkillDps.cpp firingPasses). The first pass takes them as missing.
static std::pair<bool, bool> poolsMissing(const BuildState& build, const Config& cfg, const Defences& d) {
    auto on = [&](const char* flag) { const auto it = cfg.flags.find(flag); return it != cfg.flags.end() && it->second; };
    auto over0 = [&](const char* var) { const auto it = cfg.vars.find(var); return it != cfg.vars.end() && it->second > 0.0; };
    const bool first = !cfg.flags.contains(kFirstPassLifeLost), hit = d.enemyHitEvery > 0.0;
    const bool life = first || hit || on(kFirstPassLifeLost) || on(kSwingLosesLife) || d.sealedLifePercent > 0.0 || on("low life") ||
                      (build.fullLifeSet && !on("full life")) || over0("missing life") || over0("life lost");
    return {life, first || hit || on(kFirstPassShieldLost) || on("low energy shield")};
}

void CalcContext::regainedRecently() {
    constexpr double kWindow = 8.0;
    const Defences& d = r.defences;
    const auto [lifeMissing, shieldMissing] = poolsMissing(build, cfg, d);
    const bool life = d.lifeRegain + d.lifeRegainAsRestoration > 0.0 && (lifeMissing || (d.lifeRegainFromShield && shieldMissing));
    const bool shield = d.shieldRegain + d.shieldRegainAsRestoration > 0.0 && (shieldMissing || (d.shieldRegainFromLife && lifeMissing));
    double interval = 0.0;
    if (life) interval = regainSeconds(d.lifeRegainInterval);
    if (shield) interval = interval > 0.0 ? std::min(interval, regainSeconds(d.shieldRegainInterval)) : regainSeconds(d.shieldRegainInterval);
    double perSecond = 0.0;
    if (interval > 0.0) {
        if (life && db.flag("PassiveLifeRegain", ctx)) perSecond = 1.0 / interval;
        else if (!(s.tags & bit(SkillTag::Minion))) perSecond = std::min(cfg.varOr("hits per second", 1.0 / interval), 1.0 / interval);
    }
    if (!cfg.flags.contains("regained in the last 8s")) cfg.flags["regained in the last 8s"] = perSecond > 0.0;
    if (!cfg.var("time you have regained in the last 8s")) cfg.vars["time you have regained in the last 8s"] = perSecond * kWindow;
}

void CalcContext::varResolver() {
    resolver = [&](const std::string& name, const EvalContext& ctx) -> std::optional<double> {
        // Dangerous Runaway: the bombs thrown in the last 4 s. Phantom Delivery: the bombs on the ground when they are set
        // off by moving (Config "bombs before detonating"), the bomb limit by default.
        if (name == "bombs thrown recently" && throwsBombs)
            return cfg.varOr(name, bombThrowsPerSecond(ctx) * bombsPerThrow(ctx) * (1.0 + spareBombs(ctx).first) * kRecentlySeconds);
        if (name == "bombs before detonating") return cfg.varOr(name, db.sum(ModType::Base, {"MaxBombs"}, ctx));
        if (auto plus = name.find(" + "); plus != std::string::npos)
            return db.varValue(name.substr(0, plus), ctx) + db.varValue(name.substr(plus + 3), ctx);
        if (name == "your hits in the last 2 s") return cfg.varOr("your hits per second", 0.0) * 2.0;   // Calibrate
        if (name == "evasion") return cfg.varOr(name, r.defences.evasion);   // Config sets it
        if (name == "projectile speed") return db.sum(ModType::Increased, {"ProjectileSpeed"}, ctx);
        // "for every +1% Movement Speed" (Wild Lightning): the sheet's Movement Speed, the "+X% Movement Speed" lines added
        // up without the additional ones (owner, 2026-11-10). Config "movement speed" sets it.
        if (name == "movement speed") return cfg.varOr(name, db.sum(ModType::Increased, {"MovementSpeed"}, ctx));
        if (name == "knockback distance") return db.sum(ModType::Increased, {"KnockbackDistance"}, ctx);
        // "X% of the increase/decrease on Skill Area". ASSUMED: additional Skill Area is not part of it (Rampage's line names both).
        if (name == "skill area")
            return db.sum(ModType::Increased, {"SkillArea"}, ctx) +
                   db.sum(ModType::Base, {"BeamLengthToArea"}, ctx) / 100.0 * db.sum(ModType::Increased, {"BeamLength"}, ctx);
        // Ignition Point's "the bonus and additional bonus to Skill Area". ASSUMED: taken together, as they widen the area.
        if (name == "total skill area bonus")
            return ((1.0 + db.sum(ModType::Increased, {"SkillArea"}, ctx) / 100.0) * db.more({"SkillArea"}, ctx) - 1.0) * 100.0;
        // Radical Evolution Theory: your Origin of Spirit Magus Effect, additional lines included, in percent.
        if (name == "origin effect bonus") {
            const EvalContext you{0, 0, &cfg, "", nullptr};
            return ((1.0 + db.sum(ModType::Increased, {"OriginEffect"}, you) / 100.0) * db.more({"OriginEffect"}, you) - 1.0) * 100.0;
        }
        // Circle of Life: "Gains Growth equal to 80% of the nearest Spirit Magus every 1s" (owner, 2026-12-23: held at that share).
        // The main Magus' Growth; another skill's Magi count their initial Growth (ASSUMED).
        if (name == "your growth") {
            if (const auto set = cfg.var(name)) return *set;
            return db.sum(ModType::Base, {"OwnGrowthShare"}, EvalContext{0, 0, &cfg, "", nullptr}) / 100.0 * magiGrowth();
        }
        if (name == "spirit magi growth") return magiGrowth();   // Nourishing Spring Rain: only the Magi have Growth (owner, 2026-12-23)
        // Frostbloom: the enemy's Frostbite Rating past 100 (Config "frostbite rating" sets the rating).
        if (name == "frostbite rating above 100")
            return cfg.flag("frostbitten") ? std::max(0.0, cfg.varOr("frostbite rating", r.frostbiteRating) - 100.0) : 0.0;
        // Crosser / Last Stand's "for every +3% Attack or Spell Block Chance": the two added together (owner, 2026-11-01).
        if (name == "attack or spell block chance") return db.sum(ModType::Base, {"AttackBlock", "SpellBlock"}, ctx);
        if (name == "attack block chance") return db.sum(ModType::Base, {"AttackBlock"}, ctx);
        if (name == "spell block chance") return db.sum(ModType::Base, {"SpellBlock"}, ctx);
        if (name == "cooldown recovery speed") return db.sum(ModType::Increased, {"CooldownRecoverySpeed"}, ctx);
        if (name == "skill effect duration") return db.sum(ModType::Increased, {"SkillEffectDuration"}, ctx);
        if (name == "spell burst charge speed") return db.sum(ModType::Increased, {"SpellBurstChargeSpeed"}, ctx);
        if (name == "max spell burst") return std::floor(db.sum(ModType::Base, {"MaxSpellBurst"}, ctx));
        if (name == "sealed mana compensation") {
            // Lone Walker's "+2% Aura Effect per +3% Sealed Mana Compensation" is asked as the aura (its effect scope):
            // that aura's own compensation, with its Restrain, tag and named lines (owner).
            for (const BuildState::SealedSkill& sealed : build.sealedSkills)
                if (sealed.name == ctx.skillName) {
                    EvalContext skillCtx = ctx;
                    skillCtx.skillTags = sealed.tags;
                    return sealedManaCompensation(db, sealed.name, skillCtx);
                }
            return db.sum(ModType::Increased, {"SealedManaCompensation"}, ctx);
        }
        // The skill being asked about (an Empower skill, for its supports' "for every +1 Charge").
        if (name == "max charges") return db.sum(ModType::Base, {"MaxCharges"}, ctx);
        // "per 16 of the lowest stat" (False God's Skin), "of the highest stat among ..." (Royal Cycle): of the three attributes.
        const bool lowest = name == "of the lowest stat", highest = name.starts_with("of the highest stat");
        if (lowest || highest) {
            const double str = db.varValue("strength", ctx), dex = db.varValue("dexterity", ctx), intel = db.varValue("intelligence", ctx);
            return lowest ? std::min({str, dex, intel}) : std::max({str, dex, intel});
        }
        // "when any two of Strength, Dexterity, and Intelligence are equal" (Scale of Original Sin): your whole attributes.
        if (name == "two attributes equal") {
            if (const auto set = cfg.var(name)) return *set;
            const double str = std::floor(db.varValue("strength", ctx) + 1e-9), dex = std::floor(db.varValue("dexterity", ctx) + 1e-9),
                         intel = std::floor(db.varValue("intelligence", ctx) + 1e-9);
            return str == dex || str == intel || dex == intel ? 1.0 : 0.0;
        }
        // "per stack of Blessing" (Gauze of Phantom Sin): every Blessing you hold.
        if (name == "stack of blessing")
            return cfg.varOr("focus blessing", 0.0) + cfg.varOr("agility blessing", 0.0) + cfg.varOr("tenacity blessing", 0.0);
        // "0.2% additional damage for this skill for every +1% Attack Speed" (Gale Slash): the increased Attack Speed bonus,
        // as the sheet shows it, before the Mobility falloff (owner's sheet shots, 2026-11-20); none with Soaring.
        if (name == "attack speed") {
            if (const auto set = cfg.var(name)) return *set;
            if (db.flag("NoAttackSpeedDamage", ctx)) return 0.0;
            return db.sum(ModType::Increased, {"AttackSpeed", "Speed"}, ctx);
        }
        // "+1% damage per 12 stats" (a Vorax Neck graft): the three attributes added together, as Void Embankment's
        // "per 40 stats" (owner, 2026-11-06; Defence.cpp sets it for the defences).
        if (name == "stats") {
            if (const auto set = cfg.var(name)) return *set;
            return db.varValue("strength", ctx) + db.varValue("dexterity", ctx) + db.varValue("intelligence", ctx);
        }
        // "+5 Max Life per 1 levels" (Born in Fire): the character's level.
        if (name == "character level") return cfg.varOr(name, static_cast<double>(build.characterLevel));
        // "+1% Fire Damage per 12 Strength": the character's attribute after its bonuses.
        for (const auto& [var, stat] : {std::pair{"strength", "Strength"}, {"dexterity", "Dexterity"}, {"intelligence", "Intelligence"}})
            if (name == var) {
                const EvalContext character{0, 0, ctx.config, "", nullptr};
                return std::floor(db.sum(ModType::Base, {stat}, character) *
                                  (1.0 + db.sum(ModType::Increased, {stat}, character) / 100.0) * db.more({stat}, character));
            }
        return std::nullopt;
    };
    ctx = EvalContext{s.tags, 0, &cfg, s.name, &resolver};
}

double CalcContext::base(std::string_view stat) {
    return db.sum(ModType::Base, {stat}, ctx);
}

bool CalcContext::flagSet(std::string_view stat) {
    return db.flag(stat, ctx);
}

// Jumps (tlidb Chain manual): none unless a line adds them; Lightning Lasso's skill cannot Jump. Counted again once Blur
// is known, for "+3 Jump(s) when Blur is active" (owner, 2026-12-10).
void CalcContext::countJumps() {
    jumps = base("LassoBolts") > 0.0 ? 0.0 : std::max(0.0, base("Jumps"));
    if (!jumpsConfigured) cfg.vars["jumps"] = jumps;
}

// "+25% Movement Speed for 3 s on defeat", "Gains 70% Movement Speed when consuming Demolisher Charge ... falls off to 0 within 2 s":
// on average, for something that happens `perSecond` times a second, evenly spread (group: event|seconds|falls).
void CalcContext::movementFrom(std::string_view event, double perSecond) {
    std::vector<Mod> added;   // db.add may move the mods the loop reads
    for (const Mod& m : db.mods()) {
        if (m.stat != "MovementSpeedOnEvent" || !m.group.starts_with(event) || !db.applies(m, ctx) || perSecond <= 0.0) continue;
        const std::string rest = m.group.substr(event.size() + 1);
        const double seconds = std::stod(rest);
        const double windows = seconds * perSecond;   // how many of its windows an event's gap holds
        const double share = !rest.ends_with("falls") ? std::min(1.0, windows) : windows >= 1.0 ? 1.0 - 0.5 / windows : 0.5 * windows;
        if (seconds > 0.0) added.push_back(builtin("MovementSpeed", ModType::Increased, m.value * share, m.source));
    }
    if (added.empty()) return;
    db.add(added);
    defenceMods.insert(defenceMods.end(), added.begin(), added.end());
    laterDefences();
    movementSpeed = ((1.0 + db.sum(ModType::Increased, {"MovementSpeed"}, ctx) / 100.0) * db.more({"MovementSpeed"}, ctx) - 1.0) * 100.0;
}

// Verdant Steps' 12% an Origin, defeats (Config), and the main skill's own Demolisher Charges at the first pass's rate. Blur's end: Buffs.cpp blur.
void CalcContext::movementOnEvents() {
    if (std::ranges::none_of(db.mods(), [](const Mod& m) { return m.stat == "MovementSpeedOnEvent" || m.stat == "MovementSpeedPerOrigin"; })) return;
    const auto origins = std::ranges::count_if(cfg.flags, [](const auto& f) {
        return f.second && f.first.starts_with("affected by origin of ") && f.first != "affected by origin of spirit magus";
    });
    std::vector<Mod> perOrigin;   // db.add may move the mods the loop reads
    for (const Mod& m : db.mods())
        if (m.stat == "MovementSpeedPerOrigin" && db.applies(m, ctx))
            perOrigin.push_back(builtin("MovementSpeed", ModType::Increased, m.value * static_cast<double>(origins), m.source));
    if (!perOrigin.empty()) {
        db.add(perOrigin);
        defenceMods.insert(defenceMods.end(), perOrigin.begin(), perOrigin.end());
        laterDefences();
    }
    movementFrom("defeat", cfg.varOr("enemies defeated per second", 0.0));
    if (const double interval = base("DemolisherInterval"), casts = cfg.varOr("casts per second", 0.0); interval > 0.0 && casts > 0.0)
        movementFrom("demolisher", casts * demolisherShare(interval / demolisherSpeed(), 1.0 / casts, false, 0.0));
}

void CalcContext::movementAndStacks() {
    jumpsConfigured = cfg.var("jumps").has_value();
    countJumps();
    // How far you stand from the dummy: in Proximity (4 m) unless Config says otherwise (owner, 2026-11-10).
    if (!cfg.var("metres from the dummy")) cfg.vars["metres from the dummy"] = 4.0;
    if (!cfg.flags.contains("non-sentry main skill")) cfg.flags["non-sentry main skill"] = !(s.tags & bit(SkillTag::Sentry));
    // Sentries by the dummy: the main skill's, or another skill's that is used (LoadContext::otherSentries).
    if (!cfg.flags.contains("sentries near the enemy"))
        cfg.flags["sentries near the enemy"] = (s.tags & bit(SkillTag::Sentry)) || cfg.varOr("other sentry casts per second", 0.0) > 0.0;
    // Spacetime Elapse's "while Twisted Spacetime lasts": kept up by the Damage Over Time it is cast by (owner, 2026-10-30).
    if (!cfg.flags.contains("twisted spacetime lasts")) cfg.flags["twisted spacetime lasts"] = flagSet("TwistedSpacetime");
    // Erika's Electrify is held at max (owner, 2026-11-10): 3, + "Max Electrify Stacks".
    if (const double electrify = base("ElectrifySource"); electrify > 0.0 && !cfg.var("electrify stacks"))
        cfg.vars["electrify stacks"] = electrify + base("MaxElectrify");
    // Wind Stalker's Stalker sits at max stacks (owner, 2026-10-30): 3, + Cat's Vision's Max Stalker Stacks.
    stalker = flagSet("StalkerSource") && cfg.flag("stalker active");
    stalkerStacks = stalker ? kStalkerBaseStacks + base("MaxStalkerStacks") : 0.0;
    if (!cfg.var("stalker stacks")) cfg.vars["stalker stacks"] = stalkerStacks;
    // "30% of the bonuses to Focus Speed is also applied to Movement Speed, up to +50%": increased Movement Speed.
    std::vector<Mod> added;   // db.add may move the mods the loop reads
    for (const Mod& m : db.mods()) {
        if (m.stat != "FocusSpeedMovementSpeedShare" || !db.applies(m, ctx)) continue;
        added.push_back(builtin("MovementSpeed", ModType::Increased,
                       std::min(std::stod(m.group), m.value / 100.0 * db.sum(ModType::Increased, {"FocusSpeed"}, ctx)),
                       "Focus Speed"));
    }
    db.add(added);
    movementOnEvents();
    // The sheet's Movement Speed bonus, increased and additional together (Interest, Cat Dive; owner, 2026-10-30).
    movementSpeed =
        ((1.0 + db.sum(ModType::Increased, {"MovementSpeed"}, ctx) / 100.0) * db.more({"MovementSpeed"}, ctx) - 1.0) * 100.0;
}

void CalcContext::attributes() {
    // "When Strength is greater than Dexterity": each attribute less each other one.
    for (const char* a : {"Strength", "Dexterity", "Intelligence"})
        for (const char* b : {"Strength", "Dexterity", "Intelligence"}) {
            std::string var = std::string(a) + " over " + b;
            std::ranges::transform(var, var.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (a != b && !cfg.var(var)) cfg.vars[var] = attribute(a) - attribute(b);
        }
}

// A flag from a random effect (Rat King's Megagon Dice) holds its share of the time as its value (Build.cpp). The
// effects take turns, so each share is a time of its own beside the flags that are always on.
std::pair<bool, double> CalcContext::timeShared(std::string_view stat, const EvalContext& c) {
    std::pair<bool, double> out{false, 0.0};
    for (const Mod& m : db.mods()) {
        if (m.type != ModType::Flag || m.stat != stat || m.value == 0.0 || !db.applies(m, c)) continue;
        if (m.value >= 1.0) out.first = true;
        else out.second += m.value;
    }
    return out;
}

// Attributes are whole numbers in the game (owner, 2026-12-07): rounded down, so 199 x 1.176 = 234.024 Intelligence
// is 234 and ties with 234 Strength for Goddess of Knowledge's Dirge. Down rather than to nearest is ASSUMED.
double CalcContext::attribute(std::string_view stat) {
    return std::floor(db.sum(ModType::Base, {stat}, ctx) * (1.0 + db.sum(ModType::Increased, {stat}, ctx) / 100.0) *
                      db.more({stat}, ctx));
}

// The main stats' points that add damage (+0.5% additional a point): a negative attribute does not reduce damage (owner,
// 2026-11-22: -30 Strength and -30 Dexterity cost Gale Slash nothing), so each counts from 0.
double CalcContext::mainStatPoints(const std::vector<std::string>& stats) {
    double total = 0.0;
    for (const std::string& st : stats) total += std::max(0.0, attribute(st));
    return total;
}

// --- Situational state derived from the build ------------------------------------------------
// Dual wielding (in game): +30% Attack Block and +10% additional Attack Speed as its own multiplier (owner's
// sheet: 6% -> 17% Additional Attack Speed). On whenever two weapons are held, also with Conspire / Joined
// Forces, where the off-hand does not attack (owner).
void CalcContext::weaponSituation() {
    // Disarmed (Seething Silhouette's Ritual of Offering while Berserk, owner 2026-11-09; tlidb: "not deemed to be Dual
    // Wielding or holding a Shield"): no Dual Wielding or Shield lines, and no Dual Wielding bonuses.
    if (cfg.flag("disarmed")) {
        for (const char* f : {"dual wielding", "holding a shield", "dual wielding the same type of weapons", "dual wielding different types of weapons"})
            cfg.flags[f] = false;
        return;
    }
    if (build.weapons.size() >= 2) cfg.flags["dual wielding"] = true;
    if (build.weapons.empty()) cfg.flags["unarmed"] = true;
    // Twinblade Onslaught (owner, 2026-11-08) replaces each of the two with something else.
    if (cfg.flag("dual wielding")) {
        if (!flagSet("NoDualWieldBlock")) db.add(builtin("AttackBlock", ModType::Base, kDualWieldAttackBlock, "Dual wielding"));
        if (!flagSet("NoDualWieldSpeed")) db.add(builtin("AttackSpeed", ModType::Additional, kDualWieldAttackSpeed, "Dual wielding"));
    }
}

// Consuming lines (owner: compare the rate of generation with the rate of consumption).
// Thunderclap / Burst Hammer: each cast spends stacks for its bonus. Casts get it at the rate stacks come back,
// up to every cast. ASSUMED: when generation falls short, the regular stacks are spent as soon as they come (none
// held), and permanent "additional" stacks cannot pay for it (they are never consumed).
// Waiting Attack: every period it takes all regular stacks, +X% per stack for the next period (always up). The
// stacks taken are what refills in a period, up to the max; between takes the stacks count at their time average
// (a linear refill).
// God's Boon (Thea): uses all Focus Blessing whenever it is full and off cooldown, so once per max(cooldown, refill
// time); its buffs last 10 s of each period. Per consumed stack, counting up to the buff's cap (+1 per "can stack 1
// additional time"); ASSUMED (owner: the cap counts consumed stacks, not repeated uses).
// End Night Banquet: losing N Agility stacks at max gives Banquet (+30% Armor Penetration, 2 s, tlidb) each time the
// N stacks come back; Agility is held at max - N/2 on average (owner).
// Their cooldowns and durations scale with the character's own Cooldown Recovery Speed and Skill Effect Duration
// (owner), not with lines for the main skill only. Intervals ("every N s", "Interval: N s") never scale with Cooldown
// Recovery Speed, and some cooldowns don't either (owner: Ice Puppet's Ice Cage); add those case by case.
void CalcContext::characterTiming() {
    character = EvalContext{0, 0, &cfg, "", &resolver};
    cfg.vars["skill effect duration scale"] = characterDuration(1.0);   // timed Pactspirit effects (ModDB)
    characterRecovery = (1.0 + db.sum(ModType::Increased, {"CooldownRecoverySpeed"}, character) / 100.0) *
                        db.more({"CooldownRecoverySpeed"}, character);
}

double CalcContext::characterDuration(double seconds) {
    return seconds * (1.0 + db.sum(ModType::Increased, {"SkillEffectDuration"}, character) / 100.0) *
           db.more({"SkillEffectDuration"}, character);
}

// Life consumed recently (owner, 2026-11-01): the Life costs of the last 4 s, as % of Max Life: "on skill use" lines
// per cast of the main skill (casts per second from the first pass), "per second" lines. ASSUMED: current Life stays at Max Life (regeneration keeps it
// up), and only the main skill's casts count. Config "life consumed recently" (%) sets it.
// The skill's cost (owner, 2026-11-06): its Mana Cost is fixed at every level, raised by its supports' multipliers and cost lines.
// ASSUMED: (the card's Mana Cost x supports + flat Skill Cost) x Skill Cost bonuses. It is Mana, or Life with "Converts 100% of Mana
// Cost to Life Cost". Config "mana consumed recently" sets the Mana of the last 4 s.
// "The skill cost is fixed at N" (Archmage's Hands; owner, 2026-12-09): N, whatever the card's cost and the cost lines.
double CalcContext::skillCost() {
    for (const Mod& m : db.mods())
        if (m.stat == "SkillCostFixed" && db.applies(m, ctx)) return std::max(0.0, m.value);
    return std::max(0.0, (s.manaCost + base("SkillCost")) * (1.0 + db.sum(ModType::Increased, {"SkillCost"}, ctx) / 100.0) *
                             db.more({"SkillCost"}, ctx));
}

double CalcContext::skillCostPerCast() {
    if (flagSet("NoManaCost")) return 0.0;   // Frozen Lotus. ASSUMED: a cost paid with Life stays
    return skillCost() * (1.0 - lifeCostShare());
}

// The share (0-1) of the cost paid with Life: Arcane all of it, Ice Pulse half (its corroded line all of a Spell Skill's).
double CalcContext::lifeCostShare() {
    return flagSet("ManaCostToLife") ? 1.0 : std::clamp(base("ManaCostToLifeShare") / 100.0, 0.0, 1.0);
}

// The Mana the skill spends a second at `useRate` uses a second: its cost, and
// "Consumes X% of current Mana" on use (Fallen Starlight; its interval caps the uses). ASSUMED outside Rosa's cycle:
// Mana stays near Unsealed Max Mana. Rosa's Mana cycle (Rosa.cpp) counts everything itself: Mystic Mercury's Mana, and
// the costs and these only with Utmost Devotion (Unsullied Blade: only Mystic Mercury consumes Mana otherwise).
double CalcContext::manaSpentPerSecond(double useRate) {
    double pctMana = 0.0;
    for (const Mod& m : db.mods())
        if (m.stat == "ManaConsumedPerCast" && db.applies(m, ctx)) {
            const double every = m.group.empty() ? 0.0 : std::stod(m.group);
            pctMana += m.value / 100.0 * (every > 0.0 && useRate > 0.0 ? std::min(1.0, 1.0 / (every * useRate)) : 1.0);
        }
    const double unsealedMana = cfg.varOr("max mana", r.defences.maxMana) * std::max(0.0, 100.0 - r.defences.sealedManaPercent) / 100.0;
    return (skillCostPerCast() + pctMana * unsealedMana) * useRate;
}

void CalcContext::skillCosts() {
    const double skillCost = this->skillCost();
    const double lifeCost = skillCost * lifeCostShare();
    if (!cfg.var("mana consumed recently"))
        cfg.vars["mana consumed recently"] =
            (rosaManaPerSecond >= 0.0 ? rosaManaPerSecond : manaSpentPerSecond(cfg.varOr("useRate per second", r.castsPerSecond))) * kRecentlySeconds;
    r.manaConsumedPerSecond = *cfg.var("mana consumed recently") / kRecentlySeconds;
    double consumedPerCast = 0.0, lifePerSecond = 0.0;
    for (const Mod& m : db.mods()) {
        if (!db.applies(m, ctx)) continue;
        if (m.stat == "LifeConsumedPerCast") consumedPerCast += m.value;
        else if (m.stat == "LifeConsumedPerSecond") lifePerSecond += m.value;
    }
    // "When you use Attack Skills": a share of the casts, so averaged over them all.
    if (consumedPerCast > 0.0) consumedPerCast *= usedShare(cfg.varOr("casts per second", r.castsPerSecond));
    r.lifeCostPerCast = lifeCost;
    r.lifeConsumedPerCast = consumedPerCast;
    r.lifeConsumedPerSecond = lifePerSecond;
    if (!cfg.var("life consumed recently")) {
        double perCast = consumedPerCast;
        if (const double maxLife = cfg.varOr("max life", 0.0); maxLife > 0.0) perCast += lifeCost / maxLife * 100.0;
        // Casts from the first pass (an attack's rate is worked out later in this one).
        const double casts = cfg.varOr("casts per second", r.castsPerSecond);
        cfg.vars["life consumed recently"] = kRecentlySeconds * (perCast * casts + lifePerSecond);
    }
    if (!cfg.var("life points consumed recently"))
        cfg.vars["life points consumed recently"] = *cfg.var("life consumed recently") / 100.0 * cfg.varOr("max life", 0.0);
    // Crimson King's "-45% additional damage taken if more than 15000 Life has been consumed recently": the defences again.
    defenceLifeConsumed = std::ranges::any_of(db.mods(), [](const Mod& m) {
        return m.stat == "IncomingDamage" && std::ranges::any_of(m.conditions, [](const Condition& c) {
                   return c.var == "life consumed recently" || c.var == "life points consumed recently";
               });
    });
    if (defenceLifeConsumed) laterDefences();
}

// Whether a line reads the var (a threshold or a "for each" count).
bool CalcContext::readsVar(std::string_view var) {
    return std::ranges::any_of(db.mods(), [&](const Mod& m) {
        return (m.per && m.per->var == var) || std::ranges::any_of(m.conditions, [&](const Condition& c) { return c.var == var; });
    });
}

// The Dummy's Cold Start (owner, 2026-11-09, ruling 1; 2026-11-10): coming from town, nothing happened recently, so each
// "recently" amount a line reads (the hits, Life consumed, casts of the last 4 s) starts at none and fills up over the
// first 4 s at the rate the calculation holds it at. No timeline rows for them (owner, 2026-11-10).
void CalcContext::recentRamps(SkillDpsResult& out) {
    static constexpr const char* kAmounts[] = {
        "hits recently", "mana consumed recently", "life consumed recently", "life points consumed recently",
        "elixir skills cast recently", "projectiles generated recently", "mobility skills cast recently",
        "explosions recently", "warcries cast recently", "cold pulse hits recently", "double damage hits recently",
        "focus pts gained recently", "follower steep strikes recently", "follower sweep slashes recently",
        "skill casts recently", "critical strike dealt recently", "recent reaping"};
    for (const char* name : kAmounts) {
        const auto v = cfg.var(name);
        if (!v || *v <= 0.0 || *v > 1e12 || !readsVar(name)) continue;
        if (std::ranges::any_of(out.coldRamps, [&](const ColdRamp& c) { return c.var == name; }) ||
            std::ranges::any_of(out.chanceStates, [&](const ChanceState& c) { return c.var == name; }))
            continue;
        std::string label = name;
        label[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(label[0])));
        ColdRamp ramp{name, label, *v, *v, *v / kRecentlySeconds, std::max(*v / 8.0, 1e-6)};
        ramp.row = false;
        out.coldRamps.push_back(std::move(ramp));
    }
}

} // namespace tob::calc
