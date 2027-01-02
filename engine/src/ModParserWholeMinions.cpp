// wholeLineRules(), third part (ModParserLine.cpp tries the parts in order; the first rule that matches wins).
// Gear triggers, then the owner's rulings of 2026-11-03: movement, returning projectiles, Beams, Synthetic Troops,
// Command and Overload, Spirit Magi and Growth, minion lines, Blur sources, Focus skills, Fervor, fixed values and
// restrictions.

#include "ModParserInternal.h"
#include "tob/Constants.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <functional>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace tob::parser {

namespace {

// TriggeredSkill mods for each skill `names` lists ("A and B"), with the trigger's interval or cooldown and a condition
// (the gear trigger rules below).
const auto triggered = [](const std::string& names, double level, const std::string& interval, std::vector<Mod>& out,
                          const std::string& condition = "") {
    static const Re kAnd = re(R"( and )");
    for (std::sregex_token_iterator it(names.begin(), names.end(), kAnd.regex(), -1), end; it != end; ++it) {
        std::string name = it->str();
        if (name.ends_with(" curse")) name.erase(name.size() - 6);
        Mod mod = make("TriggeredSkill", ModType::Base, level);
        mod.group = name;
        if (!condition.empty()) mod.conditions.push_back({condition});
        out.push_back(mod);
        if (!interval.empty()) {
            Mod every = make("TriggeredSkillInterval", ModType::Base, std::stod(interval));
            every.group = name;
            out.push_back(std::move(every));
        }
    }
    return true;
};

// A flag mod, with a condition when given.
const auto flagMod = [](const char* stat, std::vector<Mod>& out, const std::string& condition = "") {
    Mod mod = make(stat, ModType::Flag, 1.0);
    if (!condition.empty()) mod.conditions.push_back({condition});
    out.push_back(std::move(mod));
    return true;
};

// A rule's build for a Spirit Magus line: its Minion and Spirit Magus tags, a Stage and a per clause when given.
const auto magusMod = [](const char* stat, ModType type, int stage, std::optional<std::string> per) {
    return [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
        Mod mod = make(stat, type, std::stod(m[1].str()));
        mod.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
        if (stage > 0) {
            Condition c;
            c.var = "spirit magus stage";
            c.atLeast = stage;
            mod.conditions.push_back(c);
        }
        if (per) mod.per = PerStat{*per, 1.0};
        out.push_back(mod);
        return true;
    };
};

// Cold Infiltration from gear: against the dummy's Frostbite Rating, Biting Cold, and the minions' (addTriggerAndTroopRules).
TOB_NOINLINE void addInfiltrationRules(std::vector<Rule>& r) {
    // Varagon's Lament, against the dummy's Frostbite Rating; Broken Dream, while Biting Cold is on it (SkillDps).
    r.push_back(Rule{re(R"(^inflicts cold infiltration when dealing damage to enemies with a frostbite rating of (\d+) or above$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("InflictColdInfiltration", ModType::Flag, 1.0);
                         mod.conditions.push_back({"", false, "frostbite rating", std::stod(m[1].str())});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Vorax Limb: Chest's graft (owner, 2026-12-09): "When Minions deal damage, inflicts Cold Infiltration. Interval for each
    // enemy: 1 s": on the dummy while the build has minions (LoadContext::gearCurses "has minions"), as the curses they
    // trigger. ASSUMED: they hit the dummy at least once a second.
    r.push_back(Rule{re(R"(^when minions deal damage, inflicts (fire|cold|lightning) infiltration\s*(?:\. interval for each enemy: [\d.]+ ?s)?\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const std::string type = m[1].str();
                         const std::string stat = type == "fire" ? "InflictFireInfiltration"
                                                  : type == "cold" ? "InflictColdInfiltration"
                                                                   : "InflictLightningInfiltration";
                         Mod mod = make(stat, ModType::Flag, 1.0);
                         mod.conditions.push_back({"has minions"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^inflicts cold infiltration on enemies cursed by biting cold$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("InflictColdInfiltration", ModType::Flag, 1.0);
                         mod.conditions.push_back({"cursed by biting cold"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// Groundshaker's canvas supports.
TOB_NOINLINE void addGroundshakerRules(std::vector<Rule>& r) {
    // Groundshaker: Frequent Quake and Collapse (Attacks.cpp partShare).
    r.push_back(Rule{re(R"(^when (?:the supported skill )?consumes demolisher charge, activates the fissures that have spread to the maximum once\. \+?([\d.]+)% additional hit damage for fissures activated in this way(?:\. interval: ?([\d.]+) ?s)?\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CollapseDamage", ModType::Base, std::stod(m[1].str())));
                         if (m[2].matched) out.push_back(make("CollapseInterval", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^when the fissure created by (?:the supported skill )?has spread to the max, it lasts for ([\d.]+) ?s instead of causing explosions$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FissureLasts", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^the fissure will be activated after it has spread to the max and deals fissure damage to enemies once\. the fissure will be triggered once every ([\d.]+) ?s after that, dealing damage to enemies within range$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FissureTick", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Cripple (owner's clip, 2027-01-01): every charged cast spreads a fissure that hits the dummy, so it stays Paralyzed.
    r.push_back(Rule{re(R"(^(-[\d.]+)% additional damage while the fissure created by (?:the supported skill )?spreads$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SpreadingFissureDamage", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^when the fissure created by (?:the supported skill )?spreads, inflicts paralysis on enemies on hit$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("InflictParalysis", ModType::Flag, 1.0));
                         return true;
                     }});
}

// Gear triggers, then the owner's rulings of 2026-11-03: movement, returning projectiles, Beams, Synthetic Troops,
// Command and Overload, Spirit Magi.
TOB_NOINLINE void addTriggerAndTroopRules(std::vector<Rule>& r) {
    // Gear that triggers skills (owner, 2026-11-01): "+80% chance to trigger Lv. 20 Bull's Rage and Burst of Anger on
    // hit. Cooldown: 4s", "Trigger Lv. 20 Corruption Curse on hit. Cooldown: 1 s.", "Triggers Lv. 20 Fearless Warcry
    // when hitting an enemy. Interval: 8s", "Triggers Lv. 30 Secret Origin Unleash every 6s". The dummy is hit all the
    // time, so a chance on hit fires as soon as the cooldown allows. Each named skill is a TriggeredSkill (value =
    // level); TriggeredSkillInterval holds the trigger's cooldown or interval (Build.cpp).
    r.push_back(Rule{re(R"(^minions trigger lv\. (\d+) (.+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         return triggered(m[2].str(), std::stod(m[1].str()), "", out, "has minions");
                     }});
    r.push_back(Rule{re(R"(^(?:\+?[\d.]+% chance to )?triggers? lv\. (\d+) (.+?) (?:on hit|when hitting an enemy|upon inflicting damage)(?:\. (?:cooldown|interval): ?([\d.]+) ?s)?\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         return triggered(m[2].str(), std::stod(m[1].str()), m[3].str(), out);
                     }});
    r.push_back(Rule{re(R"(^triggers lv\. (\d+) (.+?) every ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         return triggered(m[2].str(), std::stod(m[1].str()), m[3].str(), out);
                     }});
    // Boom Gloves, Frozen Sight: like the other gear triggers, their own damage is not counted (owner, 2026-11-03).
    r.push_back(Rule{re(R"(^triggers lv\. (\d+) (.+?) (?:when inflicting paralysis|if you have inflicted frostbite recently)(?:\. cooldown: ?([\d.]+) ?s)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         return triggered(m[2].str(), std::stod(m[1].str()), m[3].str(), out);
                     }});
    // Triggered by a Mobility Skill or by moving (owner, 2026-11-03): only while the Config's "used mobility skill
    // recently" / "moved recently" is on, like other gear triggers otherwise. (The interval was rewritten to a cooldown.)
    r.push_back(Rule{re(R"(^triggers lv\. (\d+) (.+?) when using a mobility skill(?:\. cooldown: ?([\d.]+) ?s)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         return triggered(m[2].str(), std::stod(m[1].str()), m[3].str(), out, "used mobility skill recently");
                     }});
    r.push_back(Rule{re(R"(^triggers lv\. (?:\(?)?(\d+)(?:[-–]\d+\))? (.+?) (?:when moving|upon starting to move)(?:\. cooldown: ?([\d.]+) ?s)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         return triggered(m[2].str(), std::stod(m[1].str()), m[3].str(), out, "moved recently");
                     }});
    r.push_back(Rule{re(R"(^when moving, triggers a lv\. (\d+) (.+?) every ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         return triggered(m[2].str(), std::stod(m[1].str()), m[3].str(), out, "moved recently");
                     }});
    // "Gaining Tenacity Blessing triggers Lv. 25 Scorch. Interval: 0.2 s" (Fiery Oath): the Scorch curse (owner,
    // 2026-11-03), while the build gains Tenacity Blessing (Build.cpp).
    r.push_back(Rule{re(R"(^gaining tenacity blessing triggers lv\. (\d+) (.+?)(?:\. cooldown: ?[\d.]+ ?s)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         return triggered(m[2].str(), std::stod(m[1].str()), "", out, "gains tenacity blessing");
                     }});
    // --- The owner's rulings of 2026-11-03 (docs/review/coverage-questions.md) ---
    // Moving and Mobility Skills: only with the Config's "moved recently" / "used mobility skill recently".
    r.push_back(Rule{re(std::string(R"(^if you have recently moved more than [\d.]+ ?m, )") + kNum +
                        R"(% additional damage dealt by mobility skills$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Mobility);
                         mod.conditions.push_back({"moved recently"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(std::string("^") + kNum + R"(% attack horizontal projectile speed and )" + kNum +
                        R"(% additional attack horizontal projectile damage within [\d.]+ ?s after using a mobility skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const TagMask tags = bit(SkillTag::Attack) | bit(SkillTag::Horizontal) | bit(SkillTag::Projectile);
                         Mod speed = make("ProjectileSpeed", ModType::Increased, std::stod(m[1].str()));
                         Mod damage = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         for (Mod* mod : {&speed, &damage}) {
                             mod->requiredTags = tags;
                             mod->conditions.push_back({"used mobility skill recently"});
                         }
                         out.push_back(std::move(speed));
                         out.push_back(std::move(damage));
                         return true;
                     }});
    // "Every 1m moved adds +20% damage to the next auto used supported skill, up to +65%": at its cap while the
    // player moves (a Mobility Skill covers the distance, owner), for a triggered cast.
    r.push_back(Rule{re(std::string(R"(^every [\d.]+ ?m moved adds )") + kNum + R"(% damage to the next auto used supported skill, up to )" +
                        kNum + R"(% ?\..*$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Increased, std::stod(m[2].str()));
                         mod.conditions.push_back({"moved recently"});
                         mod.conditions.push_back({"skill triggered"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Returning Projectiles that "hit the enemies on their path again" (owner, 2026-11-03): each landing projectile
    // comes back as a new projectile and hits the dummy again, the returning ones with their own Shotgun falloff
    // (SkillDps); "Returning Projectile Damage" scales only those hits.
    r.push_back(Rule{re(R"(^(?:normal projectiles will return after reaching their max range and will hit enemies on their path again|)"
                        R"(after reaching their max range, projectiles will return and travel an additional [\d.]+% of that distance, hitting the enemies on their path again|)"
                        // Firebird's card. Any return means the projectiles hit again (owner, 2026-11-03).
                        R"(projectiles fired by this skill will return after reaching their max range)$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("ReturningProjectiles", out); }});
    // "14% chance for Attack Horizontal Projectiles to return" (the Nether King): that share of them hit again (owner,
    // 2026-11-03: a return chance means the projectiles return).
    r.push_back(Rule{re(std::string("^") + kNum + R"(% chance for attack horizontal projectiles to return$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ReturnChance", ModType::Base, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Attack) | bit(SkillTag::Horizontal) | bit(SkillTag::Projectile);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(std::string("^") + kNum + R"(% additional returning projectile damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ReturningProjectileDamage", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    // Beams (owner, 2026-11-03): one beam hits the dummy; "+N Beams" counts only through lines that read it.
    r.push_back(Rule{re(std::string("^") + kNum + R"( (?:additional )?beams(?: for the supported beam skill)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("Beams", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Destructive Light Cannon: "For every 1 Beam(s), this skill 21.5% additional damage". ASSUMED: it counts the
    // "+N Beams" bonuses (its own beams are not affected by bonuses).
    r.push_back(Rule{re(std::string(R"(^for every (\d+) beams?(?:\(s\))?, this skill )") + kNum + R"(% additional damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         mod.per = PerStat{"additional beams", std::stod(m[1].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Synthetic Troops (owner, 2026-11-03): more of them adds to the Module's "summons up to N" (Build.cpp).
    r.push_back(Rule{re(std::string("^(?:") + kNum + R"( to max summonable synthetic troops|max synthetic troop quantity )" + kNum + ")$"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MaxSyntheticTroops", ModType::Base, std::stod(m[1].matched ? m[1].str() : m[2].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^the number of max synthetic troops in map is fixed at (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SyntheticTroopsFixed", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Mechanical Modification: "Halve the max number of Synthetic Troop Minions that can be summoned by you, rounding
    // up to at least 1. This effect will take effect once" (Build.cpp halves the troop count).
    r.push_back(Rule{re(R"(^halve the max number of synthetic troop minions that can be summoned by you\b.*$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("HalveSyntheticTroops", ModType::Flag, 1.0));
                         return true;
                     }});
    // Command (tlidb Synthetic Troop manual; owner, 2026-11-03: worked out from its sources, Build.cpp). Gains a second
    // and the cap ("-20 Max Command"). Maniacal Army: "Whenever a Minion summoned by the supported skill deals damage,
    // gains 15 Command per second for 5 s. Interval: 1 s": the troops always hit the dummy, so ASSUMED one 15 a second,
    // refreshed (not five overlapping ones).
    r.push_back(Rule{re(std::string("^") + kNum + R"( command per second$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CommandPerSecond", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^whenever a minion summoned by the supported skill deals damage, gains ([\d.]+) command per second for [\d.]+ ?s\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod gain = make("CommandPerSecond", ModType::Base, std::stod(m[1].str()));
                         gain.group = "combat";   // only once the troops hit (the Dummy steps it)
                         out.push_back(std::move(gain));
                         return true;
                     }});
    // "Gains 8 Command every second for 3 s when Minions land a Critical Strike": the troops land crits all the time,
    // so ASSUMED a steady 8 a second, as Maniacal Army. "Gains 19.5 Command" (Dark Gate's Euphoria) is a burst once
    // per its cooldown (owner, 2026-11-03; Build.cpp reads the Euphoria).
    r.push_back(Rule{re(R"(^gains ([\d.]+) command every second for [\d.]+ ?s when minions land a critical strike$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod gain = make("CommandPerSecond", ModType::Base, std::stod(m[1].str()));
                         gain.group = "combat";   // only once the troops hit (the Dummy steps it)
                         out.push_back(std::move(gain));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^gains ([\d.]+) command$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CommandBurst", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Activation Media that trigger the skill every few seconds ("Triggers the supported skill on the closest enemy within
    // 20m every 0.5s", Rhythm): read for Synthetic Troop skills, whose troops it resummons (SkillDps); "Synthetic Troop
    // Minions summoned at a time +1" (Rally) resummons more at once (owner, 2026-11-03).
    r.push_back(Rule{re(R"(^triggers the supported skill (?:on the closest enemy within [\d.]+ ?m )?every ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("TriggerEvery", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Track (owner, 2026-11-22): "Triggers the supported skill once on up to 3 Locked-On enemy(ies) within 20 m every 0.8 s":
    // once an interval on the dummy, one enemy. Only while the dummy is Locked On (owner, 2026-12-07): a Track with "Always
    // Locks On" on any skill of the build (LoadContext::lockOn).
    r.push_back(Rule{re(R"(^triggers the supported skill once on up to \d+ locked-on enem(?:y|ies)(?:\(ies\))? within [\d.]+ ?m every ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TriggerEvery", ModType::Base, std::stod(m[1].str()));
                         mod.conditions.push_back({"enemy locked on"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Wind Rhythm (owner, 2026-11-22): the skill is cast on the Medium's cooldown, whose Cooldown Recovery Speed also takes
    // 85% of the Cast Speed bonuses (load/Skills.cpp intervalMedium).
    r.push_back(Rule{re(R"(^trigger cooldown ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("TriggerCooldown", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^([\d.]+)% of the bonuses and additional bonuses for cast speed is also applied to the cooldown recovery speed of this support skill and the supported skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CastSpeedAsTriggerRecovery", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Instructions (owner, 2026-11-22): Critical Strike sends N on a crit, at most once an interval; Channel 1 for every N
    // stacks channeled; Instruction adds the damage of those received in its interval to the next trigger, up to a cap
    // (load/Skills.cpp instructions). The interval and the cap ride in the group.
    r.push_back(Rule{re(R"(^instructions on crit (\d+) interval ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("InstructionsOnCrit", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^when channeling the supported skill, sends (\d+) instructions? for every (\d+) stacks?(?:\(s\))? channeled$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("InstructionsPerChannelStack", ModType::Base, std::stod(m[1].str()) / std::stod(m[2].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^during the trigger interval, each instruction adds \+?([\d.]+)% damage to the next skill triggered by the supported skill, up to \+?([\d.]+)% additional damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("InstructionDamage", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Activation Medium: Tangle's "Creates 1 additional Tangle" (owner, 2026-11-22: +1 Tangle; ASSUMED: within the cap of 4).
    r.push_back(Rule{re(R"(^creates (\d+) additional tangles?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MaxTangle", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Friend of Spirit Magi (owner, 2026-12-05): "When having at least 2 type(s) of Spirit Magus at the same time, Origin
    // of Spirit Magus provided by the supported skill +55% Effect": the supported Magus' Origin only (the support's
    // scope; each Origin's effectScope is its summon skill), while that many kinds of Spirit Magus are summoned
    // (Config "spirit magus types", from the summon skills slotted).
    r.push_back(Rule{re(R"(^when having at least (\d+) types? of spirit magus at the same time, origin of spirit magus provided by (?:the supported skill )?\+?([\d.]+)% effect$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("OriginEffect", ModType::Increased, std::stod(m[2].str()));
                         mod.conditions.push_back({"", false, "spirit magus types", std::stod(m[1].str())});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Motionless: "Auto-used supported skills +10% additional damage": it uses the skill only while you stand still.
    r.push_back(Rule{re(R"(^auto-used supported skills \+?(-?[\d.]+)% additional damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.conditions.push_back({"standing still while attacking"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Rhythm: "The next skill triggered by the supported skill +3% additional damage for every 1m of movement made during
    // the trigger interval, up to +20%" (BonusShares.cpp rhythmMovement; the cap in the group).
    r.push_back(Rule{re(R"(^the next skill triggered by the supported skill \+?([\d.]+)% additional damage for every 1 ?m of movement made during the trigger interval, up to \+?([\d.]+)%\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("RhythmMoveDamage", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Gale Slash (owner, 2026-11-20). Its Attack Speed bonus falls off as a Mobility Skill's (Speed.cpp
    // increasedAttackSpeed); Soaring stops the falloff and the damage from Attack Speed, and repeats the Finisher's hit.
    auto flagRule = [&r](const char* pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [stat](const std::smatch&, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(stat, ModType::Flag, 1.0));
                             return true;
                         }});
    };
    flagRule(R"(^this skill's attack speed bonus falls off at a rate equal to that of a normal mobility skill$)", "MobilityAttackSpeedFalloff");
    flagRule(R"(^the attack speed bonus provided by the supported skill no longer falls off$)", "NoAttackSpeedFalloff");
    flagRule(R"(^(?:the supported skill )?no longer deals additional damage based on attack speed bonus$)", "NoAttackSpeedDamage");
    // Wrathful Vault's jump and Rumbling Thunder's charge: Attack Mobility casts with their own falloff (Speed.cpp
    // mobilityFalloff).
    flagRule(R"(^(?:the supported skill )?is now cast when jumping forward and creates fissures upon landing\. the supported skill can no longer be triggered$)",
             "WrathfulVaultJump");
    flagRule(R"(^(?:this skill )?gains the mobility tag\. charges forward when casting this skill$)", "RumblingThunderCharge");
    flagRule(R"(^after casting this skill's starter, gains 1 stack of wind wake for every 1 combo points?(?:\(s\))? gained from the starter$)",
             "WindWakeSource");
    r.push_back(Rule{re(R"(^the supported skill's combo finisher now deals an instance of damage again after a brief delay$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ComboFinisherRepeat", ModType::Base, 1.0));
                         return true;
                     }});
    // Soaring's longer jump: movement only.
    r.push_back(Rule{re(R"(^the max jump distance(?: of the supported skill)?'s combo finisher is increased to [\d.]+ ?m$)"),
                     [](const std::smatch&, std::vector<Mod>&, std::string&) { return true; }});
    // Dominance: "Gains 2 Combo Point(s) on Critical Strikes from the Combo Starter of the supported skill. Each skill
    // cast can only trigger this effect once"; Brutality: "Gains 3 Combo Point(s) after casting the Combo Starter 1 of
    // the supported skill. Cooldown: 4 s" (Attacks.cpp comboAttack).
    r.push_back(Rule{re(R"(^gains ([\d.]+) combo points?(?:\(s\))? on critical strikes from the combo starter(?: of the supported skill)?\. each skill cast can only trigger this effect once$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ComboPointsOnStarterCrit", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^gains ([\d.]+) combo points?(?:\(s\))? after casting the combo starter 1(?: of the supported skill)?\. cooldown: ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ComboPointsAfterStarter1", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Moto's Order Calling: "The cooldown of Modularization Skills is reduced to 0.1s" (the Modules' 4 s, owner
    // 2026-11-04).
    r.push_back(Rule{re(R"(^the cooldown of modularization skills is reduced to ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ModuleCooldownSet", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Moto's Overload (owner, 2026-11-04; SkillDps "Synthetic Troops"): a buff on Minions, 4 s at base.
    auto addBase = [](const char* stat, ModType type, int group) {
        return [stat, type, group](const std::smatch& m, std::vector<Mod>& out, std::string&) {
            out.push_back(make(stat, type, std::stod(m[group].str())));
            return true;
        };
    };
    r.push_back(Rule{re(R"(^within ([\d.]+) ?s after a summon skill is cast, all your minions will gain overload\. cooldown: ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("OverloadOnSummon", ModType::Base, std::stod(m[2].str())));
                         out.push_back(make("OverloadWindow", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^overload grants \+?([\d.]+)% additional damage$)"), addBase("OverloadGrantsDamage", ModType::Base, 1)});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage when minions have overload(?: and are not at low life)?$)"),
                     addBase("OverloadDamage", ModType::Additional, 1)});
    r.push_back(Rule{re(R"(^minions \+?([\d.]+)% attack and cast speed when they have overload$)"),
                     addBase("OverloadSpeed", ModType::Increased, 1)});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional overload effect when a minion gains overload for the first time$)"),
                     addBase("OverloadFirstEffect", ModType::Additional, 1)});
    r.push_back(Rule{re(R"(^gains overload for ([\d.]+) ?s after a synthetic troop minion is spawned$)"),
                     addBase("OverloadOnSpawn", ModType::Base, 1)});
    r.push_back(Rule{re(R"(^synthetic troop minions will be defeated ([\d.]+) ?s after spawning$)"),
                     addBase("TroopLifetime", ModType::Base, 1)});
    // Spirit Magi (owner, 2026-11-04: as Synthetic Troops; Build.cpp loadMagus). Their damage, the Enhanced chance, and
    // the Stage lines of Harvest Time.
    r.push_back(Rule{re(R"(^\+?\(?(?:[\d.]+–)?([\d.]+)\)?% additional spirit magus skill damage$)"), magusMod("Damage", ModType::Additional, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^\+?\(?(?:[\d.]+–)?([\d.]+)\)?% additional spirit magi damage for every spirit magus you have$)"),
                     magusMod("Damage", ModType::Additional, 0, "spirit magi")});
    r.push_back(Rule{re(R"(^\+?\(?(?:[\d.]+–)?([\d.]+)\)?% chance for spirit magi to use an enhanced skill$)"), magusMod("EnhancedSkillChance", ModType::Base, 0, std::nullopt)});
    // The Fire Magus' Double and Triple Casting (Summon Fire Magus: Aflame, Wicked Spirit; owner's clip, 2026-12-04): each
    // of an Enhanced use's back-to-back casts rolls on its own and casts 2 (or 3) times, with no time added
    // (CalcContext::magusCastings).
    r.push_back(Rule{re(R"(^\+?\(?(?:[\d.]+–)?([\d.]+)\)?% double casting chance for minions summoned by the supported skill$)"),
                     magusMod("MagusDoubleCastChance", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^when a minion summoned by the supported skill casts an enhanced skill, \+?\(?(?:[\d.]+–)?([\d.]+)\)?% chance to )"
                        R"(trigger double casting, which makes the skill generate 2 consecutive explosions$)"),
                     magusMod("MagusDoubleCastChance", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^when triggering double casting, \+?\(?(?:[\d.]+–)?([\d.]+)\)?% chance to trigger triple casting$)"),
                     magusMod("MagusTripleCastChance", ModType::Base, 0, std::nullopt)});
    // Wicked Spirit: "When a Minion summoned by the supported skill triggers double casting, the skill +15% additional
    // Critical Strike Damage for each casting" (owner, 2026-12-04: per casting landed).
    r.push_back(Rule{re(R"(^when a minion summoned by the supported skill triggers double casting, the skill \+?\(?(?:[\d.]+–)?([\d.]+)\)?% )"
                        R"(additional critical strike damage for each casting$)"),
                     magusMod("MagusCastingCritDamage", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^when minions summoned by the supported skill are at stage 2 or higher, \+?\(?(?:[\d.]+–)?([\d.]+)\)?% chance to use an enhanced skill$)"),
                     magusMod("EnhancedSkillChance", ModType::Base, 2, std::nullopt)});
    r.push_back(Rule{re(R"(^\+?\(?(?:[\d.]+–)?([\d.]+)\)?% additional damage for every 1 points? of growth minions summoned by the supported skill have$)"),
                     magusMod("Damage", ModType::Additional, 0, "spirit magus growth")});
    r.push_back(Rule{re(R"(^when minions summoned by the supported skill are at stage 3 or higher and empowered, \+?\(?(?:[\d.]+–)?([\d.]+)\)?% additional damage for them$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("MagusEmpoweredDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                         out.push_back(mod);
                         return true;
                     }});
    // Clustering Sand (load/Minions.cpp).
    r.push_back(Rule{re(R"(^\+?\(?(?:[\d.]+–)?([\d.]+)\)?% additional damage while the empower skill of minions summoned by the supported skill lasts$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("MagusWhileEmpowerDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                         out.push_back(mod);
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?(\d+) to max summonable minions(?: for the supported skill| for)?$)"), addBase("MaxSummonableMinions", ModType::Base, 1)});
    // "You can only deal Cold Damage" (Extreme Coldness), "Only Fire Damage can be dealt" (Scorching Tempo): damage of any
    // other type is lost after conversion (owner's rule of 2026-11-03: a restriction removes what it names).
    r.push_back(Rule{re(R"(^(?:you can only deal|only) (fire|cold|lightning|physical|erosion) damage(?: can be dealt)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("OnlyDealDamage", ModType::Flag, 1.0);
                         mod.group = m[1].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Cage (Iced Drinker's Cage's hover card): +14% additional Cold Damage (multiplies), up to 4 stacks for 5 s, a stack a
    // second at most while Frostbite is inflicted: ASSUMED at max on the dummy, like other buffs.
    r.push_back(Rule{re(R"(^gains \d+ stacks?(?:\(s\))? of cage when inflicting frostbite(?:\. cooldown: ?[\d.]+ ?s)?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, (std::pow(1.14, 4.0) - 1.0) * 100.0);
                         mod.damageTypes = bit(DamageType::Cold);
                         mod.conditions.push_back({"frostbitten"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Flying Bird: only with the Config's "moved recently" (owner, 2026-11-03).
    r.push_back(Rule{re(R"(^if you have recently moved more than [\d.]+ ?m, \+?([\d.]+)% additional mobility damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags |= bit(SkillTag::Mobility);
                         mod.conditions.push_back({"moved recently"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    addInfiltrationRules(r);
}

// Growth, minion lines, Blur sources, Focus skills, Fervor, fixed values and restrictions.
TOB_NOINLINE void addMagusAndFocusRules(std::vector<Rule>& r) {
    // Growth (owner, 2026-11-04): every Magus starts at 100, items and Empower Skills add to it (Build.cpp loadMagus).
    // Troublemaker's Mini and Big Tough Guy: the Growth counts; Physique and immunity deal no damage.
    r.push_back(Rule{re(R"(^all spirit magi \+?(\d+) initial growth, [+-]\d+% physique, and gain immunity to damage while reconjuring$)"),
                     magusMod("MagusGrowth", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^\+?\(?(?:[\d.]+–)?([\d.]+)\)? initial growth for spirit magi$)"), magusMod("MagusGrowth", ModType::Base, 0, std::nullopt)});
    // Iris's Growing Breeze (owner, 2026-11-04; SkillDps works out the share of uses with Nourishment).
    r.push_back(Rule{re(R"(^grant (\d+) additional stack of nourishment to all spirit magi when casting a trait skill$)"), magusMod("NourishmentGain", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^when a spirit magus casts a skill, \+?([\d.]+)% chance for it to lose 1 stack of nourishment$)"), magusMod("NourishmentLoss", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^for every stack of nourishment a spirit magus has, when it uses a skill, \+?([\d.]+)% chance for it to lose a stack of nourishment$)"),
                     magusMod("NourishmentLossPerStack", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^([\d.]+)% of your empower skill effect bonus is also applied to spirit magi's nourishment$)"), magusMod("NourishmentEmpowerShare", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^([\d.]+)% of the bonus applied to origin of spirit magus is also applied to spirit magi's nourishment$)"), magusMod("NourishmentOriginShare", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^after gaining a total of (10) stacks of nourishment, spirit magi enter full bloom for [\d.]+ ?s$)"), magusMod("FullBloom", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^\+?\(?(?:[\d.]+–)?([\d.]+)\)?% spirit magus ultimate cooldown recovery speed$)"), magusMod("UltimateCooldownRecovery", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^\+(\d+) to max spirit magi in map$)"), magusMod("MaxSpiritMagi", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^max summonable spirit magi of spirit magus skills \+(\d+)$)"), magusMod("MagusSummonable", ModType::Base, 0, std::nullopt)});
    r.push_back(Rule{re(R"(^the chance for spirit magi to use an enhanced skill is fixed at (0)%$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("EnhancedChanceZero", ModType::Base, 1.0);
                         mod.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                         out.push_back(mod);
                         return true;
                     }});
    r.push_back(Rule{re(R"(^spirit magi do not lose nourishment when casting non-ultimates but do not gain nourishment bonuses$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("NoNourishmentBonus", ModType::Base, 1.0);
                         mod.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                         out.push_back(mod);
                         return true;
                     }});
    r.push_back(Rule{re(R"(^for every 1% fire, cold, lightning resistance, or erosion resistance, or every (\d+) armor, \+1% chance for the corresponding spirit magi to use an enhanced skill, up to \+(\d+)%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         if (!magusMod("WorldWithinArmor", ModType::Base, 0, std::nullopt)(m, out, err)) return false;
                         Mod cap = out.back();
                         cap.stat = "WorldWithinCap";
                         cap.value = std::stod(m[2].str());
                         out.push_back(cap);
                         return true;
                     }});
    r.push_back(Rule{re(R"(^if you have recently moved more than \(?(?:[\d.]+–)?[\d.]+\)? ?m, spirit magi \+?\(?(?:[\d.]+–)?([\d.]+)\)? initial growth$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         if (!magusMod("MagusGrowth", ModType::Base, 0, std::nullopt)(m, out, err)) return false;
                         out.back().conditions.push_back({"moved recently"});
                         return true;
                     }});
    // "For every 20 Growth a Spirit Magus has, it deals +1% additional damage, up to +10% additional damage"; "For
    // every 100 Growth ..., it deals +18% additional damage and -3% additional Attack and Cast Speed".
    r.push_back(Rule{re(R"(^for every (\d+) growth a spirit magus has, it deals \+?\(?(?:[\d.]+–)?([\d.]+)\)?% additional damage)"
                        R"((?:, up to \+?([\d.]+)% additional damage| and ([+-]?[\d.]+)% additional attack and cast speed)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const TagMask tags = bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                         PerStat per{"spirit magus growth", std::stod(m[1].str())};
                         if (m[3].matched) per.limit = std::stod(m[3].str());
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         mod.requiredTags |= tags;
                         mod.per = per;
                         out.push_back(mod);
                         if (m[4].matched) {
                             Mod speed = make("Speed", ModType::Additional, std::stod(m[4].str()));
                             speed.requiredTags |= tags;
                             speed.per = PerStat{"spirit magus growth", std::stod(m[1].str())};
                             out.push_back(speed);
                         }
                         return true;
                     }});
    // Moto1_Test's minion lines (owner, 2026-11-04), read in SkillDps "Synthetic Troops". Each is the minions' (Minion
    // tag). Machine Army: "For each Minion on the field, all Minions +4.4% additional damage" (its troops; its
    // "Stacks up to 7" never binds at the map's 6).
    auto minionDamage = [](std::optional<std::string> var) {
        return [var](const std::smatch& m, std::vector<Mod>& out, std::string&) {
            Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
            mod.requiredTags |= bit(SkillTag::Minion);
            if (var) mod.per = PerStat{*var, 1.0};
            out.push_back(mod);
            return true;
        };
    };
    r.push_back(Rule{re(R"(^for each minion on the field, all minions \+?([\d.]+)% additional damage\.?$)"),
                     minionDamage("minions on the field")});
    // Reflection: "Minions +6% additional damage for each type of Aura they are affected by" (the auras affecting
    // them, owner 2026-11-04; ASSUMED: yours, Config "auras").
    r.push_back(Rule{re(R"(^minions \+?([\d.]+)% additional damage for each type of aura they are affected by$)"),
                     minionDamage("auras")});
    // Steel Vanguard: "Minions deal 8% additional damage to Life" (ASSUMED: the dummy has no Energy Shield).
    r.push_back(Rule{re(R"(^minions deal \+?([\d.]+)% additional damage to life$)"), minionDamage(std::nullopt)});
    // Summon Spider Tank: "+3% additional Spider Tank Damage for every Spider Tank summoned by this skill".
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional ([a-z ]+) damage for every \2 summoned by this skill$)"),
                     minionDamage("troops summoned")});
    // Machinist's Dirge changes the result of a successful Double Damage roll for Synthetic Troops.
    r.push_back(Rule{re(R"(^when synthetic troop minions deal double damage, they deal triple damage instead\.?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TroopDoubleDamageBecomesTriple", ModType::Flag, 1.0);
                         mod.requiredTags = bit(SkillTag::Minion) | bit(SkillTag::SyntheticTroop);
                         out.push_back(mod);
                         return true;
                     }});
    // Mechanical Throne, Winter Darer: "+20% Minion Attack and Cast Speed for 4 s when your Synthetic Troops deal
    // Double Damage": up for its share of the time (SkillDps).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% minion attack and cast speed for ([\d.]+) ?s when your synthetic troops?(?: minions)? deal double damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SpeedOnTroopDoubleDamage", ModType::Increased, std::stod(m[1].str()));
                         mod.castBuffSeconds = std::stod(m[2].str());
                         out.push_back(mod);
                         return true;
                     }});
    // Radiation Field: "+10% additional Attack and Cast Speed when you or your Minions are affected by an Aura".
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional attack and cast speed when you or your minions are affected by an aura$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"AttackSpeed", "CastSpeed"}) {
                             Mod mod = make(stat, ModType::Additional, std::stod(m[1].str()));
                             mod.conditions.push_back({"", false, "auras", 1.0});
                             out.push_back(mod);
                         }
                         return true;
                     }});
    r.push_back(Rule{re(std::string(R"(^synthetic troop minions summoned at a time )") + kNum + "$"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("TroopsSummonedAtATime", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(std::string("^") + kNum + R"( max command$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MaxCommand", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Blur sources (owner, 2026-11-03): a Terra Skill's cast with a Terra skill in the build; Reaping when the build
    // reaps, its chance kept (Buffs.cpp gains Blur at reaps a second x the chance, owner 2026-12-05).
    r.push_back(Rule{re(R"(^\+?[\d.]+% chance to gain blur when casting a terra skill$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("BlurSource", out, "has terra skill"); }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% chance to gain blur when reaping$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlurSourceReaping", ModType::Flag, std::min(1.0, std::stod(m[1].str()) / 100.0)));
                         return true;
                     }});
    // "When Focus Skills are equipped in the Passive Skill Slot: -70% additional Focus Skill Damage, +70% Focus Buff
    // Effect" (and the Active Skill Slot form): while a Focus skill sits in that kind of slot (Build.cpp).
    r.push_back(Rule{re(R"(^when focus skills are equipped in the (passive|active) skill slot: ([+-]?[\d.]+)% additional focus skill damage, ([+-]?[\d.]+)% focus buff effect$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const std::string slot = "focus skill in " + m[1].str() + " slot";
                         Mod damage = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         damage.requiredTags = bit(SkillTag::Focus);
                         Mod effect = make("FocusEffect", ModType::Increased, std::stod(m[3].str()));
                         for (Mod* mod : {&damage, &effect}) mod->conditions.push_back({slot});
                         out.push_back(std::move(damage));
                         out.push_back(std::move(effect));
                         return true;
                     }});
    // Focus skills, set 2 (owner, 2026-11-03). "+30 Focus Pts required to trigger the supported skill": what a strike
    // spends (SkillDps).
    r.push_back(Rule{re(R"(^([+-]?[\d.]+) focus pts required to trigger(?: the supported skill)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FocusPtsRequired", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // "+40% additional Thunder Focus Damage": that Focus skill's strikes (and its Precise form's).
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% additional (acuteness|corrosion|ice|thunder|flame) focus damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         std::string name = m[2].str();
                         name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                         for (const std::string& skill : {name + " Focus", "Precise: " + name + " Focus"}) {
                             Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                             mod.skillScope = skill;
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // Mortal's Reverie: Transcendence for 4 s per N Focus Pts one skill spends; its "while Transcendence is active"
    // lines and the extra trigger chance (SkillDps works out the uptime per Focus skill).
    r.push_back(Rule{re(R"(^for every ([\d.]+) focus pts of the same skill consumed, gain transcendence for ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TranscendencePer", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional focus speed and \+?[\d.]+% focus skill area while transcendence is active$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FocusSpeed", ModType::Additional, std::stod(m[1].str()));
                         mod.conditions.push_back({"transcendence"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage for focus skills while transcendence is active$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Focus);
                         mod.conditions.push_back({"transcendence"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^in transcendence, when a focus skill is triggered, there is a ([\d.]+)% chance to trigger it an additional time\. )"
                        R"(([\d.]+)% of the focus speed bonus is also applied to the additional trigger chance$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TranscendenceRetrigger", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "For every 100 Focus Pts gained by the supported skill recently, +3.3% additional damage. Stacks up to 20 times"
    // (its Pts of the last 4 s) and "For every 10 Focus Pts consumed by the supported skill, +4% additional damage"
    // (what one strike spends): vars SkillDps sets for the strike.
    r.push_back(Rule{re(R"(^for every ([\d.]+) focus pts gained(?: by the supported skill)? recently, \+ ?([\d.]+)% additional damage\.? stacks up to (\d+) times?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         mod.per = PerStat{.var = "focus pts gained recently", .per = std::stod(m[1].str()),
                                           .maxSteps = std::stod(m[3].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^for every ([\d.]+) focus pts consumed(?: by the supported skill)?, \+?([\d.]+)% additional damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         mod.per = PerStat{.var = "focus pts consumed", .per = std::stod(m[1].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Flame Focus: Flint: Melting Strike in place of the explosion, set off by other skills' hits (Build.cpp).
    r.push_back(Rule{re(R"(^(?:the supported skill )?no longer causes explosions, but will cast melting strike on enemies instead$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("MeltingStrike", out); }});
    r.push_back(Rule{re(R"(^when the supported skill's focus pts reach 100 ?, other skills consume 100 focus pts on hit and trigger the supported skill$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("FocusOnHit", out); }});
    // tlidb runs the two together with a literal backslash-n on the support's card.
    r.push_back(Rule{re(R"(^(?:the supported skill )?no longer causes explosions, but will cast melting strike on enemies instead\\n)"
                        R"(when the supported skill's focus pts reach 100 ?, other skills consume 100 focus pts on hit and trigger the supported skill$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         return flagMod("MeltingStrike", out) && flagMod("FocusOnHit", out);
                     }});
    // Lich's Stab In The Back: a Main Skill cast while Blur is active spends it for its bonus. How many casts get it
    // depends on how Blur comes back (owner, 2026-11-03; SkillDps).
    r.push_back(Rule{re(R"(^while blur is active, loses blur after casting a main skill, and \+?([\d.]+)% additional damage for that cast$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("StabInTheBack", ModType::Base, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Main);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "Weaken Nearby enemies when Blur is removed": Blur ends or is refreshed every cycle, so the dummy is Weakened
    // while the build has Blur (SkillDps).
    r.push_back(Rule{re(R"(^weaken nearby enemies when blur is removed$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("WeakenOnBlurEnd", out); }});
    // Folklore of Locking Fingers: lines for one ring slot (Build.cpp keeps them only in that slot).
    r.push_back(Rule{re(R"(^grants ([\d.]+) blur rating per second$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlurRatingPerSecond", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^grants blur ([\d.]+) ?s after losing blur$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlurRegainAfterLoss", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Fervor Rating gains are no Fervor source (owner, 2026-12-09; before then they were one, 2026-11-03): they add
    // Rating only once the build has Fervor, at max Fervor nothing more, and losing it while the skill is unused never
    // happens on the dummy.
    r.push_back(Rule{re(R"(^gains [\d.]+ (?:points? of )?fervor rating (?:on a critical strike|for non-critical strikes|on critical strikes?)$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("FervorRatingGain", out); }});
    r.push_back(Rule{re(R"(^this unit and nearby allies gain fervor for [\d.]+ ?s when this skill launches a steep strike$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("FervorSource", out); }});
    // "The supported skill +5% additional damage every 0.2 s when you have at least 50 Fervor Rating, stacking up to
    // 10 time(s)": full stacks while the rating holds.
    r.push_back(Rule{re(std::string("^(?:the supported skill )?") + kNum +
                        R"(% additional damage every [\d.]+ ?s when you have at least (\d+) fervor rating, stacking up to (\d+) times?(?:\(s\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()) * std::stod(m[3].str()));
                         mod.conditions.push_back({"", false, "fervor rating", std::stod(m[2].str())});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "While having 100 Fervor Rating, +8% additional damage for the supported skill every time it is used. Stacks
    // up to 6 time(s). The damage bonus is lost when Fervor Rating is lower than 50": full stacks at 100.
    r.push_back(Rule{re(std::string(R"(^while having (\d+) fervor rating, )") + kNum +
                        R"(% additional damage (?:for the supported skill )?every time it is used\. stacks up to (\d+) times?(?:\(s\))?\..*$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[2].str()) * std::stod(m[3].str()));
                         mod.conditions.push_back({"", false, "fervor rating", std::stod(m[1].str())});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Focused Shot (owner, 2026-12-07): "For every 10 Fervor Rating, the skill's damage is additionall increased based on
    // the distance between the character and the enemy, up to +4% additional damage to a distant enemy": the full bonus
    // at 4 m or more, evenly less down to 0 at 0 m, by Config "metres from the dummy" (CalcContext::fervorDistance).
    r.push_back(Rule{re(R"(^for every (\d+) fervor rating, the skill's damage is additionall?y? increased based on the distance )"
                        R"(between the character and the enemy, up to \+?([\d.]+)% additional damage to a distant enemy(?:\. this skill is affected by fervor effect)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FervorDistanceDamage", ModType::Additional, std::stod(m[2].str()));
                         mod.per = PerStat{"fervor rating", std::stod(m[1].str())};
                         mod.effectStat = "FervorEffect";
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "Projectile Damage increases with the distance traveled, dealing up to +48% damage to Distant enemies", "..., increasing
    // the Critical Strike Rating by up to +100% against distant enemies": evenly from 0 at 0 m to full where an enemy is
    // Distant, by Config "metres from the dummy" (owner, 2026-12-26: growing lines scale evenly unless a test shows
    // otherwise). ASSUMED: the projectile starts at the player, for a Sentry's too.
    r.push_back(Rule{re(R"(^projectile damage increases with the distance traveled, (?:dealing|increasing the (critical strike rating) by) up to \+?([\d.]+)% )"
                        R"((?:(additional )?damage to|against) distant enemies$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make(m[1].matched ? "CritRating" : "Damage", m[3].matched ? ModType::Additional : ModType::Increased,
                                        std::stod(m[2].str()));
                         mod.requiredTags = bit(SkillTag::Projectile);
                         mod.per = PerStat{.var = "metres from the dummy", .per = constants::kDistantMetres, .maxSteps = 1.0, .exact = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Well Matched's "Deals up to +40% additional Attack Damage to enemies in proximity, and this damage reduces as the distance from
    // the enemy grows", and the projectiles' line: whole within 1 m, evenly down to none at 4 m (owner, 2026-12-26; setReach).
    r.push_back(Rule{re(R"(^(?:deals|(projectiles) deal) up to \+?([\d.]+)% additional (?:(attack|spell) )?damage to enemies in proximity, and this damage )"
                        R"(reduces (?:as the distance from the enemy grows|with the distance traveled by the projectiles)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         if (m[1].matched) mod.requiredTags |= bit(SkillTag::Projectile);
                         if (m[3].matched) mod.requiredTags |= bit(m[3].str() == "attack" ? SkillTag::Attack : SkillTag::Spell);
                         mod.per = PerStat{.var = kCloseness, .exact = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Shadowdancer: "+2% additional damage of a skill for every 7 points of Fervor Rating when the skill is triggered".
    r.push_back(Rule{re(std::string("^") + kNum +
                        R"(% additional damage of a skill for every (\d+) points? of fervor rating when the skill is triggered$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{"fervor rating", std::stod(m[2].str())};
                         mod.conditions.push_back({"skill triggered"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Focused Slash: Fervor: "The supported skill's Steep Strike consumes 5 Fervor Rating to make the skill deal +65%
    // additional damage". ASSUMED: the rating stays at its max (the Fervor source refills it).
    r.push_back(Rule{re(std::string(R"(^the supported skill's steep strike consumes [\d.]+ fervor rating to make the skill deal )") +
                        kNum + R"(% additional damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SteepStrikeDamage", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    // A follower's "+20% Fervor Effect for nearby allies for 4s when casting the supported skill": you are its ally.
    // ASSUMED: always up (the follower keeps casting).
    r.push_back(Rule{re(std::string("^") + kNum + R"(% fervor effect for nearby allies for [\d.]+ ?s when casting the supported skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FervorEffect", ModType::Increased, std::stod(m[1].str())));
                         return true;
                     }});
    // Scorch in place of Ignite (owner, 2026-11-03): it counts as Ignite for everything and also lowers the enemy's
    // resistances by 20% (SkillDps).
    r.push_back(Rule{re(R"(^(?:inflicts scorch instead of ignite|the ignite inflicted is replaced with scorch)$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("ScorchIgnite", out); }});
    r.push_back(Rule{re(R"(^the inflicted ignite is replaced with scorch while having at least (\d+) stacks?(?:\(s\))? of tenacity blessing.*$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ScorchIgnite", ModType::Flag, 1.0);
                         mod.conditions.push_back({"", false, "tenacity blessing", std::stod(m[1].str())});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Death's Touch, Demons' Touch: the weapon's own lines do not scale it (LoadContext::fixedWeaponStats).
    r.push_back(Rule{re(R"(^the critical strike rating is fixed at (\d+) for the weapon$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("WeaponFixedCritRating", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^weapon attack speed is fixed at ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("WeaponFixedAttackSpeed", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // "Projectile Quantity is fixed at 1": that many; Projectile Quantity bonuses add none (owner, 2026-11-03).
    r.push_back(Rule{re(R"(^(?:the )?projectile quantity (?:of the supported skill )?is fixed at (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BaseProjectilesFixed", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Restrictions (owner, 2026-11-03): each removes what it names.
    r.push_back(Rule{re(R"(^unable to inflict ignite, numbed, wilt,? and trauma$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         for (const char* f : {"CannotInflictIgnite", "CannotInflictNumbed", "CannotInflictWilt", "CannotInflictTrauma"})
                             flagMod(f, out);
                         return true;
                     }});
    r.push_back(Rule{re(std::string(R"(^the base main stat no longer additionally increases damage\. )") + kNum +
                        R"(% additional (strength|dexterity|intelligence) and (strength|dexterity|intelligence)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         flagMod("NoMainStatDamage", out);
                         for (int i : {2, 3}) out.push_back(make(capitalised(m[i].str()), ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    // Dragon Breath Armor: "You cannot deal Fire Damage unless you are Ignited"; its "You always receive Ignite Damage
    // when there are enemies nearby" Ignites you on the dummy (Build.cpp sets "you are ignited").
    r.push_back(Rule{re(R"(^you cannot deal fire damage unless you are ignited$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, -100.0);
                         mod.damageTypes = bit(DamageType::Fire);
                         mod.conditions.push_back({"you are ignited", true});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^you always receive \+?[\d.]+ ignite damage when there are enemies nearby$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("SelfIgnited", out); }});
}

// Support and revival lines on one skill's own workings: Spectral Slash: Legion, Ring of Blades: Blade Formation, Youga's
// Twisted Spacetime reap.
TOB_NOINLINE void addSkillMechanicRules(std::vector<Rule>& r) {
    // Ring of Blades: Blade Formation (owner, 2026-12-06): every blade is out at once, 5 + 1 per +1 Projectile Quantity
    // up to +7 (Channelling.cpp channelledSpell).
    r.push_back(Rule{re(R"(^when casting the supported skill, creates all projectiles at once$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BladesAtOnce", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?(\d+) max projectiles (?:for the supported skill )?for every \+?1 projectile quantity, up to \+?(\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MaxBladesPerQuantity", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("MaxBladesFromQuantity", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
    // Youga's revival affix "To Myself in Another Spacetime" (owner, 2026-12-06): a 1 s reap every 2 s while Twisted
    // Spacetime is up, the interval fixed (Reaping Recovery Speed does not shorten it: "=" in the group, Ailments.cpp).
    r.push_back(Rule{re(R"(^when dealing damage to enemies in twisted spacetime, reaps ([\d.]+) ?s of damage over time\. this effect has an? ([\d.]+) ?s interval for the same target$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ReapSource", ModType::Base, std::stod(m[1].str()));
                         mod.group = "dot|=" + m[2].str();
                         mod.conditions.push_back({"twisted spacetime lasts"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Spectral Slash: Legion: "The supported skill's Combo Finisher generates 1 additional Clone for each enemy within
    // 15 m, up to 5" (owner, 2026-12-06: the dummy counts as 5 enemies, Config "enemy count"; each such Clone hits for
    // the 30% the Clones from Combo Points do; Attacks.cpp).
    r.push_back(Rule{re(R"(^the supported skill's combo finisher generates (\d+) additional clones? for each enemy within [\d.]+ ?m, up to (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ClonesPerEnemy", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("ClonesPerEnemyMax", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
    // Focused Slash: Tranquility (owner, 2026-12-07): "While standing still, Fervor's bonus to the supported skill
    // additionally +14.8% every 0.1s, up to 10 time(s). When moving, loses this bonus": an additional Fervor bonus per
    // stack, as Long Shot's (not its basic effect); its stacks and Cold Start ramp in Buffs.cpp (tranquility).
    r.push_back(Rule{re(R"(^(?:while standing still, )?fervor's bonus (?:to the supported skill )?additionally \+?([\d.]+)% every ([\d.]+) ?s, up to (\d+) times?(?:\(s\))?\. when moving, loses this bonus\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FervorExtraEffect", ModType::Additional, std::stod(m[1].str()));
                         PerStat per;
                         per.var = "tranquility stacks";
                         per.maxStacks = per.maxSteps = std::stod(m[3].str());
                         mod.per = per;
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Lion's Roars (owner, 2026-12-07): "Gains 1 stack of buff for 5 s when casting the supported skill. Stacks up to 5
    // times" and "+4% Warcry Effect to the supported skill per buff stack": the stacks are counted from the Warcry's casts
    // (LoadContext::empowerUptime).
    r.push_back(Rule{re(R"(^gains 1 stack of buff for ([\d.]+) ?s when casting the supported skill(?:\. stacks up to (\d+) times?)?\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CastBuffSeconds", ModType::Base, std::stod(m[1].str())));
                         if (m[2].matched) out.push_back(make("CastBuffMaxStacks", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% warcry effect (?:to the supported skill )?per buff stack$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("WarcryEffectPerCastBuff", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
}

} // namespace

// Summon Erosion Magus' canvas supports (owner, 2026-12-07; CalcContext::magusTriggers): while the Magus' Empower Skill lasts,
// Frequent Quake triggers a Base or Enhanced Skill on the dummy every N s, Malignant makes it the Ultimate (+1 s to the
// interval), Malady divides the interval by the triggered skill's cast speed gain. Read by the skill they name.
TOB_NOINLINE void addMagusTriggerRules(std::vector<Rule>& r) {
    constexpr const char* kWhile = R"((?:while the empower skill of minions summoned by the supported skill lasts, )?)";
    auto value = [&r](const std::string& pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [stat](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(stat, ModType::Base, std::stod(m[1].str())));
                             return true;
                         }});
    };
    auto flag = [&r](const std::string& pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [stat](const std::smatch&, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(stat, ModType::Flag, 1.0));
                             return true;
                         }});
    };
    value(R"(^([+-]?[\d.]+)% additional duration for the empower skill of minions summoned by the supported skill$)", "MagusEmpowerDuration");
    value(std::string("^") + kWhile +
              R"(triggers a base or enhanced skill on the enemy with the highest rarity within [\d.]+ ?m every ([\d.]+) ?s\. this is determined by the enhanced skill chance$)",
          "MagusTriggerInterval");
    flag(std::string("^") + kWhile + R"(triggers the ultimate instead of a base or enhanced skill$)", "MagusTriggersUltimate");
    value(std::string("^") + kWhile + R"(\+([\d.]+) ?s to the triggered skill's interval$)", "MagusTriggerIntervalAdd");
    flag(std::string("^") + kWhile + R"(the interval of automatically triggered skills is affected by their cast speed$)", "MagusTriggerCastSpeed");
    // Wicked (owner, 2026-12-07): its Magus uses only its Base Skill; the skill summons exactly N; +N to the map's cap while
    // its Magus is out (always, on the dummy); its Origin lines for every Magus (ModParserPreprocess routes them).
    r.push_back(Rule{re(R"(^minions summoned by the supported skill can only use base skills$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("EnhancedChanceZero", ModType::Base, 1.0);
                         mod.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    value(R"(^the number of max summonable minions(?: of the supported skill)? is fixed at (\d+)$)", "MaxSummonableFixed");
    value(R"(^\+(\d+) to max spirit magi in map when a minion summoned by the supported skill exists$)", "MaxSpiritMagiWhileOut");
    r.push_back(Rule{re(R"(^converts (\d+)% of physical and elemental damage to erosion damage for all spirit magi$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* from : {"physical", "fire", "cold", "lightning"}) {
                             Mod mod = make("ConvertDamage", ModType::Base, std::stod(m[1].str()));
                             mod.group = std::string(from) + ">erosion";
                             mod.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional erosion damage for all spirit magi for each minion you have$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                         mod.damageTypes = bit(DamageType::Erosion);
                         mod.per = PerStat{.var = "minions you have", .per = 1.0};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Bombard: Guided (owner's clip, 2026-12-07 19:18: 5 numbers a cast, one more shell, all on one crit roll).
    value(R"(^(?:the supported skill )?can attack (\d+) additional times? with its tracking radius increased to [\d.]+ ?m and tracking angle to 360\S*$)",
          "ExtraShells");
    // Malady: "-20% additional Cast Speed for the Enhanced Skill of Minions summoned by the supported skill".
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% additional cast speed for the enhanced skill of minions summoned by the supported skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("CastSpeed", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus) | bit(SkillTag::EnhancedSkill);
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// Parabolic Splits (tlidb's Parabolic manual; owner's Bombard clips, 2026-12-07): a projectile with Splits fires that many
// identical projectiles on landing, which do not split again (CalcContext::projectileCount).
TOB_NOINLINE void addSplitRules(std::vector<Rule>& r) {
    auto value = [&r](const std::string& pattern, const char* stat, double sign = 1.0) {
        r.push_back(Rule{re(pattern), [stat, sign](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(stat, ModType::Base, sign * std::stod(m[1].str())));
                             return true;
                         }});
    };
    value(R"(^\+?(\d+) (?:to )?(?:parabolic projectile )?splits? quantity$)", "SplitQuantity");
    value(R"(^\+?(\d+) split quantity for the supported skill$)", "SplitQuantity");
    // Grenade: "The max Split Quantity of the supported skill is 3"; Thunderbolt Overload: "This skill's Max Split Quantity is 3".
    value(R"(^(?:the|this skill's) max split quantity(?: of the supported skill)? is (\d+)$)", "SplitQuantityMax");
    // Thunderbolt Overload: "When this skill's Split Quantity exceed 3 , +30% additional damage for each additional Split
    // (this effect does not include Split Quantity provided by the Support Skill)" (CalcContext::splitCount).
    r.push_back(Rule{re(R"(^when this skill's split quantity exceeds? (\d+) ?, ?\+?([\d.]+)% additional damage for each additional split(?: \(this effect does not include split quantity provided by the support skill\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SplitExcessDamage", ModType::Base, std::stod(m[2].str()));
                         mod.group = m[1].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Projectile Split: "+50% chance to +2 Split Quantity for that cast": the cast's own Splits, so a skill's
    // max Split Quantity caps each cast before the average (CalcContext::splitCount).
    r.push_back(Rule{re(R"(^when casting the supported skill, \+?([\d.]+)% chance to \+(\d+) split quantity for that cast$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SplitQuantityChance", ModType::Base, std::min(100.0, std::stod(m[1].str())));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^(?:the )?projectiles(?: from the supported skill)? cannot split$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CannotSplit", ModType::Flag, 1.0));
                         return true;
                     }});
    // Bombard: "The skill's Projectiles' effect after splitting -50% additional damage": each piece's damage.
    value(R"(^the skill's projectiles' effect after splitting ([+-]?[\d.]+)% additional damage$)", "SplitPieceDamage");
    // Fission: "Enhances the next supported skill, doubling its Split Quantity. Cooldown: 1.5 s".
    value(R"(^enhances the next supported skill, doubling its split quantity\. cooldown: ([\d.]+) ?s$)", "SplitDoublingInterval");
    // Smokescreen: its landing area Blinds and debuffs the enemies in it (the area's 0.6 s is inert: Bombard lands
    // shells far more often, so the enemy is always in one; ASSUMED).
    r.push_back(Rule{re(R"(^blinds all enemies within the area and inflicts a debuff on them$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("InflictBlind", ModType::Flag, 1.0));
                         out.push_back(make("InflictDebuff", ModType::Flag, 1.0));
                         return true;
                     }});
}

// Quick canvas supports (owner, 2026-12-08): one line each.
TOB_NOINLINE void addQuickSupportRules(std::vector<Rule>& r) {
    auto flag = [&r](const std::string& pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [stat](const std::smatch&, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(stat, ModType::Flag, 1.0));
                             return true;
                         }});
    };
    // Shadow Shot: Eradicate: "The supported skill inflicts a debuff on hit for 4 s" and "+10% additional Erosion Hit Damage
    // taken while the debuff is active": up for its seconds out of each of the skill's cooldowns (EnemyDebuffs.cpp).
    r.push_back(Rule{re(R"(^(?:the supported skill )?inflicts a debuff on hit for ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("InflictDebuff", ModType::Flag, 1.0));
                         out.push_back(make("DebuffSeconds", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional (physical|fire|cold|lightning|erosion) hit damage taken while the debuff is active$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         static const std::map<std::string, DamageType> kTypes = {
                             {"physical", DamageType::Physical}, {"fire", DamageType::Fire}, {"cold", DamageType::Cold},
                             {"lightning", DamageType::Lightning}, {"erosion", DamageType::Erosion}};
                         Mod mod = make("DebuffHitDamageTaken", ModType::Base, std::stod(m[1].str()));
                         mod.damageTypes = bit(kTypes.at(m[2].str()));
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Ghost Blade Einherjar: Eruption: a chance for a Sentry's cast to deal its chain's max Multistrike Count (Attacks.cpp).
    r.push_back(Rule{re(R"(^when a sentry deployed(?: by the supported skill)? casts a skill, \+?([\d.]+)% chance for that cast's multistrike count to reach the max$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SentryMaxCountChance", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Icy Blade: Quick Freeze: the Steep Strike's explosions, while the dummy is Frozen.
    r.push_back(Rule{re(R"(^when the supported skill's steep strike hits a frozen enemy, explosions generated deal \+?([\d.]+)% additional hit damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SteepExplosionDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.conditions.push_back({"frozen"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Thunder Focus: Overflow: each Thunderstrike hits the dummy twice, both in full.
    flag(R"(^after a thunderstrike generated by the supported skill hits the enemy, it hits the enemy again after [\d.]+ ?s$)",
         "ThunderstrikeHitsAgain");
    // Nether Grasp: Extermination: the fan shape changes nothing on one dummy; the dummy is in the central area unless the
    // Config says it is not at the center.
    r.push_back(Rule{re(R"(^(?:the supported skill )?creates a fan-shaped nether grasp\. ?\+ ?([\d.]+)% additional damage taken by enemies inside the nether terra's central area$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("DamageTaken", ModType::Additional, std::stod(m[1].str()));
                         mod.conditions.push_back({"enemy not at the center", true});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Rain of Arrows: Payback: each projectile hits again on its way back up.
    flag(R"(^(?:the supported skill's )?projectiles will return to the sky after landing$)", "ProjectilesReturnToSky");
    // Ice Shot: Batter: the explosion hits the lance's target too (without it, only the lance hits).
    flag(R"(^(?:the supported skill's )?explosions can hit enemies hit by projectiles$)", "ExplosionsHitProjectileTargets");
}

// Second batch of quick canvas supports (owner, 2026-12-08).
TOB_NOINLINE void addQuickSupportRules2(std::vector<Rule>& r) {
    // Precise: Selfless: you take the aura at 10%; allies and Minions take it in full (ModDB::effectScale, Troops.cpp).
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% additional aura effect received from the supported skill\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AuraEffectReceived", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    // Focused Shot: Snipe: Focused Shot is itself an Aiming skill; the distance scales it as Fervor's distance bonus does
    // (CalcContext::fervorDistance).
    r.push_back(Rule{re(R"(^(?:while an aiming skill is active, )?increases the critical strike rating(?: of the supported skill)? based on the distance between the character and the enemy, up to \+?([\d.]+)% critical strike rating(?: against distant enemies)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DistanceCritRating", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Thunder Slash: Flurry: every attack of a chain deals the max count's damage, the count capped at 3 (Attacks.cpp).
    r.push_back(Rule{re(R"(^multistrikes(?: of the supported skill)? are always deemed to have the max multistrike count, but the max multistrike count(?: for the supported skill)? is (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MultistrikeAlwaysMax", ModType::Flag, 1.0));
                         out.push_back(make("MultistrikeMaxCount", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Acuteness Focus: Dull Pain (owner, 2026-12-08, in game): Acute Smash is Acute Strike's damage at the line's
    // additional Hit Damage, in a bigger area; "up to 1 enemy" changes nothing on one dummy.
    r.push_back(Rule{re(R"(^(?:the supported skill )?no longer casts acute strike\. instead it casts acute smash on up to \d+ enem(?:y|ies)\. \+?([\d.]+)% additional hit damage dealt by smash\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("HitDamage", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    // Savage Charge: Infuriate: a share of the increased Attack Speed also restores Demolisher Charge faster (Sentries.cpp).
    r.push_back(Rule{re(R"(^([\d.]+)% of the bonus(?: to the supported skill)?'s attack speed is also applied to demolisher charge restoration speed$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AttackSpeedToDemolisher", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Fallen Star: Starfall (owner, 2026-12-08): a Charge for every Comet hit; at N a giant Comet that hits twice at the
    // line's additional Hit Damage (CalcContext::starfall).
    r.push_back(Rule{re(R"(^gains 1 stack of charge when the supported skill hits\. at (\d+) charge stacks?(?:\(s\))?, the supported skill casts an additional wave of starfall$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("StarfallCharges", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional hit damage(?: for this skill)? when casting starfall$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("StarfallDamage", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Voltaic Ripple: Turmoil: its damage over time rolls 30%-300% instead of 50%-150% (Ailments.cpp).
    r.push_back(Rule{re(R"(^damage over time dealt by the supported skill changes randomly between ([\d.]+)% and ([\d.]+)% instead$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DotRollMin", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("DotRollMax", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
    // Storm Field: Conduction: more Currents targets counted, each worth the line's bonus instead of 3% (stormCurrents,
    // Terra.cpp).
    r.push_back(Rule{re(R"(^\+(\d+) to the max targets hit by(?: the supported skill's)? electric current$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CurrentsMaxTargets", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^changes(?: the supported skill's)? currents to \+?([\d.]+)% additional hit damage(?: for each enemy hit)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CurrentsTargetBoost", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Frost Terra: Winter's Bite: the Terra's debuff, raised for each Terra Charge consumed, in place of the skill's own
    // per-Charge damage (winterBite, Terra.cpp).
    r.push_back(Rule{re(R"(^the terra spawned by the supported skill inflicts a debuff on enemies on it, making them take \+?([\d.]+)% additional cold damage\. when casting this skill, each stack of terra charge makes the debuff effect additionally \+?([\d.]+)% ?, stacking up to (\d+) stacks?, but no longer additionally increases this skill's damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod taken = make("WinterBiteTaken", ModType::Base, std::stod(m[1].str()));
                         taken.group = m[2].str() + "|" + m[3].str();
                         out.push_back(std::move(taken));
                         return true;
                     }});
    // Serpent Beam: Twin Blaze: the Fire Snake recasts the Combo Finisher once (spellCombo, SkillDps.cpp; a repeat, as Soaring's).
    r.push_back(Rule{re(R"(^when casting the combo finisher(?: of the supported skill)?, creates a fire snake at your side that recasts the finisher once$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ComboFinisherRepeat", ModType::Base, 1.0));
                         return true;
                     }});
    // Serpent Beam: Barrage: an extra Finisher beam at the line's chance per extra Beam, past 100% more than one.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% chance(?: for (?:the )?combo finisher(?: of the supported skill)?)? to fire an additional beam per \+1 beams?(?:\(s\))?(?: \(guaranteed to fire multiple beams when above 100%\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FinisherExtraBeams", ModType::Base, std::stod(m[1].str()));
                         mod.per = PerStat{"additional beams", 1.0};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Chain Lightning: Web of Lightning and Merge: only together do the extra chains hit the one dummy (Projectiles.cpp).
    r.push_back(Rule{re(R"(^for every 1 jump, the supported skill releases 1 additional chain lightning \(does not target the same enemy\)\. each chain lightning can only jump 1 times?(?:\(s\))?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ChainPerJump", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^multiple chain lightnings released by the supported skill can target the same enemy, but will prioritize different enemies\. the shotgun effect falloff coefficient(?: of the supported skill)? is ([\d.]+)%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ChainsMerge", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Activation Medium: Burst Activation: "-40% Movement Speed for 2 s when the supported skill activates Spell Burst"
    // (owner, 2026-12-08): always on, added with the other Movement Speed lines, while the build has Spell Burst.
    r.push_back(Rule{re(R"(^(-?[\d.]+)% movement speed for [\d.]+ ?s when the supported skill activates spell burst$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("MovementSpeed", ModType::Increased, std::stod(m[1].str()));
                         Condition c;
                         c.var = "max spell burst";
                         c.atLeast = 1.0;
                         mod.conditions.push_back(c);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Whirlwind Blade: Unsheath: "+40% additional Hit Damage when the supported skill's Projectiles are flying in the air":
    // the blade's first hit only, before it stops on the dummy (owner, 2026-12-08; bladeStay in Projectiles.cpp).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional hit damage when (?:the supported skill's |this skill's )?projectiles are flying in the air$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FlyingHitDamage", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Whirlwind Blade: Swift Slash: "0.05 s Damage Interval for the supported skill's Projectiles" adds to the card's
    // 0.25 s, and "Bonuses and additional bonuses to Cast Speed are also applied to the Damage Interval" (owner, 2026-12-08).
    r.push_back(Rule{re(R"(^\+?([\d.]+) ?s damage interval(?:'s| for (?:the supported skill's|this skill's)) projectiles$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BladeIntervalAdd", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^bonuses and additional bonuses to cast speed are also applied to the damage interval(?:'s| of (?:the supported skill's|this skill's)) projectiles$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BladeIntervalCastSpeed", ModType::Flag, 1.0));
                         return true;
                     }});
    // Whirlwind Blade: Sharpen: "+3.5% additional Hit Damage for every 0.2 s duration of the Projectiles, stacking up to 25
    // times": each hit by the blade's age, its flight counted (owner, 2026-12-08). Step and cap in the group.
    r.push_back(Rule{re(R"(^blade age hit damage ([\d.]+)% per ([\d.]+) ?s, at most (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BladeAgeDamage", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str() + "/" + m[3].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Icebound Beam: Frostbitten: +X% additional damage a stack, at its max unless Config "icebound beam debuff stacks".
    r.push_back(Rule{re(R"(^icebound beam debuff damage ([\d.]+)% at most (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         PerStat per{"icebound beam debuff stacks", 1.0};
                         per.maxStacks = std::stod(m[2].str());
                         per.maxSteps = std::stod(m[2].str());
                         mod.per = per;
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Shackles of Malice (owner, 2026-12-09): on a Cursed target the explosion hits instead of the chain, for the same base,
    // more for each Curse on the dummy; Spite: for each Curse on you too (Config "curses affecting you", 0 by default).
    r.push_back(Rule{re(R"(^malice explosion ([\d.]+)% per curse on (the enemy|you)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("HitDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = m[2].str() == "you" ? "curses affecting you" : "curses on enemy", .multiplies = true};
                         mod.conditions.push_back({"cursed"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // The explosion takes the Curses off the dummy, so one counts only on casts it has come back for (curseUptime,
    // SkillDps.cpp); Vendetta keeps them. Vendetta's Shotgun Effect needs several targets (owner).
    r.push_back(Rule{re(R"(^malice explosion (removes|keeps) curses$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[1].str() == "keeps" ? "HitKeepsCurses" : "HitRemovesCurses", ModType::Flag, 1.0));
                         return true;
                     }});
    // Sparkle: Strobe and Static Electricity (CalcContext::sparkleHits).
    r.push_back(Rule{re(R"(^-([\d.]+) ?s damage interval(?: for the supported skill)?'s projectiles$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SparkleIntervalCut", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^([+-][\d.]+)% projectile flight duration(?: for the supported skill)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SparkleFlightDuration", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^when a projectile(?: of the supported skill)? vanishes, \+?([\d.]+)% chance to generate a stationary projectile where the projectile vanished(?:\. the new projectile will not trigger this effect again)?\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SparkleStillChance", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Path of Flames: Raging Boil: +X% additional damage a stack, at its max unless Config "raging boil stacks".
    r.push_back(Rule{re(R"(^raging boil damage ([\d.]+)% at most (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         PerStat per{"raging boil stacks", 1.0};
                         per.maxStacks = std::stod(m[2].str());
                         per.maxSteps = std::stod(m[2].str());
                         mod.per = per;
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Lightning Storm: Surging Thunder: +X% additional damage per S s of a storm's age, at most N steps
    // (CalcContext::stormStrikes).
    r.push_back(Rule{re(R"(^storm age damage ([\d.]+)% per ([\d.]+) s, at most (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("StormAgeDamage", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str() + "/" + m[3].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Voltaic Ripple: Afterwave: a second ring at N+ Terra Charges (CalcContext::secondRing, Ailments.cpp).
    r.push_back(Rule{re(R"(^voltaic ripple second ring at (\d+) terra charges$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SecondRingAtCharges", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Blazing Bullet: Fiery Blast: +X% additional Hit Damage for the Blazing Explosion a debuff stack, at its max (8)
    // unless Config "fiery blast debuff stacks".
    r.push_back(Rule{re(R"(^blazing explosion debuff hit damage ([\d.]+)%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlazingExplosionDamage", ModType::Additional, std::stod(m[1].str()));
                         PerStat per{"fiery blast debuff stacks", 1.0};
                         per.maxStacks = 8.0;
                         per.maxSteps = 8.0;
                         mod.per = per;
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Icebound Beam: Ring Blade (owner, 2026-12-08): a Beam hit on a Frozen enemy fires the Icy Blade volley again, at
    // most once per cooldown; the volley is the at-max one (first blade in full, the rest at the falloff).
    r.push_back(Rule{re(R"(^icebound beam frozen volley cooldown ([\d.]+) s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FrozenVolleyCooldown", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Icebound Beam: Chilling Spike: N more large Icy Blades a trip at X% of the Icy Blade's base damage. ASSUMED: after the first
    // Icy Blade they take the Shotgun falloff, as the normal blades do (owner, 2026-12-08: the first hits in full).
    r.push_back(Rule{re(R"(^at max channeled stacks, generates (\d+) additional large icy blade projectiles that always penetrate and deal ([\d.]+)% of base icy blade projectile damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AtMaxExtraBlades", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("AtMaxExtraBladeDamage", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
    // Crescent Slash: Flash: "The Combo Finisher deals damage 1 additional time for every +40% Attack Speed. Stacks up to 4
    // times" (owner, 2026-12-08): the increased Attack Speed lines only, in whole 40%s; a repeat, as Soaring's.
    r.push_back(Rule{re(R"(^combo finisher repeats ([\d.]+) per ([\d.]+)% attack speed, at most (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ComboFinisherRepeat", ModType::Base, std::stod(m[1].str()));
                         PerStat per{"attack speed", std::stod(m[2].str())};
                         per.maxSteps = std::stod(m[3].str());
                         mod.per = per;
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Tidewell: Undertow: "+1 erupted Torrent for every 2 stacks of Terra Charge consumed, up to +2" (owner, 2026-12-08:
    // they hit as the card's Torrents do, with its Shotgun Effect); projectileCount in Projectiles.cpp.
    r.push_back(Rule{re(R"(^erupted torrents ([\d.]+) per ([\d.]+) terra charges consumed, at most ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("EruptionHitsAdd", ModType::Base, std::stod(m[1].str()));
                         PerStat per{"terra charges consumed", std::stod(m[2].str())};
                         per.maxSteps = std::stod(m[3].str()) / std::stod(m[1].str());
                         mod.per = per;
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Fire Burst: Heart of Flame: "+16% additional Hit Damage to enemies at the center for every 1 stack of Spell Burst
    // Charge consumed. Stacks up to 4 times", on skills cast by Spell Burst; the dummy is at the center (owner, 2026-12-08).
    r.push_back(Rule{re(R"(^spell burst center hit damage ([\d.]+)% per charge consumed, at most (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("HitDamage", ModType::Additional, std::stod(m[1].str()));
                         PerStat per{"max spell burst", 1.0};
                         per.maxSteps = std::stod(m[2].str());
                         mod.per = per;
                         mod.conditions.push_back({"cast by spell burst"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Fire Burst: Prairie Fire: "+30% additional Hit Damage for skills cast by Spell Burst each time Spell Burst is
    // activated by the supported skill. Stacks up to 4 times": a stack for each cast of the burst before it, as a
    // Multistrike chain (owner, 2026-12-08: 0, 1, 2, 3, 4, 4, ...); burstCasts in SpellBurst.cpp. The cap is the group.
    r.push_back(Rule{re(R"(^spell burst chain hit damage ([\d.]+)% per cast, at most (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BurstChainDamage", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Inexhaustible Barrage: Landslide: each wave's chance of one more, which does not repeat (barrageWaveBonus).
    r.push_back(Rule{re(R"(^there is a ([\d.]+)% chance to replenish 1 barrage wave after each barrage wave(?: of the supported skill)?(?: while using a cannon)?(?:\n|\s)?(?:the replenished barrage wave will not trigger this effect)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BarrageReplenishChance", ModType::Base, std::stod(m[1].str()));
                         mod.conditions.push_back({"wielding a cannon"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Inexhaustible Barrage: Bombard: "+10% damage increase per wave for the supported skill when using a cannon".
    r.push_back(Rule{re(R"(^\+?([\d.]+)% damage increase per wave(?: for the supported skill)? (?:when using|while wielding) a cannon$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BarrageWaveDamage", ModType::Increased, std::stod(m[1].str()));
                         mod.conditions.push_back({"wielding a cannon"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Inexhaustible Barrage: Bombard (owner, 2026-12-08): with a gun each later wave fires 1 more projectile, growing like
    // the damage increase per wave (barrageWaveBonus, Channelling.cpp).
    r.push_back(Rule{re(R"(^for every barrage wave, \+?(\d+) projectile quantity(?: for the supported skill)? (?:when using|while wielding) a gun$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ProjectilesPerBarrageWave", ModType::Base, std::stod(m[1].str()));
                         mod.conditions.push_back({"wielding a gun"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Wilting Beam: Rapid Completion: its max-stack Reaping recovers faster for each extra Beam (the base one not counted).
    r.push_back(Rule{re(R"(^for every \+1 beam(?: the supported skill has)?, \+?([\d.]+)% additional reaping recovery speed for reaping that is triggered when this skill reaches max channeled stacks$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ReapingRecoverySpeed", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{"additional beams", 1.0};
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// Marked Rain of Arrows' supports (owner, 2026-12-07; CalcContext::markTrigger, attackParts).
TOB_NOINLINE void addMarkedRainRules(std::vector<Rule>& r) {
    auto flag = [&r](const std::string& pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [stat](const std::smatch&, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(stat, ModType::Flag, 1.0));
                             return true;
                         }});
    };
    auto value = [&r](const std::string& pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [stat](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(stat, ModType::Base, std::stod(m[1].str())));
                             return true;
                         }});
    };
    // Hyper Blast: "While a Fixate Skill is active, Critical Strikes landed by the supported skill will trigger the Marks
    // after 1 s" (its Fixate part is read from Fixate's uptime) and "Upon triggering Marks, deals True Damage equal to 60%
    // of the supported skill's Hit Damage dealt within 1 s to the enemy".
    flag(R"(^(?:while a fixate skill is active, )?critical strikes landed by the supported skill will trigger the marks after 1 ?s$)",
         "MarkTriggerOnCrit");
    value(R"(^upon triggering marks, deals true damage equal to ([\d.]+)%(?: of the supported skill)?'s hit damage dealt within 1 ?s to the enemy$)",
          "MarkTriggerTrueDamage");
    // Rainfall: "The supported skill becomes a Channeled Skill and no longer launches Marked Arrows" (the tag is read from
    // the card, Upgrades.cpp): Explosive Arrows only, once a trip to max channeled stacks.
    flag(R"(^(?:the supported skill )?becomes a channeled skill and no longer launches marked arrows\.?$)", "RainfallRelease");
    // "100% of the bonus and additional bonus to the supported skill's Attack Speed is also applied to additional Hit
    // Damage" (BonusShares.cpp).
    value(R"(^([\d.]+)% of the bonus and additional bonus(?: to the supported skill)?'s attack speed is also applied to additional hit damage$)",
          "AttackSpeedToHitDamage");
}

// Debuffs the owner's 2026-12-23 coverage pass added (meanings from tlidb's hovers): Turmoil Burst, Blazing Scorch, Blinding
// Bracers, Kismet: Hawk, Dazzling Bloom's prism line; and Frostbloom's and Blazing Bullet's counts.
static void addCoverageRules5(std::vector<Rule>& r) {
    auto flag = [&](const char* pattern, const char* stat, const char* condition = "", TagMask tags = 0) {
        r.push_back(Rule{re(pattern), [stat, condition, tags](const std::smatch&, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(stat, ModType::Flag, 1.0);
                             if (*condition) mod.conditions.push_back({condition});
                             mod.requiredTags = tags;
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    flag(R"(^inflicts turmoil on enemies within a certain area around the target when the supported skill cast by spell burst hits(?:\. interval: [\d.]+ ?s)?$)",
         "Turmoil");
    flag(R"(^enemies ignited by the supported skill gain ablaze$)", "Ablaze");
    flag(R"(^blinds ignited enemies on hit$)", "InflictBlind", "ignited");
    flag(R"(^blinds nearby enemies when using an attack projectile skill$)", "InflictBlind", "",
         bit(SkillTag::Attack) | bit(SkillTag::Projectile));
    flag(R"(^blinds enemies within [\d.]+ ?m when casting dazzling bloom$)", "InflictBlind", "dazzling bloom cast");
    // "Max stacks: 6" is a card line of its own. "Recently" is 4 s; the count is the build's average, so with its fractions.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% turmoil effect for each stack of spell burst consumed recently$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TurmoilEffect", ModType::Increased, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "spell burst charges consumed in 4 s", .maxSteps = 6.0, .exact = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Lunar Eclipse's own seal (Defence.cpp), whichever skill is being worked out.
    r.push_back(Rule{re(R"(^when the supported skill is installed, seal ([\d.]+)% max mana$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SupportSealsMana", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // One dummy: one Ignited enemy, whatever its cap.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional ablaze effect for each enemy within [\d.]+ ?m ignited by the supported skill, up to \+?[\d.]+%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AblazeEffect", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% critical strike rating against enemies(?: for the supported skill)? for each point of enemy's frostbite rating exceeding 100, up to \+?([\d.]+)%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("CritRating", ModType::Increased, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "frostbite rating above 100", .limit = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage dealt by this skill for every (\d+) projectile penetrations?(?:\(s\))? this skill has$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "projectile penetrations", .per = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage when the bonus and additional bonus to skill area reach at least ([\d.]+)%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.conditions.push_back({{}, false, "total skill area bonus", std::stod(m[2].str())});
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// The owner's rulings of 2026-12-23: Still Charge, a Cane's extra trigger, Whisperwind Leaves, Great Library, Hanging Bird and
// Circle of Life.
static void addCoverageRules6(std::vector<Rule>& r) {
    auto value = [&](const char* pattern, const char* stat, ModType type, TagMask tags = 0) {
        r.push_back(Rule{re(pattern), [stat, type, tags](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(stat, type, std::stod(m[1].str()));
                             mod.requiredTags = tags;
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    // Still Charge: only the first use after each stop, so none in a standing fight unless Config "still charge" counts it on
    // every use.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage for the next (?:supported )?skill after standing still$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.conditions.push_back({"still charge"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    value(R"(^\+?([\d.]+)% chance to trigger the main spell skill 1 additional time when using it$)", "MainSpellRepeatChance", ModType::Base);
    // Read by the troops (Troops.cpp recentlySummoned).
    value(R"(^\+?([\d.]+)% additional damage for recently summoned minions$)", "RecentlySummonedDamage", ModType::Additional, bit(SkillTag::Minion));
    value(R"(^\+?([\d.]+) critical strike rating for recently summoned minions$)", "RecentlySummonedCritRating", ModType::Base, bit(SkillTag::Minion));
    r.push_back(Rule{re(R"(^additionally increases damage by ([\d.]+)% \(stacks\) for every unique kismet installed$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "unique kismets installed"};   // LoadContext::pactspiritLines
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Hanging Bird goes by the Config's "Stacks of Deflection" (owner, 2026-12-30: a switch of its own before).
    r.push_back(Rule{re(R"(^when having at least ([\d.]+) stacks of deflection, damage gains lucky$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("LuckyDamage", ModType::Flag, 1.0);
                         Condition c;
                         c.var = "stack of deflection";
                         c.atLeast = std::stod(m[1].str());
                         mod.conditions.push_back(std::move(c));
                         out.push_back(std::move(mod));
                         return true;
                     }});
    value(R"(^gains growth equal to ([\d.]+)% of the nearest spirit magus every 1 ?s, and growth gains return speed equal to command$)",
          "OwnGrowthShare", ModType::Base);
    // Physique is the model's size only.
    r.push_back(Rule{re(R"(^for every (\d+) growth, \+?([\d.]+)% additional damage for spirit magi, \+?[\d.]+% additional physique and \+?([\d.]+)% skill area for yourself$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const PerStat per{.var = "your growth", .per = std::stod(m[1].str())};
                         Mod damage = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         damage.requiredTags = bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                         damage.per = per;
                         out.push_back(std::move(damage));
                         Mod area = make("SkillArea", ModType::Increased, std::stod(m[3].str()));
                         area.per = per;
                         out.push_back(std::move(area));
                         return true;
                     }});
}

// The second coverage pass of 2026-12-23, read from the cards.
static void addCoverageRules7(std::vector<Rule>& r) {
    auto value = [&](const char* pattern, const char* stat, ModType type, std::vector<Condition> conditions = {}) {
        r.push_back(Rule{re(pattern), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(stat, type, std::stod(m[1].str()));
                             mod.conditions = conditions;
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    // Source Code: Condensation and the follower's Piercing Cold.
    value(R"(^\+?(\d+) max frostbite rating$)", "FrostbiteRating", ModType::Base);
    // Prism Butterfly Distillate: every Infiltration while the Elixir is up (a percent of the time, Elixirs.cpp).
    r.push_back(Rule{re(R"(^inflicts all infiltration effects when a spell skill deals damage(?:\. interval on each enemy: [\d.]+ ?s)?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("InflictAllInfiltrations", ModType::Base, 100.0);
                         mod.requiredTags = bit(SkillTag::Spell);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Radical Evolution Theory (revived memories). ASSUMED: "the final bonus" is all of Origin Effect, additional lines
    // included, and it adds to that aura's Aura Effect.
    r.push_back(Rule{re(R"(^([\d.]+)% of the final bonus applied to origin of spirit magus effect is also applied to ([a-z ]+)'s aura effect bonus$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("AuraEffectFor:" + m[2].str(), ModType::Increased, std::stod(m[1].str()) / 100.0);
                         mod.per = PerStat{.var = "origin effect bonus", .exact = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?(\d+) to max stacks of all blessings while outside the divine realm$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"MaxFocusBlessing", "MaxAgilityBlessing", "MaxTenacityBlessing"}) {
                             Mod mod = make(stat, ModType::Base, std::stod(m[1].str()));
                             mod.conditions.push_back({"outside divine realm"});
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    value(R"(^\+?([\d.]+)% additional damage when the target(?: of the supported skill)? are affected by 3 or more crowd control effects$)", "Damage",
          ModType::Additional, {{{}, false, "crowd control types", 3.0}});
    // Corrosion Focus: Clustering: the Projectile is at the dummy, 6 m is Nearby.
    value(R"(^if the character is within 6 ?m of a projectile launched by the supported skill, \+?([\d.]+)% additional damage for the projectile$)", "Damage",
          ModType::Additional, {{kNotNearby, true}});
    value(R"(^when an explosion(?: of the supported skill)? hits, there is a \+?([\d.]+)% chance to generate a smaller secondary explosion at the enemy's location, which deals the same damage as the original explosion$)",
          "SecondaryExplosionChance", ModType::Base);
    value(R"(^\+?([\d.]+)% additional attack frequency(?: for this skill)?'s gale for each channeled stack instead of increasing the skill area of this skill's gale$)",
          "GaleFrequencyPerStack", ModType::Base);
    // Thundercloud: Heavy Cloud: the shorter duration does nothing while you channel (owner's clip, 2027-01-01).
    value(R"(^(?:the supported skill )?generates \+?(\d+) additional thunderclouds, but -[\d.]+% additional duration$)", "ExtraThunderclouds", ModType::Base);
    // Summon Spider Tank: Spider Egg (load/Minions.cpp loadTroops).
    value(R"(^after minions summoned by the supported skill activate self-destruct protocol and self-destruct, they will split into (\d+) parts?(?:\(s\))? and explode again upon landing\. the quantity is affected by split quantity$)",
          "SelfDestructSplits", ModType::Base);
    value(R"(^after projectiles generated from the self-destruction split, (-[\d.]+)% additional damage for the effects of these projectiles$)",
          "SelfDestructSplitDamage", ModType::Base);
    // Howling Gale: Headwind: half the Gale's hits knock back, 1.5 a second at the least, so "recently" (4 s) is always
    // met; the dummy counts as knocked back (owner's clips, 2027-01-01).
    value(R"(^\+?50% knockback chance(?: for (?:this skill|the supported skill))?\. \+?([\d.]+)% additional damage taken by enemies recently knocked back(?: by (?:this skill|the supported skill))?$)",
          "DamageTaken", ModType::Additional);
    // Summon Grim Phantom: Flicker (Troops.cpp phantomBlink, selfDestructRate).
    r.push_back(Rule{re(R"(^for every 1 ?m that minions summoned by (?:the supported skill|this skill) blink, \+?([\d.]+)% additional damage for the activated self-destruct protocol$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SelfDestructDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "minion blink metres", .per = 1.0, .exact = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^the interval (?:for (?:the supported skill|this skill) )?to automatically summon minions is affected by cooldown recovery speed$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AutoSummonFromRecovery", ModType::Flag, 1.0));
                         return true;
                     }});
    // Flame Jet: Scorched Earth (Terra.cpp eruptions).
    value(R"(^(?:the supported skill's )?fire bombs leave a small flame terra on the ground after landing, dealing a small amount of damage over time\. the small flame terra lasts for ([\d.]+) ?s$)",
          "SmallFlameTerra", ModType::Base);
    // Corrosive Shot: Degeneration (Terra.cpp terra), for each of the skill's Terras that is up.
    value(R"(^each terra generated by (?:the supported skill|this skill) gives this skill a \+?([\d.]+)% chance to inflict 1 additional stack when inflicting wilt on enemies$)",
          "ExtraWiltPerTerra", ModType::Base);
    // Ring of Blades: Strength in Numbers (Channelling.cpp channelledSpell).
    r.push_back(Rule{re(R"(^when (?:the supported skill )?generates a projectile, it generates additional projectiles for up to (\d+) minions, but each minion can only have up to (\d+) projectiles?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MinionBladesUpTo", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("MinionBladesEach", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
    // Eye of the Gale: the Gale follows you, so you are always in it.
    r.push_back(Rule{re(R"(^the supported skill's gale follows the character instead of tracking enemies\. \+?([\d.]+)% additional attack and cast speed and \+?([\d.]+)% projectile speed when your character is within this skill's gale$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"AttackSpeed", "CastSpeed"}) out.push_back(make(stat, ModType::Additional, std::stod(m[1].str())));
                         out.push_back(make("ProjectileSpeed", ModType::Increased, std::stod(m[2].str())));
                         return true;
                     }});
    // Machine Guard: Dead Silence. The dummy is at the center unless the Config says not.
    value(R"(^\+?([\d.]+)% additional damage dealt to enemies in the center of self-destruct protocol activated by minions summoned by the supported skill$)",
          "SelfDestructDamage", ModType::Additional, {{"enemy not at the center", true}});
    // One named skill of the troop's (load/Minions.cpp puts it on that skill): Grim Phantom's Spur and Glare.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage for the destructive light cannon cast by minions summoned by the supported skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("NamedMinionSkillDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.group = "destructive light cannon";
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage for the destructive light cannon cast by minions summoned by the supported skill when having at least (\d+) command$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("NamedMinionSkillDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.group = "destructive light cannon";
                         mod.conditions.push_back({{}, false, "command", std::stod(m[2].str())});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Glare: every 4th cast of High Energy Beam, so a quarter of it on average.
    r.push_back(Rule{re(R"(^for every (\d+) times?(?:\(s\))? a minion summoned by the supported skill casts high energy beam, \+?([\d.]+)% additional damage for that cast for every 1 command the character has, stacking up to (\d+) times?(?:\(s\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("NamedMinionSkillDamage", ModType::Additional, std::stod(m[2].str()) / std::stod(m[1].str()));
                         mod.group = "high energy beam";
                         mod.per = PerStat{.var = "command", .maxSteps = std::stod(m[3].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// The owner's rulings of 2026-12-23 on the coverage pass' questions.
static void addCoverageRules8(std::vector<Rule>& r) {
    auto value = [&](const char* pattern, const char* stat, ModType type, TagMask tags = 0) {
        r.push_back(Rule{re(pattern), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(stat, type, std::stod(m[1].str()));
                             mod.requiredTags = tags;
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    constexpr TagMask kMagi = bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
    // Nourishing Spring Rain: only the Spirit Magi have Growth.
    r.push_back(Rule{re(R"(^nourishment (can) be applied to synthetic troop minions$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("NourishTroops", ModType::Base, 1.0);
                         mod.requiredTags = kMagi;
                         out.push_back(std::move(mod));
                         return true;
                     }});
    value(R"(^when spirit magi are present, -([\d.]+)% chance for synthetic troop minions to lose nourishment for every 1% chance to use enhanced skills$)",
          "NourishTroopsLessLoss", ModType::Base, kMagi);
    r.push_back(Rule{re(R"(^when spirit magi are present, \+?([\d.]+)% additional damage for synthetic troop minions for every (\d+) growth, up to \+?([\d.]+)%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Minion) | bit(SkillTag::SyntheticTroop);
                         mod.per = PerStat{.var = "spirit magi growth", .per = std::stod(m[2].str()), .limit = std::stod(m[3].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Dual Kismet: Perched River (tlidb runs the words together).
    r.push_back(Rule{re(R"(^loses (\d+) stacks? of (focus|agility|tenacity) blessing ?when consuming spell burst$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingLostPerBurst", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         mod.group[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(mod.group[0])));
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Leap Attack's buff on consuming a Demolisher Charge (Buffs.cpp leapBuff).
    value(R"(^this skill grants the following buff upon consuming demolisher charge: gains a buff once for each enemy hit, up to (\d+) times?$)", "LeapBuffMax", ModType::Base);
    value(R"(^\+?([\d.]+)% damage to the skill per bonus gained$)", "LeapBuffDamage", ModType::Base);
    value(R"(^\+?([\d.]+)% skill area to the skill per bonus gained$)", "LeapBuffArea", ModType::Base);
}

// The third coverage pass of 2026-12-23, read from the cards and tlidb's hovers.
static void addCoverageRules10(std::vector<Rule>& r) {
    auto flag = [&](const char* pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod(stat, out); }});
    };
    // Frost Impact (Attacks.cpp iceSpikes). tlidb runs the charge's interval and the conversion together.
    r.push_back(Rule{re(R"(^every ([\d.]+) ?s\.? ?(converts 100% of the skill's physical damage to cold damage)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         ParseResult converted = parseModLine(m[2].str(), "");
                         if (!converted.ok) return false;
                         out.push_back(make("DemolisherInterval", ModType::Base, std::stod(m[1].str())));
                         for (Mod& mod : converted.mods) out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional hit damage(?: \(multiplies\))? for each wave of ice spikes(?: launched(?: by the supported skill)?)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("IceSpikeWaveDamage", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    flag(R"(^each wave(?:'s| of the supported skill's) ice spikes no longer additionally increases damage$)", "IceSpikeWavesFlat");
    // Frozen Trajectory: every wave lands where the first does (Areas.cpp iceSpikeWaves).
    flag(R"(^the ice spikes generated by the supported skill will no longer deviate$)", "IceSpikesStay");
    r.push_back(Rule{re(R"(^(?:the supported skill )?generates (\d+) additional waves? of ice spikes, but each wave of ice spikes no longer additionally increases damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("IceSpikeWaves", ModType::Base, std::stod(m[1].str())));
                         return flagMod("IceSpikeWavesFlat", out);
                     }});
    // Crescent Slash: Rising (Attacks.cpp comboAttack).
    flag(R"(^changes the combo finisher(?: of the supported skill)? to a massive sword slash that only deals damage once$)", "FinisherHitsOnce");
    // Spectral Slash: Synchrony (owner's clip, 2026-12-31): the dummy takes two full hits a Finisher (Attacks.cpp).
    flag(R"(^the combo finisher(?: of the supported skill)? is changed to generate \d+ clones?(?:\(s\))? around you\. these clones slam the ground in place and create a series of \d+ explosions forward\.?$)", "FinisherSynchrony");
    r.push_back(Rule{re(R"(^when (?:the supported skill )?casts? a combo finisher, if it consumes at least (\d+) combo points?(?:\(s\))?, that finisher has a 100% chance to additionally inflict (\d+) stacks? of deterioration$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FinisherDeterioration", ModType::Base, std::stod(m[2].str()));
                         mod.group = m[1].str();   // the Combo Points it needs
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Savage Charge: Raid (Attacks.cpp attackParts).
    flag(R"(^triggers demolisher and removes all channeled stacks if you have demolisher charge when (?:the supported skill )?is at max channeled stacks\. otherwise, removes all channeled stacks$)",
         "ChargeRaid");
    // Ice Focus: Solemn Chill (load/Skills.cpp focusStrikeSkills): group = the Pts it consumes a second.
    r.push_back(Rule{re(R"(^ice storm generated(?: by the supported skill)? now consumes a total of ([\d.]+) focus pts per second to deal ([\d.]+) cold damage over time per second when there are enemies inside the storm instead of generating glacial spikes$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SolemnChill", ModType::Base, std::stod(m[2].str()));
                         mod.group = m[1].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Flame Focus: Blast (Ailments.cpp).
    r.push_back(Rule{re(R"(^when the melting strike generated(?: by the supported skill)? lands a critical strike, additionally increases the damage over time dealt by ([\d.]+)% of critical strike damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SkillDotFromCrit", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Dual Kismet: Twin Cities: two Defensive skills' effects in turn. Value = level; group = "skill|seconds|cycle".
    r.push_back(Rule{re(R"(^gains in turn lv (\d+) (.+) & (.+) every ([\d.]+) lasting ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (int i : {2, 3}) {
                             Mod mod = make("GainsDefensive", ModType::Base, std::stod(m[1].str()));
                             mod.group = m[i].str() + "|" + m[5].str() + "|" + std::to_string(2.0 * std::stod(m[4].str()));
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // The Nether King's Scorching Pulse on Reaping (Ailments.cpp reapPulse). Value = chance; group = interval.
    r.push_back(Rule{re(R"(^scorching pulse on reaping ([\d.]+) every ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("PulseOnReap", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Sage's revival affix Omni-Elixir Side Effect (load/Skills.cpp bottleIngredients).
    flag(R"(^(?:\[omni-elixir side effect\] )?adds the unselected ingredient effects to scent bottles, and the selected ingredients and their effects will no longer take effect$)",
         "UnselectedIngredients");
    // Dual Kismet: Plague Source. ASSUMED: its Cooldown is not a Recovery Time, so Reaping Recovery Speed leaves it ("=").
    r.push_back(Rule{re(R"(^[\d.]+ ?s after dealing damage over time, reaps ([\d.]+) ?s of damage over time\. cooldown: ?([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ReapSource", ModType::Base, std::stod(m[1].str()));
                         mod.group = "dot|=" + m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Berserker Rehan's revival affix Starfall Wasteland (load/Hero.cpp seethingSpirit; the Rage in SkillDps.cpp).
    flag(R"(^seething spirit now only uses ranged attack projectile skills(?: ?\(except channeled and parabolic skills\))?$)", "SpiritUsesRanged");
    r.push_back(Rule{re(R"(^generates ([\d.]+) rage when using a ranged skill$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("RagePerRangedUse", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    auto spirits = [](Mod mod) {
        mod.conditions.push_back({"seething spirit"});
        mod.requiredTags |= bit(SkillTag::Ranged);
        return mod;
    };
    r.push_back(Rule{re(R"(^([\d.]+)% chance for ranged skills cast by seething spirit to return after reaching their max range$)"),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(spirits(make("ReturnChance", ModType::Base, std::stod(m[1].str()))));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^(\+?\d+ to projectile quantity), (\+?\d+ horizontal projectile jumps?(?:\(s\))?), (\+?\d+ horizontal projectile penetrations?(?:\(s\))?), (\+?[\d.]+% projectile size) for ranged skills cast by seething spirit$)"),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (int i = 1; i <= 4; ++i) {
                             ParseResult part = parseModLine(m[i].str(), "");
                             if (!part.ok && !part.inert) return false;
                             for (Mod& mod : part.mods) out.push_back(spirits(std::move(mod)));
                         }
                         return true;
                     }});
    // Silent Avowal's Cause Without Effect (Defence.cpp).
    r.push_back(Rule{re(R"(^when they differ, the higher one gains lucky block$)"), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("HigherBlockLucky", ModType::Base, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% block ratio when attack block chance equals spell block chance$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlockRatioWhenEqual", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
}

// Follower skills' debuffs and ally buffs (coverage pass, 2026-12-26, second); their step is EnemyDebuffs.cpp followerDebuffs.
static void addFollowerDebuffRules(std::vector<Rule>& r) {
    auto onTarget = [&](const char* pattern, const char* stat, ModType type, double sign, DamageTypeMask types) {
        r.push_back(Rule{re(pattern), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(stat, type, sign * std::stod(m[1].str()));
                             mod.damageTypes = types;
                             if (m.size() > 2 && m[2].matched) mod.conditions.push_back({m[2].str() == "trauma" ? "traumatized" : "paralyzed"});
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    onTarget(R"(^follower target physical taken ([\d.]+) with (trauma|paralysis)$)", "DamageTaken", ModType::Additional, 1.0, bit(DamageType::Physical));
    onTarget(R"(^follower target armor cut ([\d.]+)(?: with (trauma|paralysis))?$)", "EnemyArmor", ModType::Increased, -1.0, 0);
    // Wound Ravager's Armor Break: "for every 10% Armor lost".
    onTarget(R"(^inflicts armor break on enemies when this skill hits: \+?([\d.]+)% additional physical damage taken for [\d.]+ ?s for every 10% armor lost$)",
             "ArmorBreak", ModType::Base, 1.0, 0);
    // Raging Warcry: the next 5 Attack hits after each cast; the group is how many hits a second that covers (its card's
    // 4 s cooldown, or the editor's "every N s").
    r.push_back(Rule{re(R"(^casts this skill to unleash a warcry: .*inflicts (\d+) stacks?(?:\(s\))? of debuff: \+?([\d.]+)% additional attack hit damage taken for [\d.]+ ?s while the debuff effect exists\. loses 1 stack of debuff when hit by an attack(?: every ([\d.]+) ?s)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const double every = m[3].matched ? std::stod(m[3].str()) : 4.0;
                         if (every <= 0.0) return false;
                         Mod mod = make("AttackHitsTaken", ModType::Base, std::stod(m[2].str()));
                         mod.group = std::format("{:g}", std::stod(m[1].str()) / every);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Fearless Warcry: "+6% additional Attack Damage and Ailment Damage dealt by attacks for allies for each Warcry Skill cast".
    r.push_back(Rule{re(R"(^follower fearless warcry ([\d.]+) at most (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Attack);
                         mod.per = PerStat{.var = "follower fearless warcry stacks", .maxSteps = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Glacial Trajectory. ASSUMED: the stacks' bonuses add up, its text has no "(multiplies)" as the stacks' own bonus does.
    r.push_back(Rule{re(R"(^projectile amplification gains an additional base effect: \+?([\d.]+)% additional (fire|cold|lightning|erosion|physical) damage per stack$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         for (DamageType t : kAllDamageTypeList)
                             if (normalizeText(std::string(toString(t))) == m[2].str()) mod.damageTypes = bit(t);
                         mod.per = PerStat{.var = "projectile amplification"};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Momentum Sweep: at its most stacks, the follower keeps hitting.
    r.push_back(Rule{re(R"(^grants 1 stack of buff to this unit and allies when this skill hits, \+?([\d.]+)% skill area per stack\. stacks up to (\d+) times?(?:\(s\))?\. lasts [\d.]+ ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SkillArea", ModType::Increased, std::stod(m[1].str()) * std::stod(m[2].str())));
                         return true;
                     }});
    // Split Firebolt: the Follower tab writes it only when the follower has all three Resonances.
    r.push_back(Rule{re(R"(^(?:while having 3 types of elemental resonance, )?inflicts elemental infiltration(?: when this skill hits)?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("ElementalInfiltration", out); }});
    // Synergy Shift, as the Follower tab writes it: the share of its stacks each element puts on.
    r.push_back(Rule{re(R"(^synergy shift from the follower's damage: (.+)$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         static const Re kShare = re(R"(([\d.]+)% (fire|cold|lightning|erosion))");
                         std::string rest = m[1].str();
                         for (std::smatch s; rxSearch(rest, s, kShare); rest = s.suffix().str()) {
                             Mod mod = make("SynergyShift", ModType::Base, std::stod(s[1].str()));
                             for (DamageType t : kAllDamageTypeList)
                                 if (normalizeText(std::string(toString(t))) == s[2].str()) mod.damageTypes = bit(t);
                             out.push_back(std::move(mod));
                         }
                         return !out.empty();
                     }});
    onTarget(R"(^\+?([\d.]+)% synergy shift effect$)", "SynergyShiftEffect", ModType::Increased, 1.0, 0);
    // Spell Overflow, and Spiral Strike's Stealth (Buffs.cpp mysticSpread, stealth).
    // Spell Torrent (owner, 2027-01-02): Buffs.cpp mysticSpread.
    r.push_back(Rule{re(R"(^(?:spell torrent ?: )?triggers a lv\. 1 arcane circle for allies when their mystic spread reaches the limit(?:\. interval: ?[\d.]+ ?s)?\.?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MysticSpreadCircle", ModType::Flag, 1.0));
                         return true;
                     }});
    for (const auto& [pattern, stat] : {std::pair{R"(^\+?(\d+) max mystic spread$)", "MaxMysticSpread"}, {R"(^\+?(\d+) max stealth stacks$)", "MaxStealth"}})
        onTarget(pattern, stat, ModType::Base, 1.0, 0);
    r.push_back(Rule{re(R"(^(?:the caster and you gain|gains) 1 stack of stealth when inflicting wilt(?: while in ashen shroud state)?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("StealthSource", out); }});
}

// Follower Focused Slash's Fortify (DefenceStates.cpp fortify) and the prism core Commander's Gambit (Blessings.cpp minionBlessings).
static void addFortifyAndMinionBlessingRules(std::vector<Rule>& r) {
    auto value = [&](const char* pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(stat, ModType::Base, std::stod(m[1].str())));
                             return true;
                         }});
    };
    auto flag = [&](const char* pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod(stat, out); }});
    };
    // As the Follower tab writes a gain, with the time between the skill's Steep Strikes; as the card has it, one every 10 s
    // (30% of a use every 3 s).
    r.push_back(Rule{re(R"(^(?:you )?gains? (\d+) stacks?(?:\(s\))? of fortify (?:every ([\d.]+) ?s|(?:after [\d.]+ ?s )?when .*steep strike.*)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FortifyGain", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].matched ? m[2].str() : "10";
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Lost with every skill the follower casts (owner, 2026-12-26), at the pace the Follower tab writes; as the card has it,
    // every 3 s (Focused Slash alone).
    r.push_back(Rule{re(R"(^(?:you )?loses? (\d+) stacks?(?:\(s\))? of fortify (?:every ([\d.]+) ?s|when a skill is cast)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FortifyLoss", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].matched ? m[2].str() : "3";
                         out.push_back(std::move(mod));
                         return true;
                     }});
    value(R"(^(?:united front ?: ?)?fortify gains an additional effect: \+?([\d.]+)% attack and cast speed$)", "FortifySpeed");
    flag(R"(^(?:atavistic colossus ?: ?)?cannot lose fortify$)", "FortifyKept");
    flag(R"(^when gaining any blessing, minions within [\d.]+ ?m also gain it$)", "MinionsGainBlessings");
    r.push_back(Rule{re(R"(^minions' max blessing stacks are three times your own$)"), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MinionMaxBlessings", ModType::Base, 3.0));
                         return true;
                     }});
}

// Damage lines once passed over as "no effect" (coverage, ninth set, 2026-12-26).
// Mobility Skills as the skill worked out (Speed Phantom, Leap Attack, Blink Arrow), a Module's Power Surge, a Vorax graft's
// second Curse, and lines that need enemies to be defeated (Config "enemies defeated per second").
static void addMobilityAndDefeatRules(std::vector<Rule>& r) {
    const auto mobility = [](const char* stat, ModType type, const std::string& value) {
        Mod mod = make(stat, type, std::stod(value));
        mod.requiredTags = bit(SkillTag::Mobility);
        return mod;
    };
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% cooldown recovery speed for mobility skills$)"),
                     [mobility](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(mobility("CooldownRecoverySpeed", ModType::Increased, m[1].str()));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^([\d.]+)% of the bonuses for movement speed is also applied to the cooldown recovery speed of mobility skills$)"),
                     [mobility](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(mobility("MovementSpeedMobilityRecoveryShare", ModType::Base, m[1].str()));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?(\d+) max mobility skill charges$)"), [mobility](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(mobility("MaxCharges", ModType::Base, m[1].str()));
                         return true;
                     }});
    // Dual Kismet: Star-Chasing Arrow. ASSUMED: while the enemy is Distant, an Attack Horizontal Projectile hits it.
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% additional attack speed for mobility skills if attack horizontal projectiles have dealt damage to distant enemies recently$)"),
                     [mobility](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(mobility("AttackSpeed", ModType::Additional, m[1].str()));
                         out.back().conditions.push_back({"distant"});
                         return true;
                     }});
    // Source Code: Power Surge: yours and, as allies, your Minions'.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional lightning damage to you and allies if minions summoned by this skill have recently moved more than ([\d.]+) ?m$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (TagMask tags : {TagMask{0}, bit(SkillTag::Minion)}) {
                             Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                             mod.damageTypes = bit(DamageType::Lightning);
                             mod.requiredTags = tags;
                             mod.conditions.push_back({"minions moved recently"});
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // The Vorax Rod graft (SkillDps.cpp curseChoice).
    r.push_back(Rule{re(R"(^minions can cast (\d+) additional curses?(?:\(s\))?$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MinionMaxCurses", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Grandmaster's Hands and the support that gives Focus Pts for defeats (SkillDps.cpp's Focus strikes; group: the interval).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage for the next focus skill triggered for each enemy defeated\. stacks up to (\d+) times?(?:\(s\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Focus);
                         mod.per = PerStat{.var = "enemies defeated a focus strike", .maxSteps = std::stod(m[2].str()), .exact = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^(?:the supported skill )?gains ([\d.]+) focus pts (?:for each enemy defeated|upon defeating an enemy)(?:\. interval: ?([\d.]+) ?s)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FocusPtsOnDefeat", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// Movement Speed and Skill Area lines with a condition of their own: builds turn both into damage and Attack Speed.
static void addMovementRules(std::vector<Rule>& r) {
    const auto speed = [&r](const char* pattern, Condition when = {}) {
        r.push_back(Rule{re(pattern), [when](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make("MovementSpeed", ModType::Increased, std::stod(m[1].str()));
                             if (!when.flag.empty() || !when.var.empty()) mod.conditions.push_back(when);
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    speed(R"(^\+?([\d.]+)% movement speed for nearby allies and you$)");   // Mind Infusion
    speed(R"(^\+?([\d.]+)% movement speed when there are no enemies nearby$)", {kNotNearby});
    speed(R"(^\+?([\d.]+)% movement speed when at least 2 enemies are nearby$)", {"", false, "enemies nearby", 2.0});
    speed(R"(^\+?([\d.]+)% movement speed when a spirit magus is nearby$)", {"spirit magus nearby"});
    speed(R"(^\+?([\d.]+)% movement speed if you haven't been hit recently$)", {"been hit recently", true});
    // A Terra Skill in an active slot is cast often enough, and you stand on it (owner, 2026-12-26; Config "standing on a terra").
    speed(R"(^\+?([\d.]+)% movement speed for [\d.]+ ?s when a terra skill is cast$)", {"used terra skill recently"});
    speed(R"(^\+?([\d.]+)% movement speed when standing on a terra skill(?:\. the effect lasts [\d.]+ ?s)?\.?$)", {"standing on a terra"});
    r.push_back(Rule{re(R"(^movement speed is fixed to ([\d.]+)% of the base value$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MovementSpeed", ModType::Override, std::stod(m[1].str())));   // ModDB::fixedMovement
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% skill area when standing on a terra skill(?:\. lasts for [\d.]+ ?s)?\.?$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SkillArea", ModType::Increased, std::stod(m[1].str()));
                         mod.conditions.push_back({"standing on a terra"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% skill area when there are no elites within [\d.]+ ?m nearby$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SkillArea", ModType::Increased, std::stod(m[1].str()));
                         mod.conditions.push_back({"not fighting an elite"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% skill area for projectile skills(?: if (focus|agility|tenacity) blessing was consumed recently)?$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SkillArea", ModType::Increased, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Projectile);
                         if (m[2].matched) mod.conditions.push_back({m[2].str() + " blessing consumed recently"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^for every origin of spirit magus that affects you, \+?([\d.]+)% movement speed$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MovementSpeedPerOrigin", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Context.cpp movementFrom. "When defeating Wilted enemies recently": ASSUMED each enemy defeated is Wilted.
    const auto event = [&r](const char* pattern, const std::string& name, const std::string& seconds) {
        r.push_back(Rule{re(pattern), [name, seconds](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make("MovementSpeedOnEvent", ModType::Base, std::stod(m[1].str()));
                             mod.group = name + "|" + (seconds.empty() ? m[2].str() : seconds) + (name == "demolisher" ? "|falls" : "");
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    event(R"(^\+?([\d.]+)% movement speed for ([\d.]+) ?s on defeat$)", "defeat", "");
    // A slate's "+5% damage and +1% Movement Speed for 4 s on defeat. Stacks up to 8 time(s)": the stacks the Config's enemies
    // defeated per second keep up, on average; 0 on the dummy (owner, 2026-12-30).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% damage and \+?([\d.]+)% movement speed for ([\d.]+) ?s on defeat\. stacks up to (\d+) times?(?:\(s\))?$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const auto& [stat, at] : {std::pair{"Damage", 1}, {"MovementSpeed", 2}}) {
                             const double each = std::stod(m[at].str());
                             Mod mod = make(stat, ModType::Increased, each * std::stod(m[3].str()));
                             mod.per = PerStat{.var = "enemies defeated per second", .per = 1.0, .limit = each * std::stod(m[4].str()), .exact = true};
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // Wriggling Tango: "When Movement Speed is not lower than 300% of the base value, -1% Movement Speed and +1% Projectile Speed
    // for every 1m of movement made recently, up to 100%." ASSUMED: read before its own loss, which is left out.
    r.push_back(Rule{re(R"(^when movement speed is not lower than ([\d.]+)% of the base value, -[\d.]+% movement speed and \+?([\d.]+)% projectile speed for every ([\d.]+) ?m of movement made recently, up to ([\d.]+)%\.?$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ProjectileSpeed", ModType::Increased, std::stod(m[2].str()));
                         mod.per = PerStat{.var = "metres moved recently", .per = std::stod(m[3].str()), .limit = std::stod(m[4].str())};
                         mod.conditions.push_back({"", false, "movement speed", std::stod(m[1].str()) - 100.0});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Heart of Animitta, Bodhi Girdle: "+5% additional damage for every 1 Combo Point consumed on Critical Strike from Combo
    // Finishers": a Finisher's Critical Strikes only (tlidb /cn/).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage for every ([\d.]+) combo points? consumed on critical strike from combo finishers$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("CritHitDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "combo points consumed", .per = std::stod(m[2].str())};
                         mod.conditions.push_back({"combo finisher"});
                         out.push_back(std::move(mod));
                         return true;
                     }});

    event(R"(^\+?([\d.]+)% movement speed when defeating wilted enemies recently$)", "defeat", "4");
    event(R"(^\+?([\d.]+)% movement speed for ([\d.]+) ?s when blur is lost$)", "blur", "");
    event(R"(^gains \+?([\d.]+)% movement speed when consuming demolisher charge\. (?:the|this) effect gradually falls off to 0 within ([\d.]+) ?s\.?$)", "demolisher", "");
    // One buff at a time, in equal turns; both are increased bonuses, so their average is exact for what reads them in proportion.
    r.push_back(Rule{re(R"(^every [\d.]+ ?s, gain following effects in turn: \+?([\d.]+)% skill area, \+?([\d.]+)% movement speed$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SkillArea", ModType::Increased, std::stod(m[1].str()) / 2.0));
                         out.push_back(make("MovementSpeed", ModType::Increased, std::stod(m[2].str()) / 2.0));
                         return true;
                     }});
}

static void addPassedOverRules(std::vector<Rule>& r) {
    // The core talent on the Arcanist panel and its slate: each Focus Blessing stack adds that share of Max Mana as Physical
    // Damage in place of its +5% additional damage (Blessings.cpp blessingEffects).
    r.push_back(Rule{re(R"(^changes the base effect of focus blessing to: adds physical damage equal to ([\d.]+)% of max mana to attacks and spells$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FocusBase", ModType::Override, std::stod(m[1].str())));
                         return true;
                     }});
    // Isomorphic Arms (God of Machines): Troops.cpp mainHandForMinions.
    r.push_back(Rule{re(R"(^minions gain the main-hand weapon's bonuses(?: ?\(.*\))?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MinionsGainMainHand", ModType::Flag, 1.0));
                         return true;
                     }});
    // Comradeship (a belt's Blending Ritual).
    r.push_back(Rule{re(R"(^(?:\[comradeship\] )?minions gain the belt's bonuses$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MinionsGainBelt", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^minions have hasten$)"), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MinionHasten", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^both you and your minions have attack aggression$)"), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("GainAttackAggression", ModType::Flag, 1.0));
                         out.push_back(make("MinionAttackAggression", ModType::Flag, 1.0));
                         return true;
                     }});
    // Nether King's Divinity (Killer_Sage_forking).
    r.push_back(Rule{re(R"(^you and your minions have spell aggression$)"), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("GainSpellAggression", ModType::Flag, 1.0));
                         out.push_back(make("MinionSpellAggression", ModType::Flag, 1.0));
                         return true;
                     }});
    // Warlord (reworded in ModParserPreprocess.cpp).
    r.push_back(Rule{re(R"(^\+?([\d.]+) minion affliction inflicted per second$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("AfflictionPerSecond", ModType::Base, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Minion);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Escalating Affliction (Ailments.cpp afflictionPerPoint).
    r.push_back(Rule{re(R"(^changes the effect of each point of affliction to: \+?([\d.]+)% ?- ?\+?([\d.]+)% additional damage over time taken\. refreshes every [\d.]+ ?s and is affected by lucky damage bonuses$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("AfflictionPoint", ModType::Override, std::stod(m[2].str()));
                         mod.group = m[1].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Reactive Rainbow's second line (Hit.cpp enemySide).
    r.push_back(Rule{re(R"(^for every ([\d.]+)% excess chance to avoid elemental ailments, \+([\d.]+)% chance to inflict elemental resistance reversal on enemies when dealing elemental damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ResistanceReversalPerExcessAvoidance", ModType::Base, std::stod(m[2].str()) / std::stod(m[1].str())));
                         return true;
                     }});
    // Iron Nest, Modularization: Resonance (load/Minions.cpp).
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% command return speed per second$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CommandReturnSpeed", ModType::Increased, std::stod(m[1].str())));
                         return true;
                     }});
    // Frozen Ripples (SpellBurst.cpp slowSpellBurst).
    r.push_back(Rule{re(R"(^\+?(\d+) max spell burst when movement speed is not higher than ([\d.]+)% of base$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("MaxSpellBurst", ModType::Base, std::stod(m[1].str()));
                         mod.conditions.push_back({"", true, "movement speed of base", std::stod(m[2].str()) + 1e-6});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Fire's Allure (prism core): with its "Inflicts Scorch instead of Ignite" (Ailments.cpp).
    r.push_back(Rule{re(R"(^nearby enemies within [\d.]+ ?m -([\d.]+)% fire resistance for each stack of scorch on them$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ScorchFireResistance", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Robin Hood Rampaging Rat (follower): a debuff on the enemy, at the uptime the Follower tab works out from
    // its own Projectile Skills' crits (owner, 2026-12-26; FollowerEditor.cpp projectileCritUptime).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage taken by enemies for [\d.]+ ?s when a projectile skill lands a critical strike$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DamageTaken", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    // Wriggling Tango: two pairs of supports on the Main Skill in turn (Skills.cpp supportsInTurn). One mod a turn, group = "a|b".
    r.push_back(Rule{re(R"(^every [\d.]+ ?s, gains the following effects in turn: (?:the )?main skill is supported by lv\. (\d+) (.+?) and (.+?)\. (?:the )?main skill is supported by lv\. (\d+) (.+?) and (.+?)\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (int i : {1, 4}) {
                             Mod mod = make("SupportMainSkillInTurn", ModType::Base, std::stod(m[i].str()));
                             mod.group = m[i + 1].str() + "|" + m[i + 2].str();
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // Bubo Plague (follower): each stack of its own Wilt on the enemy, multiplying (owner, 2026-12-26).
    r.push_back(Rule{re(R"(^inflicted wilt gains an additional effect: \+?([\d.]+)% additional non-erosion damage taken(?: \(multiplies\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("DamageTaken", ModType::Additional, std::stod(m[1].str()));
                         mod.damageTypes = kElementalMask | bit(DamageType::Physical);
                         mod.per = PerStat{.var = "follower wilt stacks", .multiplies = true, .exact = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Minions' Spell Burst (Troops.cpp minionSpellBurst): Rat Herder's Golden Rein, Grim Phantom's Undercurrent.
    r.push_back(Rule{re(R"(^\+?(\d+)(?: to)? minion max spell burst(?: every time a summon skill is cast recently, up to \+?(\d+))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("MaxSpellBurst", ModType::Base, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Minion);
                         if (m[2].matched) mod.per = PerStat{.var = "summon skills cast recently", .limit = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?(\d+) spell burst upper limit for minions(?: summoned by the supported skill)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("MaxSpellBurst", ModType::Base, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Minion);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^the (?:enhanced skills of|(.+?) cast by) minions(?: summoned by the supported skill)? can't activate spell burst$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("MinionNoSpellBurst", ModType::Flag, 1.0);
                         mod.requiredTags = bit(SkillTag::Minion);
                         mod.group = m[1].matched ? m[1].str() : "enhanced";
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Steel Vanguard's Dirge (Gear.cpp grantedDews).
    r.push_back(Rule{re(R"(^you have lv\. (\d+) (\w+ dew) and (\w+ dew)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (int i : {2, 3}) {
                             Mod mod = make("GrantDew", ModType::Base, std::stod(m[1].str()));
                             mod.group = m[i].str();
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
}

// The owner's rulings of 2026-12-23 on the fourth set, from clips.
// Coverage pass, 2026-12-26.
static void addCoverageRules12(std::vector<Rule>& r) {
    auto value = [&](const char* pattern, const char* stat, TagMask tags = 0) {
        r.push_back(Rule{re(pattern), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(stat, ModType::Base, std::stod(m[1].str()));
                             mod.requiredTags = tags;
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    auto flag = [&](const char* pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod(stat, out); }});
    };
    // The Wild Barbarian King, the Witch Antelope (EnemyDebuffs.cpp barbarianIntimidation, controlInTurn).
    flag(R"(^inflicts barbarian intimidation on enemies when steep strike hits an enemy$)", "BarbarianIntimidation");
    value(R"(^inflicts paralysis or weaken on enemies within [\d.]+ ?m in turn\. cooldown: ([\d.]+) ?s$)", "ControlInTurn");
    // Serpent Beam (SkillDps.cpp spellCombo).
    flag(R"(^inflicts serpent bind on hit$)", "SerpentBind");
    value(R"(^the time before combo sequence resets is fixed at ([\d.]+) ?s$)", "ComboSequenceReset");
    // Vigilant Guard (tlidb's Vigilance hover): "+1.5% additional damage for the supported skill for every 10% Attack Block Chance
    // or Spell Block Chance, up to +15%". The two add up, as for Crosser (owner, 2026-11-01).
    r.push_back(Rule{re(R"(^vigilance with a shield held$)"), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, 1.5);
                         mod.per = PerStat{.var = "attack or spell block chance", .per = 10.0, .limit = 15.0, .exact = true};
                         mod.conditions.push_back({"holding a shield"});
                         mod.effectStat = "VigilanceEffect";
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Its "+100% Vigilance Effect": by Config "taken damage recently" (owner, 2026-12-26), off on the dummy, which never hits you.
    // ASSUMED: it doubles what the Block Chance gives, the 15% cap included.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% vigilance effect gained by the supported skill if damage was taken in the last [\d.]+ ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("VigilanceEffect", ModType::Increased, std::stod(m[1].str()));
                         mod.conditions.push_back({"taken damage recently"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Charged Pummel: Connected (Channelling.cpp) and Charge Reduction (Attacks.cpp attackParts).
    flag(R"(^the bonus to the max channeled stacks is also applied to the min channeled stacks, but the skill's min channeled stacks will not be affected by other bonuses$)",
         "MaxChannelBonusToMin");
    flag(R"(^gains a buff when the supported skill is at max channeled stacks: demolisher charge is instantly restored the next \d+ times? the skill consumes it$)",
         "DemolisherAtMaxChannel");
    // Spirit Magus supports (load/Minions.cpp loadMagus): Ice Crusher, Agility, Flowing Flames; Engulfing Flames (Troops.cpp magusReaps).
    value(R"(^the enhanced skill of minions summoned by the supported skill will generate (\d+) additional explosions?(?:\(s\))?$)", "MagusEnhancedExplosions");
    value(R"(^([+-][\d.]+) ?s to the strike interval for the ultimate of minions summoned by the supported skill$)", "MagusStrikeInterval");
    flag(R"(^replaces the ultimate of minions summoned by the supported skill with melting explosion$)", "MagusMeltingExplosion");
    value(R"(^minions summoned by the supported skill reap ([\d.]+) ?s of damage over time on critical strikes for every 30% (?:of )?their critical strike damage$)",
          "MagusReapPerCritDamage");
    // A gear affix: "+35% additional Minion Damage when you have 6 Minion(s)", the count rolling 1 to 8. ASSUMED: that many or more.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional minion damage when you have (\d+) minions?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("Damage", ModType::Additional, std::stod(m[1].str())));
                         out.back().requiredTags = bit(SkillTag::Minion);
                         out.back().conditions.push_back({"", false, "minions you have", std::stod(m[2].str())});
                         return true;
                     }});
    // "+20% Critical Strike Damage per recent non-Critical Strike, up to 4 stacks" (Nether King).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% critical strike damage per recent non-critical strike, up to (\d+) stacks?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CritDamage", ModType::Base, std::stod(m[1].str())));
                         out.back().per = PerStat{.var = "non-critical strikes recently", .maxSteps = std::stod(m[2].str()), .exact = true, .random = true};
                         return true;
                     }});
    // The Minions' Skill Area (Module: Punisher counts it).
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% (additional )?(?:minion skill area|skill area (?:of|for) minions)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SkillArea", m[2].matched ? ModType::Additional : ModType::Increased, std::stod(m[1].str())));
                         out.back().requiredTags = bit(SkillTag::Minion);
                         return true;
                     }});
    // A revived memory: "after every 6 cast(s)" is every 6th cast (tlidb /cn/), once 6 of the last 4 s are held (mechanics/Counts.cpp).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% attack speed for every main attack skill cast recently\. stacks up to (\d+) times?\. at max stacks, this skill is guaranteed to deal double damage after every (\d+) casts? of the main attack skill \(except sentry and channeled skills\)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AttackSpeed", ModType::Increased, std::stod(m[1].str())));
                         out.back().per = PerStat{.var = "main attack skill casts recently", .maxSteps = std::stod(m[2].str()), .exact = true};
                         out.push_back(make("DoubleDamageEveryCasts", ModType::Base, std::stod(m[3].str())));
                         out.back().group = m[2].str();
                         return true;
                     }});
    // Dual Onslaught (While Dual Wielding): the casts take turns, so every second one has each bonus. The damage is averaged here, the
    // speed in Speed.cpp alternateCasts.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% attack and cast speed for every 1st cast(?: of the supported skill)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AlternateCastSpeed", ModType::Base, std::stod(m[1].str())));
                         out.back().conditions.push_back({"dual wielding"});
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage and \+?([\d.]+)% skill area for every 2nd cast(?: of the supported skill)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("Damage", ModType::Additional, std::stod(m[1].str()) / 2.0));
                         out.push_back(make("SkillArea", ModType::Increased, std::stod(m[2].str()) / 2.0));
                         for (Mod& mod : out) mod.conditions.push_back({"dual wielding"});
                         return true;
                     }});
    // Dazzling Bloom: the most of it on the dummy, an Elite (owner, 2026-12-29). ASSUMED: none on a normal enemy.
    r.push_back(Rule{re(R"(^(?:while the skill lasts, )?spirit magi deal higher damage to rarer enemies, up to \+?([\d.]+)%? additional damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags |= bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
                         mod.conditions.push_back({"not fighting an elite", true});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Harvest Time (Troops.cpp rotate, load/Minions.cpp); the duration's group is the Stage it needs.
    value(R"(^minions summoned by the supported skill prepare the empower skill every ([\d.]+) ?s$)", "MagusEmpowerPrepared");
    r.push_back(Rule{re(R"(^when minions summoned by the supported skill are at stage (\d) or higher, \+?([\d.]+)% additional empower duration for them$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("MagusEmpowerDuration", ModType::Base, std::stod(m[2].str()));
                         mod.group = m[1].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Summon Frost Magus: Vengeance (Magi.cpp magusTraits, empowerTriggers).
    flag(R"(^minions summoned by the supported skill can no longer actively use empower skills$)", "MagusNoActiveEmpower");
    value(R"(^([\d.]+)% of the bonus and additional bonus to cooldown recovery speed is also applied to the cooldown recovery speed of minions summoned by the supported skill$)",
          "MagusOwnerCooldownRecovery");
    value(R"(^when a minion summoned by the supported skill takes damage, triggers its empower skill\. cooldown: ([\d.]+) ?s$)", "MagusEmpowerWhenDamaged");
    // Summon Spider Tank: Steamroll (Troops.cpp).
    value(R"(^pulse damage is ([\d.]+)% of projectile damage$)", "SteamrollPulse");
    // A Vorax neck: Terra Charges on using any Terra Skill, as Swift Action gives its own (Terra.cpp).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% chance to gain (\d+) charge stacks? when using a terra skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TerraChargeOnCast", ModType::Base, std::min(100.0, std::stod(m[1].str())) / 100.0 * std::stod(m[2].str()));
                         mod.requiredTags = bit(SkillTag::Terra);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Selena's [Ceaseless Tide] (Speed.cpp loudSongState).
    flag(R"(^the loud song state also counts in bard$)", "LoudSongInBard");
    // Ring of Ice: Cascade (Speed.cpp triggeredCasts).
    value(R"(^when the supported skill hits an enemy, there is a chance to generate an icy ring at up to 1 location where enemies are hit\. this chance is equal to ([\d.]+)% of the chance of triggering an icy ring on defeat\..*$)",
          "IcyRingOnHit");
}

static void addCoverageRules11(std::vector<Rule>& r) {
    auto value = [&](const char* pattern, const char* stat, ModType type = ModType::Base) {
        r.push_back(Rule{re(pattern), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(stat, type, std::stod(m[1].str())));
                             return true;
                         }});
    };
    auto flag = [&](const char* pattern, const char* stat) {
        r.push_back(Rule{re(pattern), [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod(stat, out); }});
    };
    // Frost Impact: a Frost-Seal on the Frozen enemy gives the charge back (Attacks.cpp attackParts).
    flag(R"(^in any situation, when inflicting freeze, if this skill doesn't have demolisher charge, it immediately gains demolisher charge(?:\. interval: ?[\d.]+ ?s)?$)",
         "DemolisherOnFreeze");
    value(R"(^\+?(\d+) max electric field quantity$)", "MaxElectricFields");
    // Hammer of Ash: Quickfire (Ailments.cpp addAilments).
    value(R"(^ember projectiles leave a burning terra on the ground after exploding\. the effective speed of ignite increases by ([\d.]+)% for enemies on the burning terra$)",
          "IgniteSpeedOnTerra");
    // Lightning Beam's Thunderbolts (Hit.cpp thunderbolts).
    value(R"(^every (\d+) times?(?:\(s\))? this skill is cast, generates a thunderbolt around the caster that follows the caster$)", "ThunderboltEvery");
    value(R"(^this skill generates up to (\d+) thunderbolts?(?:\(s\))?$)", "MaxThunderbolts");
    value(R"(^the thunderbolts last for ([\d.]+) ?s$)", "ThunderboltSeconds");
    value(R"(^for every \+?1 beams?(?:\(s\))?, increases this skill's thunderbolt generation upper limit by \+?(\d+)$)", "ThunderboltsPerBeam");
    flag(R"(^another thunderbolt will be generated after the thunderbolt generated(?: by the supported skill)? vanishes\. the thunderbolt generated by this effect will not generate any more thunderbolts$)",
         "ThunderboltAgain");
    r.push_back(Rule{re(R"(^thunderbolts generated after (?:the supported skill's )?initial thunderbolts vanish do not count toward the base max thunderbolt quantity\. this effect can only generate up to (\d+) thunderbolts, and additionally -([\d.]+)% to their duration$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ThunderboltsUncounted", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();   // the Duration they lose, in %
                         out.push_back(std::move(mod));
                         return true;
                     }});
    flag(R"(^(?:the supported skill's )?thunderbolts follow the character and do not actively attack\. when you use the supported skill, the supported skill's thunderbolt launches a lightning beam at the target for 1 ?s$)",
         "ThunderboltSalvo");
}

static void addCoverageRules9(std::vector<Rule>& r) {
    auto value = [&](const char* pattern, const char* stat, ModType type, std::vector<Condition> conditions = {}, TagMask tags = 0) {
        r.push_back(Rule{re(pattern), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(stat, type, std::stod(m[1].str()));
                             mod.conditions = conditions;
                             mod.requiredTags = tags;
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    auto per = [&](const char* pattern, const char* stat, PerStat steps, TagMask tags = 0) {   // m[1] the value, m[2] the most steps
        r.push_back(Rule{re(pattern), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(stat, ModType::Additional, std::stod(m[1].str()));
                             mod.per = steps;
                             if (m.size() > 2 && m[2].matched) mod.per->maxSteps = std::stod(m[2].str());
                             mod.requiredTags = tags;
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    // Valkyrie's Night Patrol (Buffs.cpp valkyriesHymn).
    value(R"(^gains 1 stack of valkyrie's hymn for every ([\d.]+)% max mana consumed$)", "ValkyriesHymnSource", ModType::Base);
    value(R"(^\+?(\d+) max valkyrie's hymn stacks$)", "MaxValkyriesHymn", ModType::Base);
    // Howling Gale: Rapid Sweep (Channelling.cpp channelledSpell's skill; the seconds are set in galeSeconds).
    per(R"(^\+?([\d.]+)% additional damage for every 1 ?s the gale of the skill lasts\. stacks up to (\d+) times?(?:\(s\))?\. for every channeled stack this skill loses, .*$)",
        "Damage", PerStat{.var = "gale seconds"});
    // Haunting Abomination: Misdeeds (Terra.cpp terraExpansion).
    per(R"(^additionally increases this skill's damage when the supported skill's terra expands: \+?([\d.]+)% additional damage for every 1 ?s the expansion lasts$)",
        "Damage", PerStat{.var = "terra expansion seconds", .exact = true});
    // Frost Terra: Cohesion.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage and -([\d.]+)% skill area for the terra created by the supported skill every [\d.]+ ?s\. stacks up to (\d+) times?(?:\(s\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod damage = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         Mod area = make("SkillArea", ModType::Increased, -std::stod(m[2].str()));
                         for (Mod* mod : {&damage, &area}) {
                             mod->per = PerStat{.var = "stacks", .maxSteps = std::stod(m[3].str())};
                             out.push_back(std::move(*mod));
                         }
                         return true;
                     }});
    // Split Firebolt: Split and Focal Point (Projectiles.cpp smallFireballs).
    value(R"(^\+?(\d+) to the quantity of forked small fireballs$)", "SmallFireballs", ModType::Base);
    per(R"(^\+?([\d.]+)% additional hit damage for large fireballs for every 1 forked small fireball(?:\(s\))? the supported skill has$)", "HitDamage",
        PerStat{.var = "forked small fireballs"});
    // Fire Burst: Converge: the casts Violent Blast triggers explode again (Projectiles.cpp convergeExplosions).
    value(R"(^when the supported skill is triggered by its own critical strike, explodes (\d+) additional times?(?:\(s\))?$)", "CritTriggerExplosions",
          ModType::Base);
    // Corrosion Focus: Splash: "every +2 ... 1 additional ..., up to 2" (Projectiles.cpp projectileCount).
    r.push_back(Rule{re(R"(^for every \+?(\d+) to projectile quantity, the supported skill launches (\d+) additional projectiles?(?:\(s\))?, up to (\d+) additional projectiles?(?:\(s\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ProjectilePerQuantity", ModType::Base, std::stod(m[2].str()));
                         mod.group = m[1].str() + "|" + m[3].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    value(R"(^corrosion orb's shotgun effect falloff coefficient is ([\d.]+)%$)", "ShotgunFalloff", ModType::Base);
    // Ice Focus' canvas (SkillDps.cpp focusStorm).
    value(R"(^\+?([\d.]+)% additional focus pts consumed$)", "FocusPtsConsumed", ModType::Additional);
    value(R"(^the bonus and additional bonus to cast speed are also applied to the interval of glacial spikes generated by the supported skill, up to ([\d.]+)%$)",
          "FocusIntervalCastSpeed", ModType::Base);
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional skill area and \+?([\d.]+)% additional damage every second(?: for the supported skill)? while the ice storm lasts\. stacks up to (\d+) times?(?:\(s\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod area = make("SkillArea", ModType::Additional, std::stod(m[1].str()));
                         Mod damage = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         for (Mod* mod : {&area, &damage}) {
                             mod->per = PerStat{.var = "ice storm seconds", .maxSteps = std::stod(m[3].str()), .exact = true};
                             out.push_back(std::move(*mod));
                         }
                         return true;
                     }});
    // Modularization: Calibrate: your hits (load/Skills.cpp otherSkillsHits) over 2 s.
    per(R"(^for each hit the summoner landed in the last 2 ?s, \+?([\d.]+)% additional damage for minions summoned by the supported skill\. stacks up to (\d+) times?(?:\(s\))?$)",
        "Damage", PerStat{.var = "your hits in the last 2 s"}, bit(SkillTag::Minion));
    // Fury Program: nothing hurts a Minion on the dummy, so only with the Config switch.
    value(R"(^\+?([\d.]+)% additional damage when a minion summoned by this skill is at low life$)", "Damage", ModType::Additional,
          {{"minion at low life"}}, bit(SkillTag::Minion));
    // The owner's rulings of 2026-12-23 on this pass' questions. Hail Mary (Terra.cpp eruptions).
    r.push_back(Rule{re(R"(^(?:the supported skill )?no longer deals damage once at intervals\. instead, it launches 1 additional high-damage batter\b.*?batter deals \+?([\d.]+)% additional hit damage.*$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("HailMaryBatter", ModType::Base, 1.0));
                         out.push_back(make("HitDamage", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    value(R"(^the supported skill's projectiles always penetrate their targets and cause (\d+) additional explosions?(?:\(s\))?$)", "BlastQuakeExplosions",
          ModType::Base);
    r.push_back(Rule{re(R"(^when the supported skill casts a steep strike, there is a ([\d.]+)% chance to launch a circular attack\. for every (\d+) max mana, \+?([\d.]+)% to the trigger chance of this effect, up to \+?([\d.]+)%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("LunarRingChance", ModType::Base, std::stod(m[1].str())));
                         Mod mod = make("LunarRingChance", ModType::Base, std::stod(m[3].str()));
                         mod.per = PerStat{.var = "max mana", .per = std::stod(m[2].str()), .limit = std::stod(m[4].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Rat Guard: there 5 s of every 10 s, at a random spot, so half the time (its other line).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional spell damage for allies within a certain area of the rat guard$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()) * 0.5);
                         mod.requiredTags = bit(SkillTag::Spell);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Crosser (Defence.cpp): the block chance rolled twice.
    r.push_back(Rule{re(R"(^block lucky when tenacity blessing is active$)"), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlockLucky", ModType::Base, 1.0));
                         return true;
                     }});
    // Dual Kismet: Mighty Arrow: Projectile Duration has no effect on damage.
    value(R"(^([+-]?[\d.]+)% additional projectile speed and [+-]?[\d.]+% projectile duration$)", "ProjectileSpeed", ModType::Additional);
}

// Lines the coverage pass of 2026-12-26 found passed over as having no effect: every Minion's own, and canvas supports'
// debuffs on the enemy.
static void addMinionGapRules(std::vector<Rule>& r) {
    constexpr TagMask kMagi = bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
    auto stat = [&](const char* pattern, const char* name, ModType type, TagMask tags, std::optional<PerStat> per = {}, DamageTypeMask types = 0,
                    const char* flag = "", const char* group = "") {
        r.push_back(Rule{re(pattern), [=, flag = std::string(flag), group = std::string(group)](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(name, type, std::stod(m[1].str()));
                             mod.requiredTags = tags;
                             mod.damageTypes = types;
                             mod.per = per;
                             mod.group = group;
                             if (!flag.empty()) mod.conditions.push_back({flag});
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    constexpr TagMask kMinion = bit(SkillTag::Minion);
    // God of Machines' talents (load/Minions.cpp sets the switch) and Dark Advance (Troops.cpp minionCounts).
    stat(R"(^\+?([\d.]+)% minion damage if a synthetic troop skill has been cast recently$)", "Damage", ModType::Increased, kMinion, {}, 0,
         "synthetic troop skill cast recently");
    stat(R"(^\+?([\d.]+)% additional minion damage if a synthetic troop skill has been cast recently$)", "Damage", ModType::Additional, kMinion, {}, 0,
         "synthetic troop skill cast recently");
    stat(R"(^\+?([\d.]+)% additional minion damage if a dark gate has been cast recently$)", "Damage", ModType::Additional, kMinion,
         PerStat{.var = "dark gate recently uptime", .exact = true});
    // Focus Fire and Shriek: a buff on the troops for 2 s after each Dark Gate (Troops.cpp darkGateBuff). Shriek's card leaves
    // out the "%" ("+23 additional damage", the Chinese card too): +23% additional (owner, 2026-12-29: likely).
    stat(R"(^while the buff is active, \+?([\d.]+)%? base damage coefficient for subsequent effects of shotgun effect for high energy beam of minions summoned by the supported skill$)",
         "DarkGateBuffBeamCoefficient", ModType::Base, 0);
    stat(R"(^when casting dark gate, minions summoned by the supported skill gain a buff for ([\d.]+) ?s$)", "DarkGateBuffSeconds", ModType::Base, 0);
    stat(R"(^while the buff is active, \+?([\d.]+)%? additional damage for minions summoned by the supported skill$)", "DarkGateBuffDamage",
         ModType::Additional, 0);
    r.push_back(Rule{re(R"(^while the buff is active, \+?([\d.]+)% additional (damage|attack speed) for minions summoned by the supported skill for every 1 command the summoner has, stacking up to (\d+) times?(?:\(s\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make(m[2].str() == "damage" ? "DarkGateBuffDamage" : "DarkGateBuffAttackSpeed", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "command", .maxSteps = std::stod(m[3].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Dual Kismets: Mechanical Tree and Queen Ant ("(multiplies)", up to 3). Its Ailment Damage dealt by Ultimate goes with it.
    stat(R"(^\+?([\d.]+)% additional spirit magi damage for every synthetic troop$)", "Damage", ModType::Additional, kMagi,
         PerStat{.var = "synthetic troops in map"});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional ultimate damage and ailment damage dealt by ultimate(?: \(multiplies\))? for all spirit magi for every ultimate used by a spirit magus recently(?:\. stacks up to (\d+) times?(?:\(s\))?)?\.?$)"),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = kMagi | bit(SkillTag::Ultimate);
                         mod.per = PerStat{.var = "ultimates used recently", .multiplies = true, .maxSteps = m[2].matched ? std::stod(m[2].str()) : 3.0, .exact = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Summon Rock Magus: Forging: its Ultimate's cooldown and a stack for each use of the last 6 s.
    r.push_back(Rule{re(R"(^for each time minions summoned by the supported skill use their ultimate, \+?([\d.]+)% additional hit damage(?: \(multiplies\))? for their ultimate(?:\. lasts for 6 ?s)?(?:\. stacks up to (\d+) times?(?:\(s\))?)?\.?$)"),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("HitDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = kMagi | bit(SkillTag::Ultimate);
                         mod.per = PerStat{.var = "own ultimates in the last 6 s", .multiplies = true, .maxSteps = m[2].matched ? std::stod(m[2].str()) : 3.0, .exact = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    stat(R"(^\+?([\d.]+)% additional cooldown recovery speed for the ultimate of minions summoned by the supported skill$)", "CooldownRecoverySpeed",
         ModType::Additional, kMagi | bit(SkillTag::Ultimate));
    // Contained Mind, Kismet: Green Shoot, Servant Cooldown.
    stat(R"(^\+?([\d.]+)% additional cooldown recovery speed for minions$)", "CooldownRecoverySpeed", ModType::Additional, kMinion);
    stat(R"(^spirit magi \+?([\d.]+)% cooldown recovery speed$)", "CooldownRecoverySpeed", ModType::Increased, kMagi);
    stat(R"(^spirit magi's skill cooldown recovery speed \+?([\d.]+)%$)", "CooldownRecoverySpeed", ModType::Increased, kMagi);
    // Talons of Abyss' second line.
    r.push_back(Rule{re(R"(^for every (\d+) growth a spirit magus has, it \+?([\d.]+)% additional ultimate attack and cast speed$)"),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Speed", ModType::Additional, std::stod(m[2].str()));
                         mod.requiredTags = kMagi | bit(SkillTag::Ultimate);
                         mod.per = PerStat{.var = "spirit magus growth", .per = std::stod(m[1].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Summon Thunder Magus: Heavy Arrow (load/Minions.cpp), Module: Ichi Storm (Troops.cpp minionCounts).
    stat(R"(^when minions summoned by the supported skill are at stage 5 or higher and are empowered, \+?(\d+) base projectile quantity for their enhanced skill$)",
         "MagusEmpoweredProjectiles", ModType::Base, kMagi);
    stat(R"(^([\d.]+)% of the projectile speed bonus of minions summoned by this skill is also applied to the additional bonus for projectile damage$)",
         "MinionProjectileSpeedToDamage", ModType::Base, kMinion);
    // Modularization: Cluster: each of the Module's minions gives it to all of yours (addLine, Build.cpp, counts them).
    stat(R"(^\+?([\d.]+)% additional minion damage for the summoner for every minion summoned by the supported skill$)", "MinionDamagePerSummoned",
         ModType::Additional, kMinion);
    // A Critical Strike of a Minion's (Spirit Rings, Vorax limbs): yours for as long as you have Minions out.
    for (const auto& [pattern, flag] : {std::pair{R"(^gains attack aggression when minions land a critical strike$)", "GainAttackAggression"},
                                        {R"(^gains spell aggression when minion spells land a critical strike$)", "GainSpellAggression"},
                                        {R"(^gains hasten when minions land a critical strike$)", "Hasten"}})
        r.push_back(Rule{re(pattern), [name = flag](const std::smatch&, std::vector<Mod>& out, std::string&) {
                             flagMod(name, out, "summons minions");
                             return true;
                         }});
    // Debuffs on the enemy. Scorched Earth: the dummy stands in the Flame Terra. Feud: the dummy is the Terra's target (its
    // bonus per enemy defeated does nothing). Infection: ASSUMED always up. Spontaneous Combustion: once something Reaps.
    stat(R"(^\+?([\d.]+)% additional fire damage taken for enemies standing in .*burning terra$)", "DamageTaken", ModType::Additional, 0, {},
         bit(DamageType::Fire));
    stat(R"(^\+?([\d.]+)% additional damage taken by the enemy selected(?: by the supported skill)?$)", "DamageTaken", ModType::Additional, 0);
    stat(R"(^-([\d.]+)% elemental and erosion resistance for enemies when the supported skill hits(?:\. lasts for [\d.]+ ?s)?$)", "Penetration",
         ModType::Base, 0, {}, bit(DamageType::Fire) | bit(DamageType::Cold) | bit(DamageType::Lightning) | bit(DamageType::Erosion), "", kEnemyDebuffGroup);
    stat(R"(^after reaping an enemy on a fire terra, \+?([\d.]+)% additional damage taken by this enemy until it leaves the fire terra$)", "DamageTaken",
         ModType::Additional, 0, {}, 0, "reaped on a fire terra");
    // Sluggish Elder and its kind: read as Fueling's "fixed at" (ModParserWholeHeroes.cpp).
    stat(R"(^minions summoned by this skill fix the erosion resistance of nearby enemies within [\d.]+ ?m at ([\d.]+)$)", "EnemyResistanceFixed",
         ModType::Base, 0, {}, bit(DamageType::Erosion));
}

// Lines once passed over as "no effect" (coverage, thirteenth set, 2026-12-26): what you take from your own gear, how long Blessings
// and Empower and Defensive Skills last, and Attack Aggression from defeats.
static void addOwnDamageAndDurationRules(std::vector<Rule>& r) {
    const auto grouped = [&r](const char* pattern, const char* stat, ModType type, std::string group, Condition when = {}) {
        r.push_back(Rule{re(pattern), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                             Mod mod = make(stat, type, std::stod(m[1].str()));
                             mod.group = group + (m.size() > 2 ? m[2].str() : std::string());
                             if (!when.flag.empty()) mod.conditions.push_back(when);
                             out.push_back(std::move(mod));
                             return true;
                         }});
    };
    // Recklessness: with its "for every 1% Life lost", the Life swing (SkillDps.cpp).
    grouped(R"(^([\d.]+)% of current life will be consumed when the supported skill is cast$)", "LifeConsumedPerCast", ModType::Base, "");
    // Damage to yourself (Defence.cpp setLosses, addOwnDamage; the True Damage ones: ModParserRecovery.cpp). Incorrect Arbitration; Shadow Dance and Illusory
    // Chimera (group: s between two stacks); Dual Kismet: Spirit Orb, 5 orbs of 50-100 Physical Damage every 0.5 s (tlidb hover).
    grouped(R"(^inflicts trauma that deals ([\d.]+) damage on yourself on critical strike$)", "OwnTrauma", ModType::Base, "");
    grouped(R"(^gains 1 stack of wilt with ([\d.]+) base damage every ([\d.]+) ?s when there is an elite in proximity$)", "OwnWilt", ModType::Base, "",
            {"not fighting an elite", true});
    r.push_back(Rule{re(R"(^gains void orbs every [\d.]+ ?s while standing still\. stacks up to (\d+) times?(?:\(s\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         constexpr double kOrbDamage = 75.0, kOrbSeconds = 0.5;
                         out.push_back(make("OwnVoidOrbs", ModType::Base, std::stod(m[1].str()) * kOrbDamage / kOrbSeconds));
                         out.back().conditions.push_back({"standing still while attacking"});
                         return true;
                     }});
    // StackLoss.cpp, Blessings.cpp generation. group: the Blessing, or empty for all.
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% (additional )?(?:(focus|agility|tenacity) )?blessing duration$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingDuration", m[2].matched ? ModType::Additional : ModType::Increased, std::stod(m[1].str()));
                         if (m[3].matched) mod.group = capitalised(m[3].str());
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% chance to get the max stacks of (focus|agility|tenacity) blessing when (?:focus|agility|tenacity) blessing is gained$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingGainMaxChance", ModType::Base, std::stod(m[1].str()));
                         mod.group = capitalised(m[2].str());
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Multi-Coupling Equation (load/Skills.cpp empowerUptime).
    grouped(R"(^\+?([\d.]+)% empower and defensive skill effect duration$)", "EmpowerDefensiveDuration", ModType::Increased, "");
    grouped(R"(^\+?([\d.]+)% chance to gain attack aggression on defeat$)", "AttackAggressionOnDefeat", ModType::Base, "");   // Buffs.cpp
    grouped(R"(^\+?([\d.]+)% cooldown recovery speed for restoration skills$)", "RestorationCooldownRecovery", ModType::Increased, "");   // Elixirs.cpp
}

void addMinionLineRules(std::vector<Rule>& r) {
    addMinionGapRules(r);
    addFortifyAndMinionBlessingRules(r);
    addPassedOverRules(r);
    addMobilityAndDefeatRules(r);
    addMovementRules(r);
    addOwnDamageAndDurationRules(r);
    addFollowerDebuffRules(r);
    addCoverageRules12(r);
    addCoverageRules11(r);
    addCoverageRules10(r);
    addCoverageRules9(r);
    addCoverageRules8(r);
    addCoverageRules7(r);
    addCoverageRules5(r);
    addCoverageRules6(r);
    addMagusTriggerRules(r);
    addSplitRules(r);
    addMarkedRainRules(r);
    addQuickSupportRules(r);
    addQuickSupportRules2(r);
    addGroundshakerRules(r);
    addTriggerAndTroopRules(r);
    addSkillMechanicRules(r);
    addMagusAndFocusRules(r);
}

} // namespace tob::parser
