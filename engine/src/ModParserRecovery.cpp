// What gives your Life, Energy Shield and Mana back, read whole as written (ModParserRaw.cpp tries these with its own):
// restores with what brings them, and the Life Regeneration and Regain lines with a condition of their own.
//
// A restore is one "Restore" mod for each pool: its value is a % (or points), its group
// "<life|shield|mana>|<max|missing|flat>|<need>|<interval>" (Defence.cpp setRestores). Left inert: what needs an enemy
// defeated (the dummy and the hits worked out have none), and effects that fall off. Restoration Skills' own heals are read
// off their cards (load/Skills.cpp).

#include "ModParserInternal.h"

#include <algorithm>
#include <format>
#include <utility>

namespace tob::parser {

namespace {

const std::string kValue = R"(\(?(?:[\d.]+–)?([\d.]+)\)?)";
const std::string kEnd = R"((?: ?\(max active divinity: \d+\))?\.?$)";

// The wording of what brings a restore, and its name in the group. "Time" comes every interval by itself.
struct Trigger {
    const char* text;
    const char* need;
};
constexpr Trigger kTriggers[] = {
    {"per second", "Time"},
    {"per second while moving", "Moving"},
    {"per second while the skill lasts", "Time"},   // the follower's Life Tonic, at its share of the time
    {"when casting this skill if you are at low life", "Low"},   // its other line. ASSUMED: it is cast as you get there
    {"when not at full life", "Time"},
    {"when using skills", "Use"},
    {"when casting a spell skill", "Spell"},
    {"on attack critical strike", "Crit"},
    {"when a sentry lands a critical strike", "SentryCrit"},
    {"when consuming spell burst", "SpellBurst"},
    {"on block", "Block"},
    {"when blocking", "Block"},
    {"when taking hit damage", "HitTaken"},
    {"at low life", "Low"},
    {"when at low life", "Low"},
    {"and knocks back nearby enemies when at low life", "Low"},
    {"when suffer a severe injury", "Severe"},
    {"when suffering a severe injury", "Severe"},
    {"when summon skills are used", "Summon"},
    {"when taking a severe injury", "Severe"},   // Resilient
    {"when gaining torment", "Torment"},
    // Config "enemies defeated per second"; the dummy is never defeated. ASSUMED: each one defeated is Desecrated, or in Purgatory.
    {"on defeat", "Defeat"},
    {"when defeating an enemy", "Defeat"},
    {"to you and nearby allies when defeating an enemy", "Defeat"},
    {"when defeating a desecrated target", "Defeat"},
    {"when defeating enemies within the range of purgatory", "Defeat"},
};

// The triggers known, for the pattern: any other wording stays with the later rules.
std::string triggerWords() {
    std::string out;
    for (const Trigger& t : kTriggers) out += (out.empty() ? "" : "|") + std::string(t.text);
    return out;
}

bool restores(const std::smatch& m, std::vector<Mod>& out, std::string&) {
    // 1 chance, 2 value, 3 %, 4 "max" / "missing", 5 pools, 6 trigger, 7 interval
    const std::string trigger = m[6].str();
    const Trigger* found = std::ranges::find_if(kTriggers, [&](const Trigger& t) { return trigger == t.text; });
    const std::string pools = m[5].str(), need = found->need == std::string("Moving") ? "Time" : found->need;
    const double chance = m[1].matched ? std::stod(m[1].str()) / 100.0 : 1.0;   // on average
    const std::string of = !m[3].matched ? "flat" : m[4].str().starts_with("missing") ? "missing" : "max";
    const std::string interval = m[7].matched ? m[7].str() : trigger.starts_with("per second") ? "1" : "0";
    for (const auto& [word, pool] : {std::pair{"life", "life"}, {"energy shield", "shield"}, {"mana", "mana"}}) {
        if (!contains(pools, word)) continue;
        Mod mod = make("Restore", ModType::Base, std::stod(m[2].str()) * chance);
        mod.group = std::format("{}|{}|{}|{}", pool, of, need, interval);
        if (found->need == std::string("Moving")) mod.conditions.push_back({"moving while attacking"});
        out.push_back(std::move(mod));
    }
    return true;
}

// What your own lines take: "PoolLoss" mods, their group "<life|shield|mana|damage>|<max|current|flat>|<need>|<interval>" (Defence.cpp
// setLosses; "damage" is damage you take, not Life you lose).
Mod poolLoss(const char* pool, const char* of, const char* need, const std::string& interval, const std::string& value) {
    Mod mod = make("PoolLoss", ModType::Base, std::stod(value));
    mod.group = std::format("{}|{}|{}|{}", pool, of, need, interval);
    return mod;
}

void addLossRules(std::vector<Rule>& r) {
    r.push_back(Rule{re("^spends " + kValue + "% life and mana on defeat" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* pool : {"life", "mana"}) out.push_back(poolLoss(pool, "max", "Defeat", "0", m[1].str()));   // ASSUMED: of the max
                         return true;
                     }});
    r.push_back(Rule{re("^loses " + kValue + " life and " + kValue + " energy shield every second" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(poolLoss("life", "flat", "Time", "1", m[1].str()));
                         out.push_back(poolLoss("shield", "flat", "Time", "1", m[2].str()));
                         return true;
                     }});
    // Burst of Anger; Druid's Dirge ("of current").
    r.push_back(Rule{re("^(?:while this skill lasts, )?loses " + kValue + "% (?:of )?(max|current) life and (?:max )?energy shield (?:every|per) second" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const char* of = m[2].str() == "max" ? "max" : "current";
                         for (const char* pool : {"life", "shield"}) out.push_back(poolLoss(pool, of, "Time", "1", m[1].str()));
                         return true;
                     }});
    r.push_back(Rule{re("^loses " + kValue + "% current life and energy shield when inflicting wilt\\. interval: ?([\\d.]+) ?s" + kEnd),   // Chaos Abyss
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* pool : {"life", "shield"}) out.push_back(poolLoss(pool, "current", "Wilt", m[2].str(), m[1].str()));
                         return true;
                     }});
    r.push_back(Rule{re("^at full energy shield, loses " + kValue + "% of max energy shield" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(poolLoss("shield", "max", "Full", "0", m[1].str()));   // Magister's Dirge
                         return true;
                     }});
    r.push_back(Rule{re("^consumes " + kValue + "% of max life and inflicts [\\d.]+ affliction to nearby enemies when at full life\\. interval: ?([\\d.]+) ?s" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {   // Strange Snow
                         out.push_back(poolLoss("life", "max", "Full", m[2].str(), m[1].str()));
                         return true;
                     }});
    r.push_back(Rule{re("^loses " + kValue + "% max life and energy shield when whimsy explosion hits yourself" + kEnd),   // Trouble Maker
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* pool : {"life", "shield"}) out.push_back(poolLoss(pool, "max", "Whimsy", "0", m[1].str()));
                         return true;
                     }});
    r.push_back(Rule{re("^loses " + kValue + " life on hit" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {   // Plain Echo
                         out.push_back(poolLoss("life", "flat", "Hit", "0", m[1].str()));
                         return true;
                     }});
    r.push_back(Rule{re("^you take " + kValue + " secondary physical damage when blocking" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {   // Arcane Shield
                         out.push_back(poolLoss("damage", "flat", "Block", "0", m[1].str()));
                         return true;
                     }});
    r.push_back(Rule{re("^(?:\\[[^\\]]+\\] ?)?takes " + kValue + " true damage when casting a skill\\. interval: ?([\\d.]+) ?s" + kEnd),   // Rotted Taboo
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(poolLoss("damage", "flat", "Cast", m[2].str(), m[1].str()));
                         return true;
                     }});
    r.push_back(Rule{re("^takes " + kValue + " true damage every ([\\d.]+) ?s" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {   // Chest Armors
                         out.push_back(poolLoss("damage", "flat", "Time", m[2].str(), m[1].str()));
                         return true;
                     }});
}

// What a skill or its Terra gives and takes while you use it (Defence.cpp ownSkills): asked as that skill.
void addSkillStateRules(std::vector<Rule>& r) {
    // ASSUMED: Spell Burst charges all fight; it does nothing without one.
    r.push_back(Rule{re("^regenerates " + kValue + "% of life per second when spell burst is charging" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("LifeRegenPct", ModType::Base, std::stod(m[1].str())));
                         out.back().conditions.push_back({{}, false, "max spell burst", 1.0});
                         return true;
                     }});
    auto restore = [](const char* group, const std::string& value) {
        Mod mod = make("Restore", ModType::Base, std::stod(value));
        mod.group = group;
        return mod;
    };
    r.push_back(Rule{re("^restores " + kValue + "% energy shield per second while spell burst is charging" + kEnd), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(restore("shield|max|Time|1", m[1].str()));
                         out.back().conditions.push_back({{}, false, "max spell burst", 1.0});
                         return true;
                     }});
    // Snow Shell, and the follower's Terrain Cover.
    r.push_back(Rule{re("^when (?:you and your allies are|the follower and allies are) on a terra spawned by (?:the supported|this) skill, " + kValue + "% max energy shield will be restored per second" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(restore("shield|max|Terra|1", m[1].str()));
                         return true;
                     }});
    // Mind Control: its one link on the dummy.
    r.push_back(Rule{re("^" + kValue + "% max life per second per link" + kEnd), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(restore("life|max|Link|1", m[1].str()));
                         return true;
                     }});
    // Dangerous Runaway.
    r.push_back(Rule{re("^when throwing bombs, restores " + kValue + "% max life and max energy shield\\. interval: ?([\\d.]+)(?: ?s)?" + kEnd), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const std::string pool : {"life", "shield"}) out.push_back(restore((pool + "|max|Bomb|" + m[2].str()).c_str(), m[1].str()));
                         return true;
                     }});
    // Thornfield and its Retribution. "Of Max Life and Energy Shield": of the two together.
    r.push_back(Rule{re("^you take true damage equal to " + kValue + "% of max life and energy shield every second (?:while this skill's terra is active|if you are inside the supported skill's terra)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(poolLoss("damage", "pools", "Terra", "1", m[1].str()));
                         return true;
                     }});
}

Mod regeneration(const char* stat, ModType type, const std::string& sign, const std::string& value) {
    return make(stat, type, (sign == "-" ? -1.0 : 1.0) * std::stod(value));
}

} // namespace

void addRecoveryRules(std::vector<Rule>& r) {
    addLossRules(r);
    addSkillStateRules(r);
    // Not those with rules of their own: Mana alone (ModParserRaw.cpp) and Sentinel's on Block (ModParserRulesDefence.cpp).
    r.push_back(Rule{re("^(?!restores [^ ]+ mana )(?!restores [^ ]+ missing life and energy shield when blocking)"
                        "(?:instantly |while selves of all realms is active and for [\\d.]+ ?s after its effect ends, )?"   // Selves: always up (owner, 2026-12-22)
                        "(?:([\\d.]+)% chance to )?restores? " + kValue + "(%)? (?:of )?((?:max |missing )?)"
                        "((?:max )?(?:life|energy shield|mana)(?:, energy shield, and mana| and (?:max )?(?:energy shield|mana))?) "
                        "(" + triggerWords() + ")(?:\\. interval: ?([\\d.]+) ?s)?" + kEnd), restores});
    r.push_back(Rule{re("^minions summoned by this skill grant " + kValue + "% life regeneration to you and allies" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("LifeRegenPct", ModType::Base, std::stod(m[1].str())));   // Module: Restoration Protocol
                         return true;
                     }});
    // On an enemy under 3 Crowd Control effects (CalcContext::controlRestores).
    r.push_back(Rule{re("^(?:regenerates|restores) " + kValue + "% (?:of )?max life( and max mana)? every second for ([\\d.]+) ?s (upon defeating|upon hitting) an enemy under at least 3 (?:crowd control|control) effects" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("RestoreUnderControl", ModType::Base, std::stod(m[1].str())));
                         out.back().group = (m[2].matched ? "both|" : "life|") + (m[4].str() == "upon hitting" ? std::string("0") : m[3].str());
                         return true;
                     }});
    // Magnus' Laws and the like: "Restores 25% of Max Life and Mana per 3 s when Tenacity Blessing is active".
    r.push_back(Rule{re("^restores " + kValue + "% of max life and mana per ([\\d.]+) ?s when tenacity blessing is active" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* pool : {"life", "mana"}) {
                             Mod mod = make("Restore", ModType::Base, std::stod(m[1].str()));
                             mod.group = std::format("{}|max|Time|{}", pool, m[2].str());
                             mod.conditions.push_back({"tenacity blessing active"});
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // Life Regeneration with a condition. "When Life is not full": it does nothing at full Life anyway.
    r.push_back(Rule{re("^regenerates " + kValue + "(%)? (?:of )?life per second (while moving|when life is not full|when taking damage over time)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make(m[2].matched ? "LifeRegenPct" : "LifeRegenFlat", ModType::Base, std::stod(m[1].str()));
                         if (m[3].str() == "while moving") mod.conditions.push_back({"moving while attacking"});
                         if (m[3].str() == "when taking damage over time") mod.conditions.push_back({"taking damage over time"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re("^([+-])" + kValue + "% (additional )?life regeneration speed( when at low life)?" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(regeneration("LifeRegenSpeed", m[3].matched ? ModType::Additional : ModType::Increased, m[1].str(), m[2].str()));
                         if (m[4].matched) out.back().conditions.push_back({"low life"});
                         return true;
                     }});
    r.push_back(Rule{re("^when armor is no lower than ([\\d.]+) ?, \\+?" + kValue + "% life regeneration speed" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(regeneration("LifeRegenSpeed", ModType::Increased, "+", m[2].str()));
                         out.back().conditions.push_back({{}, false, "armor", std::stod(m[1].str())});
                         return true;
                     }});
    r.push_back(Rule{re("^if only 1 ring is equipped, ([+-]?)([\\d.]+)% life regeneration speed" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(regeneration("LifeRegenSpeed", ModType::Increased, m[1].str(), m[2].str()));
                         out.back().conditions.push_back({"only 1 ring equipped"});
                         return true;
                     }});
    r.push_back(Rule{re("^regenerates " + kValue + "% mana per second" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ManaRegenPct", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Restoration Skills (Restoration.h): theirs only, whether a line says "Restoration Skills: ..." or a support its skill.
    const std::string own = "(?: (?:for|from) the supported skill| for restoration skills)?";
    r.push_back(Rule{re("^(?:restoration skills: )?([+-]?)" + kValue + "% (additional )?restoration effect( at low life)?" + own + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(regeneration(m[4].matched ? "RestorationEffectAtLow" : "RestorationEffect", m[3].matched ? ModType::Additional : ModType::Increased,
                                                    m[1].str(), m[2].str()));
                         return true;
                     }});
    r.push_back(Rule{re("^(?:restoration skills: )?\\(?([+-]?)(?:[\\d.]+–-?)?([\\d.]+)\\)?% restoration duration" + own + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(regeneration("RestorationDuration", ModType::Increased, m[1].str(), m[2].str()));
                         return true;
                     }});
    for (const auto& [pattern, stat] : {std::pair{"^the supported skill's restoration effect becomes instant", "RestorationInstant"},
                                        {"^the restoration effect from (?:supported|elixir) skills cannot be removed", "RestorationSticky"},
                                        {"^unable to use restoration skills", "NoRestorationSkills"}})
        r.push_back(Rule{re(pattern + kEnd), [name = std::string(stat)](const std::smatch&, std::vector<Mod>& out, std::string&) {
                             out.push_back(make(name, ModType::Flag, 1.0));
                             return true;
                         }});
    r.push_back(Rule{re("^\\+" + kValue + "% additional damage taken during the supported skill's restoration effect" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("RestorationMoreTaken", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re("^\\+" + kValue + " max restoration skill charges" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MaxRestorationCharges", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Enamor: the slots with a Restoration Skill are LoadContext::elixirSkills'.
    r.push_back(Rule{re("^when a restoration skill is equipped in the (second|third|fourth|fifth) slot, restores " + kValue + "% max life and max energy shield per second" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* pool : {"life", "shield"}) {
                             Mod mod = make("Restore", ModType::Base, std::stod(m[2].str()));
                             mod.group = std::format("{}|max|Time|1", pool);
                             mod.conditions.push_back({"restoration skill in the " + m[1].str() + " slot"});
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // Regain.
    r.push_back(Rule{re("^doubled? (life|energy shield) regain" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[1].str() == "life" ? "LifeRegain" : "ShieldRegain", ModType::Additional, 100.0));
                         return true;
                     }});
    r.push_back(Rule{re("^life regain is only effective when life is lower than ([\\d.]+)%" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("LifeRegainBelow", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re("^regains additional (life based on missing energy shield|energy shield based on missing life)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[1].str().starts_with("life") ? "LifeRegainFromShield" : "ShieldRegainFromLife", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^(?:\[[^\]]+\] )?additional bonuses to energy shield regain interval also apply to life regain interval, up to -([\d.]+)%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ShieldIntervalToLife", ModType::Base, std::stod(m[1].str())));   // Ancestral Hate
                         return true;
                     }});
    // Divine Ember. ASSUMED: while you have the Blessing you keep gaining it; that it stops Mana too is not counted.
    r.push_back(Rule{re("^you cannot restore life or mana if you have gained agility blessing recently" + kEnd),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CannotRestoreLife", ModType::Flag, 1.0));
                         out.back().conditions.push_back({"agility blessing active"});
                         return true;
                     }});
    r.push_back(Rule{re("^cannot restore life" + kEnd),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CannotRestoreLife", ModType::Flag, 1.0));
                         return true;
                     }});
}

} // namespace tob::parser
