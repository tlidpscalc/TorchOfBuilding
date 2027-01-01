// wholeLineRules(), first part (ModParserLine.cpp tries the parts in order; the first rule that matches wins).
// Numbed, Blessing sources and consumption, Thea and God's Boon, the Shotgun Effect, Demolisher, Steep Strike, Blur,
// Warcry, the Divine Realm and Desecration, Cold Pulse, Frostbite Rating, triggers and Fervor Rating.

#include "ModParserInternal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <format>
#include <functional>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace tob::parser {

namespace {

// A Blessing source flag that also carries its rate: the flag's value is the chance per trigger (0-1], its group
// "<trigger>|<interval s>|<stacks per gain>", trigger "hit", "crit", "noncrit", "cast" or "every <s>". An empty group
// is a source of unknown rate, counted as fast enough for any consumption (ASSUMED). The interval is filled in by
// parseUncached from the line's "Interval: X s".
Mod blessingSource(const std::string& stat, const std::string& trigger = {}, double chance = 1.0, double stacks = 1.0) {
    Mod mod = make(stat, ModType::Flag, std::clamp(chance, 1e-9, 1.0));
    if (!trigger.empty()) mod.group = trigger + "|0|" + std::format("{:g}", stacks);
    return mod;
}

// The New God's core talents (owner's hovers, 2026-12-23; mechanics/NewGod.cpp). Falling Stars, Revealed Truth and Ruined
// City are defensive: inert.
TOB_NOINLINE void addNewGodRules(std::vector<Rule>& r) {
    r.push_back(Rule{re(R"(^the new god is devouring six gods' blessings\.?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("DevourBlessings", ModType::Flag, 1.0);
                         mod.group = "4";   // s, from the hover
                         out.push_back(std::move(mod));
                         return true;
                     }});
    static const std::string kNext = R"( for the next several main (attack|spell) skills after the (tenacity|focus) blessing is devoured\. ?)"
                                     R"(\+?1 to the number of main (?:attack|spell) skills? buffed for every (?:1 )?stacks?(?:\(s\))? of (?:tenacity|focus) blessing devoured\.?$)";
    auto next = [](const std::smatch& m, std::size_t kindAt, const char* stat, double value) {
        Mod mod = make("DevourNextSkills", ModType::Base, value);
        mod.group = capitalised(m[kindAt + 1].str()) + "|" + stat;
        mod.requiredTags = bit(SkillTag::Main) | bit(m[kindAt].str() == "attack" ? SkillTag::Attack : SkillTag::Spell);
        return mod;
    };
    // Dying Dragon.
    r.push_back(Rule{re(std::string("^") + kNum + "% skill area and " + kNum + "% additional damage" + kNext),
                     [next](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(next(m, 3, "SkillArea", std::stod(m[1].str())));
                         out.push_back(next(m, 3, "HitDamage", std::stod(m[2].str())));
                         return true;
                     }});
    // Broken Dream.
    r.push_back(Rule{re(std::string("^") + kNum + "% chance to deal double damage" + kNext),
                     [next](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(next(m, 2, "DoubleDamageChance", std::stod(m[1].str())));
                         return true;
                     }});
    // End of War.
    r.push_back(Rule{re(std::string("^after fervor is devoured, ") + kNum + R"(% additional critical strike rating for the next [\d.]+ ?s\. )" +
                        std::string(kNum) + "% additional damage on critical strike for every (?:1 )?(?:point of )?fervor rating devoured$"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DevourFervorCritRating", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("DevourFervorCritDamage", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
}

// Prophecy of Revelation's Blessing talents (owner, 2026-11-10; docs/review/thea-prophecy-of-revelation-questions.md 8):
// spends take one stack each, back as fast as the build's gains bring them (Blessings.cpp blessingStacks).
TOB_NOINLINE void addBlessingSpendRules(std::vector<Rule>& r) {
    // Marksman: "There is a 50% chance to consume 1 stack of Agility Blessing when casting a Projectile Skill".
    r.push_back(Rule{re(R"(^there is a ([\d.]+)% chance to consume (\d+) stacks? of (focus|agility|tenacity) blessing when casting an? (\w+) skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& error) {
                         const auto tag = skillTagFromString(m[4].str());
                         if (!tag) {
                             error = "unknown skill tag '" + m[4].str() + "'";
                             return false;
                         }
                         Mod mod = make("BlessingConsumePerCast", ModType::Base, std::stod(m[1].str()) / 100.0 * std::stod(m[2].str()));
                         mod.group = capitalised(m[3].str());
                         mod.requiredTags = bit(*tag);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Bonuses on the casts that spend a stack: "+140% Critical Strike Rating when a Projectile Skill consumes Agility
    // Blessing", "90% of Multistrike Chance also applies to Attack Damage bonuses when an Attack Skill consumes Agility
    // Blessing". Group "<Type>|<stat>|<scaling var>"; Blessings.cpp adds them for the share of casts that spend one.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% critical strike rating when an? (\w+) skill consumes (focus|agility|tenacity) blessing$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& error) {
                         const auto tag = skillTagFromString(m[2].str());
                         if (!tag) {
                             error = "unknown skill tag '" + m[2].str() + "'";
                             return false;
                         }
                         Mod mod = make("BlessingSpendBonus", ModType::Base, std::stod(m[1].str()));
                         mod.group = capitalised(m[3].str()) + "|CritRating|";
                         mod.requiredTags = bit(*tag);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^([\d.]+)% of multistrike chance also applies to attack damage bonuses when an attack skill consumes (focus|agility|tenacity) blessing$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingSpendBonus", ModType::Base, std::stod(m[1].str()) / 100.0);
                         mod.group = capitalised(m[2].str()) + "|Damage|multistrike chance";
                         mod.requiredTags = bit(SkillTag::Attack);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Assassin: "While having Lucky Damage, consumes 1 stack of Agility Blessing every 4s, making Hit Damage Very Lucky
    // for the next 4s". The value is the period.
    r.push_back(Rule{re(R"(^while having lucky damage, consumes 1 stacks? of (focus|agility|tenacity) blessing every ([\d.]+) ?s, making hit damage very lucky for the next [\d.]+ ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingVeryLucky", ModType::Base, std::stod(m[2].str()));
                         mod.group = capitalised(m[1].str());
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // The Brave: "When casting a Warcry Skill, gains 1 stack of Tenacity Blessing for each enemy affected": the dummy's
    // count plus the minimum number of enemies affected, on each Warcry cast (Blessings.cpp).
    r.push_back(Rule{re(R"(^when casting a warcry skill, gains? (\d+) stacks? of (focus|agility|tenacity) blessing for each enemy affected$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(blessingSource(capitalised(m[2].str()) + "BlessingSourceWarcry", "warcry", 1.0, std::stod(m[1].str())));
                         return true;
                     }});
    // Bladerunner: "Gains max stacks of Agility Blessing and +6% additional Attack Speed for 4s upon reaching Max
    // Multistrike Count": every Multistrike chain ends at its max count (owner, 2026-10-30), so both come once a chain.
    r.push_back(Rule{re(R"(^gains max stacks of (focus|agility|tenacity) blessing and \+?([\d.]+)% additional attack speed for ([\d.]+) ?s upon reaching max multistrike count$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(blessingSource(capitalised(m[1].str()) + "BlessingSourceMultistrike", "chain", 1.0, 0.0));
                         Mod speed = make("MultistrikeMaxSpeed", ModType::Base, std::stod(m[2].str()));
                         speed.group = m[3].str();
                         out.push_back(std::move(speed));
                         return true;
                     }});
}

// What a Netherrealm map takes from your stacks, in the game's own words (mechanics/StackLoss.cpp; owner, 2026-12-25). "for you" is
// the map's wording: the same line on an item has none.
static void addMapStackLossRules(std::vector<Rule>& r) {
    r.push_back(Rule{re(R"(^you lose (\d+) stacks? of (?:(focus|agility|tenacity) )?blessing every ([\d.]+) ?s\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingLostEvery", ModType::Base, std::stod(m[1].str()));
                         mod.group = (m[2].matched ? capitalised(m[2].str()) : std::string()) + "|" + m[3].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^every (\d+) stack(?:s|\(s\))? of (focus|agility|tenacity) blessing(?: or (focus|agility|tenacity) blessing)? removes (\d+) stack(?:s|\(s\))? of (?:this|focus|agility|tenacity) blessing\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingGainLost", ModType::Base, std::stod(m[4].str()) / std::max(1.0, std::stod(m[1].str())));
                         mod.group = capitalised(m[2].str()) + (m[3].matched ? "," + capitalised(m[3].str()) : std::string());
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^([+-][\d.]+)% (?:(focus|agility|tenacity) )?blessing duration for you\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingDurationOnMap", ModType::Base, std::stod(m[1].str()));
                         if (m[2].matched) mod.group = capitalised(m[2].str());
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^unable to gain fervor for ([\d.]+) ?s after losing it\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FervorGainWait", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // On top of Blur's own 10 a second.
    r.push_back(Rule{re(R"(^you lose ([\d.]+) blur rating every second\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlurRatingPerSecond", ModType::Base, -std::stod(m[1].str())));
                         return true;
                     }});
}

// Numbed and Ignite stacks, Blur from moving, Blessing sources and consumption.
TOB_NOINLINE void addNumbedAndBlessingRules(std::vector<Rule>& r) {
    // Profane and Repentance, buffs on the player (tlidb hovers; CalcContext::repentanceAndProfane says when they are up).
    // Profane: "Additionally increases Wilt and Deterioration Duration by 7%. Additionally increases Erosion Damage by
    // 7% for 10s", gained when inflicting Wilt or Deterioration. Repentance: "+4% additional Erosion Damage (multiplies)
    // for each stack of Repentance. Stacks up to 4 time(s). Lasts 8s", a stack whenever a Blessing is gained.
    auto buffSource = [](const char* flag, std::vector<std::string> lines) {
        return [flag, lines = std::move(lines)](const std::smatch&, std::vector<Mod>& out, std::string& error) {
            out.push_back(make(flag, ModType::Flag, 1.0));
            for (const std::string& l : lines) {
                ParseResult part = parseUncached(l, {});
                if (!part.ok) return error = part.error, false;
                // Profane's own lines take Profane Effect (a follower's Potent Profane); your minions' Profane does not.
                if (l.find("having profane") != std::string::npos)
                    for (Mod& mod : part.mods) mod.effectStat = "ProfaneEffect";
                out.insert(out.end(), part.mods.begin(), part.mods.end());
            }
            return true;
        };
    };
    // A gear base affix, and a follower's Evil Might (its buffs on allies are always up, owner 2026-11-03).
    const std::vector<std::string> kProfane = {"+7% additional erosion damage while having profane",
                                               "+7% additional deterioration duration while having profane",
                                               "+7% additional wilt duration while having profane"};
    std::vector<std::string> minionsToo = kProfane;
    minionsToo.push_back("+7% additional minion erosion damage");
    r.push_back(Rule{re(R"(^has profane\. minions have profane$)"), buffSource("HasProfane", minionsToo)});
    r.push_back(Rule{re(R"(^(?:has profane|the follower and nearby allies gain profane for [\d.]+ ?s when casting this skill)$)"),
                     buffSource("HasProfane", kProfane)});
    // Origin Tartarus: Shackles of Malice (CalcContext::illWill).
    r.push_back(Rule{re(R"(^inflicts 1 stack of ill will for each crowd control effect the target has(?: when this skill hits)?(?:\. interval: ?[\d.]+ ?s)?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("IllWillSource", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^gains profane when inflicting wilt or deterioration$)"),
                     buffSource("ProfaneSource", kProfane)});
    r.push_back(Rule{re(R"(^gains 1 stack of repentance when gaining any blessing$)"),
                     buffSource("RepentanceSource", {"+4% additional erosion damage (multiplies) for each stack of repentance"})});
    // Electric Punishment: "+16% additional damage to Numbed enemies. For every stack of Numbed the enemy has,
    // +1% additional damage". One line, so both parts add into one multiplier (owner).
    r.push_back(Rule{re(std::string("^") + kNum + R"(% additional damage to numbed enemies\. for every stack of numbed )"
                        R"(the enemy has, (?:the supported skill deals )?)" + kNum + "% additional damage$"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod flat = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         Mod perStack = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         perStack.per = PerStat{"numbed stacks", 1.0, std::nullopt, false, std::nullopt};
                         for (Mod* mod : {&flat, &perStack}) {
                             mod->group = "damage to numbed enemies";
                             mod->conditions.push_back({"numbed"});
                         }
                         out.push_back(std::move(flat));
                         out.push_back(std::move(perStack));
                         return true;
                     }});
    // Additional Ignite: "For each stack of Ignite an enemy has, the supported skill deals +9% additional Ignite
    // Damage to the enemy, up to +27%"; the engine sets "<ailment> stacks" from the stacks it works out.
    r.push_back(Rule{re(std::string(R"(^for each stack of (ignite|wilt|trauma) an enemy has, (?:the supported skill deals )?)") +
                        kNum + R"(% additional (ignite|wilt|trauma) damage to the enemy, up to \+?(\d+(?:\.\d+)?)% ?\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         if (m[1].str() != m[3].str()) {
                             err = "counts one ailment's stacks for another's damage";
                             return false;
                         }
                         Mod mod = make(std::string(m[3].str() == "ignite" ? "IgniteDamage" : m[3].str() == "wilt" ? "WiltDamage" : "TraumaDamage"),
                                        ModType::Additional, std::stod(m[2].str()));
                         mod.per = PerStat{m[1].str() + " stacks", 1.0, std::stod(m[4].str()), false, std::nullopt};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "Gains 1 stack(s) of Tenacity Blessing, Agility Blessing, and Focus Blessing in turn" (also every N s while
    // standing still, then only while the Config says so).
    r.push_back(Rule{re(R"(^gains? (?:a |\d+ )?stacks? of tenacity blessing ?, agility blessing ?, and focus blessing )"
                        R"((in turn|every [\d.]+ ?s while standing still)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* f : {"TenacityBlessingSource", "AgilityBlessingSource", "FocusBlessingSource"}) {
                             Mod mod = make(f, ModType::Flag, 1.0);
                             if (m[1].str() != "in turn") mod.conditions.push_back({"standing still while attacking"});
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // Blur from moving: "100% chance to gain Blur per 5 m you move", a source while the Config says the player moved
    // recently (owner).
    r.push_back(Rule{re(R"(^\+?[\d.]+% chance to gain blur per [\d.]+ ?m you move$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlurSource", ModType::Flag, 1.0);
                         mod.conditions.push_back({"moved recently"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Blessing sources (owner: max stacks whenever the build can gain them on the dummy). Triggers a dummy test
    // has (hitting, dealing damage, casting, crits, standing still, full Life, intervals) make a source; ones it
    // never has (defeats, taking damage or hits, blocking, moving, Regain) are recognised with no effect.
    r.push_back(Rule{re(R"(^(?:\+?([\d.]+)% chance to )?gains? (a |\d+ )?(?:stacks? (?:of )?)?(focus|agility|tenacity) blessing,? (.+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         static const Re kOnDummy = re(
                             R"(^(when hitting an enemy|upon inflicting damage|upon dealing damage|on hit|on critical strike|)"
                             R"(when casting an? (?:\w+ )?skill|)"
                             // "when using a Non-Main Skill" (Knight of Pale Blue): held at max on the dummy (owner,
                             // 2026-11-22: Activation Medium skills keep it up).
                             R"(when casting this skill|when using a non-main skill|per [\d.]+ ?s while standing still|)"
                             R"(per second when at full life)$)");
                         static const Re kOffDummy = re(
                             R"(^(on defeat|on taking damage|when taking (?:\w+ )?damage|when blocking|)"
                             R"(if you have blocked recently|after taking a hit.*|)"
                             R"(every [\d.]+ ?s if you have blocked recently)$)");
                         // Sources that need something else in the build; SkillDps checks it.
                         static const std::vector<std::pair<Re, const char*>> kNeeds = {
                             {re(R"(^upon inflicting damage to a frostbitten enemy$)"), "Frostbite"},
                             {re(R"(^when reaping$)"), "Reaping"},
                             {re(R"(^when consuming spell burst$)"), "SpellBurst"},
                             // Prophecy of Revelation (owner, 2026-11-10): gains on hits held at max on the dummy, their
                             // rate worked out for the Dummy's Cold Start; each needs the enemy to have the ailment.
                             {re(R"(^when dealing damage to ignited enemies$)"), "Ignited"},
                             {re(R"(^when dealing damage to an? numbed enemy$)"), "Numbed"},
                             {re(R"(^when hitting an enemy with elemental ailments$)"), "ElementalAilment"},
                         };
                         static const Re kHit = re(R"(^(when hitting an enemy.*|upon inflicting damage.*|upon dealing damage|on hit|)"
                                                   R"(when dealing damage to .+)$)");
                         static const Re kCast = re(R"(^when casting (an? (?:\w+ )?skill|this skill)$)");
                         static const Re kEvery = re(R"(^per ([\d.]+) ?s while standing still$)");
                         static const Re kManaConsumed = re(R"(^for every ([\d.]+)% mana consumed$)");
                         const double chance = m[1].matched ? std::stod(m[1].str()) / 100.0 : 1.0;
                         const double stacks = m[2].matched && m[2].str() != "a " ? std::stod(m[2].str()) : 1.0;
                         const std::string name = capitalised(m[3].str());
                         const std::string trigger = m[4].str();
                         if (name == "Focus" && trigger == "every 1 s when night feather entanglement reaches max stacks") {
                             Mod mod = make("FocusBlessingSource", ModType::Flag, 1.0);
                             mod.conditions.push_back({"night feather at max"});
                             out.push_back(std::move(mod));
                             return true;
                         }
                         std::smatch tm;
                         std::string rate;
                         if (rxMatch(trigger, kHit)) rate = "hit";
                         else if (trigger == "on critical strike") rate = "crit";
                         else if (rxMatch(trigger, kCast)) rate = "cast";
                         else if (rxMatch(trigger, tm, kEvery)) rate = "every " + tm[1].str();
                         else if (trigger == "per second when at full life") rate = "every 1";
                         // Regain (owner, 2026-11-10): on a hit, at most once a Regain Interval (Blessings.cpp).
                         else if (trigger == "upon regaining" || trigger == "when regaining") rate = "regain";
                         // "for every 10% Mana consumed": the Mana the build spends a second (Blessings.cpp).
                         else if (rxMatch(trigger, tm, kManaConsumed)) rate = "mana " + tm[1].str();
                         // A Projectile Skill hitting a distant enemy: its hits, while the dummy is Distant (setReach).
                         if (trigger == "when a projectile skill hits a distant enemy") {
                             Mod mod = blessingSource(name + "BlessingSource", "hit", chance, stacks);
                             mod.requiredTags = bit(SkillTag::Projectile);
                             mod.conditions.push_back({"distant"});
                             out.push_back(std::move(mod));
                             return true;
                         }
                         if (rate == "regain" || rate.starts_with("mana ")) {
                             out.push_back(blessingSource(name + "BlessingSource", rate, chance, stacks));
                             return true;
                         }
                         for (const auto& [pattern, need] : kNeeds)
                             if (rxMatch(trigger, pattern)) {
                                 out.push_back(blessingSource(name + "BlessingSource" + need, rate, chance, stacks));
                                 return true;
                             }
                         // Moving (owner): a source while the Config says the player moved recently, at an
                         // unknown rate. Standing still: only while the Config says so.
                         static const Re kPerMetre = re(R"(^(?:per [\d.]+ ?m you move|per [\d.]+ ?s when moving)$)");
                         if (rxMatch(trigger, kPerMetre)) {
                             Mod mod = blessingSource(name + "BlessingSource", {}, chance, stacks);
                             mod.conditions.push_back({"moved recently"});
                             out.push_back(std::move(mod));
                             return true;
                         }
                         // A Barrier, up on a build with a source of it (owner, 2026-12-25; load/Config.cpp).
                         static const Re kBarrier = re(R"(^every ([\d.]+) ?s when having barrier$)");
                         if (rxMatch(trigger, tm, kBarrier)) {
                             Mod mod = blessingSource(name + "BlessingSource", "every " + tm[1].str(), chance, stacks);
                             mod.conditions.push_back({"barrier is active"});
                             out.push_back(std::move(mod));
                             return true;
                         }
                         // Using a Mobility Skill (owner, 2026-11-03): with the Config's "used mobility skill recently".
                         static const Re kMobility = re(R"(^when using (?:a )?mobility skills?$)");
                         if (rxMatch(trigger, kMobility)) {
                             Mod mod = blessingSource(name + "BlessingSource", {}, chance, stacks);
                             mod.conditions.push_back({"used mobility skill recently"});
                             out.push_back(std::move(mod));
                             return true;
                         }
                         if (rxMatch(trigger, kOnDummy)) {
                             Mod mod = blessingSource(name + "BlessingSource", rate, chance, stacks);
                             if (contains(trigger, "standing still")) mod.conditions.push_back({"standing still while attacking"});
                             out.push_back(std::move(mod));
                         }
                         else if (rxMatch(trigger, kOffDummy))
                             out.push_back(make(name + "BlessingSourceOffDummy", ModType::Flag, 1.0));
                         else {
                             err = "blessing gained '" + trigger + "': not known whether a dummy test triggers it";
                             return false;
                         }
                         return true;
                     }});
    // An ally's skill: "This unit and allies gain 3 stack(s) of Tenacity Blessing when casting this skill".
    r.push_back(Rule{re(R"(^this unit and allies gain \d+ stacks? of (focus|agility|tenacity) blessing when casting this skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         std::string name = m[1].str();
                         name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                         out.push_back(make(name + "BlessingSource", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% chance for critical strikes to grant (\d+) stacks? of (focus|agility|tenacity) blessing$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(blessingSource(capitalised(m[3].str()) + "BlessingSource", "crit",
                                                      std::stod(m[1].str()) / 100.0, std::stod(m[2].str())));
                         return true;
                     }});
    // "Gains 1 stack of random Blessing upon dealing damage", "Gains 3 stack(s) of a random Blessing when consuming
    // Spell Burst": every type at max (owner: given time each type fills up; the Config lowers them).
    r.push_back(Rule{re(R"(^gains? (a |\d+ )?stacks? of (?:a )?random blessing (upon dealing damage|when consuming spell burst)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const bool onDamage = m[2].str() == "upon dealing damage";
                         const double stacks = m[1].matched && m[1].str() != "a " ? std::stod(m[1].str()) : 1.0;
                         // Each type gets a third of the gains.
                         for (const char* t : {"Focus", "Agility", "Tenacity"})
                             out.push_back(onDamage ? blessingSource(std::string(t) + "BlessingSource", "hit", 1.0, stacks / 3.0)
                                                    : blessingSource(std::string(t) + "BlessingSourceSpellBurst"));
                         return true;
                     }});
    // Blessings your Minions' hits give you. ASSUMED: one of their hits a second counts.
    r.push_back(Rule{re(R"(^when minions summoned by this skill hit, \+?([\d.]+)% chance to grant you and allies (\d+) stacks?(?:\(s\))? of (focus|agility|tenacity) blessing$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(blessingSource(capitalised(m[3].str()) + "BlessingSource", "every 1", std::stod(m[1].str()) / 100.0, std::stod(m[2].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% chance to gain a stack of a random blessing when minions deal damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* t : {"Focus", "Agility", "Tenacity"}) {
                             Mod mod = blessingSource(std::string(t) + "BlessingSource", "every 1", std::stod(m[1].str()) / 100.0, 1.0 / 3.0);
                             mod.conditions.push_back({"summons minions"});
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // Elixir Fairies: "When casting an Elixir Skill, gains 4 stacks of a random Blessing" (a third of the gains each), and
    // "Gains 1 stack(s) of all Blessings when casting an Elixir Skill" (each type): every type at max, as the other
    // random Blessing sources (owner); their rate is the Elixir casts (Blessings.cpp generation, trigger "elixir").
    r.push_back(Rule{re(R"(^when casting an elixir skill, gains? (\d+) stacks?(?:\(s\))? of (?:a )?random blessing$|)"
                        R"(^gains? (\d+) stacks?(?:\(s\))? of all blessings when casting an elixir skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const double stacks = m[1].matched ? std::stod(m[1].str()) / 3.0 : std::stod(m[2].str());
                         for (const char* t : {"Focus", "Agility", "Tenacity"})
                             out.push_back(blessingSource(std::string(t) + "BlessingSource", "elixir", 1.0, stacks));
                         return true;
                     }});
    // Grace Boots: "+20% chance for Non-Critical Strikes to grant 1 stack of Focus Blessing", "+30% for Non-Critical
    // Strikes to grant 1 stack of any Blessing": a source unless every hit crits (owner).
    r.push_back(Rule{re(R"(^\+?([\d.]+)%(?: chance)? for non-critical strikes to grant (\d+) stacks? of (focus|agility|tenacity|any) blessing$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         std::vector<std::string> types = {"Focus", "Agility", "Tenacity"};
                         double stacks = std::stod(m[2].str());
                         if (m[3].str() != "any") types = {capitalised(m[3].str())};
                         else stacks /= 3.0;   // any Blessing: a third of the gains each
                         for (const std::string& t : types)
                             out.push_back(blessingSource(t + "BlessingSourceNonCrit", "noncrit", std::stod(m[1].str()) / 100.0, stacks));
                         return true;
                     }});
    // Cover the Sun: "When casting a Curse, simultaneously apply 1 stack(s) of Tenacity Blessing": needs a curse.
    // The enemy holds the Tenacity Blessing too: each stack is -4% additional damage taken (multiplies; tlidb's
    // Blessing text, owner 2026-12-04), while it is Cursed, at Config "tenacity blessing on enemy" stacks.
    r.push_back(Rule{re(R"(^when casting a curse, simultaneously apply \d+ stacks? of (focus|agility|tenacity) blessing$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         std::string name = m[1].str();
                         name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                         out.push_back(make(name + "BlessingSourceCurse", ModType::Flag, 1.0));
                         if (name == "Tenacity") {
                             Mod taken = make("DamageTaken", ModType::Additional, -4.0);
                             taken.conditions.push_back({"cursed"});
                             taken.per = PerStat{.var = "tenacity blessing on enemy", .multiplies = true};
                             out.push_back(std::move(taken));
                         }
                         return true;
                     }});
    // Heart of Rock: "After taking a hit, gains 1 stack of Tenacity Blessing every 0.25 s for 2 s": no hits on a dummy.
    r.push_back(Rule{re(R"(^after taking a hit, gains? \d+ stacks? of (focus|agility|tenacity) blessing every [\d.]+ ?s for [\d.]+ ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         std::string name = m[1].str();
                         name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                         out.push_back(make(name + "BlessingSourceOffDummy", ModType::Flag, 1.0));
                         return true;
                     }});
    // "Has Hasten when reaching Max Agility Blessing stacks", "When having Agility Blessing, has Hasten" (reworded
    // in preprocessing): "has hasten" is a whole-line flag, so its condition is taken here.
    r.push_back(Rule{re(R"(^has hasten while (.+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Hasten", ModType::Flag, 1.0);
                         mod.conditions.push_back({canonicalFlag(m[1].str())});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Thunderclap: "If you have Agility Blessing stacks when casting the Main Skill, consumes 1 stack(s) of Agility
    // Blessing to make that cast deal +35% additional Lightning Damage"; Burst Hammer: "If the summoner has Tenacity
    // Blessing stacks when casting this skill, consumes 1 stack of Tenacity Blessing to make this cast deal +30%
    // additional damage". Group "<Type>|<stacks per cast>"; SkillDps works out how many casts get it. Thunderclap is the
    // Main Skill's alone.
    r.push_back(Rule{re(R"(^if (?:you have|the summoner has) (focus|agility|tenacity) blessing stacks when casting (the main skill|this skill), )"
                        R"(consumes (\d+) stacks? of (?:focus|agility|tenacity) blessing to make (?:that|this) cast deal )" +
                        std::string(kNum) + R"(% additional (?:(physical|fire|cold|lightning|erosion) )?damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingCastBonus", ModType::Base, std::stod(m[4].str()));
                         mod.group = capitalised(m[1].str()) + "|" + m[3].str();
                         if (m[2].str() == "the main skill") mod.requiredTags = bit(SkillTag::Main);
                         if (m[5].matched) mod.damageTypes = damageTypeMaskFromString(m[5].str()).value_or(0);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Bladerunner: "Consumes 1 stack of Agility Blessing when casting an Attack Skill" (SkillDps: the stacks held, and
    // "consumed recently").
    r.push_back(Rule{re(R"(^consumes (\d+) stacks? of (focus|agility|tenacity) blessing when casting an? (\w+) skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& error) {
                         const auto tag = skillTagFromString(m[3].str());
                         if (!tag) {
                             error = "unknown skill tag '" + m[3].str() + "'";
                             return false;
                         }
                         Mod mod = make("BlessingConsumePerCast", ModType::Base, std::stod(m[1].str()));
                         mod.group = capitalised(m[2].str());
                         mod.requiredTags = bit(*tag);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Waiting Attack: "Consumes all Agility Blessing every 8s. For each stack consumed, +5% additional damage in the
    // next 8s". Group "<Type>|<period s>".
    r.push_back(Rule{re(R"(^consumes all (focus|agility|tenacity) blessing every ([\d.]+) ?s\. for each stack consumed, )" +
                        std::string(kNum) + R"(% additional damage in the next [\d.]+ ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingPeriodicConsume", ModType::Base, std::stod(m[3].str()));
                         mod.group = capitalised(m[1].str()) + "|" + m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    addMapStackLossRules(r);
    addBlessingSpendRules(r);
}

// Thea and Blessing-linked gear, God's Boon, the Shotgun Effect, Demolisher, Steep Strike, Channelling, Pactspirit
// skills, Blur, Warcry and the Divine Realm.
// Ice Lances' canvas supports (owner, 2026-12-07; CalcContext::projectileHits, frostTerraOnEnemy).
TOB_NOINLINE void addIceLancesRules(std::vector<Rule>& r) {
    // Rebound: "The supported skill's Projectiles can Jump off the ground", then back at enemies hit before: every second
    // Jump hits the dummy again, at the Shotgun falloff (its other two lines are inert, ModParserLine.cpp).
    r.push_back(Rule{re(R"(^the supported skill's projectiles can jump off the ground$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("JumpOffGround", ModType::Flag, 1.0));
                         return true;
                     }});
    // Thunderbolt Overload: Retribution: every Jump goes for the highest rarity enemy nearby, the dummy (owner's clips,
    // 2026-12-30; CalcContext::projectileHits).
    r.push_back(Rule{re(R"(^after the supported skill's projectiles land, they target an enemy with the highest rarity within [\d.]+ ?m and jump at the target\. projectiles jump on the spot after the target is defeated$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("JumpsAtRarest", ModType::Flag, 1.0));
                         return true;
                     }});
    // Permafrost: a Frost Terra under the dummy every N s; its +X% Duration; the bonus against enemies on a Frost Terra
    // stacked by the Frost Terras on it.
    r.push_back(Rule{re(R"(^every ([\d.]+) ?s, the next supported skill triggers a lv\. \d+ frost terra on hit$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("PermafrostInterval", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?[\d.]+% base radius for the terra triggered by this effect and \+?([\d.]+)% additional duration$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("PermafrostDuration", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^the supported skill's additional damage bonus against enemies on a frost terra can be stacked, with the number of stacks equal to the frost terra quantity$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FrostTerraStacks", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^(?:the supported skill deals )?\+?([\d.]+)% additional damage to enemies on a frost terra$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "frost terra stacks", .per = 1.0};
                         mod.conditions.push_back({"enemy on a frost terra"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Ice Corrosion: Slow on the dummy while it is on a Frost Terra.
    r.push_back(Rule{re(R"(^when the supported skill hits a unit on a frost terra, inflicts \d+ stacks?(?:\(s\))? of slow$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("InflictSlow", ModType::Flag, 1.0);
                         mod.conditions.push_back({"enemy on a frost terra"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // An older line (owner, 2026-12-07: likely gone from the game; one Frost Terra at most otherwise).
    r.push_back(Rule{re(R"(^\+?(\d+) (?:to )?(?:max )?terra quantity$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("TerraQuantity", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
}

// Shadow Swamp and its canvas supports (owner, 2026-12-07; CalcContext::shadowSwampMoves / shadowSwampHits). The Swamp
// moves only on a Shadow Shot hit (a hand-cast one or Splatter's), each move another explosion; Terra Charges are used
// by the cast, not by moves.
TOB_NOINLINE void addShadowSwampRules(std::vector<Rule>& r) {
    r.push_back(Rule{re(R"(^enemies on a swamp terra are weakened$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("InflictWeaken", ModType::Flag, 1.0));
                         return true;
                     }});
    // The move bonus, per Terra Charge the cast used, and Gushing Spring's, added to it ("stacks with the Base Movement
    // Bonus"); both the Swamp's own damage over time only.
    r.push_back(Rule{re(R"(^for every stack of terra charge consumed, the swamp terra gains an additional effect every time it moves: \+?([\d.]+)% additional damage over time \(does not apply to ailment damage\)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SwampMoveDotPerCharge", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^whenever the swamp terra (?:generated by the supported skill )?moves, \+?([\d.]+)% additional damage over time \(does not apply to ailment damage\)\. this effect stacks with the base movement bonus$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SwampMoveDot", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Splatter: a Shadow Shot volley every N s, one Shadow Shot of it hitting the dummy (owner), at -X% damage.
    r.push_back(Rule{re(R"(^every ([\d.]+) ?s, the swamp terra (?:generated by the supported skill )?fires a massive amount of shadow shots at the \d+ nearest targets\. shadow shots generated by this effect additionally deal -([\d.]+)% damage and ailment damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SplatterInterval", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("SplatterDamage", ModType::Base, -std::stod(m[2].str())));
                         return true;
                     }});
    // Overlapping Waves: per Shadow Shot hit on the dummy recently (4 s).
    r.push_back(Rule{re(R"(^for every time the enemy has been hit by shadow shot recently, the supported skill deals \+?([\d.]+)% additional damage to it(?:\. stacks up to (\d+) times?)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "shadow shot hits recently", .per = 1.0};
                         if (m[2].matched) mod.per->maxSteps = std::stod(m[2].str());
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Still Water: the Swamp follows you and never moves; each cast puts the move bonus at its max.
    r.push_back(Rule{re(R"(^(?:the swamp terra (?:generated by the supported skill )?follows you and is unable to move|when casting the supported skill, instantly increases the swamp terra's movement damage boost to the max)$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("StillWater", ModType::Flag, 1.0));
                         return true;
                     }});
}

// Hound's Fangs' canvas supports (owner, 2026-12-07; CalcContext::houndsFangs).
TOB_NOINLINE void addHoundsFangsRules(std::vector<Rule>& r) {
    r.push_back(Rule{re(R"(^inflicts (\d+) stacks? of impale when the supported skill hits an enemy$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ImpaleOnHit", ModType::Flag, 1.0));
                         return true;
                     }});
    // Volley: "No longer fires Massive Fangs when Bite Charge reaches 10 stacks or higher, and instead continuously fires
    // a total of 10 Small Fangs at nearby enemies" (with "Small Fangs fired this way can hit the same enemy", inert).
    r.push_back(Rule{re(R"(^no longer fires massive fangs when bite charge reaches \d+ stacks or higher, and instead continuously fires a total of (\d+) small fangs at nearby enemies(?:\.?\s*(?:\n)?\s*small fangs fired this way can hit the same enemy)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("VolleyFangs", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Sharp Teeth: "No longer fires Massive Fangs when Bite Charge reaches 10 stacks or higher" and "For the next 2s,
    // casting this skill fires a Massive Fang instead. -30% additional Cast Speed and cannot gain Bite Charge during
    // this period" (alone or joined by a "\n").
    r.push_back(Rule{re(R"(^(?:no longer fires massive fangs when bite charge reaches \d+ stacks or higher\.?\s*(?:\n)?\s*)?for the next ([\d.]+) ?s, casting this skill fires a massive fang instead\. ([+-]?[\d.]+)% additional cast speed and cannot gain bite charge during this period$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("MassiveFangWindow", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^no longer fires massive fangs when bite charge reaches \d+ stacks or higher$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("NoAutoMassiveFang", ModType::Flag, 1.0));
                         return true;
                     }});
    // Pounce: "+115% additional Damage for Massive Fangs against Elites" (the dummy is one).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage for massive fangs(?: against elites)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MassiveFangDamage", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
}

// Flame Slash's fire torrents, Blazing Meteor's and Moon's Dawn's canvas supports (owner, 2026-12-07).
TOB_NOINLINE void addFlameSlashAndMeteorRules(std::vector<Rule>& r) {
    // Psionic Missile's canvas (owner, 2026-12-07; CalcContext::explosionBonuses, projectileCount): Convergence's
    // landing together (all missiles on the dummy, as by default) and later explosions' bonus; Emission's dispersed
    // landing (only the first on the dummy) and its pulse, a projectile hit at 150% of an explosion.
    r.push_back(Rule{re(R"(^projectiles fired by the supported skill always land (together|dispersed)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[1].str() == "together" ? "LandsTogether" : "LandsDispersed", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage for subsequent projectile explosions in the same skill cast(?: for each projectile fired(?: by the supported skill)?)?(?:, up to (\d+) times?(?:\(s\))?)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SubsequentExplosionDamage", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].matched ? m[2].str() : "1000";
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^generates a pulse after all projectiles fired by the supported skill land, dealing additional damage once(?:\.?\s*(?:\n)?\s*pulse damage is equal to ([\d.]+)% of explosion damage)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("PulseSource", ModType::Flag, 1.0));
                         if (m[1].matched) out.push_back(make("PulseDamage", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^pulse damage is equal to ([\d.]+)% of explosion damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("PulseDamage", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Moon's Dawn: Illumination: the fork count rolls Lucky with Lucky Damage (CalcContext::moonblades).
    r.push_back(Rule{re(R"(^lucky damage also affects the projectile quantity(?: of the supported skill)?'?s? forks$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ForkCountLucky", ModType::Flag, 1.0));
                         return true;
                     }});
    // Flame Slash (owner, 2026-12-07): "For every 115% Area bonus for this skill, the number of fire torrents +2"
    // (CalcContext::fireTorrents); their distance and "the damage from multiple fire torrents can be stacked" are inert
    // (ModParserLine.cpp: all of them hit the dummy by default).
    r.push_back(Rule{re(R"(^for every ([\d.]+)% area bonus(?: for this skill)?, the number of fire torrents \+(\d+)\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FireTorrentsPerArea", ModType::Base, std::stod(m[2].str()));
                         mod.group = m[1].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Blazing Meteor's canvas (owner, 2026-12-07; CalcContext::ashExplosionsPerHit): Spark's Ash at 2+ Jumps, Aftershock's
    // extra detonations, Detonation's explosions per +2 Projectile Quantity (up to +2). Detonation's "Explosions caused
    // by Ash also detonate Ash" is inert (ModParserLine.cpp): the Ash goes off in pairs every second hit, the same count.
    r.push_back(Rule{re(R"(^\+?(\d+) to ash generated when the supported skill's jump count is greater than or equal to (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("AshPerHitAtJumps", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^ash can be detonated (\d+) additional times?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AshExtraDetonations", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?(\d+) ash explosion count(?: for the supported skill)?(?: for every \+?(\d+) to projectile quantity it has, up to \+?(\d+))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("AshExplosionsPerQuantity", ModType::Base, std::stod(m[1].str()));
                         if (m[2].matched) {
                             mod.per = PerStat{.var = "projectile quantity", .per = std::stod(m[2].str()),
                                               .maxSteps = std::stod(m[3].str()) / std::stod(m[1].str())};
                         }
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

TOB_NOINLINE void addSolarRingRules(std::vector<Rule>& r) {
    // Broken Sun Ring's keyword (tlidb): "+48% Skill Area; enemies within the Solar Ring take +40% additional damage
    // (Corona +60%) and are considered to be within 3m of you". The dummy is always inside it (owner) unless Config
    // says otherwise; the 3m part makes it Nearby and in Proximity whatever the distance switches say (SkillDps).
    // "+1 to All Skills' Levels" raises the ring to Corona's +60% (PR 76's dummy readings, 2026-11-04: x1.42 without the line, x1.63
    // with it, Corona x1.58 and x1.61). In game it takes the level when the necklace is put on, at a relog or on changing area (owner,
    // 2027-01-01; Frost Spike clips: hits of 46-47 with the line added after the necklace, 53 once it was put on again), so the app
    // always counts it.
    r.push_back(Rule{re(R"(^(solar ring|corona)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const auto taken = [&](double percent) -> Mod& {
                             out.push_back(make("DamageTaken", ModType::Additional, percent));
                             out.back().conditions.push_back({"enemy outside the solar ring", true});
                             return out.back();
                         };
                         if (m[1].str() == "corona") {
                             taken(60.0);
                         } else {
                             taken(40.0).conditions.push_back({"", true, "all skills level bonus", 1.0});
                             taken(60.0).conditions.push_back({"", false, "all skills level bonus", 1.0});
                         }
                         out.push_back(make("SolarRing", ModType::Flag, 1.0));
                         out.push_back(make("SkillArea", ModType::Increased, 48.0));   // yours, wherever the enemy stands
                         return true;
                     }});
}

TOB_NOINLINE void addTheaShotgunAndRealmRules(std::vector<Rule>& r) {
    // Thea (Oracle) and Blessing-linked gear. Stats read in SkillDps (Blessings block, Divine Realm, Desecration).
    // "Gain a Divine Blessing every 2s in the following order: Focus - Agility - Tenacity": each type every 6 s.
    r.push_back(Rule{re(R"(^gain a divine blessing every ([\d.]+) ?s in the following order: .*$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const std::string every = std::format("every {:g}", 3.0 * std::stod(m[1].str()));
                         for (const char* t : {"Focus", "Agility", "Tenacity"})
                             out.push_back(blessingSource(std::string(t) + "BlessingSource", every));
                         return true;
                     }});
    // Prophecy of Punishment: "Deals Lucky Damage and +5% additional Max Damage per stack of Agility Blessing when
    // the number of Agility Blessing stacks equals the number of Focus Blessing stacks".
    r.push_back(Rule{re(std::string(R"(^deals lucky damage and )") + kNum +
                        R"(% additional max damage per stack of agility blessing when the number of agility blessing )"
                        R"(stacks equals the number of focus blessing stacks$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod lucky = make("LuckyDamage", ModType::Flag, 1.0);
                         Mod max = make("MaxDamage", ModType::Additional, std::stod(m[1].str()));
                         max.per = PerStat{"agility blessing", 1.0, std::nullopt, false, std::nullopt};
                         for (Mod* mod : {&lucky, &max}) mod->conditions.push_back({"agility equals focus blessing"});
                         out.push_back(std::move(lucky));
                         out.push_back(std::move(max));
                         return true;
                     }});
    // End Night Banquet: "Loses 2 stack(s) of Agility Blessing and gains Banquet when Agility Blessing reaches max
    // stacks" (reworded in preprocessing to "... while agility blessing is at max").
    r.push_back(Rule{re(R"(^loses (\d+) stacks? of agility blessing and gains banquet while agility blessing is at max$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BanquetLoss", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // God's Boon (Wisdom of The Gods): "God's Boon: Consumes all Focus Blessings to grant self God's Boon. Cooldown:
    // 15 s". The value is the cooldown.
    r.push_back(Rule{re(R"(^god's boon: consumes all focus blessings to grant self god's boon\. cooldown: ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("GodsBoon", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // God's Boon's buffs, group "<stat>|<max or stack>|<seconds>|<stack cap>".
    r.push_back(Rule{re(std::string("^") + kNum +
                        R"(% additional damage if god's boon consumes max stacks of focus blessing\. lasts for ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("GodsBoonBuff", ModType::Base, std::stod(m[1].str()));
                         mod.group = "Damage|max|" + m[2].str() + "|0";
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(std::string("^") + kNum +
                        R"(% (additional damage|double damage chance) for each stack of focus blessing that god's boon )"
                        R"(consumes\. lasts for \+?([\d.]+) ?s\. stacks up to (\d+) times?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("GodsBoonBuff", ModType::Base, std::stod(m[1].str()));
                         mod.group = std::string(m[2].str() == "additional damage" ? "Damage" : "DoubleDamageChance") +
                                     "|stack|" + m[3].str() + "|" + m[4].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^buffs gained from god's boon can stack (\d+) additional times?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("GodsBoonExtraStacks", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // "The supported skill has Shotgun Effect. The Shotgun Effect falloff coefficient is 70%, but it has a shorter
    // range": its projectiles all hit the same target, later ones at (100 - 70)%.
    // "-20% base damage coefficient for subsequent effects (Projectiles) of Shotgun Effect for the supported skill":
    // multiplies the later hits' coefficient (owner's reading, 2026-10-27: 36% x 0.8 = 28.8%).
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% base damage coefficient for subsequent (?:effects|projectiles) of shotgun effect(?: for the supported skill)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ShotgunSubsequent", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    // Corrosive Throw: Blitz Strike (owner, 2026-12-03): "Every 3 s, the next time the supported skill is cast, Blinks
    // ... then gains a buff that lasts for 2 s" and "While the buff is active, the supported skill has Shotgun Effect":
    // the Shotgun Effect (the card's falloff) is up 2 s of every 3; the Blink does nothing for DPS.
    r.push_back(Rule{re(R"(^every ([\d.]+) ?s, the next time (?:the supported skill )?is cast, blinks forward .*then gains a buff that lasts for ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlitzInterval", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("BlitzDuration", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^while the buff is active, (?:the supported skill )?has shotgun effect\.?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ShotgunWhileBlitz", ModType::Flag, 1.0);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Corrosive Throw's card and Swift Strike (owner's clips, 2026-12-03): one more projectile per Multistrike Count,
    // up to 3; Swift Strike's bonuses per stack (CalcContext::multistrikeCountShot).
    r.push_back(Rule{re(R"(^every time this skill multistrikes, gains 1 stack of buff\.? \+(\d+) projectile quantity for each stack of the buff, up to (\d+) ?, which is reset when multistrike ends\. the increased projectile quantity is affected by the multistrike count of the current skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ProjectilesPerMultistrikeCount", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("ProjectilesPerMultistrikeCountMax", ModType::Base, std::stod(m[2].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^buffs gained from multistrikes(?: of the supported skill)? also \+([\d.]+)% additional (attack speed|damage)(?: for the supported skill)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[2].str() == "damage" ? "MultistrikeBuffDamage" : "MultistrikeBuffAttackSpeed",
                                            ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Without a number (Sparkle: Magnetic Field, Split Shot: Volley): the skill's own falloff when its card states one,
    // else most skills' 36% later hits (Projectiles.cpp).
    r.push_back(Rule{re(R"(^(?:the supported skill )?has shotgun effect\.?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ShotgunGranted", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^(?:the supported skill )?has shotgun effect\. the shotgun effect falloff coefficient is ([\d.]+)%(?:, but it has a shorter range)?\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ShotgunFalloff", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Demolisher (tlidb manual): the skill gains a charge once every N s while it has none, sooner with Restoration
    // Speed; casting with a charge consumes it ("when consuming Demolisher Charge" bonuses).
    r.push_back(Rule{re(R"(^(?:the|this) skill gains (?:1 )?demolisher charge (?:once )?every ([\d.]+) ?s\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DemolisherInterval", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% demolisher charge (?:restoration|recovery) speed$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DemolisherRestorationSpeed", ModType::Increased, std::stod(m[1].str())));
                         return true;
                     }});
    // Charged Pummel: "When consuming Demolisher Charge, 70% additional Hit Damage for the Pummel per channeled
    // stacks."
    r.push_back(Rule{re(R"(^when consuming demolisher charge, \+?([\d.]+)% additional hit damage for the pummel per channeled stacks\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("PummelDemolisherDamage", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Slash-Strike (tlidb manual): a cast is a Sweep Slash, or a Steep Strike at the Steep Strike chance. "This skill
    // +20% Steep Strike chance." on the card, "+12% Steep Strike chance." from talents and supports.
    r.push_back(Rule{re(R"(^(?:this skill )?([+-]?[\d.]+)% steep strike chance(?: for the supported skill)?\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SteepStrikeChance", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Thunder Slash gets its Steep Strikes from Multistrikes instead; with Icy Blade: Hidden Edge, Icy Blade gets
    // them only from attempts (hitting a Frozen enemy, owner 2026-10-29).
    r.push_back(Rule{re(R"(^(?:(?:this|the supported) skill )?cannot obtain steep strike attempts with steep strike chance\.?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("NoSteepStrikeChance", ModType::Base, 1.0));
                         return true;
                     }});
    // Focused Slash: Behead; Whirlwind: Wind Barrier.
    r.push_back(Rule{re(R"(^(?:the supported skill |this skill )?is guaranteed to (?:perform|land) a steep strike$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SteepStrikeChance", ModType::Base, 1000.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^(?:the supported skill |this skill )?no longer launches steep strikes?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("NoSteepStrike", ModType::Base, 1.0));
                         return true;
                     }});
    // Icy Blade: Hidden Edge: "For every +1% Steep Strike chance, +1.2% additional Hit Damage for this skill's Steep
    // Strike form", counting chance above 100% (owner).
    r.push_back(Rule{re(R"(^for every \+?1% steep strike chance, \+?([\d.]+)% additional hit damage(?: for this skill)?'s steep strike form$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SteepStrikeDamagePerChance", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Thunder Slash: "Gains a Steep Strike for every 2 Multistrikes performed during Sweep Slash" (Attacks.cpp
    // multistrikeSteepShare).
    r.push_back(Rule{re(R"(^gains a steep strike for every (\d+) multistrikes performed during sweep slash$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SteepEveryMultistrikes", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Thunder Slash: "The skill's Multistrikes gain 2% additional damage increment for every +1% Steep Strike chance".
    // Additional increment multiplies the increment by (100% + it) (tlidb's Multistrike manual); the chance counts in full.
    r.push_back(Rule{re(R"(^the skill's multistrikes gain ([\d.]+)% additional damage increment for every \+?1% steep strike chance$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MultistrikeIncrementPerSteepChance", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Activation Medium: Preparation's trigger. It sets how often a curse it casts is renewed (curse uptime,
    // SkillDps.cpp).
    r.push_back(Rule{re(R"(^prepares the supported skill every ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("PrepareInterval", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    addSolarRingRules(r);
    // Icy Blade: "+100% chance to grant 1 Steep Strike attempt(s) when this skill hits a Frozen enemy" (its interval
    // is cut off earlier): an attempt makes the next cast a Steep Strike.
    r.push_back(Rule{re(R"(^\+?([\d.]+)% chance to grant 1 steep strike attempt\(?s?\)? when this skill hits a frozen enemy$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SteepStrikeAttemptOnFrozen", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Channelling (tlidb manual, owner): a card's "Max channeled stacks: 5" / "Channels up to 5 stacks" is the skill's
    // base; "+2 Max Channeled Stacks (for the supported skill)" and "+2 to the Min Channeled Stacks" add to it.
    r.push_back(Rule{re(R"(^(?:max channeled stacks: ?|channels up to )(\d+)(?: stacks)?\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BaseMaxChanneledStacks", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Split Shot: Rapid Advance (owner's clips, 2026-12-31): the tag comes from the card (supportTagChange); one attack is one round
    // and one stack, held at max, and one of the round's Projectiles hits the dummy, as without the support.
    r.push_back(Rule{re(R"(^(?:the supported skill )?becomes a channeled skill, which continuously fires projectiles at enemies within a certain area, with the number of projectiles fired each time equal to the skill's projectile quantity\. max channeled stacks: ?(\d+)\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BaseMaxChanneledStacks", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^([+-]?\d+) (?:to (?:the )?)?(max|min|minimum) channeled stacks$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[2].str() == "max" ? "MaxChanneledStacks" : "MinChanneledStacks", ModType::Base,
                                            std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^(max|min|minimum) channeled stacks \+?(\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[1].str() == "max" ? "MaxChanneledStacks" : "MinChanneledStacks", ModType::Base,
                                            std::stod(m[2].str())));
                         return true;
                     }});
    // Melting Flames' Burning Heart: "Debuff: +26% additional Fire Damage taken by the enemy for 3s." with its
    // "Cooldown: 5 s." joined on. Up duration (x Skill Effect Duration) / cooldown of the time (owner).
    r.push_back(Rule{re(R"(^debuff: \+?([\d.]+)% additional (fire|cold|lightning|erosion|physical) damage taken by the enemy )"
                        R"(for ([\d.]+) ?s\. cooldown: ?([\d.]+) ?s\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         Mod mod = make("DamageTaken", ModType::Additional, std::stod(m[1].str()));
                         if (!applyQualifiers(m[2].str() + " ", mod, err)) return false;
                         mod.timedSeconds = std::stod(m[3].str());
                         mod.timedCooldown = std::stod(m[4].str());
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Bitter Thunder's Excruciating Thunder: "Bestows the surging power of lightning to the pact holder, granting +14%
    // additional Lightning Damage and +15% additional Max Damage for 5s." with "Cooldown: 10s." joined on.
    r.push_back(Rule{re(R"(^bestows the surging power of lightning to the pact holder, granting \+?([\d.]+)% additional )"
                        R"(lightning damage and \+?([\d.]+)% additional max damage for ([\d.]+) ?s\. cooldown: ?([\d.]+) ?s\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         Mod lightning = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         if (!applyQualifiers("lightning ", lightning, err)) return false;
                         Mod max = make("MaxDamage", ModType::Additional, std::stod(m[2].str()));
                         for (Mod* mod : {&lightning, &max}) {
                             mod->timedSeconds = std::stod(m[3].str());
                             mod->timedCooldown = std::stod(m[4].str());
                         }
                         out.push_back(std::move(lightning));
                         out.push_back(std::move(max));
                         return true;
                     }});
    // Ice Puppet's Ice Cage: "Focus energy to create an ice prison Near yourself and the Pact Holder, which debuffs
    // Frostbitten enemies inside every second and makes them take +10% additional Cold Damage, up to 4 stacks, for
    // 6s." with its "Cooldown: 10s" line joined on. Value = % per stack, group = "<stacks>|<duration>|<cooldown>".
    r.push_back(Rule{re(R"(^focus energy to create an ice prison near yourself and the pact holder, which debuffs )"
                        R"(frostbitten enemies inside every second and makes them take \+?([\d.]+)% additional cold )"
                        R"(damage, up to (\d+) stacks, for ([\d.]+) ?s\. cooldown: ?([\d.]+) ?s\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("IceCage", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str() + "|" + m[3].str() + "|" + m[4].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Blur (owner): Valerie's Night Stroll's refresh is the only way a new Blur gain resets the Rating. The Corroded
    // line adds Blur Effect. Value = interval (s).
    r.push_back(Rule{re(R"(^refreshes blur upon gaining blur[.,] interval: ?([\d.]+) ?s(?:\. ([+-]?[\d.]+)% blur effect)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlurRefreshInterval", ModType::Base, std::stod(m[1].str())));
                         if (m[2].matched) out.push_back(make("BlurEffect", ModType::Increased, std::stod(m[2].str())));
                         return true;
                     }});
    // "Gains Blur for 1 s after losing Blur": Blur comes back that many seconds after it ends. Value = seconds.
    r.push_back(Rule{re(R"(^gains blur for ([\d.]+) ?s after losing blur$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlurRegainAfterLoss", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Blur Rating gained every second offsets its decay (owner, 2026-11-01); a fixed Blur Rating holds at its value,
    // past the max, as a fixed Fervor Rating does.
    r.push_back(Rule{re(R"(^gains? ([\d.]+) blur rating per second$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlurRatingPerSecond", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^has ([\d.]+) points?(?:\(s\))? of fixed blur rating$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FixedBlurRating", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Warcry (owner, 2026-11-01): Max Warcry Skill Charges do nothing on the dummy (it is recast on cooldown);
    // "Doubles Max Warcry Skill Effects" doubles the per-enemy stack cap.
    r.push_back(Rule{re(R"(^doubles max warcry skill effects$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DoubleMaxWarcryStacks", ModType::Flag, 1.0));
                         return true;
                     }});
    // "+25% additional damage for 3 s after Blur ends". Value = %, group = duration (s).
    r.push_back(Rule{re(std::string("^") + kNum + R"(% additional damage for ([\d.]+) ?s after blur ends$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlurEndDamage", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(std::string("^") + kNum + R"(% additional cooldown recovery speed for god's boon$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("GodsBoonRecovery", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    // Divine Realm: cast on the closest enemy for 8 s with an 8 s cooldown, or prepared every few seconds: up on the
    // dummy. Whether the player stands in it is the Config's "inside divine realm" (owner: builds do either).
    r.push_back(Rule{re(R"(^click the trait skill to use divine realm on the closest enemy for [\d.]+ ?s\. cooldown: [\d.]+ ?s$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DivineRealm", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^every [\d.]+ ?s, prepares divine realm\. prioritizes triggering divine realm on the (?:nearest|farthest) enemy$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DivineRealm", ModType::Flag, 1.0));
                         return true;
                     }});
    // "+6% additional damage for every stack of Blessing when the Divine Realm is active. Stacks up to 8 time(s)":
    // all three types together (owner).
    r.push_back(Rule{re(std::string("^") + kNum +
                        R"(% additional damage for every stack of blessing when the divine realm is active\. stacks up to (\d+) times?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{"total blessing", 1.0, std::stod(m[1].str()) * std::stod(m[2].str()), false, std::nullopt};
                         mod.conditions.push_back({"divine realm active"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^converts all (tenacity|agility) blessing to (?:agility|tenacity) blessing when (outside|within) the divine realm$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[2].str() == "outside" ? "DivineRealmConvertOutside" : "DivineRealmConvertInside",
                                            ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^the increase/decrease of max (?:tenacity|agility) blessing stacks is also applied to (?:agility|tenacity) )"
                        R"(blessing when you're (outside of|within) the divine realm\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[1].str() == "within" ? "DivineRealmMaxShareInside" : "DivineRealmMaxShareOutside",
                                            ModType::Flag, 1.0));
                         return true;
                     }});
    // Thea's Artificial Moon: "+1% additional damage for every stack of Tenacity Blessing or Agility Blessing. Stacks up to 15%
    // time(s)": both together, up to 15% (tlidb /cn/).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% additional damage for every stack of tenacity blessing or agility blessing\. stacks up to ([\d.]+)% times?(?:\(s\))?$)"), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "tenacity and agility blessing", .per = 1.0, .limit = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "1.7% additional damage for every stack of any Blessing owned when outside the Divine Realm, up to an additional
    // +34%", and the same for Attack and Cast Speed.
    r.push_back(Rule{re(std::string("^") + kNum +
                        R"(% additional (damage|attack and cast speed) for every stack of any blessing owned when outside the )"
                        R"(divine realm, up to an additional \+?([\d.]+)%$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const std::vector<std::string> stats =
                             m[2].str() == "damage" ? std::vector<std::string>{"Damage"} : std::vector<std::string>{"AttackSpeed", "CastSpeed"};
                         for (const std::string& stat : stats) {
                             Mod mod = make(stat, ModType::Additional, std::stod(m[1].str()));
                             mod.per = PerStat{"total blessing", 1.0, std::stod(m[3].str()), false, std::nullopt};
                             mod.conditions.push_back({"outside divine realm"});
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    r.push_back(Rule{re(std::string(R"(^(when in the divine realm, )?)") + kNum + R"(% additional damage to enemies in the divine realm$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         mod.conditions.push_back({m[1].matched ? "inside divine realm" : "divine realm active"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(std::string("^") + kNum + R"(% attack and cast speed when outside the divine realm while the divine realm is active$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"AttackSpeed", "CastSpeed"}) {
                             Mod mod = make(stat, ModType::Increased, std::stod(m[1].str()));
                             mod.conditions.push_back({"outside divine realm"});
                             mod.conditions.push_back({"divine realm active"});
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
}

// Desecration, Life costs, Barrage waves, Cold Pulse, Frostbite Rating, Juggernaut, triggers, core talents and Fervor
// Rating.
// Mana taken on use (Fallen Starlight), for Mana consumed recently.
TOB_NOINLINE void addManaConsumedRules(std::vector<Rule>& r) {
    // Mana taken on use (GRosa2_Mana, 2026-12-04): Fallen Starlight's "Consumes 4% of current Mana when casting a Main
    // Skill. Interval: 0.03s". It counts towards Mana consumed recently (Context.cpp, Rosa.cpp's Mana cycle); the interval
    // (read before intervals are taken off, ModParserPreprocess.cpp) caps the uses it takes Mana on (group). ASSUMED: the main skill's casts are the ones counted.
    r.push_back(Rule{re(R"(^consumes ([\d.]+)% of current mana (?:on skill use|when casting a main skill|when you use attack skills)(?: every ([\d.]+) ?s)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ManaConsumedPerCast", ModType::Base, std::stod(m[1].str()));
                         if (m[2].matched) mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

TOB_NOINLINE void addDesecrationAndRatingRules(std::vector<Rule>& r) {
    // Desecration (Blasphemer): inflicted every 5 s, each time a third of the max, refreshing the duration, so it
    // builds to the max (owner).
    r.push_back(Rule{re(R"(^click the trait skill to inflict desecration on the enemy with the highest rarity within [\d.]+ ?m\. )"
                        R"(cooldown: [\d.]+ ?s\. inflicts one-third of the max stacks each time \(rounded up\)$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("InflictDesecration", ModType::Flag, 1.0));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^converts the effects of affixes that increase max blessings stacks into effects that reduce max )"
                        R"(blessings stacks and increase max desecration stacks\. increases max desecration stacks by up to (\d+) )"
                        R"(for each type of blessings$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlessingToDesecration", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^if the max blessings stacks are further increased when the max stacks of all blessings are 0, converts )"
                        R"(the effects of their affixes into effects that increase max desecration stacks\. desecration stacks up )"
                        R"(to (\d+) times$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ExtremeDesecration", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Life costs (owner, 2026-11-01): "Consumes 10% of current Life on skill use", "Consumes 2% of current Life when you
    // use Attack Skills", "Consumes 10% of current Life and Energy Shield per second while Fervor is active". They
    // count towards Life consumed recently (SkillDps); no DPS effect of their own.
    r.push_back(Rule{re(R"(^consumes ([\d.]+)% of current life(?: and energy shield)? (on skill use|when you use attack skills|per second)( while fervor is active)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const bool perSecond = m[2].str() == "per second";
                         Mod mod = make(perSecond ? "LifeConsumedPerSecond" : "LifeConsumedPerCast", ModType::Base,
                                        std::stod(m[1].str()));
                         if (m[2].str() == "when you use attack skills") mod.requiredTags = bit(SkillTag::Attack);
                         if (m[3].matched) mod.conditions.push_back({"fervor"});
                         if (m[0].str().find("and energy shield") != std::string::npos) {   // the defences' (Defence.cpp setLosses)
                             Mod shield = mod;
                             shield.stat = "PoolLoss";
                             shield.group = perSecond ? "shield|current|Time|1" : "shield|current|Use|0";
                             out.push_back(std::move(shield));
                         }
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "+1% additional duration for the current Warcry for each enemy affected by Warcry" (owner, 2026-11-01): the
    // Warcry's duration x (1 + 1% x the enemies it affects), the dummy's count plus the minimum (Build.cpp).
    r.push_back(Rule{re(R"(^([+-]?[\d.]+)% additional duration for the current warcry for each enemy affected by warcry$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("WarcryDurationPerEnemy", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Barrage waves (owner, 2026-11-01): "Barrage Skills +60% damage increase per wave", "The supported skill +20%
    // damage increase per wave" (increased damage per wave after the first, averaged over the waves, SkillDps);
    // "+125% chance to +1 to Barrage Skill Total Waves when casting a Barrage Skill" (value = chance, group = waves).
    r.push_back(Rule{re(R"(^(barrage skills|the supported skill) \+?([\d.]+)% damage increase per wave$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BarrageWaveDamage", ModType::Increased, std::stod(m[2].str()));
                         if (m[1].str() == "barrage skills") mod.requiredTags = bit(SkillTag::Barrage);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?([\d.]+)% chance to \+?(\d+) to barrage skill total waves when casting a barrage skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BarrageExtraWaves", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         mod.requiredTags = bit(SkillTag::Barrage);
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Blizzard (owner, 2026-12-02): "Drops 1 wave of Blizzard in its base state" and "+2 total waves of the skill" (Hail's
    // "+1 total waves for the supported skill"): every cast drops all its waves, each at full damage (SkillDps).
    r.push_back(Rule{re(R"(^drops (\d+) waves? of [a-z' ]+ in its base state$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BarrageBaseWaves", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^\+?(\d+) total waves(?: of the skill)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BarrageTotalWaves", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    auto flagMod = [](const char* stat, std::vector<Mod>& out) {
        out.push_back(make(stat, ModType::Flag, 1.0));
        return true;
    };
    // Flame Jet (owner, 2026-12-02): Furnace's "+2 erupted Fire Bomb(s)", every bomb on the dummy as the card's 2;
    // Scorched Earth's "Eruption Interval is no longer affected by Cast Speed".
    r.push_back(Rule{re(R"(^\+?(\d+) erupted fire bombs?(?:\(s\))?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("EruptedFireBombs", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^(?:the supported skill's )?eruption interval is no longer affected by cast speed$)"),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("EruptionNoCastSpeed", out); }});
    // Blizzard's Drop Speed (owner, 2026-12-02): only how fast its waves fall, no DPS effect; it times them on the Dummy.
    r.push_back(Rule{re(R"(^this skill's drop speed is affected by cast speed, up to \+?100%, but never slower than base speed$)"),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("DropSpeedFromCastSpeed", out); }});
    // Avalanche (owner's clips, 2026-12-02): every wave lands at once and counts as the last (barrageWaveBonus).
    static const std::string kTogether = R"(all waves(?: of the supported skill)? will be released at the same time)";
    static const std::string kLastWave = R"(all waves(?: of the supported skill)? are considered the last wave)";
    r.push_back(Rule{re("^" + kTogether + "$"),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("BarrageWavesTogether", out); }});
    r.push_back(Rule{re("^" + kLastWave + "$"),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("BarrageAllLastWave", out); }});
    r.push_back(Rule{re("^" + kTogether + R"((?:\\n| ))" + kLastWave + "$"),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         return flagMod("BarrageWavesTogether", out) && flagMod("BarrageAllLastWave", out);
                     }});
    // Freezing Point: "The supported skill's Barrage wave bonus is fixed at 0" (damage increase per wave counts for nothing).
    r.push_back(Rule{re(R"(^(?:the supported skill's )?barrage wave bonus is fixed at 0$)"),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return flagMod("NoBarrageWaveBonus", out); }});
    // Freezing Point (owner, 2026-12-02): an Empower Skill with no casting action, cast on its 2 s cooldown; its hits still
    // deal damage, and the debuffs it inflicts on hit take its Empower Effect and reach every skill (load/Skills.cpp).
    // The 4 s debuff outlasts the cooldown, so it is always up. tlidb runs the three together with a literal backslash-n
    // (or a line break).
    auto noCastingAction = [=](std::vector<Mod>& out) { return flagMod("NoCastingAction", out); };
    auto debuffEmpower = [=](std::vector<Mod>& out) { return flagMod("DebuffsTakeEmpowerEffect", out); };
    auto cooldownSet = [](const std::string& seconds, std::vector<Mod>& out) {
        out.push_back(make("SkillCooldownSet", ModType::Base, std::stod(seconds)));
        return true;
    };
    static const std::string kNoCast = R"((?:the supported skill )?becomes an empower skill and no longer has a casting action)";
    static const std::string kEmpowerDebuffs = R"(debuffs inflicted when the supported skill hits are now affected by empower effect)";
    static const std::string kCooldownSet =
        R"((?:the )?cooldown (?:of the supported skill )?becomes ([\d.]+) ?s, and the duration of inflicted debuffs becomes [\d.]+ ?s)";
    r.push_back(Rule{re("^" + kNoCast + "$"),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return noCastingAction(out); }});
    r.push_back(Rule{re("^" + kEmpowerDebuffs + "$"),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) { return debuffEmpower(out); }});
    r.push_back(Rule{re("^" + kCooldownSet + "$"),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) { return cooldownSet(m[1].str(), out); }});
    r.push_back(Rule{re("^" + kNoCast + R"((?:\\n| ))" + kEmpowerDebuffs + R"((?:\\n| ))" + kCooldownSet + "$"),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         return noCastingAction(out) && debuffEmpower(out) && cooldownSet(m[1].str(), out);
                     }});
    // Gemma's Cold Pulse: Frostbitten Heart's trigger interval, Dance of Frost's "-2 s Cold Pulse Interval", Blooming
    // Frost Flower's extra cast per Frostbite (its per-target interval). The pulse itself is worked out in SkillDps.
    r.push_back(Rule{re(R"(^cold pulse interval ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ColdPulseInterval", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^([+-][\d.]+) ?s cold pulse interval$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ColdPulseInterval", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^cold pulse on frostbite interval ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ColdPulseFrostbiteInterval", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Dance of Frost's stacks: one per pulse hit of their 8 s (Build.cpp sets "cold pulse hits recently").
    r.push_back(Rule{re(R"(^cold pulse hit cold damage taken ([\d.]+) cap (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         Mod mod = make("DamageTaken", ModType::Additional, std::stod(m[1].str()));
                         if (!applyQualifiers("cold ", mod, err)) return false;
                         const double cap = std::stod(m[2].str());
                         mod.per = PerStat{"cold pulse hits recently", 1.0, std::nullopt, false, cap, cap};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Wings of Light's add-on to Intimidated: while the enemy is Intimidated, per Crowd Control type on it (up to the
    // stacks), on Spell damage, scaled by Intimidating Effect (owner, 2026-11-02). ASSUMED: the ailment damage of
    // non-Spell skills is left out.
    r.push_back(Rule{re(R"(^intimidated spell damage taken ([\d.]+) per crowd control type up to (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("DamageTaken", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Spell);
                         mod.conditions.push_back({"intimidated"});
                         mod.effectStat = "IntimidatingEffect";
                         mod.per = PerStat{.var = "crowd control types", .per = 1.0, .maxSteps = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^frostbite rating upper limit (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FrostbiteRatingCap", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Value: the rating per type; group: the cap of that bonus (owner: 350 caps the bonus, which can pass the
    // Frostbite Rating's upper limit).
    r.push_back(Rule{re(R"(^frostbite rating per affliction type ([\d.]+) up to ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FrostbiteRatingPerAffliction", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "inflicts paralysis, blind, weaken, slow, taunt, and frostbite": each one named.
    r.push_back(Rule{re(R"(^(attacks )?inflicts? ((?:(?:paralysis|weaken|slow|blind|taunt|frostbite|intimidated)(?:,? and |, |$))+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         static const Re kName = re(R"(paralysis|weaken|slow|blind|taunt|frostbite|intimidated)");
                         const std::string list = m[2].str();
                         for (std::sregex_iterator it(list.begin(), list.end(), kName.regex()), end; it != end; ++it) {
                             std::string name = it->str();
                             name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                             Mod mod = make("Inflict" + name, ModType::Flag, 1.0);
                             if (m[1].matched) mod.requiredTags = bit(SkillTag::Attack);
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    r.push_back(Rule{re(R"(^proximity debuff ([+-]?[\d.]+) (.*)damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         Mod mod = make("DamageTaken", ModType::Additional, std::stod(m[1].str()));
                         if (!applyQualifiers(m[2].str(), mod, err)) return false;
                         mod.conditions.push_back({kNotInProximity, true});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^euphoria per remnant stack ([\d.]+) (\d+) ?(.*)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         if (!applyQualifiers(m[3].str(), mod, err)) return false;
                         mod.per = PerStat{.var = "remnant stacks", .per = 1.0, .maxSteps = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^supported skill debuff ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DamageTaken", ModType::Additional, std::stod(m[1].str())));
                         return true;
                     }});
    // Juggernaut at max stacks: Armor scaled down (EnemyArmor, SkillDps) and the resistance as penetration, like
    // Elementalist's Dirge. ASSUMED: the dummy holds every stack while the skill crits.
    r.push_back(Rule{re(R"(^juggernaut ([\d.]+) ([\d.]+) (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         const double stacks = std::stod(m[3].str());
                         out.push_back(make("EnemyArmor", ModType::Increased, -std::stod(m[1].str()) * stacks));
                         Mod pen = make("Penetration", ModType::Base, std::stod(m[2].str()) * stacks);
                         if (!applyQualifiers("elemental and erosion", pen, err)) return false;
                         out.push_back(std::move(pen));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^trauma stack debuff ([\d.]+) ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         Mod mod = make("DamageTaken", ModType::Additional, std::stod(m[1].str()));
                         if (!applyQualifiers("hit physical", mod, err)) return false;
                         mod.per = PerStat{.var = "trauma stacks", .per = 1.0, .limit = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^wilt stack debuff ([\d.]+) (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("DamageTaken", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "wilt stacks", .per = 1.0, .multiplies = true, .maxSteps = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^deterioration stack debuff ([\d.]+) (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("DeteriorationDamage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "deterioration stacks", .per = 1.0, .maxSteps = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "Adds Elemental Damage equal to 1.4% of Max Energy Shield to Attacks and Spells": the full amount of each of
    // Fire, Cold and Lightning (owner, 2026-11-02).
    r.push_back(Rule{re(std::string("^adds elemental damage equal to ") + kNum + R"(% of max energy shield to attacks and spells$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (DamageType t : {DamageType::Fire, DamageType::Cold, DamageType::Lightning})
                             for (const char* stat : {"AddedDamageMin", "AddedDamageMax"}) {
                                 Mod mod = make(stat, ModType::Base, std::stod(m[1].str()) / 100.0);
                                 mod.damageTypes = bit(t);
                                 mod.per = PerStat{.var = "max energy shield", .per = 1.0, .exact = true};
                                 out.push_back(std::move(mod));
                             }
                         return true;
                     }});
    r.push_back(Rule{re(R"(^proximity stacked debuff ([\d.]+) (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("DamageTaken", ModType::Additional, std::stod(m[1].str()) * std::stod(m[2].str()));
                         mod.conditions.push_back({kNotInProximity, true});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // The nearest minion's Max Life is the Config's "synthetic troop max life" (not worked out by the engine); none
    // without a Synthetic Troop skill.
    r.push_back(Rule{re(R"(^tangle damage ([\d.]+) per (\d+) synthetic troop max life up to ([\d.]+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Tangle);
                         mod.per = PerStat{.var = "synthetic troop max life", .per = std::stod(m[2].str()),
                                           .limit = std::stod(m[3].str())};
                         mod.conditions.push_back({"has synthetic troops"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^inflicts frostbite when cold pulse hits an enemy$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ColdPulseFrostbite", ModType::Flag, 1.0));
                         return true;
                     }});
    // "Triggers the Main Active Skill every 1.5 s": one more cast of the main skill every interval, beside your own
    // (owner, 2026-11-01). Value = the interval (s).
    r.push_back(Rule{re(R"(^triggers the main active skill every ([\d.]+) ?s$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MainSkillTriggerInterval", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Immolating World: "Triggers a Main Skill once every 0.5 s while having at least 20 Max Blessing Stack(s). The
    // interval is affected by Cast Speed": the main skill's casts come from this trigger alone (owner). Group: the
    // max stacks needed, the three types together.
    r.push_back(Rule{re(R"(^triggers a main skill once every ([\d.]+) ?s while having at least (\d+) max blessing stacks?\. )"
                        R"(the interval is affected by cast speed$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BlessingTrigger", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // tlidb: "Additional <type> Blessing stacks will not count towards maximum <type> Blessing stacks" and are never
    // consumed. "Own 2 additional stacks of Tenacity Blessing".
    r.push_back(Rule{re(R"(^own (\d+) additional stacks? of (focus|agility|tenacity) blessing$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         std::string name = m[2].str();
                         name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                         out.push_back(make("Additional" + name + "Blessing", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // "+30% chance to gain Agility Blessing per 2 m you move": the dummy test stands still.
    r.push_back(Rule{re(R"(^[+-]?[\d.]+% chance to gain (focus|agility|tenacity) blessing per [\d.]+ ?m you move$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         std::string name = m[1].str();
                         name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
                         out.push_back(make(name + "BlessingSourceOffDummy", ModType::Flag, 1.0));
                         return true;
                     }});
    // Divine Grace (a Blending Ritual, owner's hover 2026-10-28): "Changes the base effect of all Blessings to: +4%
    // additional damage and -4% additional damage taken (multiplies) | Max stacks of each Blessing: 4".
    r.push_back(Rule{re(std::string(R"(^changes the base effect of all blessings to: )") + kNum +
                        R"(% additional damage(?: and ([+-]?[\d.]+)% additional damage taken)?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AllBlessingBase", ModType::Override, std::stod(m[1].str())));
                         // "-4% additional damage taken (multiplies)": every stack multiplies (SkillDps, defences).
                         if (m[2].matched) out.push_back(make("AllBlessingTaken", ModType::Override, std::stod(m[2].str())));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^max stacks of each blessing: (\d+)$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlessingMaxFixed", ModType::Override, std::stod(m[1].str())));
                         return true;
                     }});
    // Transition (core talent / blend): "When casting a skill, there is a 50% chance for that cast to deal +16%
    // additional damage". Averaged over casts it is chance x bonus as one additional multiplier (independent of the
    // other multipliers, so the mean of the product is the product of the means).
    r.push_back(Rule{re(std::string(R"(^when casting a skill, there is an? ([\d.]+)% chance for that cast to deal )") + kNum +
                        R"(% additional damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("Damage", ModType::Additional,
                                            std::stod(m[1].str()) / 100.0 * std::stod(m[2].str())));
                         return true;
                     }});
    // Impermanence: "-90% additional Min Physical Damage, and +80% additional Max Physical Damage".
    r.push_back(Rule{re(std::string("^") + kNum + R"(% additional min (\w+ )?damage,? and )" + kNum +
                        R"(% additional max (\w+ )?damage$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         Mod lo = make("MinDamage", ModType::Additional, std::stod(m[1].str()));
                         Mod hi = make("MaxDamage", ModType::Additional, std::stod(m[3].str()));
                         if (!applyQualifiers(m[2].str(), lo, err) || !applyQualifiers(m[4].str(), hi, err)) return false;
                         out.push_back(std::move(lo));
                         out.push_back(std::move(hi));
                         return true;
                     }});
    // Joined Force: "Adds 60% of the damage of the Off-Hand Weapon to the final damage of the Main-Hand Weapon"
    // (with "Off-Hand Weapons do not participate in Attacks while Dual Wielding", inert): the off-hand's share
    // joins the main hand, as Joined Forces / Conspire do (confirmed).
    r.push_back(Rule{re(std::string(R"(^adds )") + kNum +
                        R"(% of the damage of the off-hand weapon to the final damage of the main-hand weapon$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("OffHandMerge", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Play Safe: "100% of the bonuses and additional bonuses to Cast Speed is also applied to Spell Burst Charge
    // Speed" (tlidb Spell Burst page: "100% of Cast Speed bonuses and additional bonuses").
    r.push_back(Rule{re(std::string("^") + kNum +
                        R"(% of (?:the )?(?:bonuses and additional bonuses to cast speed|cast speed bonuses and additional bonuses) )"
                        R"((?:is|are) also applied to spell burst charge speed$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("CastSpeedToBurstCharge", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Insatiable Greed (Law of Greed): "150% of the bonuses to Attack Speed is also applied to Spell Burst Charge Speed":
    // the increased bonuses only (Play Safe names "bonuses and additional bonuses"). SpellBurst.cpp burstTiming.
    r.push_back(Rule{re(std::string("^") + kNum + R"(% of the bonuses to attack speed (?:is|are) also applied to spell burst charge speed$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AttackSpeedToBurstCharge", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Ambition: "+100% chance to gain 10 Fervor rating on hit" and "Gains Fervor when there are enemies Nearby"
    // (the dummy is Nearby): Fervor sources; the dummy sits at max Fervor Rating (confirmed).
    // "Has 80 point(s) of fixed Fervor Rating": Fervor held at that rating (owner, 2026-10-30).
    r.push_back(Rule{re(R"(^has ([\d.]+) points?(?:\(s\))? of fixed fervor rating$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FixedFervorRating", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
}

// Steep Strike lines of supports and slates: Keen Edge, Big Stride and the Nether King's trigger.
TOB_NOINLINE void addSteepStrikeRules(std::vector<Rule>& r) {
    // Thunder Slash: Keen Edge: "-1 to the number of Multistrikes required for the supported skill's Steep Strike
    // attempts": the card's 2 becomes 1.
    r.push_back(Rule{re(R"(^([+-]?\d+) to the number of multistrikes required(?: for the supported skill)?'s steep strike attempts$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SteepEveryMultistrikes", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Thunder Slash: Big Stride: "After moving 8 m, the supported skill is guaranteed to launch a Steep Strike over the
    // next 4s": every cast is a Steep Strike for 4 s after moving 8 m (owner, 2026-12-05); Config "big stride uptime"
    // (%) sets how much of the fight that is (Attacks.cpp attackParts).
    r.push_back(Rule{re(R"(^after moving [\d.]+ ?m, the supported skill is guaranteed to launch a steep strike over the next [\d.]+ ?s$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SteepStrikeAfterMoving", ModType::Base, 1.0));
                         return true;
                     }});
    // Nether King's Banishment effect for Spell Burst (fullBurstTrigger, load/Skills.cpp).
    r.push_back(Rule{re(R"(^when spell burst is fully charged, triggers the main spell skill on the nearest enemy within [\d.]+ ?m and attempts to activate the main spell skill's spell burst\.?$)"),
                     [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FullBurstTriggersMain", ModType::Flag, 1.0));
                         return true;
                     }});
    // Solid River: the same from a Charge Speed on (burstTriggerAtSpeed, load/Skills.cpp).
    r.push_back(Rule{re(std::string("^when burst charge recovery speed is at least ") + kNum +
                        R"(% of the base value, reaching the max spell burst charge triggers the main skill on the nearest enemy within [\d.]+ ?m and attempts to activate the main spell skill's spell burst\.?$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FullBurstTriggersMainAt", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Nether King's Banishment effect for Steep Strike: "+1% chance to trigger a Main Steep Strike Skill for every 1%
    // Steep Strike Chance exceeding 100% when casting a Main Steep Strike Skill. +40% additional damage and +40% additional
    // Skill Area for the triggered skill" (Attacks.cpp attackParts). Rampage takes the Skill Area (owner, 2026-12-26).
    r.push_back(Rule{re(R"(^\+?([\d.]+)% chance to trigger a main steep strike skill for every 1% steep strike chance exceeding 100% when casting a main steep strike skill\. \+?([\d.]+)% additional damage and \+?([\d.]+)% additional skill area for the triggered skill$)"),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("SteepTriggerPerExcess", ModType::Base, std::stod(m[1].str())));
                         out.push_back(make("SteepTriggerDamage", ModType::Base, std::stod(m[2].str())));
                         out.push_back(make("SteepTriggerArea", ModType::Base, std::stod(m[3].str())));
                         return true;
                     }});
}

} // namespace

void addBlessingLineRules(std::vector<Rule>& r) {
    addNumbedAndBlessingRules(r);
    addNewGodRules(r);
    addFlameSlashAndMeteorRules(r);
    addHoundsFangsRules(r);
    addIceLancesRules(r);
    addShadowSwampRules(r);
    addTheaShotgunAndRealmRules(r);
    addSteepStrikeRules(r);
    addDesecrationAndRatingRules(r);
    addManaConsumedRules(r);
}

} // namespace tob::parser
