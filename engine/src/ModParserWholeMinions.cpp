// wholeLineRules(), third part (ModParserLine.cpp tries the parts in order; the first rule that matches wins).
// Gear triggers, then the owner's rulings of 2026-11-03: movement, returning projectiles, Beams, Synthetic Troops,
// Command and Overload, Spirit Magi and Growth, minion lines, Blur sources, Focus skills, Fervor, fixed values and
// restrictions.

#include "ModParserInternal.h"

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
    r.push_back(Rule{re(R"(^triggers lv\. (?:\(?)?(\d+)(?:[-–]\d+\))? (.+?) when moving(?:\. cooldown: ?([\d.]+) ?s)?$)"),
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
    // the Stage lines of Harvest Time. "Prepare the Empower Skill every 5 s" stays out until ruled.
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
    // "Fixed at" sets the base value; bonuses still scale it (owner, 2026-11-03: Demons' Touch, Death's Touch).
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
    // Grenade: "The max Split Quantity of the supported skill is 3".
    value(R"(^the max split quantity(?: of the supported skill)? is (\d+)$)", "SplitQuantityMax");
    // Projectile Split: "+50% chance to +2 Split Quantity for that cast": on average the chance x the Splits (ASSUMED).
    r.push_back(Rule{re(R"(^when casting the supported skill, \+?([\d.]+)% chance to \+(\d+) split quantity for that cast$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SplitQuantity", ModType::Base,
                                            std::min(100.0, std::stod(m[1].str())) / 100.0 * std::stod(m[2].str())));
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
    // (CalcContext::stormAge).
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

void addMinionLineRules(std::vector<Rule>& r) {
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
