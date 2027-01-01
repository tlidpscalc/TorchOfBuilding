// Worn gear: the weapons and their conditions, the items' lines and Energy, Realm Beyond Reach.
// Steps of LoadContext::run (Build.cpp), in its order; LoadContext.h holds what they share.

#include "LoadContext.h"

#include "tob/Upgrades.h"

#include <format>

namespace tob::load {

namespace {

bool isWeaponSlot(const std::string& slot) {
    const std::string k = looseKey(slot);
    return k == "mainhand" || k == "offhand" || k == "mainhandweapon" || k == "offhandweapon" || k == "weapon";
}

bool isMainHand(const std::string& slot) {
    return isWeaponSlot(slot) && looseKey(slot).rfind("off", 0) != 0;
}

// Weapon items: local ("gear") modifiers build the weapon; everything else is global.
void loadWeaponItem(BuildState& b, const nlohmann::json& lines, const std::string& slot, const std::string& source) {
    DamageByType base{}, added{};
    std::array<double, kDamageTypeCount> damageInc{};
    double speedBase = 0.0, speedInc = 0.0, critBase = 0.0, critInc = 0.0;
    // The weapon's implicit crit is written without a sign ("500 Critical Strike Rating"); global
    // crit rating on the same item always has one ("+55 Spell Critical Strike Rating").
    static const Re kBaseCrit(R"(^\s*(\d+(?:\.\d+)?) critical strike rating\s*$)", Re::NoCase);

    for (const auto& l : lines) {
        const std::string line = l.get<std::string>();
        std::smatch m;
        if (rxMatch(line, m, kBaseCrit)) {
            critBase += std::stod(m[1].str());
            b.lines.push_back({source, line, true, false, ""});
            continue;
        }
        ParseResult pr = parseModLine(line, source);
        b.lines.push_back({source, line, pr.ok, pr.inert, pr.error});
        if (!pr.ok) continue;
        for (const Mod& mod : pr.mods) {
            // "+20% additional damage for Main-Hand Weapons" names its hand itself (Attacks.cpp), wherever it is worn.
            // The "fixed at" lines wait for fixedWeaponStats, whichever item has them.
            if (mod.stat.rfind("Weapon", 0) != 0 || mod.stat == "WeaponBaseDamage" || mod.stat.rfind("WeaponFixed", 0) == 0) {
                b.mods.add(mod);
                if (isMainHand(slot)) b.mainHandMods.push_back(mod);
                continue;
            }
            if (mod.stat == "WeaponAttackSpeed") (mod.type == ModType::Base ? speedBase : speedInc) += mod.value;
            if (mod.stat == "WeaponCritRating") (mod.type == ModType::Base ? critBase : critInc) += mod.value;
            // "Elemental" adds the same roll to each of fire, cold and lightning (confirmed).
            for (DamageType t : kAllDamageTypeList) {
                if (!(mod.damageTypes & bit(t))) continue;
                const std::size_t i = index(t);
                if (mod.stat == "WeaponBaseMin") base[i].min += mod.value;
                if (mod.stat == "WeaponBaseMax") base[i].max += mod.value;
                if (mod.stat == "WeaponAddedMin") added[i].min += mod.value;
                if (mod.stat == "WeaponAddedMax") added[i].max += mod.value;
                if (mod.stat == "WeaponDamage") damageInc[i] += mod.value;   // "% Gear <type> Damage" (confirmed)
            }
        }
    }
    if (speedBase <= 0.0) return;   // not a weapon base (e.g. only modifiers were entered)

    WeaponStats w;
    w.slot = slot;
    for (std::size_t i = 0; i < kDamageTypeCount; ++i) {
        const double f = std::max(0.0, 1.0 + damageInc[i] / 100.0);   // "-100% gear physical damage" removes it
        w.damage[i] = {(base[i].min + added[i].min) * f, (base[i].max + added[i].max) * f};
        w.gearDamageScale[i] = f;
    }
    w.attackSpeed = speedBase * (1.0 + speedInc / 100.0);
    w.baseAttackSpeed = speedBase;
    w.gearAttackSpeedInc = speedInc;
    w.critRating = critBase * (1.0 + critInc / 100.0);
    b.weapons.push_back(w);
}

// The item lines each of a Vorax limb's grafts put there, by graft: its saved "resolved" lines, or for older saves its
// range text ("+1% additional damage per (2–3) Fervor Rating") with any number in each range.
std::vector<std::vector<std::size_t>> graftLines(const nlohmann::json& item) {
    std::vector<std::vector<std::size_t>> out;
    const nlohmann::json& organ = obj(obj(item, "craft"), "organ");
    if (!organ.is_object()) return out;
    const nlohmann::json& lines = arr(item, "lines");
    std::vector<bool> taken(lines.size(), false);
    static const Re kRange(R"(\(([+-]?[\d.]+)(?:–|-)([+-]?[\d.]+)\))");
    static const Re kSpecial(R"([.^$|()\[\]{}*+?\\])");
    for (const auto& graft : arr(organ, "lines")) {
        std::vector<std::function<bool(const std::string&)>> wanted;
        if (graft.contains("resolved"))
            for (const auto& r : graft["resolved"]) wanted.push_back([text = r.get<std::string>()](const std::string& line) { return line == text; });
        else {
            std::string text = graft.value("text", "");
            for (std::size_t bar; !text.empty();) {
                bar = text.find(" | ");
                const std::string part = text.substr(0, bar);
                std::string pattern;
                std::sregex_iterator it(part.begin(), part.end(), kRange.regex()), end;
                std::size_t last = 0;
                for (; it != end; ++it) {
                    pattern += rxReplace(part.substr(last, it->position() - last), kSpecial, "\\$&") + R"([+-]?[\d.]+)";
                    last = it->position() + it->length();
                }
                wanted.push_back([whole = std::regex(pattern + rxReplace(part.substr(last), kSpecial, "\\$&"))](const std::string& line) {
                    return std::regex_match(line, whole);
                });
                text = bar == std::string::npos ? std::string() : text.substr(bar + 3);
            }
        }
        std::vector<std::size_t> found;
        for (const auto& w : wanted)
            for (std::size_t i = 0; i < lines.size(); ++i)
                if (!taken[i] && lines[i].is_string() && w(lines[i].get_ref<const std::string&>())) {
                    taken[i] = true;
                    found.push_back(i);
                    break;
                }
        out.push_back(found);
    }
    return out;
}

constexpr double kMaxChestEnergy = 122.0;

// An off-hand item saved without its type (a legendary): a Shield has a base line of gear Armor, Evasion or Energy Shield
// (all ten legendary Shields on tlidb), a weapon never has.
bool hasShieldBase(const nlohmann::json& item) {
    static const Re kBase(R"(^\+\d+ gear (?:armor|evasion|energy shield)$)", Re::NoCase);
    std::smatch m;
    for (const auto& line : arr(item, "lines"))
        if (const std::string text = line.is_string() ? line.get<std::string>() : ""; rxMatch(text, m, kBase)) return true;
    return false;
}

} // namespace

} // namespace tob::load

namespace tob {

std::vector<std::string> heldTypes(const GameData& data, const nlohmann::json& build) {
    std::vector<std::string> out;
    for (const char* hand : {"Main Hand", "Off Hand"})
        for (const auto& item : load::arr(build, "items")) {
            if (!item.is_object() || item.value("slot", "") != hand) continue;
            std::string type = item.value("type", "");
            if (type.empty() && item.contains("craft") && item["craft"].is_object()) type = item["craft"].value("type", "");
            // A legendary is saved without its type (a player's two Oathkeepers, 2026-12-31): its gear type's list has it.
            if (type.empty())
                if (const auto known = data.legendaryTypes.find(looseKey(load::obj(load::obj(item, "craft"), "legendary").value("name", item.value("name", ""))));
                    known != data.legendaryTypes.end())
                    type = known->second;
            if (type.empty() && std::string_view(hand) == "Off Hand" && load::hasShieldBase(item)) type = "Shield";
            out.push_back(type);
        }
    return out;
}

} // namespace tob

namespace tob::load {

// "When holding a one-handed weapon / a two-handed weapon / a shield" from the worn weapons' types (a crafted item's
// "craft.type", e.g. "One-Handed Sword", "STR Shield", a legendary's from its name); without a type the Config switches stay as set.
void LoadContext::weaponConditions() {
    bool offHandWorn = false;
    std::set<std::string> weaponTypes;   // Bladerunner's Dirge: "each unique type of weapon equipped" (owner, 2026-11-07)
    std::vector<std::string> handTypes;  // Feline Fury: both hands' weapon types (shields left out)
    for (const auto& item : arr(build, "items")) offHandWorn = offHandWorn || item.value("slot", "") == "Off Hand";
    for (const std::string& type : heldTypes(data, build)) {
        if (!type.empty() && !type.ends_with("Shield")) {
            weaponTypes.insert(type);
            handTypes.push_back(type);
        }
        static const std::set<std::string> kOneHanded = {"Claw", "Dagger", "Wand", "Rod", "Scepter", "Cane", "Pistol"};
        static const std::set<std::string> kTwoHanded = {"Tin Staff", "Cudgel", "Bow", "Crossbow", "Musket", "Fire Cannon"};
        if (type.starts_with("One-Handed") || kOneHanded.contains(type)) b.config.flags["holding a one-handed weapon"] = true;
        else if (type.starts_with("Two-Handed") || kTwoHanded.contains(type)) b.config.flags["holding a two-handed weapon"] = true;
        else if (type.ends_with("Shield")) b.config.flags["holding a shield"] = true;
        // "... while wielding a Sword / an Axe / a Hammer / a Dagger / Claws" (Bladerunner's Dirge): the weapon's kind.
        for (const auto& [kind, flag] : {std::pair{"Sword", "wielding a sword"}, {"Axe", "wielding an axe"},
                                         {"Hammer", "wielding a hammer"}, {"Dagger", "wielding a dagger"}, {"Claw", "wielding claws"}})
            if (type.ends_with(kind)) b.config.flags[flag] = true;
        if (type.ends_with("Wand") || type.ends_with("Tin Staff")) b.config.flags["wielding a wand or tin staff"] = true;
        // "... when using a gun / a cannon" (Inexhaustible Barrage; tlidb keeps "guns and cannons" apart). ASSUMED: Pistols
        // and Muskets are the guns.
        if (type == "Pistol" || type == "Musket") b.config.flags["wielding a gun"] = true;
        if (type == "Fire Cannon") b.config.flags["wielding a cannon"] = true;
    }
    b.config.vars.try_emplace("unique type of weapon equipped", static_cast<double>(weaponTypes.size()));
    // "When Dual Wielding the same type of weapons" / "different types" (Feline Fury; owner, 2026-11-08): from the two
    // hands' types when both are known; otherwise the Config switches stay as set.
    if (handTypes.size() == 2) b.config.flags[handTypes[0] == handTypes[1] ? "dual wielding the same type of weapons"
                                                                              : "dual wielding different types of weapons"] = true;
    if (!offHandWorn) b.config.flags["off-hand slot empty"] = true;   // "when your off-hand weapon slot is empty"
    // Lonesome: "If only 1 Ring is equipped".
    if (std::ranges::count_if(arr(build, "items"), [](const nlohmann::json& item) {
            return item.value("slot", "").starts_with("Ring");
        }) == 1)
        b.config.flags["only 1 ring equipped"] = true;
}

// The Energy a character has besides its level's: the in-game Energy panel says "Every level +1", and "Character level" gives
// +104 at level 100 and +91 at level 87 (two characters' screenshots, 2026-12-31).
constexpr double kStartingEnergy = 4.0;

// Energy: +1 per character level and the starting 4, plus each worn item's Energy (up to 61, 122 on
// chests and two-handed weapons, rolled by Gear Empowerment), plus "Max Energy" mods added at the end.
// The level is the Config tab's, else the build's own (the Talents tab and the game-log import set that one).
void LoadContext::wornGear() {
    energy = b.config.varOr("character level", build.value("character_level", 0.0));
    if (energy > 0.0) energy += kStartingEnergy;   // a build without a level counts none
    b.characterLevel = static_cast<int>(b.config.varOr("character level", build.value("character_level", 100.0)));
    // "+5 Max Life per 1 levels" (Born in Fire) is read wherever a sum is asked, also without the calculation's
    // resolver (the defences, a Magus's owner): the level is a value every query sees.
    b.config.vars["character level"] = b.characterLevel;
    int plainRings = 0;
    for (const auto& item : wornItems) {
        // Almighty ("Own massive Energy"): the chest's Energy at its max (owner, 2026-11-05).
        const nlohmann::json& itemLines = arr(item, "lines");
        const bool almighty = std::ranges::any_of(itemLines, [](const nlohmann::json& l) { return l.is_string() && l.get<std::string>() == "Almighty"; });
        energy += almighty ? kMaxChestEnergy : item.value("energy", 0.0);
        const std::string slot = item.value("slot", "");
        const int ringSlotSide = slot == "Ring 1" ? 1 : slot == "Ring 2" ? 2 : slot == "Ring" ? ++plainRings : 0;
        const std::string source = "Gear: " + slot + ": " + item.value("name", "");   // "Gear: Main Hand: Headless Cleric Wand"
        // A line that is just a named effect (a Vorax graft's "Wield My Sword") stands for that effect's lines.
        // A belt's Blending Ritual named after a core talent ("[Bunch] +1 to Max Focus Blessing Stacks | +3% ...") is
        // that core talent: its lines (the labelled one and the parts after it) drop out when it is already in effect.
        std::size_t skipFrom = 0, skipCount = 0;
        const std::string blend = obj(obj(item, "craft"), "blending").value("text", "");
        std::string blendCore;
        if (blend.starts_with("[") && blend.find(']') != std::string::npos) {
            const std::string core = blend.substr(1, blend.find(']') - 1);
            blendCore = core;
            const auto& all = arr(item, "lines");
            for (std::size_t i = 0; i < all.size(); ++i)
                if (all[i].get<std::string>().starts_with("[" + core + "]") && data.coreTalent(core) &&
                    !firstCore(b, core, source, false)) {
                    skipFrom = i;
                    skipCount = 1;
                    for (std::size_t at = blend.find(" | "); at != std::string::npos; at = blend.find(" | ", at + 3)) ++skipCount;
                    for (std::size_t k = i; k < i + skipCount && k < all.size(); ++k)
                        b.lines.push_back({source, all[k].get<std::string>(), true, true,
                                           "inactive: core talent " + core + " already in effect (core talents do not stack)"});
                }
        }
        // A Vorax limb's grafts whose legendary is worn add nothing (see inactiveGrafts).
        std::set<std::size_t> deadGrafts;
        if (const auto inactive = inactiveGrafts(wornItems, item); !inactive.empty()) {
            const std::string from = item["craft"]["organ"].value("legendary", "");
            const auto placed = graftLines(item);
            for (std::size_t g = 0; g < placed.size() && g < inactive.size(); ++g) {
                if (!inactive[g]) continue;
                for (const std::size_t i : placed[g]) {
                    deadGrafts.insert(i);
                    b.lines.push_back({source, arr(item, "lines")[i].get<std::string>(), true, true,
                                       "inactive: grafted from " + from + ", which is worn"});
                }
            }
        }
        nlohmann::json lines = nlohmann::json::array();
        std::size_t index = 0;
        for (const auto& l : arr(item, "lines")) {
            if ((skipCount > 0 && index >= skipFrom && index < skipFrom + skipCount) || deadGrafts.contains(index)) {
                ++index;
                continue;
            }
            ++index;
            // A legendary line labelled with a core talent and carrying its text ("[True Flame] When an enemy is
            // Ignited, ..." on Magnus' Mindflame, issue #16) is that core talent, as a belt's Blending Ritual: it drops
            // out when the talent is already in effect (core talents do not stack). Parts joined on after it (" | ")
            // are the item's own and stay. A Blending Ritual's labelled line was settled above.
            std::string labelled = l.get<std::string>();
            if (labelled.starts_with("[") && labelled.find("] ") != std::string::npos) {
                const std::string core = labelled.substr(1, labelled.find("] ") - 1);
                if (core != blendCore && data.coreTalent(core) && !firstCore(b, core, source, false)) {
                    const std::size_t bar = labelled.find(" | ");
                    b.lines.push_back({source, labelled.substr(0, bar), true, true,
                                       "inactive: core talent " + core + " already in effect (core talents do not stack)"});
                    if (bar == std::string::npos) continue;
                    labelled = labelled.substr(bar + 3);
                }
            }
            // A Corroded Pantheon's Elegy names its Dirge and adds a line after it ("God of War's Dirge +18% additional
            // damage on Critical Strike", as the game log has it): the Dirge's lines, then that line.
            static const Re kDirgeAndLine(R"(^(.+?'s Dirge) (.+)$)");
            const std::string text = labelled;
            std::smatch dm;
            nlohmann::json expanded = nlohmann::json::array();
            if (const nlohmann::json* k = data.keystone(text)) {
                expanded = *k;
            } else if (rxMatch(text, dm, kDirgeAndLine) && data.keystone(dm[1].str())) {
                expanded = *data.keystone(dm[1].str());
                expanded.push_back(dm[2].str());
            } else if (static const Re kAndGains(R"(^(.+)\. Gains (.+)$)");
                       rxMatch(text, dm, kAndGains) && data.keystone(dm[2].str())) {
                // Law of Greed: "Seals 10% Max Mana. Gains Insatiable Greed": the line, then the named effect's lines.
                expanded.push_back(dm[1].str());
                for (const auto& k : *data.keystone(dm[2].str())) expanded.push_back(k);
            } else if (const std::size_t bar = text.find(" | "); bar != std::string::npos && data.keystone(text.substr(0, bar))) {
                // A named effect with a line joined on ("Stray Bird | +50% additional Returning Projectile Damage").
                expanded = *data.keystone(text.substr(0, bar));
                expanded.push_back(text.substr(bar + 3));
            } else {
                expanded.push_back(labelled);
            }
            // "... when equipped in the right Ring slot" (Folklore of Locking Fingers): only in that slot. ASSUMED: Ring 1
            // is the left ring and Ring 2 the right (two plain "Ring" slots: the first is the left).
            static const Re kRingSide(R"(^(.+?) when equipped in the (left|right) ring slot$)", Re::NoCase);
            // Legless Bird's Lament: "... when equipped with Boots" counts only with Boots worn.
            static const Re kWithBoots(R"(^(.+?) when equipped with boots$)", Re::NoCase);
            for (const auto& e : expanded) {
                const std::string line = e.get<std::string>();
                if (std::smatch rm; rxMatch(line, rm, kWithBoots)) {
                    const bool boots = std::ranges::any_of(wornItems, [](const nlohmann::json& w) { return w.value("slot", "") == "Boots"; });
                    if (boots) lines.push_back(rm[1].str());
                    else b.lines.push_back({source, line, true, true, "inactive: only with Boots equipped"});
                    continue;
                }
                if (std::smatch rm; rxMatch(line, rm, kRingSide)) {
                    const bool right = normalizeText(rm[2].str()) == "right";
                    if (ringSlotSide != (right ? 2 : 1)) {
                        b.lines.push_back({source, line, true, true, std::format("inactive: only in the {} ring slot", rm[2].str())});
                        continue;
                    }
                    lines.push_back(rm[1].str());
                    continue;
                }
                if (!auraExtra(b, data, line, source)) lines.push_back(e);
            }
        }
        if (isWeaponSlot(slot)) loadWeaponItem(b, lines, slot, source);
        else {
            const std::size_t before = b.mods.mods().size();
            addLines(b, lines, source);
            if (looseKey(slot) == "belt") b.beltMods.assign(b.mods.mods().begin() + static_cast<std::ptrdiff_t>(before), b.mods.mods().end());
        }
        {
            // "+120 gear Energy Shield" lines are local (owner): the item's Energy Shield is their sum x (1 + its own
            // "+X% gear Energy Shield"), added to Max Energy Shield like a flat line. An Off Hand shield's too
            // (Killer_Sage_forking's sheet, 2026-11-11: its Magic Shield's +146 was left out).
            double flat = 0.0, pct = 0.0;
            GearDefence& own = gearDefence[slot];
            own.source = source;
            for (const auto& l : lines) {
                const std::string text = l.get<std::string>();
                const bool gearLine = normalizeText(text).find("gear ") != std::string::npos;
                for (const Mod& m : parseModLine(text, source).mods) {
                    if (m.stat == "GearEnergyShield" && m.conditions.empty())
                        (m.type == ModType::Base ? flat : pct) += m.value;
                    if (m.stat == "GearArmorPct") own.armorPct += m.value;
                    if (m.stat == "GearEvasionPct") own.evasionPct += m.value;
                    // "+1615 gear Evasion", "+800 gear Armor": the item's own, for gearSlotDefence.
                    if (gearLine && m.type == ModType::Base && m.conditions.empty())
                        (m.stat == "Armor" ? own.armor : m.stat == "Evasion" ? own.evasion : own.unused) += m.value;
                }
            }
            own.energyShield = flat;
            own.energyShieldPct = pct;
            if (flat > 0.0) {
                Mod es{};
                es.stat = "MaxEnergyShield";
                es.type = ModType::Base;
                es.value = flat * (1.0 + pct / 100.0);
                es.source = source;
                b.mods.add(es);
            }
        }
        for (const auto& core : arr(item, "blend_core")) {
            if (!firstCore(b, core.get<std::string>(), source)) continue;
            if (const nlohmann::json* c = data.coreTalent(core.get<std::string>())) addLines(b, (*c)["mods"], source);
            else b.lines.push_back({source, core.get<std::string>(), false, false, "unknown core talent"});
        }
    }
    std::stable_sort(b.weapons.begin(), b.weapons.end(), [](const WeaponStats& a, const WeaponStats& c) {
        return looseKey(a.slot).rfind("main", 0) == 0 && looseKey(c.slot).rfind("main", 0) != 0;
    });
}

// "The Critical Strike Rating is fixed at 500 for the Weapon" (Death's Touch, gloves), "Weapon Attack Speed is fixed at
// 1.35" (Demons' Touch, gloves): the weapon's own lines, flat or %, bonuses or reductions, do not change it (owner,
// 2026-12-22, replacing 2026-11-03's reading). ASSUMED: another item's "+X% Main-Hand Weapon Attack Speed" still scales it.
void LoadContext::fixedWeaponStats() {
    for (const Mod& m : b.mods.mods())
        for (WeaponStats& w : b.weapons) {
            if (m.stat == "WeaponFixedCritRating") w.critRating = m.value;
            if (m.stat == "WeaponFixedAttackSpeed") {
                w.baseAttackSpeed = w.attackSpeed = m.value;
                w.gearAttackSpeedInc = 0.0;
            }
        }
}

// "+30% additional Helmet, Glove, and Boot Defense", "-50% Helmet Defense" (Dual Kismet: Heartless, Headless): the Energy
// Shield, Armor and Evasion of the item in that slot ("Chest Armor" is the Chest). An item's gear Energy Shield is its sum
// x (1 + its own "+X% gear Energy Shield" + the slot's increased Defense) x each additional one (in game, Heartless on a
// Rosa build: +30% of the helmet's and gloves' gear Energy Shield, 120 base lines included, 2026-12-05). A slot's
// increased Defense adds to the item's own % (owner, 2026-12-23: "+40% Defense gained from Chest Armor", issue #51).
// "Evasion gained from Helmet" and the like count for that defence only. "+40% gear Evasion", "+50% Gear Armor": the
// item's own %, as Energy Shield's (owner's Opening Heart, 2026-12-25: (1615 + 646) x 1.31 = the card's 2962). A shield's lines go by the Off Hand.
void LoadContext::gearSlotDefence() {
    const EvalContext ctx{0, 0, &b.config, "", nullptr};
    for (const auto& [slot, own] : gearDefence) {
        // What the slot's lines add to one of its defences, `flat` its sum of base lines and `pct` its own %, `counted` when that is in already.
        auto gained = [&](const char* one, double flat, double pct, bool counted) {
            const std::string all = "GearDefenseFor:" + slot, only = one + slot;
            const double increased = b.mods.sum(ModType::Increased, {all, only}, ctx);
            return flat * ((1.0 + (pct + increased) / 100.0) * b.mods.more({all, only}, ctx) - (1.0 + (counted ? pct : 0.0) / 100.0));
        };
        auto add = [&](const char* to, double value) {
            if (value == 0.0) return;
            Mod m{};
            m.stat = to;
            m.type = ModType::Base;
            m.value = value;
            m.source = own.source + " (" + slot + " Defense)";
            b.mods.add(m);
        };
        add("MaxEnergyShield", gained("GearShieldFor:", own.energyShield, own.energyShieldPct, true));
        add("Armor", gained("GearArmorFor:", own.armor, own.armorPct, false));
        add("Evasion", gained("GearEvasionFor:", own.evasion, own.evasionPct, false));
    }
}

// Realm Beyond Reach (tlidb hovers; owner, 2026-11-05): a stack for each Corrosion affix, the purple lines of the Legendary Gear
// worn, up to 10. Config "corrosion affixes" sets the count. At its threshold a Flash triggers every Lv. 20 skill of its kind in
// the game that a player can have (playersOwn; owner, 2026-12-31). ASSUMED: a Dew is up for its duration in each Interval;
// Scutum and Defensive Skills change no damage; each stack's "additional" Elixir Skill Effect adds.
void LoadContext::realmBeyondReach() {
    std::vector<std::pair<std::string, double>> constellations;
    for (const Mod& m : b.mods.mods())
        if (m.stat == "Constellation") constellations.emplace_back(m.group, m.value);
    if (!constellations.empty()) {
        constexpr double kMaxConstellationStacks = 10.0, kFlashLevel = 20.0;
        double purple = 0.0;
        for (const auto& item : wornItems) {
            const nlohmann::json& legendary = obj(obj(item, "craft"), "legendary");
            for (const char* part : {"lines", "choices"})
                for (const auto& line : arr(legendary, part))
                    if (line.is_object() && line.value("corroded", false)) purple += 1.0;
        }
        b.config.vars.try_emplace("corrosion affixes", purple);
        const double stacks = std::min(kMaxConstellationStacks, b.config.varOr("corrosion affixes", 0.0));
        auto flash = [&](const char* tag, double interval) {
            for (const auto& [key, card] : data.skills.items()) {
                const std::string name = card.value("name", key);
                const nlohmann::json& cardTagNames = arr(card, "tags");
                if (std::ranges::find(cardTagNames, nlohmann::json(tag)) == cardTagNames.end() || !playersOwn(name, card)) continue;
                Mod trigger;
                trigger.stat = "TriggeredSkill";
                trigger.value = kFlashLevel;
                trigger.group = name;
                trigger.source = "Flash";
                b.mods.add(trigger);
                trigger.stat = "TriggeredSkillInterval";
                trigger.value = interval;
                b.mods.add(trigger);
            }
        };
        for (const auto& [name, threshold] : constellations) {
            if (name == "aquarius") {
                addLine(b, "+10% Elixir Skill Duration", "Aquarius", {.multiplier = stacks});
                addLine(b, "-7% additional Elixir Skill Effect", "Aquarius", {.multiplier = stacks});
                if (stacks < threshold) continue;
                constexpr double kDewInterval = 6.0;
                static const Re kLasts(R"(^Lasts for ([\d.]+) ?s\.?$)");
                const EvalContext elixir{bit(SkillTag::Elixir), 0, &b.config};
                const double longer = (1.0 + b.mods.sum(ModType::Increased, {"SkillEffectDuration"}, elixir) / 100.0) *
                                      b.mods.more({"SkillEffectDuration"}, elixir);
                const double effect = (1.0 + b.mods.sum(ModType::Increased, {"ElixirEffect"}, elixir) / 100.0) * b.mods.more({"ElixirEffect"}, elixir);
                for (const auto& [key, card] : data.skills.items()) {
                    const std::string skill = card.value("name", key);
                    if (!skill.ends_with(" Dew") || !(cardTags(card) & bit(SkillTag::Elixir))) continue;
                    const nlohmann::json text = levelText(card, static_cast<int>(kFlashLevel));
                    double lasts = 0.0;
                    std::smatch dm;
                    for (const auto& l : text)
                        if (const std::string line = l.is_string() ? l.get<std::string>() : ""; rxMatch(line, dm, kLasts)) lasts = std::stod(dm[1].str());
                    const double up = std::min(1.0, lasts * longer / kDewInterval);
                    for (const auto& l : text) {
                        // The Elixir Effect's lines: those of its "+N" or "-N" form.
                        const std::string line = l.is_string() ? l.get<std::string>() : "";
                        if (line.starts_with("+") || line.starts_with("-")) addLine(b, line, "Aquarius Flash: " + skill, {.multiplier = up * effect});
                    }
                }
            } else if (name == "hercules") {
                addLine(b, "+10% Empower Skill Duration", "Hercules", {.multiplier = stacks});
                addLine(b, "-2 to Empower Skill Level", "Hercules", {.multiplier = stacks});
                if (stacks >= threshold) flash("Empower", 12.0);
            } else if (stacks >= threshold) {
                flash("Defensive", 10.0);
            }
        }
    }
}

// Steel Vanguard's Dirge: "You have Lv. 20 Swiftness Dew and Resistance Dew": both Elixir Effects (+32% Movement Speed, +16%
// Elemental and Erosion Resistance), at your Elixir Skill Effect. ASSUMED: always up, as "you have" says; Aquarius' Flash of the
// same Dew does not count again on top.
void LoadContext::grantedDews() {
    std::map<std::string, int> dews;   // each once, at its highest level
    for (const Mod& m : b.mods.mods())
        if (m.stat == "GrantDew") dews[m.group] = std::max(dews[m.group], static_cast<int>(m.value));
    if (dews.empty()) return;
    const EvalContext elixir{bit(SkillTag::Elixir), 0, &b.config};
    const double effect = (1.0 + b.mods.sum(ModType::Increased, {"ElixirEffect"}, elixir) / 100.0) * b.mods.more({"ElixirEffect"}, elixir);
    for (const auto& [name, level] : dews) {
        const nlohmann::json* card = data.skill(name);
        if (!card) continue;
        const std::string skill = card->value("name", name);
        for (Mod& m : b.mods.mutableMods())
            if (m.source == "Aquarius Flash: " + skill) m.value = 0.0;
        const nlohmann::json text = levelText(*card, level);
        for (const auto& l : text)
            if (const std::string line = l.is_string() ? l.get<std::string>() : ""; line.starts_with("+") || line.starts_with("-"))
                addLine(b, line, "Granted: " + skill, {.multiplier = effect});
    }
}

} // namespace tob::load
