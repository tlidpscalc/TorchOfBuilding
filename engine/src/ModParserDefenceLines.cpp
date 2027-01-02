// The smaller defence lines, read whole as written (ModParserRaw.cpp tries these with its own): what keeps ailments, spells
// and blocked damage off you, resistances and pools that follow another value, and values a line fixes. Defence.cpp reads them.
//
// Left inert: what needs an enemy defeated, and the chance to be spared an
// ailment's damage only (no ailment on you is worked out).

#include "ModParserInternal.h"

#include <algorithm>
#include <initializer_list>
#include <string>
#include <utility>

namespace tob::parser {

namespace {

const std::string kValue = R"(\(?(?:[\d.]+–)?([\d.]+)\)?)";
// A belt's Blending Ritual writes the core talent first: "[Resistance] +1% chance to ...".
const std::string kStart = R"(^(?:\[[^\]]+\] )?)";
const std::string kEnd = R"((?: ?\(max active divinity: \d+\))?\.?$)";

// The patterns start with "^", which kStart replaces.
// One mod whose value is the line's number, signed when the pattern starts with "([+-]?)".
Rule valueRule(const std::string& pattern, const char* stat, ModType type = ModType::Base) {
    return Rule{re(kStart + pattern.substr(1) + kEnd), [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                    const std::size_t at = m.size() - 1;
                    const double sign = at > 1 && m[1].str() == "-" ? -1.0 : 1.0;
                    out.push_back(make(stat, type, sign * std::stod(m[at].str())));
                    return true;
                }};
}

Rule flagRule(const std::string& pattern, std::initializer_list<const char*> stats) {
    return Rule{re(kStart + pattern.substr(1) + kEnd), [names = std::vector<std::string>(stats.begin(), stats.end())](const std::smatch&, std::vector<Mod>& out, std::string&) {
                    for (const std::string& stat : names) out.push_back(make(stat, ModType::Flag, 1.0));
                    return true;
                }};
}

// "Immune to Trauma", "Immune to Trauma Damage": shown on the Main tab. "Immune to Ignite" and the Crowd Control ones are
// in ModParser.cpp's table; a Netherrealm map reads them.
void addImmunities(std::vector<Rule>& r) {
    r.push_back(flagRule("^immune to trauma", {"ImmuneToTrauma"}));
    r.push_back(flagRule("^immune to wilt", {"ImmuneToWilt"}));
    r.push_back(flagRule("^immune to freeze", {"ImmuneToFreeze"}));
    r.push_back(flagRule("^immune to taunt", {"ImmuneToTaunt"}));
    r.push_back(flagRule("^immune to trauma damage", {"ImmuneToTraumaDamage"}));
    r.push_back(flagRule("^immune to wilt damage", {"ImmuneToWiltDamage"}));
    r.push_back(flagRule("^immune to ignite damage", {"ImmuneToIgniteDamage"}));
    // The effect on you, Ignite's Scorch too, that much weaker; none at -100% (owner, 2026-12-25).
    r.push_back(Rule{re(kStart + "(?:\\(-[\\d.]+–)?([+-]?)" + kValue + "% (ignite|numbed|paralysis|slow|weaken) effect received" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("EffectReceived", ModType::Base, (m[1].str() == "-" ? -1.0 : 1.0) * std::stod(m[2].str())));
                         out.back().group = m[3].str();
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "(-)" + kValue + "% to paralysis, weaken, and slow effects received while attack and spell block chance is no less than 50%" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* effect : {"paralysis", "weaken", "slow"}) {
                             out.push_back(make("EffectReceivedAtHalfBlock", ModType::Base, -std::stod(m[2].str())));
                             out.back().group = effect;
                         }
                         return true;
                     }});
    // Crossing the Divine Threshold.
    r.push_back(Rule{re(kStart + "immune to crowd control effects and curses while inside the divine realm" + kEnd), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"ImmuneToCrowdControl", "ImmuneToCurses"}) {
                             out.push_back(make(stat, ModType::Flag, 1.0));
                             out.back().conditions.push_back({"inside divine realm"});
                         }
                         return true;
                     }});
    // The dummy leaves it full: Config "energy shield is not full".
    r.push_back(Rule{re(kStart + "\\+?" + kValue + "% (attack, cast, and )?movement speed when (?:the )?energy shield is not full" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"MovementSpeed", "AttackSpeed", "CastSpeed"}) {
                             if (stat != std::string_view("MovementSpeed") && !m[2].matched) continue;
                             out.push_back(make(stat, ModType::Increased, std::stod(m[1].str())));
                             out.back().conditions.push_back({"energy shield is not full"});
                         }
                         return true;
                     }});
    // An item's own Armor and Evasion (LoadContext::gearSlotDefence).
    r.push_back(Rule{re(kStart + "\\+?" + kValue + "% gear (armor|evasion)" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[2].str() == "armor" ? "GearArmorPct" : "GearEvasionPct", ModType::Increased, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "\\+?" + kValue + "% additional minion damage when life or energy shield is 50% or higher" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Minion);
                         mod.conditions.push_back({"life and energy shield below half", true});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Every crowd control effect on you, as a map's "+120% additional crowd control effects received" (owner, 2026-12-25).
    r.push_back(Rule{re(kStart + "effects of control effects received ([+-]?)" + kValue + "%" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("EffectReceived", ModType::Base, (m[1].str() == "-" ? -1.0 : 1.0) * std::stod(m[2].str())));
                         out.back().group = "crowd control";
                         return true;
                     }});
    r.push_back(flagRule("^immune to trauma, wilt, and ignite", {"ImmuneToTrauma", "ImmuneToWilt", "ImmuneToIgnite"}));
    r.push_back(Rule{re(kStart + "immune to freeze while having energy shield" + kEnd), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ImmuneToFreeze", ModType::Flag, 1.0);
                         mod.conditions.push_back({{}, false, "max energy shield", 1.0});
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// Immunities with a condition (Chaotic Ending, Dawn Break, Beneath the Styx, Verdant Steps, Illusory Chimera).
void addStateImmunities(std::vector<Rule>& r) {
    auto immune = [](std::vector<const char*> stats, Condition when) {
        return [=](const std::smatch&, std::vector<Mod>& out, std::string&) {
            for (const char* stat : stats) {
                out.push_back(make(stat, ModType::Flag, 1.0));
                out.back().conditions.push_back(when);
            }
            return true;
        };
    };
    r.push_back(Rule{re(kStart + "immune to freeze when focus blessing reaches max stacks" + kEnd), immune({"ImmuneToFreeze"}, {"focus blessing at max"})});
    r.push_back(Rule{re(kStart + "immune to trauma while fervor is active" + kEnd), immune({"ImmuneToTrauma"}, {"fervor"})});
    r.push_back(Rule{re(kStart + "immune to trauma, ignite, and wilt when there are at least " + kValue + " excess stacks?(?:\\(s\\))? of min channeled stacks" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string& err) {
                         return immune({"ImmuneToTrauma", "ImmuneToIgnite", "ImmuneToWilt"}, {{}, false, "excess min channeled stacks", std::stod(m[1].str())})(m, out, err);
                     }});
    auto origins = [](std::vector<const char*> stats, std::vector<const char*> needed) {
        return [=](const std::smatch&, std::vector<Mod>& out, std::string&) {
            for (const char* stat : stats) {
                out.push_back(make(stat, ModType::Flag, 1.0));
                for (const char* origin : needed) out.back().conditions.push_back({std::string("affected by origin of ") + origin});
            }
            return true;
        };
    };
    r.push_back(Rule{re(kStart + "when simultaneously affected by origin of ice, origin of fire, and origin of thunder, you and your minions are immune to elemental ailments?" + kEnd),
                     origins({"ImmuneToElementalAilments"}, {"ice", "fire", "thunder"})});
    r.push_back(Rule{re(kStart + "when simultaneously affected by origin of rock and origin of erosion, you and your minions are immune to wilt and trauma" + kEnd),
                     origins({"ImmuneToWilt", "ImmuneToTrauma"}, {"rock", "erosion"})});
}

// Lines that depend on what you equip or are in.
void addEquippedLines(std::vector<Rule>& r) {
    auto elemental = [](std::vector<Mod>& out, const std::string& prefix, double value) {
        for (const char* type : {"Fire", "Cold", "Lightning"}) out.push_back(make(prefix + type + "Resistance", ModType::Base, value));
    };
    r.push_back(Rule{re(kStart + "when a defensive skill is equipped in the (first|second|third|fourth|fifth) slot, \\+?" + kValue + "% elemental resistance" + kEnd),   // Enamor
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         elemental(out, "", std::stod(m[2].str()));
                         for (Mod& mod : out) mod.conditions.push_back({"defensive skill in the " + m[1].str() + " slot"});
                         return true;
                     }});
    // The follower's Frost Shield (Potent Resistance), at its share of the time.
    r.push_back(Rule{re("^(?:potent resistance ?: ?)?\\+?" + kValue + "% max elemental and erosion resistances? to affected allies(?: while this skill lasts)?" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         elemental(out, "Max", std::stod(m[1].str()));
                         out.push_back(make("MaxErosionResistance", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Breakthrough: Adaptive Armor (owner's screenshot, 2026-12-25): the follower's other skills, counted by followerSkillTypes
    // (load/Follower.cpp).
    r.push_back(Rule{re("^for each (cold|fire|lightning|erosion) skill, grants \\+?" + kValue + "% max (cold|fire|lightning|erosion) resistance to you and causes you to take -" + kValue +
                        "% additional (cold|fire|lightning|erosion) damage" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         auto type = [](const std::string& t) {
                             return t == "cold" ? DamageType::Cold : t == "fire" ? DamageType::Fire : t == "lightning" ? DamageType::Lightning : DamageType::Erosion;
                         };
                         std::string kind = m[3].str();
                         kind[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(kind[0])));
                         out.push_back(make("Max" + kind + "Resistance", ModType::Base, std::stod(m[2].str())));
                         out.push_back(make("IncomingDamage", ModType::Additional, -std::stod(m[4].str())));
                         out.back().damageTypes = bit(type(m[5].str()));
                         for (Mod& mod : out) mod.per = PerStat{.var = "other follower " + m[1].str() + " skills"};
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "while in vigilant, iris -" + kValue + "% additional damage taken" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("IncomingDamage", ModType::Additional, -std::stod(m[1].str())));
                         out.back().conditions.push_back({"in vigilant"});
                         return true;
                     }});
    // Webbed Arcane Headscarf ("aborbs", as the game writes it).
    r.push_back(Rule{re(kStart + "when the energy shield is lower than " + kValue + " ?, barrier breaks after blocking hit damage " + kValue + " times" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BarrierBreaks", ModType::Base, std::stod(m[2].str())));
                         out.back().group = m[1].str();   // under this much Energy Shield
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "when max life is higher than " + kValue + " ?, creates a barrier that abs?orbs " + kValue + "% damage" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BarrierAbsorbs", ModType::Base, std::stod(m[2].str())));
                         out.back().conditions.push_back({{}, false, "max life", std::stod(m[1].str()) + 1e-6});
                         return true;
                     }});
}

// Lines that follow the Blessings, the Kismets installed or the attributes.
// Lines whose size the calculation works out (mechanics/DefenceUses.cpp).
void addUseLines(std::vector<Rule>& r) {
    r.push_back(Rule{re("^when (?:the supported|this) skill is channeled, \\+?" + kValue + "% chance to avoid damage for every channeled stack, up to (\\d+) times?(?:\\(s\\))?" + kEnd),   // Wind Barrier
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("AvoidPerChanneledStack", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re("^gains a stack of buff when you use the supported skill: \\+?" + kValue + "% evasion per stack of buffs?" + kEnd),   // Emergency Avoidance
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("EvasionPerMobilityUse", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "\\+?" + kValue + "% life regain and (?:energy )?shield regain for combo finishers" + kEnd),   // Vajra Handguards
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FinisherRegain", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    // Alloy Covenant, United Stand: the troops' own Regain, and its share for you (Defence.cpp).
    r.push_back(Rule{re(kStart + "\\+?" + kValue + "% life regain and energy shield regain for minions" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"LifeRegain", "ShieldRegain"}) {
                             out.push_back(make(stat, ModType::Base, std::stod(m[1].str())));
                             out.back().requiredTags = bit(SkillTag::Minion);
                         }
                         return true;
                     }});
    r.push_back(Rule{re(kStart + kValue + "% of the life and energy shield regain effect of synthetic troop minions is also applied to you" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("TroopRegainToYou", ModType::Base, std::stod(m[1].str())));
                         out.back().conditions.push_back({"has synthetic troops"});
                         return true;
                     }});
    // Ice-Fire Radiance (SkillDps.cpp frostfireBlend). Its Mana part is not counted.
    r.push_back(Rule{re("^regenerates " + kValue + "% life and mana per second when entering frostfire rampage\\. the effect gradually falls off to 0 within ([\\d.]+) ?s" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("FrostfireRegen", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Red Shoes of Cruelty: a share of the Movement Speed bonus, up to a most.
    r.push_back(Rule{re("^(?:\\[[^\\]]+\\] ?)?while main terra skill is active, takes true damage equal to a percentage of max life and energy shield\\. this percentage equals " + kValue +
                        "% of movement speed bonus, up to " + kValue + "%" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TerraTrueDamagePerSpeed", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re("^while main terra skill is active, additionally increases the damage taken by enemies within the terra skill area by a percentage that equals " + kValue +
                        "% of movement speed bonus, up to " + kValue + "%" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TerraDamageTakenPerSpeed", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// What gives Deflection and what keeps it (Defence.cpp Deflection; mechanics/DefenceUses.cpp deflectionSources).
void addDeflectionLines(std::vector<Rule>& r) {
    auto timed = [](const char* stat) {
        return [stat](const std::smatch& m, std::vector<Mod>& out, std::string&) {   // 1 stacks, 2 the interval or metres
            Mod mod = make(stat, ModType::Base, std::stod(m[1].str()));
            mod.group = m[2].str();
            out.push_back(std::move(mod));
            return true;
        };
    };
    const std::string stacks = R"((\d+) stacks?(?:\(s\))? of deflection)";
    r.push_back(Rule{re(kStart + "gains " + stacks + " every ([\\d.]+) ?s if you have been hit recently" + kEnd), timed("DeflectionWhenHit")});   // Adaptive Defense
    // The follower's Emergency Evasion, as FollowerEditor writes it.
    r.push_back(Rule{re(kStart + "gains " + stacks + " every ([\\d.]+) ?s" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         if (std::stod(m[2].str()) <= 0.0) return false;
                         out.push_back(make("DeflectionGain", ModType::Base, std::stod(m[1].str()) / std::stod(m[2].str())));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "gains " + stacks + " when reaping\\.? interval:? ?([\\d.]+) ?s" + kEnd), timed("DeflectionOnReap")});
    r.push_back(Rule{re(kStart + "for every ([\\d.]+) ?m moved, gains " + stacks + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("DeflectionPerMove", ModType::Base, std::stod(m[2].str()));
                         mod.group = m[1].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(flagRule("^gains max stacks of deflection if you haven't been hit recently", {"DeflectionWhenCalm"}));
    r.push_back(Rule{re(kStart + "deflection is no longer consumed when hit, but deflection now only lasts for ([\\d.]+) ?s" + kEnd),   // Into the Night
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("DeflectionLasts", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + R"(when hit while having at least (\d+) stacks?(?:\(s\))? of agility blessing, consumes \d+ stacks?(?:\(s\))? of agility blessing instead of losing deflection\. interval: ?([\d.]+) ?s)" + kEnd),
                     timed("DeflectionForAgility")});
    r.push_back(Rule{re(kStart + R"(after a stack of agility blessing is devoured, the next certain instances of hit damage taken do not lose deflection\. \+?(\d+) to the number of instances for every 1 stack of agility blessing devoured)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {   // Falling Stars
                         out.push_back(make("DeflectionForDevoured", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
}

// Thrill Barrier and Hardened Barrier (tlidb): +20% additional Elemental and Physical Damage while they last; what they reflect
// does nothing to a dummy that does not attack.
void addNamedBarriers(std::vector<Rule>& r) {
    constexpr double kBarrierDamage = 20.0;
    auto damage = [](double value, bool elemental) {
        Mod mod = make("Damage", ModType::Additional, value);
        mod.damageTypes = elemental ? bit(DamageType::Fire) | bit(DamageType::Cold) | bit(DamageType::Lightning) : bit(DamageType::Physical);
        return mod;
    };
    // Illusory Chimera. ASSUMED: a Barrier that is up keeps being gained within the 5 s.
    r.push_back(Rule{re(kStart + "gains thrill barrier and hardened barrier simultaneously for [\\d.]+ ?s when gaining barrier" + kEnd),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         for (const bool elemental : {true, false}) {
                             out.push_back(damage(kBarrierDamage, elemental));
                             out.back().conditions.push_back({"barrier is active"});
                         }
                         return true;
                     }});
    // Guild Guard Boots. A dummy gives no Severe Injury, so Hardened Barrier is the Config's to switch on.
    r.push_back(Rule{re(kStart + "\\+?" + kValue + "% chance to gain hardened barrier when suffering a severe injury\\. lasts for [\\d.]+ ?s" + kEnd),
                     [=](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(damage(kBarrierDamage, false));
                         out.back().conditions.push_back({"hardened barrier is active"});
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "\\+?" + kValue + "% chance to gain a ([\\d.]+) ?s thrill barrier upon inflicting elemental ailments" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ThrillOnAilment", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Precise: Harmony, Precise: Purify.
    r.push_back(Rule{re("^gains immunity to (elemental ailment|wilt and trauma) for ([\\d.]+) ?s after casting the supported skill" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ImmuneAfterCast", ModType::Base, std::stod(m[2].str()));
                         mod.group = m[1].str().starts_with("elemental") ? "Elemental Ailments" : "Wilt and Trauma";
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

void addFollowingLines(std::vector<Rule>& r) {
    r.push_back(Rule{re(kStart + kValue + R"(% elemental resistance and erosion resistance for each stack of tenacity blessing\. stacks up to (\d+) time(?:s|\(s\))?)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"FireResistance", "ColdResistance", "LightningResistance", "ErosionResistance"}) {
                             Mod mod = make(stat, ModType::Base, std::stod(m[1].str()));
                             mod.per = PerStat{.var = "tenacity blessing", .maxSteps = std::stod(m[2].str())};
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    r.push_back(Rule{re(kStart + kValue + "% life regeneration per second per stack of tenacity blessing owned" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("LifeRegenPct", ModType::Base, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "tenacity blessing"};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "-" + kValue + R"(% additional life regain interval while having at least (\d+) stack(?:s|\(s\))? of tenacity blessing)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("LifeRegainInterval", ModType::Additional, -std::stod(m[1].str()));
                         mod.conditions.push_back({{}, false, "tenacity blessing", std::stod(m[2].str())});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "converts " + kValue + "% of physical damage taken and " + kValue +
                        R"(% of erosion damage taken to random elemental damage for each stack of max focus blessing\. stacks up to (\d+) time(?:s|\(s\))?)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const auto& [group, at] : {std::pair{"physical>random elemental", 1}, {"erosion>random elemental", 2}}) {
                             Mod mod = make("TakenConversion", ModType::Base, std::stod(m[at].str()));
                             mod.group = group;
                             mod.per = PerStat{.var = "max focus blessing", .maxSteps = std::stod(m[3].str())};
                             out.push_back(std::move(mod));
                         }
                         return true;
                     }});
    // Great Library's other line; the count is LoadContext::pactspiritLines'.
    r.push_back(Rule{re(kStart + "reduces your damage taken by " + kValue + R"(% \(multiplies\) for every unique kismet installed)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("IncomingDamage", ModType::Additional, -std::stod(m[1].str()));
                         mod.per = PerStat{.var = "unique kismets installed", .multiplies = true};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Futile Tradeoff.
    r.push_back(Rule{re(kStart + "when the sum of all stats is " + kValue + " or less, -" + kValue + "% additional elemental damage taken" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("IncomingDamage", ModType::Additional, -std::stod(m[2].str()));
                         mod.damageTypes = bit(DamageType::Fire) | bit(DamageType::Cold) | bit(DamageType::Lightning);
                         mod.conditions.push_back({{}, true, "sum of all stats", std::stod(m[1].str()) + 1e-6});   // not above it
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

Mod nearby(Mod mod, const std::string& flag, bool negate) {
    mod.conditions.push_back({flag, negate});
    return mod;
}

// What the enemies around you change. The Config says how far the enemy is; it is no Boss and no common enemy unless the
// Config says so (the dummy is an Elite, owner).
void addNearbyLines(std::vector<Rule>& r) {
    r.push_back(Rule{re(kStart + R"(\+?)" + kValue + "% block ratio when there is a boss nearby" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(nearby(make("BlockRatio", ModType::Base, std::stod(m[1].str())), "a boss is nearby", false));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + R"(\+?)" + kValue + "% chance to avoid damage,? when there are (no|common) enemies nearby" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const bool none = m[2].str() == "no";
                         out.push_back(nearby(make("AvoidDamage", ModType::Base, std::stod(m[1].str())), none ? kNotNearby : "common enemies nearby", false));
                         return true;
                     }});
    // Well Matched. Its bonus shrinks as the enemy gets further (tlidb's Chinese page), as its "+40% additional Attack Damage" line:
    // whole within 1 m, evenly down to none at 4 m (owner, 2026-12-26).
    r.push_back(Rule{re(kStart + "-" + kValue + "% additional damage taken from enemies in proximity, and this damage reduces as the distance from the enemy grows" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("IncomingDamage", ModType::Additional, -std::stod(m[1].str())));
                         out.back().per = PerStat{.var = kCloseness, .exact = true};
                         return true;
                     }});
    r.push_back(Rule{re(kStart + R"(\+)" + kValue + "% armor effective rate for non-physical dmg for every nearby sentry within 10 ?m" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ArmorNonPhysicalRate", ModType::Base, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "sentries"};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Reverse-Reverse-Reverse Mirror: a monster's Agility Blessing is a player's, +2% additional damage a stack (owner, 2026-12-25; its
    // speed is not counted: how often you are hit is the Config's).
    r.push_back(Rule{re(kStart + R"(\(?-(?:[\d.]+–-)?([\d.]+)\)?% additional damage taken\. nearby enemies have (\d+) additional stack(?:s|\(s\))? of agility blessing)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("IncomingDamage", ModType::Additional, -std::stod(m[1].str())));
                         out.push_back(nearby(make("IncomingDamage", ModType::Additional, 2.0 * std::stod(m[2].str())), kNotNearby, true));
                         return true;
                     }});
}

// Damage that goes elsewhere or is less while something holds.
void addTakenLines(std::vector<Rule>& r) {
    // On the dummy while a Curse of the build's is on it.
    r.push_back(Rule{re(kStart + "-" + kValue + "% additional damage taken from cursed enemies" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("IncomingDamage", ModType::Additional, -std::stod(m[1].str()));
                         mod.conditions.push_back({"cursed"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // With a Summon Skill equipped; an Elixir's (Saltpeter Mushroom Distillate) goes on with what its enemies do when defeated.
    r.push_back(Rule{re(kStart + kValue + "% of damage taken is transferred to a random minion( while having bond)?(?:, and [\\d.]+% chance for enemies to explode when defeated .*)?" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TakenToMinion", ModType::Base, std::stod(m[1].str()));
                         mod.conditions.push_back({"summons minions"});
                         if (m[2].matched) mod.conditions.push_back({"having bond"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Modularization: Shared Burden, a support of the skill whose Minions take it: they are there while the skill is.
    r.push_back(valueRule("^when there is 1 or more minions summoned by the supported skill, " + kValue +
                              "% of damage taken is transferred to a minion summoned by the supported skill",
                          "TakenToMinion"));
    r.push_back(valueRule("^transfers " + kValue + "% of damage taken to the minions summoned by the supported skill", "TakenToMinion"));   // Protection Field
    // Resurrection Warcry.
    r.push_back(Rule{re(kStart + "-" + kValue + "% additional damage taken by you for each enemy affected(?: by warcry)?, stacking up to (\\d+) times" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("IncomingDamage", ModType::Additional, -std::stod(m[1].str()));
                         mod.per = PerStat{.var = "enemies affected by warcry", .maxSteps = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Barrier's, up on a build with a source of it (Defence.cpp).
    r.push_back(Rule{re(kStart + "-" + kValue + "% additional armor when you don't have a barrier" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(nearby(make("Armor", ModType::Additional, -std::stod(m[1].str())), "barrier is active", true));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + R"(\+?)" + kValue + "% energy shield regain while barrier is active" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(nearby(make("ShieldRegain", ModType::Base, std::stod(m[1].str())), "barrier is active", false));
                         return true;
                     }});
    // Over-Shield Module (mechanics/DefenceStates.cpp overShield).
    r.push_back(Rule{re(kStart + "- ?" + kValue + R"(% additional damage taken when casting ingenuity overload for ([\d.]+) ?s)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("TakenAfterOverload", ModType::Additional, -std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// Temporary Life and Mana (tlidb Life: extra Life, taken first when you are damaged; Defence.cpp setTemporaryLife) and lines whose
// size follows a count or a limit of their own.
void addTemporaryLines(std::vector<Rule>& r) {
    auto grouped = [](const char* stat, ModType type, double value, const std::string& group) {
        Mod mod = make(stat, type, value);
        mod.group = group;
        return mod;
    };
    // Siegfried: Vessel of Sin (follower): the share of the time it is up; its group is the interval.
    r.push_back(Rule{re(kStart + R"(every ([\d.]+) ?s, lets out a warcry if there are enemies within [\d.]+ ?m of you\. for each enemy affected, grants you )"
                                 "temporary life equal to " + kValue + R"(% of current life for ([\d.]+) ?s\. stacks up to (\d+) time(?:s|\(s\))?)" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         const double every = std::stod(m[1].str());
                         out.push_back(grouped("TemporaryLife", ModType::Base, std::stod(m[2].str()) * std::min(1.0, std::stod(m[3].str()) / every), m[1].str()));
                         out.back().per = PerStat{.var = "enemies affected by warcry", .maxSteps = std::stod(m[4].str())};
                         return true;
                     }});
    // Elixir of Immortality; its group is the most, in % of Max Life.
    r.push_back(Rule{re(kStart + R"(every (\d+) recent excess life restoration is converted to (\d+) temporary life, up to )" + kValue + "% of base max life" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(grouped("ExcessToTemporaryLife", ModType::Base, 100.0 * std::stod(m[2].str()) / std::stod(m[1].str()), m[3].str()));
                         return true;
                     }});
    // Resilient Moss, an Elixir's Ingredient (tlidb's Chinese page: "this effect is at most -60%"): the limit comes after
    // Elixir Skill Effect (mechanics/Elixirs.cpp).
    r.push_back(Rule{re(kStart + "-" + kValue + "% additional damage taken when any minion exists \\(up to -" + kValue + "% additional damage\\)" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(grouped("ElixirTakenLess", ModType::Base, std::stod(m[1].str()), m[2].str()));
                         out.back().conditions.push_back({"summons minions"});
                         return true;
                     }});
    // Ancestral Hate (SkillDps.cpp spiritToll): "<seconds>|<at most, %>".
    r.push_back(Rule{re(kStart + "for every attack skill used by seething spirit within ([\\d.]+) ?s, \\+?" + kValue + "% additional hit damage taken by you, up to " + kValue + "%" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(grouped("TakenPerSpiritUse", ModType::Base, std::stod(m[2].str()), m[1].str() + "|" + m[3].str()));
                         return true;
                     }});
    // The Brave's Dirge (HitSurvival.cpp); its group is for how long.
    r.push_back(Rule{re(kStart + "-" + kValue + "% additional damage taken for ([\\d.]+) ?s upon leaving low life" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(grouped("TakenLessLeavingLow", ModType::Base, std::stod(m[1].str()), m[2].str()));
                         return true;
                     }});
    r.push_back(valueRule(R"(^\+?)" + kValue + "% additional life", "MaxLife", ModType::Additional));   // Anthem
}

// Stasis Vault's delay and what a hit that would kill you sets off (HitSurvival.cpp).
void addFatalLines(std::vector<Rule>& r) {
    r.push_back(Rule{re(kStart + "stasis vault gains an additional base effect: while stasis vault is active, " + kValue +
                        "% of hit damage taken is not settled immediately, but is settled as " + kValue + R"(% of that damage after ([\d.]+) ?s)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("HitsHeld", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str() + "|" + m[3].str();
                         mod.conditions.push_back({"stasis vault active"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // "FatalSave": its value is the chance, %; the group "<Life left or restored, %>|<also the other pools and the held hits: 0 or
    // 1>|<less damage taken after it, %>|<for, s>|<interval, s>",
    // then "|<Temporary Life, % of Max Life>|<the same amount is lost over, s>" for the one that gives it.
    auto save = [](double chance, const std::string& group) {
        Mod mod = make("FatalSave", ModType::Base, chance);
        mod.group = group;
        return mod;
    };
    r.push_back(Rule{re(kStart + "stasis vault gains an additional base effect: while stasis vault is active, clockwork core triggers spacetime inversion "
                                 R"(when you take fatal damage\. cooldown: ([\d.]+) ?s)" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(save(100.0, "100|1|0|0|" + m[1].str()));
                         out.back().conditions.push_back({"stasis vault active"});
                         return true;
                     }});
    // Ajax: Iron Curtain (follower). Its card's next line is "Interval: 60s" (tlidb), which a build does not keep.
    r.push_back(Rule{re(kStart + "instantly restores " + kValue + "% max life to you and -" + kValue +
                        R"(% additional damage taken for ([\d.]+) ?s when you take fatal damage)" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(save(100.0, m[1].str() + "|0|" + m[2].str() + "|" + m[3].str() + "|60"));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "upon taking fatal damage, gains temporary life equal to " + kValue + "% of max life and loses " + kValue +
                        R"(% max life over the next ([\d.]+) ?s\. interval: ([\d.]+) ?s)" + kEnd),   // Indomitable (slates)
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         if (m[1].str() != m[2].str()) return false;
                         out.push_back(save(100.0, "0|0|0|0|" + m[4].str() + "|" + m[1].str() + "|" + m[3].str()));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "upon taking fatal damage, you have a " + kValue + "% chance to keep at least 1 life" + kEnd),   // Determined
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(save(std::stod(m[1].str()), "0|0|0|0|0"));
                         return true;
                     }});
}

// What a cast gives for some seconds: "CastEffect" mods, averaged over the casts in load/CastEffects.cpp (its group's words).
void addCastEffects(std::vector<Rule>& r) {
    auto effect = [](const char* stat, ModType type, double value, const std::string& when) {
        Mod mod = make("CastEffect", type, value);
        mod.group = stat + ("|" + when);
        return mod;
    };
    r.push_back(Rule{re(kStart + "-" + kValue + R"(% additional damage taken for ([\d.]+) ?s when casting the supported skill)" + kEnd),   // Inspiring Warcry
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(effect("IncomingDamage", ModType::Additional, -std::stod(m[1].str()), m[2].str() + "|holds|own"));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + R"(\+?)" + kValue + R"(% additional evasion\. it drops to 0 gradually within ([\d.]+) ?s)" + kEnd),   // All In
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(effect("Evasion", ModType::Additional, std::stod(m[1].str()), m[2].str() + "|fades|own"));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + R"(\+?)" + kValue + "% life regain and shield regain while the supported skill lasts" + kEnd),   // Resurgence
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"LifeRegain", "ShieldRegain"}) out.push_back(effect(stat, ModType::Base, std::stod(m[1].str()), "0|holds|own"));
                         return true;
                     }});
    // "+20% Erosion Resistance Penetration and +15% Life Regain and Energy Shield Regain if you have used a Erosion Skill recently".
    r.push_back(Rule{re(kStart + R"(\+?)" + kValue + R"(% erosion resistance penetration and \+?)" + kValue +
                        "% life regain and energy shield regain if you have used an? erosion skill recently" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("Penetration", ModType::Base, std::stod(m[1].str())));
                         out.back().damageTypes = bit(DamageType::Erosion);
                         for (const char* stat : {"LifeRegain", "ShieldRegain"}) out.push_back(make(stat, ModType::Base, std::stod(m[2].str())));
                         for (Mod& mod : out) mod.conditions.push_back({"used a erosion skill recently"});
                         return true;
                     }});
    // Horn Ring: "+200% Critical Strike Rating and 100% Critical Strike Damage for Minions when casting an Empower Skill. Lasts for 6 s".
    r.push_back(Rule{re(kStart + R"(\+?)" + kValue + R"(% critical strike rating and \+?)" + kValue +
                        R"(% critical strike damage for minions when casting an empower skill\. lasts (?:for )?([\d.]+) ?s)" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(effect("CritRating", ModType::Increased, std::stod(m[1].str()), m[3].str() + "|holds|empower"));
                         out.push_back(effect("CritDamage", ModType::Base, std::stod(m[2].str()), m[3].str() + "|holds|empower"));
                         for (Mod& mod : out) mod.requiredTags = bit(SkillTag::Minion);
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "when casting an empower skill, regenerates " + kValue + R"(% life and mana per second\. the effect gradually falls off to 0 within ([\d.]+) ?s)" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"LifeRegenPct", "ManaRegenPct"}) out.push_back(effect(stat, ModType::Base, std::stod(m[1].str()), m[2].str() + "|fades|empower"));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + R"(when casting an elixir skill, \+?)" + kValue + R"(% injury buffer\. the effect gradually falls off to 0 within ([\d.]+) ?s)" + kEnd),
                     [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(effect("InjuryBuffer", ModType::Base, std::stod(m[1].str()), m[2].str() + "|fades|elixir"));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + R"(doubles life regain and shield regain for ([\d.]+) ?s when casting an empower skill or defensive skill\. interval: ?([\d.]+) ?s)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {   // Full Load
                         Mod mod = make("RegainDoubledOnCast", ModType::Base, 1.0);
                         mod.group = m[1].str() + "|" + m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(flagRule("^energy shield starts to charge immediately", {"ShieldChargeOnCast"}));   // Forced Start
    r.push_back(valueRule("^when casting the supported skill, energy shield cannot be interrupted by damage for ([\\d.]+) ?s", "ShieldChargeFirmOnCast"));
    // Mouth of the Spring. tlidb's Chinese page: "while Spell Burst is charging". ASSUMED: it always is on a build that bursts.
    r.push_back(Rule{re(kStart + "-" + kValue + "% additional damage taken when spell burst charge is activated" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("IncomingDamage", ModType::Additional, -std::stod(m[1].str()));
                         mod.conditions.push_back({{}, false, "max spell burst", 1.0});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Stoneskin (Defence.cpp setStoneskin). Its share is kept in the group: the skill's uptime scales the amount only.
    r.push_back(valueRule("^" + kValue + " damaged absorbed of damage taken", "StoneskinShield"));
    r.push_back(Rule{re(kStart + "absorbs up to absorb " + kValue + R"(% damage taken\. cannot absorb damage over time)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("StoneskinAbsorption", ModType::Base, 1.0);
                         mod.group = m[1].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "gains bulwark equal to " + kValue + R"(% of armor and reduces 100% non-true damage taken every ([\d.]+) ?s\. bulwark is refreshed when gained again)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("BulwarkFromArmor", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "-" + kValue + "% additional damage taken when without deflection" + kEnd),   // Born in the Breeze
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("TakenWithoutDeflection", ModType::Additional, -std::stod(m[1].str())));
                         return true;
                     }});
}

// Defences that also give damage, or cost what gives it (owner, 2026-12-25: count them in the DPS too).
void addDefenceDamageLines(std::vector<Rule>& r) {
    // Witch's Cauldron: every time Energy Shield fills up it is gone, and for the seconds after it these are up (Defence.cpp
    // fullShieldEvery).
    r.push_back(Rule{re(kStart + "when at full energy shield, removes all energy shields, \\+" + kValue + "% additional max mana, and \\+" + kValue +
                        "% additional spell damage for ([\\d.]+) ?s" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod lost = make("PoolLoss", ModType::Base, 100.0);
                         lost.group = "shield|max|Full|0";
                         out.push_back(std::move(lost));
                         out.push_back(make("FullShieldMana", ModType::Base, std::stod(m[1].str())));
                         out.back().group = m[3].str();
                         out.push_back(make("FullShieldSpellDamage", ModType::Base, std::stod(m[2].str())));
                         out.back().group = m[3].str();
                         return true;
                     }});
    // The Brave's Dirge: for its share of the time, from the Life swing (SkillDps.cpp kLowLifeEntries).
    r.push_back(Rule{re(kStart + "\\+" + kValue + "% additional damage for ([\\d.]+) ?s upon entering low life" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("Damage", ModType::Additional, std::stod(m[1].str()));
                         mod.per = PerStat{.var = "entered low life uptime", .per = 1.0, .exact = true};
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Elixir of Immortality. tlidb's Chinese page has one 5% for both halves of the damage line.
    r.push_back(Rule{re(kStart + "every " + kValue + " recent excess mana restoration is converted to " + kValue + " temporary mana, up to " + kValue + "% of base max mana" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("ExcessToTemporaryMana", ModType::Base, 100.0 * std::stod(m[2].str()) / std::stod(m[1].str())));
                         out.back().group = m[3].str();
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "for every temporary life equal to " + kValue + "% of base max life or temporary mana equal to (?:[\\d.]+% of )?base max mana, \\+?" + kValue +
                        "% additional damage, up to \\+?" + kValue + "%" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("DamagePerTemporaryLife", ModType::Base, std::stod(m[2].str()));
                         mod.group = m[1].str() + "|" + m[3].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Interlocking Soul (owner, 2026-12-25: every Minion's attack costs you).
    r.push_back(Rule{re(kStart + "consumes " + kValue + "% of max life when (you use summon skills|minions attack)" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("PoolLoss", ModType::Base, std::stod(m[1].str())));
                         out.back().group = m[2].str() == "minions attack" ? "life|max|MinionAttack|0" : "life|max|Summon|0";
                         return true;
                     }});
    // Ghost Slaughter, corroded: the Rating is gone too (Buffs.cpp fervor).
    r.push_back(Rule{re(kStart + "consumes all fervor rating when at low life\\. restores " + kValue + "% life for every fervor rating consumed\\. interval: ?([\\d.]+) ?s" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("FervorToLife", ModType::Base, std::stod(m[1].str())));
                         out.back().group = m[2].str();
                         return true;
                     }});
    // Ice Pulse, and its corroded line for Spell Skills only.
    r.push_back(Rule{re(kStart + "converts (?:" + kValue + "% of|(spell) skills') mana cost to life cost" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         if (m[1].matched && std::stod(m[1].str()) >= 100.0) {
                             out.push_back(make("ManaCostToLife", ModType::Flag, 1.0));
                             return true;
                         }
                         out.push_back(make("ManaCostToLifeShare", ModType::Base, m[1].matched ? std::stod(m[1].str()) : 100.0));
                         if (m[2].matched) out.back().requiredTags = bit(SkillTag::Spell);
                         return true;
                     }});
    // Preparation (core talent).
    r.push_back(Rule{re(kStart + "adds " + kValue + " max energy shield for every ([\\d.]+) mana consumed recently" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MaxEnergyShield", ModType::Base, std::stod(m[1].str())));
                         out.back().per = PerStat{.var = "mana consumed recently", .per = std::stod(m[2].str())};
                         return true;
                     }});
    // Obscure (tlidb /cn/: "when the skill is cast, 15.25% of max Blur Rating as Blur Rating").
    r.push_back(valueRule("^\\+?" + kValue + "% blur rating above its max stack when casting skills", "BlurRatingOnCast"));
    r.push_back(Rule{re("^blur rating \\+" + kValue + "% of max blur rating every time you evade or avoid damage(?: while the skill lasts)?\\. interval: ?([\\d.]+) ?s" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlurRatingOnAvoid", ModType::Base, std::stod(m[1].str())));
                         out.back().group = m[2].str();
                         return true;
                     }});
    r.push_back(flagRule("^gains blur when energy shield starts to charge", {"BlurOnShieldCharge"}));   // Lich
}

// Block, avoidance and resistance lines that change how a hit is mitigated.
void addMitigationLines(std::vector<Rule>& r) {
    // Castling. tlidb's Chinese page: Block Chance is the Block Ratio, and against each damage form the ratio is that form's
    // Block Chance. Its second line, "Blocking is not guaranteed", says a block is never certain.
    r.push_back(flagRule("^block chance equals block ratio\\. the block ratio for a corresponding damage type equals its block chance", {"BlockChanceIsRatio"}));
    // Gargoyle Horn (Licorice Tincture Blend): "Additionally" is an additional bonus (tlidb /cn/), the True Damage lasts 4 s.
    r.push_back(Rule{re(kStart + "additionally increases block chance by " + kValue + "% ?, but you take true damage equal to " + kValue +
                        "% of the mitigated damage every second after each successful block" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BlockChance", ModType::Additional, std::stod(m[1].str())));
                         out.push_back(make("BlockedTakenBack", ModType::Base, 4.0 * std::stod(m[2].str())));
                         return true;
                     }});
    // Reactive Rainbow's first line: a chance at each hit, from the avoidance past 100%.
    r.push_back(Rule{re(kStart + "for every " + kValue + "% excess chance to avoid elemental ailments, \\+" + kValue +
                        "% chance to deem your max elemental resistance as the effective elemental resistance when taking elemental damage" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MaxResistancePerExcessAvoidance", ModType::Base, std::stod(m[2].str()) / std::stod(m[1].str())));
                         return true;
                     }});
    r.push_back(valueRule("^when taking damage, \\+?" + kValue + "% chance to count max elemental and erosion resistance as effective elemental and erosion resistance",
                          "MaxResistanceAsEffective"));   // Origin Tartarus: Frost Shield
    // Revealed Truth (the New God): Blur is devoured every 4 s, so while you gain it you never avoid damage. ASSUMED: with no Blur
    // the line does nothing. Its chances to avoid ailments and crowd control are not counted.
    r.push_back(Rule{re("^after blur is devoured, cannot avoid damage for the next 4 ?s\\..*$"), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("CannotAvoidDamage", ModType::Flag, 1.0);
                         mod.conditions.push_back({"blur"});
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(R"(^after barrier is devoured, barrier absorption rate is fixed at 0\b.*$)"), [](const std::smatch&, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("BarrierAbsorbsNothing", ModType::Flag, 1.0));   // Ruined City, every 4 s too
                         return true;
                     }});
    // Magister's Dirge: each loss of 40% at Full Energy Shield is a stack for the 4 s of "recently" (Defence.cpp fullShieldStacks).
    r.push_back(Rule{re(kStart + "\\+" + kValue + "% additional max energy shield when losing full energy shield recently\\. stacks up to (\\d+) times?(?: \\(multiplies\\))?" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ShieldPerFullLoss", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].str();
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Emergency Aid.
    r.push_back(Rule{re("^(?:the supported skill )?gains " + kValue + " charging progress when suffering a severe injury(?:\\. interval: ?([\\d.]+) ?s)?" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("SevereChargingProgress", ModType::Base, std::stod(m[1].str()));
                         mod.group = m[2].matched ? m[2].str() : "0";
                         out.push_back(std::move(mod));
                         return true;
                     }});
}

// The Minions' own defences (MinionDefence.cpp). Lines "for Minions summoned by the supported skill" come here without those words
// (ModParser.cpp minionLine), which gives them the Minion tag.
// What costs Minions Life ("MinionLifeLoss", its group what and how often; MinionDefence.cpp lifeLost), and damage of one ailment on you.
void addLifeLossLines(std::vector<Rule>& r) {
    // Block Protocol (Module).
    r.push_back(Rule{re("^\\+?" + kValue + "% attack and spell block chance for minions summoned by this skill(?:\\. minions taunt enemies when blocking)?" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MinionBlock", ModType::Base, std::stod(m[1].str())));
                         out.back().requiredTags = bit(SkillTag::Minion);
                         return true;
                     }});
    // Self-Reconstruct.
    r.push_back(Rule{re(kStart + "minions with overload regenerate " + kValue + "% max life per second for every (\\d+) command owned" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("OverloadLifeRegen", ModType::Base, std::stod(m[1].str()));
                         mod.requiredTags = bit(SkillTag::Minion) | bit(SkillTag::SyntheticTroop);
                         mod.per = PerStat{.var = "command", .per = std::stod(m[2].str())};
                         out.push_back(std::move(mod));
                         return true;
                     }});
    // Nurturing Breeze.
    r.push_back(Rule{re(kStart + kValue + "% of the bonus and additional bonus to life regain, shield regain, life regain interval, and shield regain interval is also applied to merged spirit magi" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("MergedRegainShare", ModType::Base, std::stod(m[1].str())));
                         return true;
                     }});
    auto magi = [](const char* what) {   // Friend Nemesis
        return [=](const std::smatch& m, std::vector<Mod>& out, std::string&) {
            Mod mod = make("MinionLifeLoss", ModType::Base, std::stod(m[1].str()));
            mod.requiredTags = bit(SkillTag::Minion) | bit(SkillTag::SpiritMagus);
            mod.group = what + m[2].str();
            out.push_back(std::move(mod));
            return true;
        };
    };
    r.push_back(Rule{re("^spirit magi take " + kValue + " secondary physical damage when they are not at full life ?\\. interval: ?([\\d.]+) ?s" + kEnd), magi("damage|")});
    r.push_back(Rule{re("^when taking damage, removes " + kValue + "% max life from spirit magi\\. interval: ?([\\d.]+) ?s" + kEnd), magi("hit|")});
    r.push_back(Rule{re("^the supported skill links to your own minions whenever possible, removing " + kValue + "% of minions' life per second\\. this skill deals \\+?" + kValue +
                        "% additional damage to enemies for every minion it is linked to, up to (\\d+) minions" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {   // Mind Control: Enthrall
                         out.push_back(make("MinionLifeLoss", ModType::Base, std::stod(m[1].str())));
                         out.back().group = "link|1";
                         Mod damage = make("Damage", ModType::Additional, std::stod(m[2].str()));
                         damage.per = PerStat{.var = "minions linked", .maxSteps = std::stod(m[3].str())};
                         out.push_back(std::move(damage));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "(?:\\(-[\\d.]+–)?([+-]?)" + kValue + "% (additional )?(ignite|trauma|wilt) damage taken" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("AilmentDamageTaken", m[3].matched ? ModType::Additional : ModType::Increased, (m[1].str() == "-" ? -1.0 : 1.0) * std::stod(m[2].str())));
                         out.back().group = m[4].str();
                         return true;
                     }});
}

void addMinionDefences(std::vector<Rule>& r) {
    addLifeLossLines(r);
    using Out = std::vector<Mod>;
    auto minions = [](Mod mod, const std::string& who = "minion") {
        mod.requiredTags |= bit(SkillTag::Minion);
        if (who.starts_with("synthetic")) mod.requiredTags |= bit(SkillTag::SyntheticTroop);
        if (who.starts_with("spirit")) mod.requiredTags |= bit(SkillTag::SpiritMagus);
        return mod;
    };
    const std::string who = "(minions|synthetic troop minions|spirit magi)";
    r.push_back(Rule{re(kStart + "-" + kValue + "% additional damage taken by " + who + kEnd), [=](const std::smatch& m, Out& out, std::string&) {
                         out.push_back(minions(make("IncomingDamage", ModType::Additional, -std::stod(m[1].str())), m[2].str()));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + who + " are immune to (physical|fire|cold|lightning|erosion|elemental) damage" + kEnd), [=](const std::smatch& m, Out& out, std::string&) {
                         out.push_back(minions(make("MinionImmune", ModType::Base, 1.0), m[1].str()));
                         out.back().group = m[2].str();
                         return true;
                     }});
    r.push_back(Rule{re("^minions summoned by the supported skill are immune to damage" + kEnd), [=](const std::smatch&, Out& out, std::string&) {
                         out.push_back(minions(make("MinionImmune", ModType::Base, 1.0)));   // Modularization: Sever
                         out.back().group = "all";
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "\\+?" + kValue + "% minion elemental resistance" + kEnd), [=](const std::smatch& m, Out& out, std::string&) {
                         for (const char* stat : {"FireResistance", "ColdResistance", "LightningResistance"})
                             out.push_back(minions(make(stat, ModType::Base, std::stod(m[1].str()))));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + "adds " + kValue + "% of max life to minion energy shield" + kEnd), [=](const std::smatch& m, Out& out, std::string&) {
                         out.push_back(minions(make("LifeToEnergyShield", ModType::Base, std::stod(m[1].str()))));
                         return true;
                     }});
    // Synthetic Troop: Force Field.
    r.push_back(Rule{re("^\\+?" + kValue + "% max life as energy shield for minions summoned by the supported skill when having at least (\\d+) command" + kEnd),
                     [=](const std::smatch& m, Out& out, std::string&) {
                         out.push_back(minions(make("LifeToEnergyShield", ModType::Base, std::stod(m[1].str()))));
                         out.back().conditions.push_back({{}, false, "command", std::stod(m[2].str())});
                         return true;
                     }});
    // Peril of Synthetic Troops.
    r.push_back(Rule{re(kStart + "adds " + kValue + "% of the player's max (life|energy shield) to the base (?:life|energy shield) of synthetic troop(?: minions)?" + kEnd),
                     [=](const std::smatch& m, Out& out, std::string&) {
                         out.push_back(minions(make(m[2].str() == "life" ? "PlayerLifeToMinions" : "PlayerShieldToMinions", ModType::Base, std::stod(m[1].str())), "synthetic"));
                         return true;
                     }});
    // Prayer, for its share of the time (LoadContext::readDefensive).
    r.push_back(Rule{re("^synthetic troop minions restore \\+?" + kValue + "% of max life per second(?: while the skill lasts)?" + kEnd), [=](const std::smatch& m, Out& out, std::string&) {
                         out.push_back(minions(make("MinionRestore", ModType::Base, std::stod(m[1].str())), "synthetic"));
                         return true;
                     }});
    // Stone Refinement: its Magi's Armor, and the damage it gives them.
    r.push_back(Rule{re("^" + kValue + "% of the bonus and additional bonus to the summoner's armor is also applied to minions summoned by the supported skill" + kEnd),
                     [=](const std::smatch& m, Out& out, std::string&) {
                         out.push_back(minions(make("SummonerArmorShare", ModType::Base, std::stod(m[1].str()))));
                         return true;
                     }});
    r.push_back(Rule{re("^\\+?" + kValue + "% additional damage for every " + kValue + " armor they have, up to \\+?([\\d.]+)%" + kEnd), [=](const std::smatch& m, Out& out, std::string&) {
                         out.push_back(minions(make("Damage", ModType::Additional, std::stod(m[1].str()))));
                         PerStat per{"minion armor", std::stod(m[2].str())};
                         per.limit = std::stod(m[3].str());
                         out.back().per = per;
                         return true;
                     }});
}

} // namespace

void addDefenceLineRules(std::vector<Rule>& r) {
    addImmunities(r);
    addStateImmunities(r);
    addEquippedLines(r);
    addUseLines(r);
    addDeflectionLines(r);
    addNamedBarriers(r);
    addFollowingLines(r);
    addNearbyLines(r);
    addTakenLines(r);
    addMitigationLines(r);
    addDefenceDamageLines(r);
    addMinionDefences(r);
    addTemporaryLines(r);
    addFatalLines(r);
    addCastEffects(r);
    // Avoidance. tlidb writes "avoidElemental".
    r.push_back(valueRule(R"(^\+?)" + kValue + "% chance to avoid spell damage", "AvoidSpellDamage"));
    r.push_back(valueRule(R"(^\+?)" + kValue + "% chance to avoid ?elemental ailments", "AvoidElementalAilments"));
    r.push_back(valueRule(R"(^\+?)" + kValue + "% chance to avoid ?elemental ailments for every 1% effective erosion resistance",
                          "AvoidElementalAilmentsPerErosion"));
    r.push_back(valueRule("^has a " + kValue + "% chance to avoid blocked damage", "AvoidBlockedDamage"));
    // Evade and Block.
    r.push_back(valueRule(R"(^([+-]) ?)" + kValue + "% evade upper limit", "MaxEvade"));
    r.push_back(flagRule("^unable to evade", {"CannotEvade"}));
    r.push_back(flagRule("^cannot charge energy shield", {"CannotChargeShield"}));   // Tide of the Styx
    r.push_back(flagRule("^cannot regenerate mana", {"CannotRegenMana"}));
    // Scion of Light's Elemental Shield (Defence.cpp setElementalShield).
    r.push_back(valueRule("^you gain an elemental shield that absorbs up to " + kValue + " elemental damage", "ElementalShield"));
    r.push_back(valueRule("^elemental shield absorption rate: " + kValue + "%", "ElementalShieldAbsorption"));
    r.push_back(flagRule("^cannot block attacks", {"CannotBlockAttacks"}));
    r.push_back(valueRule(R"(^(?:\[[^\]]+\] ?)?\+?)" + kValue + " (?:to )?max deflection(?: stacks?)?", "MaxDeflection"));
    r.push_back(flagRule("^gains max stacks of deflection on evade", {"DeflectionOnEvade"}));
    r.push_back(valueRule("^deflection is not consumed immediately when hit, but after " + kValue + " ?s instead", "DeflectionLingers"));
    // mechanics/Reflected.cpp
    r.push_back(flagRule("^crowd control effects inflicted are reflected back onto you", {"ControlReflected"}));
    r.push_back(flagRule("^ailments inflicted are reflected back onto you", {"AilmentsReflected"}));
    // Safeguard Ring: you stand in its field, and so does the enemy unless the Config says not (owner, 2027-01-02).
    r.push_back(Rule{re("^-" + kValue + "% additional damage dealt by enemies outside the circle(?: as the buff lasts)?" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make("IncomingDamage", ModType::Additional, -std::stod(m[1].str())));
                         out.back().conditions.push_back({"enemy is outside the safeguard field"});
                         return true;
                     }});
    r.push_back(valueRule(R"(^\+?)" + kValue + "% defense from shield", "GearDefenseFor:Off Hand", ModType::Increased));
    r.push_back(Rule{re(kStart + R"(\+(\d{1,3}),(\d{3}) (evasion|armor))" + kEnd), [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         out.push_back(make(m[3].str() == "armor" ? "Armor" : "Evasion", ModType::Base, std::stod(m[1].str() + m[2].str())));
                         return true;
                     }});
    // Resistances: One For All, and a keystone's max.
    r.push_back(valueRule("^gains cold and lightning resistance equal to " + kValue + "% of fire resistance", "FireResistanceToColdLightning"));
    r.push_back(valueRule("^" + kValue + "% of the increase/decrease on max fire resistance is also applied to max cold and max lightning resistance",
                          "MaxFireResistanceToColdLightning"));
    // Pools.
    r.push_back(Rule{re(kStart + "adds " + kValue + "% of max mana as energy shield(?:, up to " + kValue + ")?" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         Mod mod = make("ManaToEnergyShield", ModType::Base, std::stod(m[1].str()));
                         if (m[2].matched) mod.group = m[2].str();   // the most this line adds
                         out.push_back(std::move(mod));
                         return true;
                     }});
    r.push_back(Rule{re(kStart + R"(\+?)" + kValue + "% additional max life, max mana,? and max energy shield( when an elixir skill is active)?" + kEnd),
                     [](const std::smatch& m, std::vector<Mod>& out, std::string&) {
                         for (const char* stat : {"MaxLife", "MaxMana", "MaxEnergyShield"}) {
                             out.push_back(make(stat, ModType::Additional, std::stod(m[1].str())));
                             if (m[2].matched) out.back().conditions.push_back({"elixir skill active"});
                         }
                         return true;
                     }});
    r.push_back(flagRule("^your evasion and max energy shield are fixed at 0", {"EvasionFixedZero", "EnergyShieldFixedZero"}));
    r.push_back(valueRule("^your max life is set to " + kValue, "MaxLife", ModType::Override));
}

} // namespace tob::parser
