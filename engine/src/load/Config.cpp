// The Config: the user's switches and values, and what the build sets in them (situation flags, "recently"
// lines, dual wielding, Life and Mana states, the Energy support slots spend).
// Steps of LoadContext::run (Build.cpp), in its order; LoadContext.h holds what they share.

#include "LoadContext.h"
#include "tob/Defence.h"

namespace tob::load {

namespace {

// Low Life and Low Mana: under 35% of the max (tlidb, owner 2026-11-02). Full Life, Mana or Energy Shield: at least 95%.
constexpr double kLowPercent = 35.0;
constexpr double kFullPercent = 95.0;

} // namespace

// Config first: conditions the user sets for the scenario being calculated.
void LoadContext::readConfig() {
    cfg = obj(build, "config");
    for (const auto& f : arr(cfg, "flags")) b.config.flags[f.get<std::string>()] = true;
    const nlohmann::json& vars = obj(cfg, "vars");
    for (auto it = vars.begin(); it != vars.end(); ++it) b.config.vars[it.key()] = it.value().get<double>();
    // Hanging Bird's own switch until 2026-12-30, now the count of stacks: a build saved with it on has 3.
    if (const auto old = b.config.flags.find("at least 3 stacks of deflection"); old != b.config.flags.end()) {
        b.config.flags.erase(old);
        b.config.vars.try_emplace("stack of deflection", 3.0);
    }
}

void LoadContext::enemyConfig() {
    if (cfg.contains("enemy")) {
        b.enemy.resistance = cfg["enemy"].value("resistance", 30.0);
        b.enemy.armorPhysical = cfg["enemy"].value("armor_physical", 50.0);
        b.enemy.armorNonPhysical = cfg["enemy"].value("armor_non_physical", 30.0);
    }
}

// Lines typed in the Config tab's Extra modifiers box: anything no other editor produces yet.
// Lines starting with "#" or "/" are comments (owner, 2026-12-05). A named effect (keystones.json: "Oracle of the Saints", a Vorax graft, a Dirge) stands for its lines, as on gear.
void LoadContext::extraLines() {
    nlohmann::json lines = nlohmann::json::array();
    for (const auto& l : arr(build, "extra_lines")) {
        if (l.is_string() && commentLine(l.get<std::string>())) continue;   // "#" or "/": a comment
        const nlohmann::json* named = l.is_string() ? data.keystone(l.get<std::string>()) : nullptr;
        if (!named) {
            lines.push_back(l);
            continue;
        }
        for (const auto& k : *named) lines.push_back(k);
    }
    addLines(b, lines, "Extra modifiers");
}

// A line reading "you are Ignited" gets the Config switch (owner, 2026-11-05), off unless a line Ignites you.
void LoadContext::ignitedSelf() {
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) { return m.stat == "AilmentsReflected"; })) return;   // the calculation knows (Reflected.cpp)
    for (const Mod& m : b.mods.mods())
        if (std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "you are ignited"; }))
            b.config.flags.try_emplace("you are ignited", false);
}

// Savage Charge: "The character will be forced to move forward when channeling the skill": it feeds Thunder Focus on the dummy
// (owner, 2026-12-30), so with the skill in use you are constantly moving. The Config turns it off, or sets the metres.
// At your Movement Speed (movePace, Barrier.h): the owner's clip, 2026-12-30, +18% and +8% additional, no Focus Speed: a strike every
// 4.85-4.87 s, where 40 m at 8.28 m/s is 4.83 s.
void LoadContext::forcedMovement() {
    for (const auto& slot : arr(skills, "active")) {
        if (!slot.is_object() || !slot.value("enabled", true) || !slotUsed(slot)) continue;
        const std::string name = slot.value("name", "");
        if (name.empty() || !(slot.value("full_dps", false) || name == b.main.name || name == realMain)) continue;
        const nlohmann::json* card = data.skill(name);
        if (card && std::ranges::any_of(arr(*card, "description"), [](const nlohmann::json& block) {
                return block.dump().find("forced to move forward when channeling") != std::string::npos;
            }))
            b.config.flags.try_emplace("constantly moving", true);
    }
}

// Flags the user switched off, applied last so they also override flags set while loading (e.g. "cursed").
// Movement (owner, 2026-10-27): "standing still while attacking" is on by default; "moved recently" is on when the
// build has lines that read it (players with on-move effects move). The Config turns either off.
void LoadContext::situationFlags() {
    forcedMovement();
    b.config.flags.try_emplace("standing still while attacking", true);
    if (b.main.tags & bit(SkillTag::Terra)) b.config.flags.try_emplace("cast terra at full charges", false);
    // Legendary Soldier Spectacles (tlidb hovers; owner, 2026-11-05): with a Mobility Skill the build is inside the Arena all the
    // time. The dummy, an Elite, has 1 stack of Notoriety, not Low-Life, so no doubling. Renown sits at its 3 stacks plus the
    // Arena's 1, Config "renown stacks" sets it. Both are Aura Statuses. ASSUMED: neither counts as an Aura affecting you.
    const auto hasStat = [&](std::string_view stat) {
        return std::ranges::any_of(b.mods.mods(), [&](const Mod& m) { return m.stat == stat; });
    };
    if (b.mobility && hasStat("ArenaSource")) {
        for (const char* line : {"+2000 Critical Strike Rating", "+100% Critical Strike Damage", "+20% Attack and Cast Speed"})
            addLine(b, line, "Notoriety", {.effectStat = "AuraEffect"});
        if (hasStat("RenownSource")) {
            b.config.vars.try_emplace("renown stacks", 4.0);
            const std::size_t first = b.mods.mods().size();
            for (const char* line : {"+20 Attack Critical Strike Rating", "+24% Critical Strike Damage", "+7% additional damage"})
                addLine(b, line, "Renown", {.effectStat = "AuraEffect"});
            for (std::size_t i = first; i < b.mods.mods().size(); ++i) {
                PerStat per;
                per.var = "renown stacks";
                b.mods.mutableMods()[i].per = per;
            }
        }
    }
    // A build with a source of a Barrier has it up (owner, 2026-12-25), for damage lines "while Barrier is active" too. ASSUMED: also
    // with a New God devouring it every 4 s, and Guard's (every 5 uses, at most once 6 s) lasts until the next.
    b.config.flags.try_emplace("been hit recently", b.config.varOr("seconds between enemy hits", 0.0) > 0.0);   // the dummy never hits you
    const bool defeats = b.config.varOr("enemies defeated per second", 0.0) > 0.0;
    if ((hasStat("BarrierSource") || (defeats && hasStat("BarrierOnDefeat"))) && !hasStat("BarrierAbsorbsNothing")) b.config.flags.try_emplace("barrier is active", true);
    if (hasStat("BlastQuakeExplosions")) b.config.vars.try_emplace("blast quake explosion sets hitting", 2.0);
    // Throat-Slasher's "if you haven't used a Main Skill recently": the main skill is always in use. Off in the Config for
    // one that is only triggered. ASSUMED: a triggered skill is not used.
    b.config.flags.try_emplace("used main skill recently", true);
    // "if you haven't used any Restoration Skills recently" holds unless the build has one (owner, 2026-11-05).
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
            return std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "used restoration skill recently"; });
        })) {
        bool restoration = false;
        for (const auto& s : arr(skills, "active"))
            if (const nlohmann::json* card = s.is_object() && s.value("enabled", true) ? data.skill(s.value("name", "")) : nullptr;
                card && (cardTags(*card) & bit(SkillTag::Restoration)))
                restoration = true;
        b.config.flags.try_emplace("used restoration skill recently", restoration);
    }
    // Sentry builds keep casting their Sentry skill (owner, 2026-10-30): on unless switched off, shown when a line reads it.
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
            return std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "sentry skill cast recently"; });
        }))
        b.config.flags.try_emplace("sentry skill cast recently", true);
    // The Nether King's Indomitable: "+10% additional damage and Minion Damage while this effect is ready or triggered". The dummy never deals
    // Fatal Damage, so its interval is never running.
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
            return std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "this effect is ready or triggered"; });
        }))
        b.config.flags.try_emplace("this effect is ready or triggered", true);
    // Curses on the dummy (Clinging Curse's "for each Curse affecting them"): every Curse the build puts on it.
    b.config.vars.try_emplace("curses on enemy", static_cast<double>(b.curses.size()));
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
            return std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "weakness infiltration minion bug"; });
        }))
        b.config.flags.try_emplace("weakness infiltration minion bug", true);
    // Path of Flames on top of the enemy: each Reap takes its damage over time twice (owner's clips, 2027-01-02; Ailments.cpp).
    // On by default: the dummy is fought so; running in wide circles about half of the Reaps do.
    if (std::ranges::any_of(arr(skills, "active"), [](const nlohmann::json& s) {
            return s.is_object() && s.value("enabled", true) && s.value("name", "") == "Path of Flames";
        }) && std::ranges::any_of(b.mods.mods(), [](const Mod& m) { return m.stat == "ReapSource"; }))
        b.config.flags.try_emplace("path of flames reaped twice", true);
    // Whirlwind Blade's blades all taking the Shotgun falloff (owner's clip, 2026-12-08; maybe a game bug): on by default.
    if (b.main.projectiles.stayInterval > 0.0) b.config.flags.try_emplace("whirlwind blade shotgun bug", true);
    // A channelled skill is channelled without a break on the dummy (Channelling.cpp), so "while channeling" holds with it
    // (Windbreath Dispersion, issue #43); shown when a line reads it.
    if ((b.main.tags & bit(SkillTag::Channeled)) && std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
            return std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "channeling"; });
        }))
        b.config.flags.try_emplace("channeling", true);
    // Wind Stalker's Stalker is up at max stacks (owner, 2026-10-30): on unless switched off.
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
            return m.stat == "StalkerSource" ||
                   std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "stalker active"; });
        }))
        b.config.flags.try_emplace("stalker active", true);
    // Blitz Strike's Blinks are movement (owner, 2026-12-03: its "Multistrike will not be interrupted" is there for that):
    // one every ~3 s keeps "moved recently" on.
    if (hasStat("BlitzInterval")) b.config.flags.try_emplace("moved recently", true);
    // Rushed (owner, 2026-12-08, from player feedback): "recently moved more than N m" is on by default when a line reads
    // it (Rushed, gear); the owner's standing-still pinned builds save it off. Likewise a hand-cast Mobility Skill in an
    // active slot turns "used mobility skill recently" on (a Mobility main skill already sets it, Speed.cpp); those
    // pinned builds save it off too. The Config turns either off.
    for (const Mod& m : b.mods.mods())
        for (const Condition& c : m.conditions)
            if (c.flag.starts_with("recently moved more than")) b.config.flags.try_emplace(c.flag, true);
    if (b.mobility) b.config.flags.try_emplace("used mobility skill recently", true);
    const bool readsMoving = std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
        return (m.per && m.per->var == "metres moved recently") ||
               std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "moved recently"; });
    });
    // A Module's Power Surge: off, since Minions only walk into range of the dummy and then stay (owner, 2026-12-26). The Config turns it on.
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
            return std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "minions moved recently"; });
        }))
        b.config.flags.try_emplace("minions moved recently", false);
    if (readsMoving) b.config.flags.try_emplace("moved recently", true);
}

// Lines that say "recently" (owner, 2026-11-06) are on by themselves when an active skill does what they name. Only the ones a line
// reads are set, so Config lists no others; Config can still switch them off.
void LoadContext::recentlyLines() {
    {
        std::set<std::string> done;
        for (const auto& s : arr(skills, "active")) {
            const nlohmann::json* card = s.is_object() && s.value("enabled", true) ? data.skill(s.value("name", "")) : nullptr;
            if (!card) continue;
            for (const auto& tag : arr(*card, "tags")) {
                const std::string kind = normalizeText(tag.get<std::string>());
                if (kind == "fire" || kind == "cold" || kind == "lightning" || kind == "physical" || kind == "erosion") {
                    done.insert("used a " + kind + " skill recently");
                    done.insert("dealt " + kind + " damage recently");
                } else if (kind == "terra" || kind == "combo") done.insert("used " + kind + " skill recently");
                else if (kind == "channeled") done.insert("used a channeled skill recently");
            }
        }
        for (const Mod& m : b.mods.mods())
            for (const Condition& k : m.conditions)
                if (!k.flag.empty() && done.contains(k.flag)) b.config.flags.try_emplace(k.flag, true);
    }
    // "When standing on a Terra Skill", Mirrored Shade: yes while the build uses a Terra Skill (owner, 2026-12-26).
    if (std::ranges::any_of(b.mods.mods(), [](const Mod& m) {
            return m.stat == "MirroredShadeInterval" || std::ranges::any_of(m.conditions, [](const Condition& c) { return c.flag == "standing on a terra"; });
        })) {
        bool terra = (b.main.tags & bit(SkillTag::Terra)) != 0;
        for (const auto& s : arr(skills, "active"))
            if (const nlohmann::json* card = s.is_object() && s.value("enabled", true) ? data.skill(s.value("name", "")) : nullptr)
                terra = terra || (cardTags(*card) & bit(SkillTag::Terra));
        b.config.flags.try_emplace("standing on a terra", terra);
    }
    for (const auto& f : arr(cfg, "flags_off")) b.config.flags[f.get<std::string>()] = false;
    // "If Sentry Skill is not used in the last 1 s" (owner, 2026-12-26): a trigger's casts are not uses, yours are.
    b.config.flags.try_emplace("sentry skill used in the last second",
                               (!b.config.flags.contains("sentry skill cast recently") || b.config.flag("sentry skill cast recently")) &&
                                   std::ranges::any_of(arr(skills, "active"), [&](const nlohmann::json& s) {
                                   if (!s.is_object() || !s.value("enabled", true) || !slotUsed(s)) return false;
                                   const nlohmann::json* card = data.skill(s.value("name", ""));
                                   return card && (cardTags(*card) & bit(SkillTag::Sentry));
                               }));
    b.config.flags["moving while attacking"] = !b.config.flag("standing still while attacking");
    if (!aurasSet)
        for (const Mod& m : b.mods.mods())
            if (m.stat == "ExtraAura" &&
                std::ranges::all_of(m.conditions, [&](const Condition& c) { return b.config.flag(c.flag) != c.negate; }))
                b.config.vars["auras"] += 1.0;
}

// Two weapons held: dual wielding, whatever the Config says (as SkillDps), so its block and "while Dual Wielding"
// lines reach the defences too.
void LoadContext::dualWielding() {
    if (b.weapons.size() >= 2) b.config.flags["dual wielding"] = true;
}

// The game's own bonus for holding a Shield (its "Shielded" buff), as dual wielding has one: +15% Defense, additive with other
// Armor, Evasion and Energy Shield bonuses, and -5% additional Movement Speed (a player's sheet from the owner, 2026-12-26: 15% in
// each one's Buff row, x0.95 in Movement Speed's). Tradeoff's "While holding a Shield, -15% Defense, +5% additional Movement
// Speed" answers both. Its condition drops it while Disarmed (CalcContext::weaponSituation).
void LoadContext::shielded() {
    if (!b.config.flag("holding a shield")) return;
    for (const char* line : {"+15% Defense while holding a Shield", "-5% additional Movement Speed while holding a Shield"}) addLine(b, line, "Holding a shield");
}

// Life and Mana states (owner, 2026-11-02): from what the seals leave, as Config switches a build can set (some
// consume Life or Mana to hold one). Sealed Life counts as lost (Config "life lost", %, sets it). Low is under 35%
// of the max (tlidb Low Life / Low Mana); Full is at least 95% left (owner). Energy Shield is full and never low on
// the dummy unless the Config says so. Helmets' "Non-Full Life state will be considered as Low Life" makes any loss Low Life.
void LoadContext::lifeAndManaStates() {
    {
        const EvalContext character{0, 0, &b.config, "", nullptr};
        const Defences d = calculateDefences(b);
        const double lifeLost = b.config.varOr("life lost", d.sealedLifePercent);
        auto named = [&](const char* flag) {   // in the Config's flags or flags_off
            for (const char* list : {"flags", "flags_off"})
                for (const auto& f : arr(cfg, list))
                    if (f.is_string() && f.get<std::string>() == flag) return true;
            return false;
        };
        b.lowLifeSet = named("low life") || b.config.var("life lost").has_value();
        b.fullLifeSet = named("full life") || b.config.var("life lost").has_value();
        b.config.flags.try_emplace("full life", 100.0 - lifeLost >= kFullPercent);
        b.config.flags.try_emplace("low life", 100.0 - lifeLost < kLowPercent ||
                                                   (lifeLost > 0.0 && b.mods.flag("NonFullLifeIsLow", character)));
        b.config.flags.try_emplace("full mana", 100.0 - d.sealedManaPercent >= kFullPercent);
        b.config.flags.try_emplace("full energy shield", true);
        b.config.flags.try_emplace("low mana", 100.0 - d.sealedManaPercent < kLowPercent);
        b.config.flags.try_emplace("low energy shield", false);
        // With no Max Energy Shield at all (No Loose Ends), "while you have no Energy Shield" holds.
        if (d.maxEnergyShield <= 0.0) b.config.flags.try_emplace("no energy shield", true);
        if (b.config.flag("low life") && (b.config.flag("no energy shield") || b.config.flag("low energy shield"))) b.config.flags.try_emplace("life and energy shield below half", true);
        // The enemy: at Low Life only with a line that deems it so (a trait's "deem this enemy to be at Low Life");
        // ASSUMED: the dummy is never at Full Life. "Low Life or Full Life" is either one.
        b.config.flags.try_emplace("enemy at low life", b.mods.flag("DeemEnemyLowLife", character) ||
                                                             b.mods.sum(ModType::Base, {"IncarnationLowLife"}, character) > 0.0);
        b.config.flags.try_emplace("enemy at full life", false);
        b.config.flags["enemy at low life or full life"] = b.config.flag("enemy at low life") || b.config.flag("enemy at full life");
    }
}

// Energy unlocks support slots (owner's screenshot: 185 spent of 188). Each slot costs its column's Energy.
// A skill's row is unlocked slot by slot, so it pays for every slot up to its last one with a support, the empty ones before it
// too (supports go in any of them; owner, 2027-01-01: in game an open 5th slot charges everything up to it).
void LoadContext::supportSlotEnergy() {
    auto slotEnergy = [](const nlohmann::json& skill, const double* cost) {
        if (!skill.is_object() || skill.value("name", "").empty()) return 0.0;
        const auto& supports = arr(skill, "supports");
        int last = skill.value("row_open", 0) - 1;   // up to a greyed out support (LoadContext::greyedSupports)
        for (int i = 0; i < static_cast<int>(supports.size()) && i < 5; ++i)
            if (supports[i].is_object() && !supports[i].value("name", "").empty()) last = std::max(last, i);
        double spent = 0.0;
        for (int i = 0; i <= last; ++i) spent += cost[i];
        return spent;
    };
    // Lich's Dirge's "for each non-Exclusive Support Skill equipped": every support but the Magnificent and Noble ones (tlidb's
    // "Exclusive Support Skill Tag") and the Activation Mediums, Exclusive too (owner, 2026-12-30), on every skill.
    double nonExclusive = 0.0;
    for (const char* kind : {"active", "passive"})
        for (const auto& s : arr(skills, kind)) {
            if (!s.is_object() || s.value("name", "").empty()) continue;
            for (const auto& sup : arr(s, "supports")) {
                const std::string name = sup.is_object() ? sup.value("name", "") : "";
                if (!name.empty() && !name.ends_with("(Magnificent)") && !name.ends_with("(Noble)") && !name.starts_with("Activation Medium:"))
                    ++nonExclusive;
            }
        }
    b.config.vars.try_emplace("non-exclusive support skill equipped", nonExclusive);
    double spent = 0.0;
    for (const auto& s : arr(skills, "active")) spent += slotEnergy(s, kActiveSupportSlotEnergy);
    for (const auto& s : arr(skills, "passive"))
        spent += slotEnergy(s, s.is_object() && s.value("active_slot", false) ? kActiveSupportSlotEnergy : kPassiveSupportSlotEnergy);
    energy += b.mods.sum(ModType::Base, {"MaxEnergy"}, EvalContext{b.main.tags, 0, &b.config});
    b.config.vars["energy"] = energy;
    b.config.vars["energy spent"] = spent;
    // Never below 0: supports over the character's Energy would turn Lich's Dirge's loss into a bonus (2026-12-30).
    if (!b.config.var("remaining energy")) b.config.vars["remaining energy"] = std::max(0.0, energy - spent);
}

} // namespace tob::load
