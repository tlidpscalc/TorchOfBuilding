// Build tests: legendaries, Vorax grafts and Pantheon's Elegy.
#include "../engine/src/Reach.h"
#include "build_fixtures.h"
#include "tob/Defence.h"

#include <regex>

using namespace tob;
using namespace buildtest;
using Catch::Approx;

// A Vorax limb's grafted legendary affixes are inactive while that legendary is worn (owner, 2026-11-01; the game's card
// shows "Howling Wind:Gale(Inactive)"). Girth's Vorax ring has two Dawn Break grafts; with Dawn Break worn as his other
// ring they add nothing, and the DPS is the same as the limb without them.
TEST_CASE("Vorax grafts are inactive while their legendary is worn") {
    std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/Girth_Rosa.json");
    nlohmann::json build = nlohmann::json::parse(in);
    build["skills"]["main"] = "Berserking Blade";
    for (auto& item : build["items"])
        if (item["slot"] == "Ring 1")
            item = {{"slot", "Ring 1"},
                    {"name", "Dawn Break"},
                    {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Dawn Break"}}}}},
                    {"lines", {"+35 Max Life", "+750 Armor and Evasion", "+50 Strength", "Have Fervor",
                               "Has 65 point(s) of fixed Fervor Rating", "+1% additional damage per 2 Fervor Rating"}}};
    const BuildState worn = loadBuild(gameData(), build);
    int inactive = 0;
    for (const LineReport& l : worn.lines)
        if (l.source.starts_with("Gear: Ring 2") && l.error == "inactive: grafted from Dawn Break, which is worn") ++inactive;
    CHECK(inactive == 2);
    nlohmann::json without = build;
    for (auto& item : without["items"])
        if (item["slot"] == "Ring 2") {
            item["craft"].erase("organ");
            auto& lines = item["lines"];
            lines.erase(std::remove_if(lines.begin(), lines.end(), [](const nlohmann::json& l) {
                            return l == "Have Fervor" || l == "+1% additional damage per 2 Fervor Rating";
                        }), lines.end());
        }
    CHECK(calculateMainSkillDps(worn).dps == Approx(calculateMainSkillDps(loadBuild(gameData(), without)).dps));
    // Without Dawn Break worn, the grafts work.
    std::ifstream again(std::string(TOB_DATA_DIR) + "/builds/Girth_Rosa.json");
    const BuildState own = loadBuild(gameData(), nlohmann::json::parse(again));
    CHECK(std::none_of(own.lines.begin(), own.lines.end(),
                       [](const LineReport& l) { return l.error.starts_with("inactive: grafted from"); }));
}

// Pantheon's Elegy is the exception (owner, 2026-11-01): a grafted Dirge works beside a worn Pantheon's Elegy with
// another god's Dirge; its own god's Dirge does not. ASSUMED (owner unsure: let them work for now): its other grafted
// lines work. A saved graft's "resolved" lines are the item lines it placed.
TEST_CASE("A grafted Pantheon's Elegy Dirge works beside another god's Pantheon's Elegy") {
    auto build = [](const std::string& wornDirge, const std::string& graftDirge) {
        nlohmann::json limb = {{"slot", "Helmet"},
                               {"name", "Vorax Limb: Head"},
                               {"craft", {{"kind", "vorax"},
                                          {"organ", {{"legendary", "Pantheon's Elegy"},
                                                     {"lines", {{{"text", graftDirge}, {"resolved", {graftDirge}}},
                                                                {{"text", "+6% Movement Speed"}, {"resolved", {"+6% Movement Speed"}}}}}}}}},
                               {"lines", {"+20 Max Life", graftDirge, "+6% Movement Speed"}}};
        nlohmann::json elegy = {{"slot", "Chest"},
                                {"name", "Pantheon's Elegy"},
                                {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Pantheon's Elegy"}}}}},
                                {"lines", {"+110 Max Life", "+6% Movement Speed", wornDirge}}};
        nlohmann::json b = {{"items", {limb, elegy}}};
        std::vector<std::string> dead;
        for (const LineReport& l : loadBuild(gameData(), b).lines)
            if (l.error.starts_with("inactive: grafted from")) dead.push_back(l.line);
        return dead;
    };
    CHECK(build("God of Might's Dirge", "God of War's Dirge").empty());
    CHECK(build("God of War's Dirge", "God of War's Dirge") == std::vector<std::string>{"God of War's Dirge"});
}

// A legendary keeps its base's own line (tlidb shows it above the affixes): gear stats, and a jewellery or belt base's
// line, which tlidb keeps in another block ("+24 Intelligence" on Immolating World). Phantom's page also shows other
// items (Frantic Shadow), whose weapon stats are not Phantom's.
TEST_CASE("Legendaries keep their base's own line") {
    std::ifstream in(std::string(TOB_DATA_DIR) + "/json/legendaries.json");
    const nlohmann::json legendaries = nlohmann::json::parse(in);
    auto implicit = [&](const char* name) { return legendaries.at(name).at("implicit").get<std::vector<std::string>>(); };
    CHECK(implicit("Immolating World") == std::vector<std::string>{"+24 Intelligence"});
    CHECK(implicit("Omni-Elixir Notes") == std::vector<std::string>{"+110 Max Life"});
    CHECK(implicit("Israfel's Laws") == std::vector<std::string>{"+120 gear Energy Shield"});
    CHECK(implicit("Scorching Tempo") ==
          std::vector<std::string>{"500 Critical Strike Rating", "1.2 Attack Speed", "Adds 32 - 32 Fire Damage to Spells"});
    CHECK(implicit("Phantom") == std::vector<std::string>{"+3 Intelligence"});
}

// Every gear legendary sits under a gear type, which is how the editors list it for a slot. Omniscient Prototype (SS14)
// is on Divine Body, an INT Chest Armor that drops only as it, so tlidb's INT Chest Armor page leaves it out; the
// scraper reads its type from the base's page (2026-12-03, the owner's report). Its lines all load.
TEST_CASE("Every gear legendary has a gear type") {
    std::ifstream lin(std::string(TOB_DATA_DIR) + "/json/legendaries.json");
    const nlohmann::json legendaries = nlohmann::json::parse(lin);
    std::ifstream gin(std::string(TOB_DATA_DIR) + "/json/gear_types.json");
    const nlohmann::json gearTypes = nlohmann::json::parse(gin);
    auto typeOf = [&](const std::string& slug) {
        for (const auto& [type, g] : gearTypes.items())
            for (const auto& s : g.value("legendaries", nlohmann::json::array()))
                if (s == slug) return type;
        return std::string();
    };
    for (const auto& [name, l] : legendaries.items())
        if (!l.value("variants", nlohmann::json::object()).empty()) {
            INFO(name);
            CHECK_FALSE(typeOf(l.at("slug")).empty());
        }
    CHECK(typeOf("Omniscient_Prototype") == "INT Chest Armor");

    nlohmann::json chest = {{"slot", "Chest"},
                            {"name", "Omniscient Prototype"},
                            {"craft", {{"kind", "legendary"}, {"legendary", {{"name", "Omniscient Prototype"}}}}},
                            {"lines", {"+10 gear Energy Shield", "+7 Gear Armor", "+1 Max Life", "+1 Max Mana", "Almighty"}}};
    const BuildState s = loadBuild(gameData(), nlohmann::json{{"items", {chest}}});
    int lines = 0;
    for (const LineReport& l : s.lines)
        if (l.source.starts_with("Gear: Chest")) {
            INFO(l.line << ": " << l.error);
            CHECK(l.error.empty());
            ++lines;
        }
    CHECK(lines == 5);
}

// The Crafter pairs a random line's options with their corroded versions by place, so both lists are as long (a two-line
// option was two options until 2026-12-26: a corroded Imperial Iron Sentry could not be made).
TEST_CASE("Every random legendary line has one corroded version per option") {
    std::ifstream lin(std::string(TOB_DATA_DIR) + "/json/legendaries.json");
    const nlohmann::json legendaries = nlohmann::json::parse(lin);
    for (const auto& [name, l] : legendaries.items()) {
        const nlohmann::json& variants = l.at("variants");
        for (const auto& [group, options] : variants.items())
            if (group.starts_with("<") && variants.contains(group + " Corroded")) {
                INFO(name << " " << group);
                CHECK(options.size() == variants[group + " Corroded"].size());
            }
    }
    CHECK(legendaries["Imperial Iron Sentry"]["variants"]["<A Random Attack Sentry or Spell Sentry Affix>"].size() == 2);
}

// A craftable lower tier (affix_tiers.json) never has a bigger number than the same affix's tier 0 (gear_types.json), and
// never beats a better tier there in every number (chest armor's Elemental Resistance; owner, 2026-12-25).
// Tiers past 7 are not craftable, and in "for every N" lines a bigger N is weaker.
TEST_CASE("No craftable lower affix tier beats a better one") {
    std::ifstream tin(std::string(TOB_DATA_DIR) + "/json/affix_tiers.json");
    const nlohmann::json tiers = nlohmann::json::parse(tin);
    std::ifstream gin(std::string(TOB_DATA_DIR) + "/json/gear_types.json");
    const nlohmann::json gearTypes = nlohmann::json::parse(gin);
    // Each "(a–b)" or lone number of a text as {a, b}, without signs: "(-8–-5)%" is weaker than "(-20–-16)%".
    auto numbers = [](const std::string& text) {
        static const std::regex number(R"(\(-?(\d+(?:\.\d+)?)–-?(\d+(?:\.\d+)?)\)|(\d+(?:\.\d+)?))");
        std::vector<std::pair<double, double>> out;
        for (std::sregex_iterator it(text.begin(), text.end(), number), end; it != end; ++it) {
            const std::smatch& m = *it;
            out.emplace_back(std::stod(m[m[3].matched ? 3 : 1].str()), std::stod(m[m[3].matched ? 3 : 2].str()));
        }
        return out;
    };
    std::vector<std::string> stronger;
    std::set<std::string> kept;
    for (const auto& [type, sides] : tiers.items())
        for (const auto& [side, rows] : sides.items())
            for (const auto& row : rows) {
                const std::string tier = row.at("tier"), text = row.at("text");
                kept.insert(type + " " + tier + " " + text);
                if (tier == "0+" || !row.value("crafted", true) || text.find("for every") != std::string::npos)
                    continue;
                for (const auto& top : gearTypes.at(type).at(side))
                    if (top.at("family") == row.at("family") && top.at("tier") == "0") {
                        const auto low = numbers(text), best = numbers(top.at("text"));
                        for (std::size_t i = 0; i < low.size() && i < best.size(); ++i)
                            if (low[i].first > best[i].first || low[i].second > best[i].second) {
                                stronger.push_back(type + " T" + tier + " " + text);
                                break;
                            }
                    } else if (top.at("family") == row.at("family") && top.at("tier") != "0+" &&
                               std::stoi(top.at("tier").get<std::string>()) < std::stoi(tier)) {
                        const auto low = numbers(text), better = numbers(top.at("text"));
                        if (low.size() == better.size() && std::ranges::equal(low, better, [](const auto& a, const auto& b) {
                                return a.first > b.first && a.second > b.second;
                            }))
                            stronger.push_back(type + " T" + tier + " " + text);
                    }
            }
    CAPTURE(stronger);
    CHECK(stronger.empty());
    // True lower tiers stay: a Scepter's Intelligence has T2 to T12, from the two tables together.
    std::set<std::string> intelligence;
    for (const auto* table : {&gearTypes, &tiers})
        for (const auto& row : table->at("Scepter").at("prefixes"))
            if (row.value("family", 0) == 1093400) intelligence.insert(row.at("tier"));
    for (int tier = 2; tier <= 12; ++tier) CHECK(intelligence.contains(std::to_string(tier)));
    // A bigger number that is weaker stays.
    CHECK(kept.contains("DEX Shield 3 +1% Attack Speed and Movement Speed for every (9–10)% of Attack or Spell Block"));
}

TEST_CASE("Pantheon's Elegy: a Dirge stands for its lines, and a Corroded one adds its line") {
    // Alpha feedback (Mia, 2026-11-01): the Dirges were not supported. Their lines are tlidb's hover cards
    // (keystones.json); a Corroded belt's Dirge comes with one more line after the name.
    GameData data = attackData();
    data.keystones = gameData().keystones;
    data.skills["Test Strike"]["stats"]["Main Stat"] = "Strength";
    auto run = [&](std::vector<std::string> lines, std::string weapon = "") {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json belt = {{"slot", "Belt"}, {"name", "Pantheon's Elegy"}, {"lines", lines}};
        build["items"].push_back(belt);
        if (!weapon.empty()) build["items"][0]["craft"] = {{"type", weapon}};
        return calculateMainSkillDps(loadBuild(data, build));
    };
    const SkillDpsResult plain = run({});
    REQUIRE(plain.critChance < 1.0);
    // God of War's Dirge: "Guaranteed to land Critical Strikes".
    const SkillDpsResult war = run({"God of War's Dirge"});
    CHECK(war.critChance == Approx(1.0));
    CHECK(run({"God of War's Dirge +20% additional damage on Critical Strike"}).dps == Approx(war.dps * 1.20));
    // God of Machines's Dirge: the main Spell is also triggered every 0.2 s, 5 more casts a second.
    {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        const double own = calculateMainSkillDps(loadBuild(data, build)).castsPerSecond;
        build["items"].push_back({{"slot", "Belt"}, {"name", "Pantheon's Elegy"}, {"lines", {"God of Machines's Dirge"}}});
        CHECK(calculateMainSkillDps(loadBuild(data, build)).castsPerSecond == Approx(own + 5.0));
    }
    // Goddess of Knowledge's Dirge: the main attribute no longer adds damage, so Strength does nothing.
    const double noStr = run({"The base main attribute no longer additionally increases damage"}).dps;
    CHECK(run({"The base main attribute no longer additionally increases damage", "+200 Strength"}).dps == Approx(noStr));
    CHECK(run({"+200 Strength"}).dps > plain.dps);
    // Bladerunner's Dirge: each line holds only with its weapon worn.
    CHECK(run({"+100% Critical Strike Damage while wielding a Dagger"}).dps == Approx(plain.dps));
    CHECK(run({"+100% Critical Strike Damage while wielding a Dagger"}, "Dagger").dps > plain.dps);
    const ParseResult ms = parseModLine("Multistrikes deal 40% increasing damage while wielding a Sword");
    REQUIRE(ms.ok);
    REQUIRE(ms.mods.size() == 1);
    CHECK(ms.mods[0].stat == "MultistrikeIncrement");
    REQUIRE(ms.mods[0].conditions.size() == 1);
    CHECK(ms.mods[0].conditions[0].flag == "wielding a sword");
    // Ranger's Dirge: both Aggressions and +200% of their Effect while the build has Fervor.
    const ParseResult ranger = parseModLine("While having Fervor, gains Attack Aggression and Spell Aggression, and +200% Attack "
                                            "Aggression and Spell Aggression Effect");
    REQUIRE(ranger.ok);
    REQUIRE(ranger.mods.size() == 4);
    for (const Mod& mod : ranger.mods) CHECK((mod.conditions.size() == 1 && mod.conditions[0].flag == "fervor"));
    CHECK(parseModLine("Loses Fervor when there are no enemies in Proximity").inert);
    CHECK(parseModLine("Loses Fervor at Low Life").inert);
    // Prophet's Dirge.
    const ParseResult frost = parseModLine("Upon inflicting damage, inflicts Frostbite");
    REQUIRE(frost.ok);
    CHECK(frost.mods[0].stat == "InflictFrostbite");
    // Its Max Frostbite Rating counts the kinds of damage the hits deal: Physical alone is one (+20), with Cold added
    // two (+40).
    const char* prophetRating = "+20 to Max Frostbite Rating for each damage type among Physical/Elemental/Erosion dealt recently";
    const double plainRating = run({"Upon inflicting damage, inflicts Frostbite"}).frostbiteRating;
    CHECK(run({"Upon inflicting damage, inflicts Frostbite", prophetRating}).frostbiteRating == Approx(plainRating + 20.0));
    CHECK(run({"Upon inflicting damage, inflicts Frostbite", prophetRating, "Adds 5 - 5 Cold Damage"}).frostbiteRating ==
          Approx(plainRating + 40.0));

    // Goddess of Knowledge's Dirge: +2% per 3 points of the lowest attribute, up to 80%, once per attribute tied for
    // lowest (the bonuses multiply).
    const char* lowest = "+2% additional damage per 3 points of your lowest attribute among Strength, Dexterity, and "
                         "Intelligence. (Up to 80%. If the lowest attributes are tied, the bonuses from each tied "
                         "attribute multiply with one another)";
    auto stats = [](int str, int dex, int intel) {
        return std::vector<std::string>{"+" + std::to_string(str) + " Strength", "+" + std::to_string(dex) + " Dexterity",
                                        "+" + std::to_string(intel) + " Intelligence"};
    };
    auto with = [&](std::vector<std::string> lines) {
        lines.push_back(lowest);
        return run(lines).dps;
    };
    CHECK(with(stats(30, 60, 60)) == Approx(run(stats(30, 60, 60)).dps * 1.20));   // 10 steps: +20%
    CHECK(with(stats(30, 30, 60)) == Approx(run(stats(30, 30, 60)).dps * 1.20 * 1.20));   // two tied
    CHECK(with(stats(300, 300, 300)) == Approx(run(stats(300, 300, 300)).dps * 1.80 * 1.80 * 1.80));   // capped, three tied
    // Attributes are whole numbers (owner, 2026-12-07; tester's report): 26 x 1.155 = 30.03 Intelligence is 30, tied.
    const std::vector<std::string> fraction{"+30 Strength", "+30 Dexterity", "+26 Intelligence", "+15.5% Intelligence"};
    CHECK(with(fraction) == Approx(run(fraction).dps * 1.20 * 1.20 * 1.20));
}

TEST_CASE("Pantheon's Elegy: the owner's answers for Elementalist, Shadowdancer, Onslaughter and Goddess of Hunting") {
    GameData data = attackData();
    data.keystones = gameData().keystones;
    for (const char* card : {"Timid", "Precise: Swiftness"}) data.skills[card] = gameData().skills[card];
    auto run = [&](std::vector<std::string> lines, std::string weapon = "", bool swiftness = false) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Belt"}, {"name", "Pantheon's Elegy"}, {"lines", lines}});
        if (!weapon.empty()) build["items"][0]["craft"] = {{"type", weapon}};
        if (swiftness) build["skills"]["passive"] = {{{"name", "Precise: Swiftness"}}};
        return calculateMainSkillDps(loadBuild(data, build));
    };
    const SkillDpsResult plain = run({});

    // Elementalist's Dirge lowers the resistance as Penetration does (owner, 2026-11-01).
    const ParseResult res = parseModLine("-35% Elemental Resistance for enemies within 20m");
    REQUIRE(res.ok);
    REQUIRE(res.mods.size() >= 1);
    CHECK(res.mods[0].stat == "Penetration");
    CHECK(res.mods[0].value == Approx(35.0));

    // Shadowdancer's Dirge: the Physical hit is mitigated as Lightning: 30% resistance and the 30% non-physical armor
    // cut instead of 50% armor, x0.7 x0.7 / 0.5 = x0.98, its Physical bonuses kept (the Dirge's own +20% too).
    CHECK(run({"Converts Physical Damage taken by enemies within 10m to Lightning Damage"}).dps == Approx(plain.dps * 0.98));
    CHECK(run({"Shadowdancer's Dirge"}).dps == Approx(plain.dps * 0.98 * 1.20));

    // Onslaughter's Dirge: Lv. 25 Timid (+42% additional Hit Damage taken) on the dummy, only with a Two-Handed weapon.
    CHECK(run({"Onslaughter's Dirge"}).dps == Approx(plain.dps));
    const double twoHanded = run({}, "Two-Handed Sword").dps;
    CHECK(run({"Onslaughter's Dirge"}, "Two-Handed Sword").dps == Approx(twoHanded * 1.42));

    // Goddess of Hunting's Dirge: Precise: Swiftness also gives +120% Attack and Cast Speed, scaled by Aura Effect,
    // and nothing without the Aura.
    CHECK(run({"Goddess of Hunting's Dirge"}).dps == Approx(plain.dps));
    CHECK(run({"Goddess of Hunting's Dirge"}, "", true).castsPerSecond ==
          Approx(run({"+120% Attack and Cast Speed"}, "", true).castsPerSecond));
    CHECK(run({"Goddess of Hunting's Dirge", "+50% Aura Effect"}, "", true).castsPerSecond ==
          Approx(run({"+180% Attack and Cast Speed", "+50% Aura Effect"}, "", true).castsPerSecond));
}

TEST_CASE("Legendary effects read from their cards and hover cards (2026-11-05)") {
    GameData data = attackData();
    data.keystones = gameData().keystones;
    data.skills["Biting Cold"] = *gameData().skill("Biting Cold");
    auto run = [&](std::initializer_list<const char*> lines, bool boots = false, std::initializer_list<const char*> flags = {}) {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (boots) build["items"].push_back({{"slot", "Boots"}, {"name", "Test Boots"}, {"lines", nlohmann::json::array()}});
        for (const char* f : flags) build["config"]["flags"].push_back(f);
        return loadBuild(data, build);
    };
    auto hit = [&](std::initializer_list<const char*> lines, bool boots = false, std::initializer_list<const char*> flags = {}) {
        return calculateMainSkillDps(run(lines, boots, flags)).hitDps;
    };
    const char* toFire = "Converts 100% of Physical Damage to Fire Damage";
    const char* toCold = "Converts 100% of Physical Damage to Cold Damage";
    const char* frostbite = "Inflicts Frostbite when dealing Hit Cold Damage";
    const double plain = hit({});
    REQUIRE(plain > 0.0);

    // A restriction removes what it names (owner, 2026-11-03): only the named type is left, after conversion.
    CHECK(hit({"Only Fire Damage can be dealt"}) == Approx(0.0));
    CHECK(hit({"Only Physical Damage can be dealt"}) == Approx(plain));
    CHECK(hit({toFire, "Only Fire Damage can be dealt"}) == Approx(hit({toFire})));
    CHECK(hit({"Extreme Coldness"}) == Approx(0.0));
    CHECK(hit({toCold, "Extreme Coldness"}) == Approx(hit({toCold, "+50 to Max Frostbite Rating"})));
    // The Sheet leaves out the damage rows of the types that are lost (owner's sheet, 2026-11-22).
    auto hasRow = [&](std::initializer_list<const char*> lines, const std::string& name) {
        const SkillDpsResult res = calculateMainSkillDps(run(lines));
        return std::ranges::any_of(res.sheet, [&](const SheetStat& row) { return row.name == name; });
    };
    CHECK(hasRow({}, "Physical Damage"));
    CHECK_FALSE(hasRow({"Extreme Coldness"}, "Physical Damage"));
    // A named effect with a line joined on: both count.
    CHECK(hit({"Extreme Coldness | +20 to Max Frostbite Rating"}) == Approx(0.0));
    CHECK(hit({toFire, "Corroded Heart | +10% additional damage"}) == Approx(hit({toFire, "Corroded Heart"}) * 1.1));

    // Corroded Heart: the cut works as Penetration, like the Elementalist's Dirge (owner, 2026-11-01).
    CHECK(hit({toFire, "Corroded Heart"}) == Approx(hit({toFire, "Damage penetrates 40% Elemental and Erosion Resistance"})));
    CHECK(hit({toFire, "Corroded Heart"}) > hit({toFire}));

    // Cage: 4 stacks of +14% (multiplies) on Cold Damage, while Frostbite is inflicted.
    const char* cage = "Gains 1 stack(s) of Cage when inflicting Frostbite. Interval: 1 s";
    CHECK(hit({toCold, frostbite, cage}) == Approx(hit({toCold, frostbite}) * std::pow(1.14, 4)));
    CHECK(hit({toCold, cage}) == Approx(hit({toCold})));
    CHECK(hit({toFire, frostbite, cage}) == Approx(hit({toFire, frostbite})));

    // Infiltrations are +13% additional damage taken of their type.
    const char* grasp = "[Penetrating] When dealing Fire, Lightning, or Cold Damage, inflicts Fire Infiltration, Lightning Infiltration, or Cold Infiltration respectively.";
    CHECK(hit({toFire, grasp}) == Approx(hit({toFire}) * 1.13));
    CHECK(hit({toCold, grasp}) == Approx(hit({toCold}) * 1.13));
    CHECK(hit({grasp}) == Approx(plain));
    CHECK(hit({toCold, frostbite, "Inflicts Cold Infiltration when dealing damage to enemies with a Frostbite Rating of 1 or above"}) ==
          Approx(hit({toCold, frostbite}) * 1.13));
    CHECK(hit({toCold, frostbite, "Inflicts Cold Infiltration when dealing damage to enemies with a Frostbite Rating of 1000 or above"}) ==
          Approx(hit({toCold, frostbite})));
    const char* biting = "Triggers Lv. 20 Biting Cold when moving. Cooldown: 5 s";
    const char* dream = "Inflicts Cold Infiltration on enemies cursed by Biting Cold";
    CHECK(hit({toCold, dream}) == Approx(hit({toCold})));
    CHECK(hit({toCold, biting, dream}, false, {"moved recently"}) == Approx(hit({toCold, biting}, false, {"moved recently"}) * 1.13));

    // Legless Bird's Lament: the line counts only with Boots worn.
    const char* legless = "+5% additional damage and Minion Damage when equipped with Boots";
    CHECK(hit({legless}, true) == Approx(plain * 1.05));
    CHECK(hit({legless}) == Approx(plain));
    const BuildState barefoot = run({legless});
    CHECK(std::ranges::any_of(barefoot.lines, [](const LineReport& l) { return l.error == "inactive: only with Boots equipped"; }));

    // Cover the Sun (owner, 2026-12-04): Hatred of the Last Dragon's Ordrak's attack does negligible damage, so the
    // named effect reads as inert; the enemy's Tenacity Blessing is -4% additional damage taken a stack (multiplies),
    // while it is Cursed, at its max stacks (4) unless Config sets them.
    const BuildState dragon = run({"Hatred of the Last Dragon"});
    CHECK(std::ranges::any_of(dragon.lines, [](const LineReport& l) { return l.line.find("Ordrak") != std::string::npos && l.ok && l.inert; }));
    CHECK(hit({"Hatred of the Last Dragon"}) == Approx(plain));
    const char* tenacity = "When casting a Curse, simultaneously apply 1 stack(s) of Tenacity Blessing";
    const double cursed = hit({}, false, {"cursed"});
    CHECK(hit({tenacity}, false, {"cursed"}) == Approx(cursed * std::pow(0.96, 4)));
    CHECK(hit({tenacity}) == Approx(plain));
}

TEST_CASE("Legendary rulings of 2026-11-05: resistance, armor and being Ignited") {
    GameData data = attackData();
    data.keystones = gameData().keystones;
    auto run = [&](const char* skill, std::initializer_list<const char*> lines, std::initializer_list<const char*> flags = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        for (const char* f : flags) build["config"]["flags"].push_back(f);
        return loadBuild(data, build);
    };
    auto hit = [&](std::initializer_list<const char*> lines, std::initializer_list<const char*> flags = {}) {
        return calculateMainSkillDps(run("Test Bolt", lines, flags)).hitDps;
    };
    const double plain = hit({});
    REQUIRE(plain > 0.0);

    // Sage's Insight: each line counts when the Spell deals its type in any amount, and cuts the other three, so Test Bolt
    // (Cold) with Fire added cuts Cold once, Fire once and Lightning twice.
    const char* onFire = "When a Spell hit inflicts Fire Damage, -20% Cold, Lightning, and Erosion Resistance for the target for 3 s";
    const char* onCold = "When a Spell hit inflicts Cold Damage, -20% Fire, Lightning, and Erosion Resistance for the target for 3 s";
    const char* asFire = "Adds 30% of Cold Damage as Fire Damage";
    const char* asLightning = "Adds 30% of Cold Damage as Lightning Damage";
    CHECK(hit({onFire}) == Approx(plain));
    CHECK(hit({onCold}) == Approx(plain));
    CHECK(hit({asFire, onFire, onCold}) ==
          Approx(hit({asFire, "Damage penetrates 20% Cold Resistance", "Damage penetrates 20% Fire Resistance"})));
    CHECK(hit({asFire, asLightning, onFire, onCold}) ==
          Approx(hit({asFire, asLightning, "Damage penetrates 20% Cold Resistance", "Damage penetrates 20% Fire Resistance",
                      "Damage penetrates 40% Lightning Resistance"})));
    // Added damage is a type the skill deals.
    const char* flatFire = "Adds 10 - 10 Fire Damage to Spells";
    CHECK(hit({flatFire, onFire}) > hit({flatFire}));

    // When Winter Comes: 30% on a Barrage Skill at max stacks; nothing on other skills.
    const char* winter = "-3% Elemental Resistance for enemies when a Barrage Skill hits. Stacks up to 10 time(s). Lasts for 2 s";
    const char* starFire = "Converts 100% of Physical Damage to Fire Damage";
    CHECK(calculateMainSkillDps(run("Test Star", {starFire, winter})).dps ==
          Approx(calculateMainSkillDps(run("Test Star", {starFire, "Damage penetrates 30% Fire Resistance"})).dps));
    CHECK(hit({winter}) == Approx(plain));

    // The Coward's Counterfire: the dummy's armor (30% against Cold) is ignored, also joined to its named effect.
    const char* noArmor = "Ignores Armor when an Elite is Nearby";
    CHECK(hit({noArmor}) == Approx(plain / 0.7));
    CHECK(hit({noArmor, "+16% Armor DMG Mitigation Penetration"}) == Approx(plain / 0.7));   // counts as 0: Penetration does nothing
    CHECK(hit({"Corroded Heart | Ignores Armor when an Elite is Nearby"}) == Approx(hit({"Corroded Heart"}) / 0.7));

    // Sun's Embrace: the resistance x3 on an Ignited enemy, after "-X% Resistance" cuts and before Penetration.
    const char* toFire = "Converts 100% of Cold Damage to Fire Damage";
    const char* sun = "Additionally increases Ignited enemies' Fire Resistance by 200%";
    const char* cut = "-50% Elemental and Erosion Resistance for enemies within 15m";
    const double fire = hit({toFire});
    CHECK(hit({toFire, sun}) == Approx(fire));
    CHECK(hit({toFire, sun}, {"ignited"}) == Approx(fire * 0.1 / 0.7));
    CHECK(hit({toFire, sun, cut}, {"ignited"}) == Approx(fire * 1.6 / 0.7));
    CHECK(hit({toFire, sun, "Damage penetrates 20% Fire Resistance"}, {"ignited"}) == Approx(fire * 0.3 / 0.7));

    // Dragon Breath Armor: its lines read Config "you are ignited"; a line that Ignites you turns it on.
    const char* ignores = "Damage ignores enemy Fire Resistance when you are Ignited";
    const char* ignitesYou = "You always receive +1 Ignite Damage when there are enemies nearby";
    CHECK(run("Test Bolt", {ignores}).config.flags.contains("you are ignited"));
    CHECK_FALSE(run("Test Bolt", {ignores}).config.flag("you are ignited"));
    CHECK_FALSE(run("Test Bolt", {}).config.flags.contains("you are ignited"));
    CHECK(hit({toFire, ignores}) == Approx(fire));
    CHECK(hit({toFire, ignores}, {"you are ignited"}) == Approx(fire / 0.7));
    CHECK(hit({toFire, ignores, ignitesYou}) == Approx(fire / 0.7));
    // Ignored resistance counts as 0: neither Penetration nor cuts do anything.
    CHECK(hit({toFire, ignores, "Damage penetrates 20% Fire Resistance"}, {"you are ignited"}) == Approx(fire / 0.7));
    CHECK(hit({toFire, ignores, cut}, {"you are ignited"}) == Approx(fire / 0.7));
}

TEST_CASE("Legendary rulings of 2026-11-05: conditions") {
    auto run = [](const char* skill, std::initializer_list<const char*> lines, nlohmann::json config = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        for (auto& [key, value] : config.items()) build["config"]["vars"][key] = value;
        return loadBuild(attackData(), build);
    };
    auto dps = [&](const char* skill, std::initializer_list<const char*> lines, nlohmann::json config = nlohmann::json::object()) {
        return calculateMainSkillDps(run(skill, lines, std::move(config)));
    };

    // Vow's Grasp: exactly 1 Aura, and Precise: Rejuvenation counts as one, for every line reading the Auras on you.
    const char* vow = "+20% additional Melee Physical Damage when the character is only affected by 1 Aura";
    const char* rejuvenation = "Obtain a Lv. 20 Precise: Rejuvenation buff";
    const double strike = dps("Test Strike", {}).hitDps;
    CHECK(dps("Test Strike", {vow}).hitDps == Approx(strike));
    CHECK(dps("Test Strike", {vow, rejuvenation}).hitDps == Approx(strike * 1.2));
    CHECK(run("Test Strike", {rejuvenation}).config.var("auras").value_or(0.0) == 1.0);
    CHECK(dps("Test Strike", {vow}, {{"auras", 1}}).hitDps == Approx(strike * 1.2));
    CHECK(dps("Test Strike", {vow, rejuvenation}, {{"auras", 2}}).hitDps == Approx(strike));
    // "while standing still": not with the Config's switch off.
    nlohmann::json moving = attackBuild(false, false);
    moving["config"]["flags_off"].push_back("standing still while attacking");
    moving["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Has Lv. 25 Precise: Rejuvenation while standing still"}}});
    CHECK(loadBuild(attackData(), moving).config.var("auras").value_or(0.0) == 0.0);
    moving["config"]["flags_off"] = nlohmann::json::array();
    CHECK(loadBuild(attackData(), moving).config.var("auras").value_or(0.0) == 1.0);

    // Magmaskull: the dummy is at Max Affliction unless Affliction per second is 0 or less; Config "affliction" overrides.
    const char* fire = "Converts 100% of Cold Damage to Fire Damage";
    const char* afflict = "+30 Affliction inflicted per second";
    const char* skull = "+12% additional Hit Fire Damage to enemies with Max Affliction";
    const double bolt = dps("Test Bolt", {fire, afflict}).hitDps;
    CHECK(dps("Test Bolt", {fire, afflict, skull}).hitDps == Approx(bolt * 1.12));
    CHECK(dps("Test Bolt", {fire, skull}).hitDps == Approx(dps("Test Bolt", {fire}).hitDps));
    CHECK(dps("Test Bolt", {fire, "-30 Affliction inflicted per second", skull}).hitDps == Approx(dps("Test Bolt", {fire}).hitDps));
    CHECK(dps("Test Bolt", {fire, afflict, skull}, {{"affliction", 99}}).hitDps == Approx(bolt));
    CHECK(dps("Test Bolt", {fire, skull}, {{"affliction", 100}}).hitDps == Approx(dps("Test Bolt", {fire}).hitDps * 1.12));
    CHECK(dps("Test Bolt", {afflict, skull}).hitDps == Approx(dps("Test Bolt", {afflict}).hitDps));   // Cold: not Fire Damage
    // Over a 60 s fight it reaches 100 after 3.33 s.
    CHECK(dps("Test Bolt", {fire, afflict, skull}, {{"fight duration", 60}}).hitDps ==
          Approx(dps("Test Bolt", {fire, afflict}, {{"fight duration", 60}}).hitDps * (1.0 + 0.12 * (1.0 - 100.0 / 30.0 / 60.0))));

    // Vajra Handguards: the Infiltrations add, so all three are +75%, on the Finisher only.
    const char* vajra = "+25% additional Combo Finisher Damage to an enemy for every Infiltration Effect the enemy has";
    auto stage = [](const SkillDpsResult& r, std::string_view name) {
        for (const auto& c : r.components)
            if (c.name == name) return c.dps;
        return 0.0;
    };
    const SkillDpsResult combo = dps("Test Combo", {});
    REQUIRE(stage(combo, "combo finisher") > 0.0);
    const char* fireInfiltration = "Inflicts Fire Infiltration when this skill hits";
    const char* coldInfiltration = "Inflicts Cold Infiltration when this skill hits";
    const char* lightningInfiltration = "Inflicts Lightning Infiltration when this skill hits";
    CHECK(stage(dps("Test Combo", {vajra}), "combo finisher") == Approx(stage(combo, "combo finisher")));
    CHECK(stage(dps("Test Combo", {vajra, fireInfiltration}), "combo finisher") == Approx(stage(combo, "combo finisher") * 1.25));
    CHECK(stage(dps("Test Combo", {vajra, fireInfiltration, coldInfiltration, lightningInfiltration}), "combo finisher") ==
          Approx(stage(combo, "combo finisher") * 1.75));
    CHECK(stage(dps("Test Combo", {vajra, fireInfiltration}), "combo starter 1") == Approx(stage(combo, "combo starter 1")));
    CHECK(stage(dps("Test Combo", {vajra}, {{"infiltration effects", 2}}), "combo finisher") == Approx(stage(combo, "combo finisher") * 1.5));

    // Devouring Tide: on a chain's extra attacks; with an initial count, on every attack of the chain.
    const char* tide = "Adds 30% of Physical Damage as Fire Damage during Multistrike";
    const char* always = "Adds 30% of Physical Damage as Fire Damage";
    const char* multistrike = "+100% Multistrike Chance";
    const char* moved = "+1 to the initial Multistrike Count";
    CHECK(dps("Test Strike", {tide}).hitDps == Approx(strike));
    const double hitPlain = dps("Test Strike", {}).averageHit;
    const double gain = dps("Test Strike", {always}).averageHit / hitPlain;
    REQUIRE(gain > 1.0);
    const double chain = dps("Test Strike", {multistrike}).hitDps;
    CHECK(dps("Test Strike", {multistrike, tide}).hitDps == Approx(chain * (1.0 + gain) / 2.0));
    CHECK(dps("Test Strike", {multistrike, moved, tide}).hitDps == Approx(chain * gain));
    // A Combo skill's chain: the Finisher gains only where it is an extra attack.
    CHECK(dps("Test Combo", {multistrike, tide}).hitDps > dps("Test Combo", {multistrike}).hitDps);
    CHECK(dps("Test Combo", {tide}).hitDps == Approx(combo.hitDps));

    // Strayed Healer's Waistguard: true unless the build has a Restoration Skill; Config turns it around.
    const char* healer = "+25% additional Wilt Damage if you haven't used any Restoration Skills recently";
    const char* extraStack = "+40% chance to inflict an additional stack of Wilt if you haven't used any Restoration Skills recently";
    const char* wilt = "Adds 10 - 30 Base Wilt Damage";
    const char* chance = "+100% Wilt chance";
    const double rot = ailmentDps(dps("Test Strike", {wilt, chance}), "wilt");
    REQUIRE(rot > 0.0);
    CHECK(ailmentDps(dps("Test Strike", {wilt, chance, healer}), "wilt") == Approx(rot * 1.25));
    CHECK(ailmentDps(dps("Test Strike", {wilt, chance, extraStack}), "wilt") == Approx(rot * 1.4));
    CHECK_FALSE(run("Test Strike", {healer}).config.flag("used restoration skill recently"));
    CHECK(run("Test Strike", {healer}).config.flags.contains("used restoration skill recently"));

    GameData data = attackData();
    data.skills["Test Tonic"] = {{"name", "Test Tonic"}, {"tags", {"Restoration"}}, {"stats", nlohmann::json::object()},
                                 {"levels", nlohmann::json::array()}};
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["active"].push_back({{"name", "Test Tonic"}, {"level", 20}});
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {wilt, chance, healer}}});
    CHECK(loadBuild(data, build).config.flag("used restoration skill recently"));
    CHECK(ailmentDps(calculateMainSkillDps(loadBuild(data, build)), "wilt") == Approx(rot));
}

TEST_CASE("Legendary rulings of 2026-11-05: named effects") {
    GameData data = attackData();
    data.keystones = gameData().keystones;
    auto run = [&](const char* skill, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(data, build));
    };
    auto bolt = [&](std::initializer_list<const char*> lines) { return run("Test Bolt", lines).hitDps; };
    const double plain = bolt({});
    REQUIRE(plain > 0.0);

    // The Three Saints: equal levels pick each element a third of the time.
    const char* oracle = "Oracle of the Saints";
    CHECK(bolt({oracle}) == Approx(plain));
    // Levels multiply their element's hit, the lower levels are picked more, by 1 / (1 + share)^4 (the owner's formula
    // and clips, 2026-12-23).
    auto picked = [](double perLevel, std::initializer_list<double> levels) {
        double total = 0.0, weights = 0.0, sum = 0.0;
        for (double l : levels) total += l;
        for (double l : levels) {
            const double weight = 1.0 / std::pow(1.0 + l / total, 4.0);
            weights += weight;
            sum += weight * std::pow(perLevel, l);
        }
        return sum / weights;
    };
    CHECK(bolt({oracle, "+1 Fire Skill Level", "+2 Cold Skill Level"}) ==
          Approx(plain * picked(1.39, {1, 2, 0})));
    CHECK(bolt({"Mantra of the Saints", "+1 Fire Skill Level", "+2 Cold Skill Level"}) ==
          Approx(plain * picked(1.36, {1, 2, 0})));
    // The owner's third clip (2026-12-23): at 7, 7 and 1 levels the lowest is picked 64.1% of the time (73 of 112 seen).
    CHECK(bolt({"Mantra of the Saints", "+7 Fire Skill Level", "+1 Cold Skill Level", "+7 Lightning Skill Level"}) ==
          Approx(plain * (0.3588 * std::pow(1.36, 7) + 0.6412 * 1.36)).epsilon(0.002));
    {   // The levels and picks are shown (a tester's request, 2026-12-23), at the Sheet's end too, with what gives them.
        const auto shown = run("Test Bolt", {"Mantra of the Saints", "+7 Fire Skill Level", "+1 Cold Skill Level", "+11 Lightning Skill Level"});
        REQUIRE(shown.gearStats.size() == 3);
        CHECK(shown.gearStats[0].name == "Fire Skill Levels");
        CHECK(shown.gearStats[0].value.starts_with("7 / 9, picked "));
        CHECK(shown.gearStats[1].value.starts_with("1 / 9, picked "));
        CHECK(shown.gearStats[2].value.starts_with("11 / 9, picked "));
        REQUIRE(shown.gearStats[0].sources.size() == 1);
        CHECK(shown.gearStats[0].sources[0].value == "+7");
        CHECK(std::ranges::count(shown.sheet, std::string(kSaintsGroup), &SheetStat::group) == 3);
        CHECK(run("Test Bolt", {}).gearStats.empty());
    }
    // They no longer raise the skill's level: Test Bolt's own +2 Cold is the one element seldom picked.
    CHECK(bolt({"+2 Cold Skill Level"}) > plain);
    CHECK(bolt({oracle, "+2 Cold Skill Level"}) == Approx(plain * picked(1.39, {2, 0, 0})));
    // Up to 9 levels each.
    CHECK(bolt({oracle, "+12 Fire Skill Level", "+12 Cold Skill Level", "+12 Lightning Skill Level"}) == Approx(plain * std::pow(1.39, 9)));
    // Forced conversion: only the element picked gets its bonuses, whatever the skill's type; conversions are ignored.
    CHECK(bolt({oracle, "+50% Fire Damage"}) == Approx(plain * (1.5 / 3.0 + 2.0 / 3.0)));
    CHECK(bolt({oracle, "+50% Cold Damage"}) == Approx(plain * (1.5 / 3.0 + 2.0 / 3.0)));
    CHECK(bolt({oracle, "Converts 100% of Cold Damage to Fire Damage"}) == Approx(plain));
    // Levels from resistance: 60% is 3 steps of 20% and 50% is 2, in whole levels. 3, 1 and 0 levels, then 2, 1
    // and 0.
    const char* perResistance = "+1 to corresponding Elemental Skill Level for every 20% Effective Elemental Resistance you have";
    CHECK(bolt({oracle, perResistance, "+60% Fire Resistance", "+1 Cold Skill Level"}) ==
          Approx(plain * picked(1.39, {3, 1, 0})));
    CHECK(bolt({oracle, perResistance, "+50% Fire Resistance", "+1 Cold Skill Level"}) ==
          Approx(plain * picked(1.39, {2, 1, 0})));
    // Attacks are not converted.
    CHECK(run("Test Strike", {oracle}).hitDps == Approx(run("Test Strike", {}).hitDps));
    // Typed in the Config tab's Extra modifiers box, a named effect stands for its lines as on gear (owner, 2026-12-05).
    nlohmann::json typed = attackBuild(false, false);
    typed["skills"]["main"] = "Test Bolt";
    typed["skills"]["active"][0]["name"] = "Test Bolt";
    typed["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+1 Fire Skill Level", "+2 Cold Skill Level"}}});
    typed["extra_lines"] = {oracle};
    const BuildState typedState = loadBuild(data, typed);
    CHECK(calculateMainSkillDps(typedState).hitDps == Approx(bolt({oracle, "+1 Fire Skill Level", "+2 Cold Skill Level"})));
    CHECK(std::ranges::all_of(typedState.lines, [](const LineReport& l) { return l.source != "Extra modifiers" || l.ok; }));
    // A line starting with "#" or "/" is a comment (owner, 2026-12-05): skipped, not reported unsupported.
    typed["extra_lines"] = {"#Oracle of the Saints", "  // Mantra of the Saints", "/+20% additional spell damage"};
    const BuildState commented = loadBuild(data, typed);
    CHECK(std::ranges::none_of(commented.lines, [](const LineReport& l) { return l.source == "Extra modifiers"; }));
    CHECK(calculateMainSkillDps(commented).hitDps == Approx(bolt({"+1 Fire Skill Level", "+2 Cold Skill Level"})));
    CHECK(commentLine("#x"));
    CHECK_FALSE(commentLine("+20% additional spell damage"));

    // Almighty: the chest's Energy at its max, 122.
    nlohmann::json chest = attackBuild(false, false);
    chest["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"energy", 50}, {"lines", nlohmann::json::array()}});
    const double rolled = loadBuild(data, chest).config.var("energy").value_or(0.0);
    chest["items"].back()["lines"].push_back("Almighty");
    CHECK(loadBuild(data, chest).config.var("energy").value_or(0.0) == Approx(rolled + 72.0));
    CHECK(parseModLine("Almighty").inert);

    // Supreme Throne: 10 stacks of +1% additional Channeled Skill Damage, at max on the dummy.
    const char* throne = "Gains 2 stacks of Throne every 0.5 s when channeling, up to 10 stacks";
    CHECK(run("Test Channel", {throne}).hitDps == Approx(run("Test Channel", {}).hitDps * 1.1));
    CHECK(run("Test Channel", {"Gains 1 Throne at max channeled stacks, up to 10 stacks"}).hitDps == Approx(run("Test Channel", {}).hitDps * 1.1));
    CHECK(run("Test Bolt", {throne}).hitDps == Approx(plain));
    // Frozen Will: a gear trigger, so Shattering's own damage is not counted.
    CHECK(parseModLine("Hitting a Frostbitten enemy triggers Shattering. Interval: 1 s").inert);

    // Hatred of the Last Dragon is not read as a line of its own: keystones.json holds its hover line.
    CHECK_FALSE(parseModLine("Hatred of the Last Dragon").ok);

    // Silent Monologue: from 100000 Evasion each hit deals its highest or lowest value. Half each averages the same as a
    // roll, Lucky keeps the better of two (3/4) and Reap What You Sow's Unlucky Damage the worse (1/4).
    const char* gray = "No Gray Between";
    const char* reap = "Reap What You Sow";
    const char* evasion = "+200000 gear Evasion";
    const char* lucky = "Lucky Damage";
    const char* range = "+100% additional Max Damage";   // the test weapon has no range of its own
    auto strike = [&](std::initializer_list<const char*> lines) { return run("Test Strike", lines).hitDps; };
    const double even = strike({range, evasion});
    const double luckyHit = strike({range, evasion, lucky});
    REQUIRE(luckyHit > even);   // two thirds of the range against a half
    const double spread = (luckyHit - even) * 6.0;
    CHECK(strike({range, evasion, gray}) == Approx(even));
    CHECK(strike({range, evasion, gray, lucky}) == Approx(even + spread / 4.0));
    CHECK(strike({range, evasion, gray, reap}) == Approx(even - spread / 4.0));
    CHECK(strike({range, "+1000 gear Evasion", gray, reap}) == Approx(strike({range, "+1000 gear Evasion"})));   // no Extremity
    CHECK(parseModLine("While having Extremity, gains Lucky Evading and -10% Evade Upper Limit when dealing Max Damage. Lasts 8s").mods.at(0).stat == "EvasionLucky");
    // Power of Conviction reads your Evasion: +1% per 600, up to +200%.
    const SkillDpsResult some = run("Test Strike", {"+60000 gear Evasion", "Power of Conviction"});
    const double steps = std::floor(some.defences.evasion / 600.0);
    const std::string line = std::format("+{:g}% additional Max Damage", steps);
    CHECK(some.hitDps == Approx(run("Test Strike", {"+60000 gear Evasion", line.c_str()}).hitDps));
    CHECK(strike({range, evasion, "Power of Conviction"}) == Approx(strike({range, evasion, "+200% additional Max Damage"})));
}

TEST_CASE("Legendary rulings of 2026-11-05: cast shares") {
    auto run = [](const char* skill, std::initializer_list<const char*> lines, nlohmann::json vars = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        // Fast enough that a 0.5 s interval misses some casts.
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+100% Attack and Cast Speed"}}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        for (auto& [key, value] : vars.items()) build["config"]["vars"][key] = value;
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    auto every = [](double casts, double interval) { return casts * interval > 1.0 ? 1.0 / (casts * interval) : 1.0; };

    // Shamed: one cast in each 0.5 s. A Multistrike's attacks each count as a cast.
    const char* momentum = "[Momentum] +30% additional Attack Damage for the next Main Skill every 0.5 s. Refreshes the interval on defeat.";
    const SkillDpsResult strike = run("Test Strike", {});
    REQUIRE(strike.castsPerSecond > 2.0);
    CHECK(run("Test Strike", {momentum}).hitDps == Approx(strike.hitDps * (1.0 + 0.3 * every(strike.castsPerSecond, 0.5))));
    const char* multistrike = "+100% Multistrike Chance";
    const SkillDpsResult chain = run("Test Strike", {multistrike});
    REQUIRE(chain.castsPerSecond > strike.castsPerSecond);
    CHECK(run("Test Strike", {multistrike, momentum}).hitDps == Approx(chain.hitDps * (1.0 + 0.3 * every(chain.castsPerSecond, 0.5))));
    CHECK(run("Test Bolt", {momentum}).hitDps == Approx(run("Test Bolt", {}).hitDps));   // Attack Damage only

    // Golden Touch: the Elixir still needs its charges, so nothing changes.
    CHECK(parseModLine("Triggers the Elixir Skill in the second slot when casting a Main Skill. Interval: 1.5 s").inert);

    // Ruinous Star: one cast in each 0.5 s is converted to Erosion, the others deal their usual damage.
    const char* obliterate = "Every 0.5 s, your next non-Channeled Main Skill is enhanced by Obliterate";
    const char* toErosion = "Converts 100% of Physical Damage to Erosion Damage";
    const double share = every(strike.castsPerSecond, 0.5);
    const double converted = run("Test Strike", {toErosion}).hitDps;
    REQUIRE(converted != Approx(strike.hitDps));
    CHECK(run("Test Strike", {obliterate}).hitDps == Approx((1.0 - share) * strike.hitDps + share * converted));
    CHECK(run("Test Strike", {"Every 0.1 s, your next non-Channeled Main Skill is enhanced by Obliterate"}).hitDps == Approx(converted));
    CHECK(run("Test Channel", {obliterate}).hitDps == Approx(run("Test Channel", {}).hitDps));   // not Channeled
    CHECK(run("Test Terra", {obliterate}).hitDps == Approx(run("Test Terra", {}).hitDps));       // not Terra

    // Only enhanced casts inflict Deterioration, and each stack ticks: 3 ticks in 1 s, 5 with Duration, the increments adding;
    // it keeps ticking until it expires, the increment growing 5 times and then holding (owner, 2026-12-05): 4 s is 12
    // ticks, x1, 1.3, 1.6, 1.9, 2.2, then 2.5 seven times.
    const char* chance = "+50% Deterioration Chance";
    const char* needs = "Skills not enhanced by Obliterate cannot inflict Deterioration";
    const char* ticks = "Deterioration no longer deals True Damage when it expires. Instead, it deals True Damage once every 0.33s while "
                        "it lasts. The damage gains a 30% additional damage increment each time, up to 5 time(s)";
    const SkillDpsResult rot = run("Test Rot", {});
    const double rotShare = every(rot.castsPerSecond, 0.5);
    CHECK(run("Test Rot", {chance, needs}).deteriorationDps == 0.0);
    CHECK(run("Test Rot", {chance, needs, obliterate}).deteriorationDps == Approx(rot.hitDps * rotShare * 0.5 * 0.6));
    CHECK(run("Test Rot", {chance, ticks}).deteriorationDps == Approx(rot.hitDps * 0.5 * 0.6 * 3.9));
    CHECK(run("Test Rot", {chance, ticks, "+70% Deterioration Duration"}).deteriorationDps == Approx(rot.hitDps * 0.5 * 0.6 * 8.0));
    CHECK(run("Test Rot", {chance, ticks, "+300% Deterioration Duration"}).deteriorationDps == Approx(rot.hitDps * 0.5 * 0.6 * (8.0 + 7 * 2.5)));
    // "Additional" Duration lines add into one multiplier (owner's Rosa2 clips, 2026-12-05): +60% and +60% are 2.2 s,
    // 6 ticks (multiplied, 2.56 s would be 7).
    CHECK(run("Test Rot", {chance, ticks, "+60% additional Deterioration Duration", "+60% additional Deterioration Duration"})
              .deteriorationDps == Approx(rot.hitDps * 0.5 * 0.6 * (8.0 + 2.5)));
    // A Spell converted to Erosion by Obliterate inflicts it too.
    CHECK(run("Test Bolt", {chance, needs, obliterate}).deteriorationDps > 0.0);

    // Heart of the Storm: up 8 s of each 10 s; +125% at 10 m, growing evenly, 4 m unless set.
    const char* windfield = "Automatically generates a windfield centered on yourself for 8 s. Cooldown: 10 s";
    const char* storm = "You gain Storm while inside the windfield";
    const SkillDpsResult arrow = run("Test Arrow", {});
    REQUIRE(arrow.hitDps > 0.0);
    CHECK(run("Test Arrow", {windfield}).hitDps == Approx(arrow.hitDps));
    CHECK(run("Test Arrow", {windfield, storm}).hitDps == Approx(arrow.hitDps * (1.0 + 0.8 * 0.5)));
    CHECK(run("Test Arrow", {windfield, storm}, {{"metres from the dummy", 10}}).hitDps == Approx(arrow.hitDps * (1.0 + 0.8 * 1.25)));
    CHECK(run("Test Arrow", {windfield, storm}, {{"metres from the dummy", 20}}).hitDps == Approx(arrow.hitDps * (1.0 + 0.8 * 1.25)));
    // Distant is 6 m away: the distance says it, no switch (owner, 2026-12-26). Growing lines go evenly up to it.
    const char* far = "+50% additional Projectile Damage against Distant enemies";
    const char* grows = "Projectile Damage increases with the distance traveled, dealing up to +30% additional damage to Distant enemies";
    const auto at = [&](const char* line, double metres) { return run("Test Arrow", {line}, {{"metres from the dummy", metres}}).hitDps / arrow.hitDps; };
    CHECK(run("Test Arrow", {far}).hitDps == Approx(arrow.hitDps));
    CHECK(at(far, 5.9) == Approx(1.0));
    CHECK(at(far, 6.0) == Approx(1.5));
    CHECK(run("Test Arrow", {grows}).hitDps == Approx(arrow.hitDps * 1.2));   // 4 m unless set
    CHECK(at(grows, 0.0) == Approx(1.0));
    CHECK(at(grows, 3.0) == Approx(1.15));
    CHECK(at(grows, 6.0) == Approx(1.3));
    CHECK(at(grows, 12.0) == Approx(1.3));
    const char* rating = "Projectile Damage increases with the distance traveled, increasing the Critical Strike Rating by up to +100% against distant enemies";
    CHECK(parseModLine(rating).mods.at(0).stat == "CritRating");
    // Lines that shrink with the distance: whole within 1 m, evenly down to none at 4 m (owner, 2026-12-26). With no distance
    // set such a build stands at 1 m, unless a line of its own grows with the distance.
    const char* shrinks = "Projectiles deal up to +30% additional damage to enemies in Proximity, and this damage reduces with the distance traveled by the Projectiles";
    CHECK(run("Test Arrow", {shrinks}).hitDps == Approx(arrow.hitDps * 1.3));
    CHECK(at(shrinks, 0.5) == Approx(1.3));
    CHECK(at(shrinks, 1.0) == Approx(1.3));
    CHECK(at(shrinks, 2.5) == Approx(1.15));
    CHECK(at(shrinks, 4.0) == Approx(1.0));
    CHECK(at(shrinks, 8.0) == Approx(1.0));
    CHECK(run("Test Arrow", {shrinks, grows}).hitDps == Approx(arrow.hitDps * 1.2));
    // Older builds: the switch with no distance is 6 m, and a distance beside it wins.
    const auto saved = [&](const char* line, std::optional<double> metres) {
        BuildState b;
        b.config.flags["distant"] = true;
        if (metres) b.config.vars["metres from the dummy"] = *metres;
        ModDB db;
        setReach(b.config, db);
        for (Mod m : parseModLine(line).mods) db.add(std::move(m));
        EvalContext ctx;
        ctx.skillTags = bit(SkillTag::Projectile);
        ctx.config = &b.config;
        return db.more({"Damage"}, ctx);
    };
    CHECK(saved(far, {}) == Approx(1.5));
    CHECK(saved(grows, {}) == Approx(1.3));
    CHECK(saved(far, 3.0) == Approx(1.0));
    CHECK(saved(grows, 3.0) == Approx(1.15));
    // Cooldown Recovery Speed and Duration change the share of the time.
    CHECK(run("Test Arrow", {windfield, storm, "+25% Cooldown Recovery Speed"}).hitDps == Approx(arrow.hitDps * 1.5));
    CHECK(run("Test Arrow", {windfield, storm, "+25% Skill Effect Duration"}).hitDps == Approx(arrow.hitDps * 1.5));
    // Storm Effect: the skill's uses of the last 4 s, up to 10.
    const char* effect = "For each Attack Horizontal Projectile Skill used recently, +10% Storm Effect. Stacks up to 10 time(s)";
    const double uses = std::min(10.0, arrow.castsPerSecond * 4.0);
    CHECK(run("Test Arrow", {windfield, storm, effect}).hitDps == Approx(arrow.hitDps * (1.0 + 0.8 * 0.5 * (1.0 + 0.1 * uses))));
    {
        // A trigger's casts are not uses (owner, 2026-12-26), so a skill on Rhythm has no stacks.
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Ghost Blade Einherjar";
        build["skills"]["active"] = nlohmann::json::array({{{"name", "Ghost Blade Einherjar"}, {"supports", nlohmann::json::array()}}});
        auto rhythm = [&](std::vector<std::string> lines, bool triggered) {
            nlohmann::json b = build;
            b["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", std::move(lines)}});
            if (triggered) b["skills"]["active"][0]["supports"].push_back({{"name", "Activation Medium: Rhythm"}, {"bonus", "cooldown"}, {"line_tiers", {"1", "2", "1"}}, {"values", {0.5, 15.0}}});
            return calculateMainSkillDps(loadBuild(gameData(), b)).hitDps;
        };
        const char* three = "Max Sentry Quantity +3";
        CHECK(rhythm({three, windfield, storm}, true) > 0.0);
        CHECK(rhythm({three, windfield, storm, effect}, true) == Approx(rhythm({three, windfield, storm}, true)));
        CHECK(rhythm({three, windfield, storm, effect}, false) > rhythm({three, windfield, storm}, false));
        // Corrosive Throw used by Activation Medium: Motionless keeps them at 10 (owner, 2026-12-26).
        build["skills"]["active"].push_back({{"name", "Corrosive Throw"}, {"full_dps", true}, {"hand_cast", false},
                                             {"supports", {{{"name", "Activation Medium: Motionless"}}}}});
        const double none = rhythm({three}, true);
        CHECK(rhythm({three, windfield, storm, effect}, true) == Approx(none * (1.0 + 0.8 * 0.5 * 2.0)));
    }
    CHECK(run("Test Strike", {windfield, storm}).hitDps == Approx(strike.hitDps));   // Attack Horizontal Projectiles only
}

TEST_CASE("Legendary rulings of 2026-11-05: Arena and Laceration") {
    auto run = [](std::initializer_list<const char*> lines, bool mobility = false, nlohmann::json vars = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        if (mobility) build["skills"]["active"].push_back({{"name", "Test Leap"}, {"level", 20}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        for (auto& [key, value] : vars.items()) build["config"]["vars"][key] = value;
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    // Legendary Soldier Spectacles: inside the Arena all the time with a Mobility Skill: 1 Notoriety and 4 stacks of Renown,
    // which ignores the enemy's Armor. No doubling: the dummy is not Low-Life.
    const char* arena = "Creates an Arena after using a Mobility Skill. Interval: 2 s";
    const char* renown = "Gains 1 stack of Renown every 1 s while inside the Arena. Renown lasts for 10 s";
    const char* armor = "Ignores enemy Armor when you have at least 4 stack(s) of Renown";
    const double plain = run({}, true).hitDps;
    REQUIRE(plain > 0.0);
    const SkillDpsResult same = run({"+2000 Critical Strike Rating", "+100% Critical Strike Damage", "+20% Attack and Cast Speed",
                                     "+80 Attack Critical Strike Rating", "+96% Critical Strike Damage", "+28% additional damage",
                                     "Ignores Armor when an Elite is Nearby"}, true);
    REQUIRE(same.hitDps > plain);
    CHECK(run({arena, renown, armor}, true).hitDps == Approx(same.hitDps));
    CHECK(run({arena, renown, armor}).hitDps == Approx(run({}).hitDps));   // no Mobility Skill, no Arena
    // Under 4 stacks the Armor counts.
    const SkillDpsResult three = run({"+2000 Critical Strike Rating", "+100% Critical Strike Damage", "+20% Attack and Cast Speed",
                                      "+60 Attack Critical Strike Rating", "+72% Critical Strike Damage", "+21% additional damage"}, true);
    CHECK(run({arena, renown, armor}, true, {{"renown stacks", 3}}).hitDps == Approx(three.hitDps));
    // The corroded line's Armor Penetration at 4 stacks, not under.
    const char* corroded = "+50% Armor DMG Mitigation Penetration when you have at least 4 stack(s) of Renown";
    const char* penetration = "+50% Armor DMG Mitigation Penetration";
    CHECK(run({arena, renown, corroded}, true).hitDps == Approx(run({arena, renown, penetration}, true).hitDps));
    CHECK(run({arena, renown, corroded}, true).hitDps > run({arena, renown}, true).hitDps * 1.2);
    CHECK(run({arena, renown, corroded}, true, {{"renown stacks", 3}}).hitDps == Approx(run({arena, renown}, true, {{"renown stacks", 3}}).hitDps));
    // Aura Statuses: Aura Effect raises them.
    CHECK(run({arena, "+50% Aura Effect"}, true).castsPerSecond == Approx(run({"+30% Attack and Cast Speed"}, true).castsPerSecond));
    CHECK(parseModLine("Enemies with Notoriety have Giantism").inert);

    // Ralph's Dreadcrest: 30 stacks of +8% additional Physical Damage add up, and the Effect counts Trauma's stacks.
    const char* inflict = "Adds 10 - 30 Base Trauma Damage";
    const char* chance = "+100% Trauma chance";
    const char* laceration = "Gains 1 stack of Laceration when inflicting Trauma";
    const char* effect = "+34% Laceration Effect for each stack of Trauma";
    const double hit = run({inflict, chance}).hitDps;
    CHECK(run({laceration}).hitDps == Approx(run({}).hitDps));   // no Trauma, no Laceration
    CHECK(run({inflict, chance, laceration}).hitDps == Approx(hit * 3.4));
    CHECK(run({inflict, chance, laceration}, false, {{"laceration stacks", 10}}).hitDps == Approx(hit * 1.8));
    CHECK(run({inflict, chance, laceration, effect}).hitDps == Approx(hit * (1.0 + 2.4 * 1.34)));
    // Its damage a second is damage taken recently (owner, 2026-12-26).
    const char* taken = "+36% damage if you have taken damage recently";
    CHECK(run({inflict, chance, taken}).hitDps == Approx(hit));
    CHECK(run({inflict, chance, laceration, taken}).hitDps == Approx(run({inflict, chance, laceration, "+36% damage"}).hitDps));
    CHECK(run({inflict, chance, laceration, taken}, false, {{"laceration stacks", 0}}).hitDps == Approx(hit));
    CHECK(run({inflict, chance, laceration, effect, "+1 Trauma limit"}).hitDps == Approx(hit * (1.0 + 2.4 * 1.68)));
}

TEST_CASE("Legendary rulings of 2026-11-05: Gash and Finisher Combo Points") {
    // Crimson Gash: 21 charges, 8 stacks at most. They slow the next charges for 3 s (-320%: 4.2 times as long, 2.1 s each), then 0.5 s
    // each: the cast waits for all 21 (owner, 2026-12-23), the 6 s Terra being up that share of the time, Gash half the Terra.
    const char* charges = "Max Terra Charge Stacks +20";
    const double gap = 3.0 + (21.0 - 3.0 / 2.1) * 0.5;
    const double perCharge = skillWith("Test Terra", {}, {{"terra charges consumed", 0}}).dps;
    CHECK(skillWith("Test Terra", {charges, "When consuming Terra Charge, gains 1 stack(s) of Gash for every 1 stack(s) of Terra Charge consumed"}).dps ==
          Approx(perCharge * (1 + 0.26 * 21) * (6.0 / gap) * (1 + 0.5 * (std::pow(1.12, 8) - 1))));
    CHECK(skillWith("Test Terra", {charges, "When consuming Terra Charge, gains 4 stack(s) of Gash for every 3 stack(s) of Terra Charge consumed"}).dps ==
          Approx(perCharge * (1 + 0.26 * 21) * (6.0 / gap) * (1 + 0.5 * (std::pow(1.12, 8) - 1))));

    // Stacks add and keep their own timers. 3 charges every 1 s: the stacks of the last 3 s, 8 at most, so 8 all the time. Every 2 s:
    // 6 for the first second, then 3 once the older ones run out. At 8 a new stack replaces the oldest.
    const char* gashLine = "When consuming Terra Charge, gains 1 stack(s) of Gash for every 1 stack(s) of Terra Charge consumed";
    auto every = [&](double seconds) {
        return skillWith("Test Terra", {"Max Terra Charge Stacks +2", "+1000% Terra Charge Recovery Speed", gashLine},
                         {{"terra recast interval", seconds}}).dps;
    };
    CHECK(every(1.0) == Approx(perCharge * (1 + 0.26 * 3) * std::pow(1.12, 8)));
    CHECK(every(2.0) == Approx(perCharge * (1 + 0.26 * 3) * (std::pow(1.12, 6) + std::pow(1.12, 3)) / 2.0));

    // Config "cast terra at full charges": at +300% and 8 stacks (-20%, so 0.6 s a charge) 21 charges fill in 5 s, not the Terra's 6 s,
    // so Gash is up 3 s of each 5 s. The switch is off by default and listed for Terra skills.
    auto terra = [](bool atFull) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Terra";
        build["skills"]["active"][0]["name"] = "Test Terra";
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {"Max Terra Charge Stacks +20", "+300% Terra Charge Recovery Speed",
                                             "When consuming Terra Charge, gains 1 stack(s) of Gash for every 1 stack(s) of Terra Charge consumed"}}});
        if (atFull) build["config"]["flags"].push_back("cast terra at full charges");
        return loadBuild(attackData(), build);
    };
    CHECK(terra(false).config.flags.contains("cast terra at full charges"));
    CHECK_FALSE(terra(false).config.flag("cast terra at full charges"));
    const double gashUp = std::pow(1.12, 8) - 1;
    CHECK(calculateMainSkillDps(terra(false)).dps == Approx(perCharge * (1 + 0.26 * 21) * (1 + 0.5 * gashUp)));
    CHECK(calculateMainSkillDps(terra(true)).dps == Approx(perCharge * (1 + 0.26 * 21) * (1 + 0.6 * gashUp)));

    // Heart of Animitta: a Finisher's crit puts a point into the next Finisher, averaged by the share of Finishers that have it.
    // Test Combo's Finisher has 3 hits and x1.6 Amplification with 2 points, 4 and x1.9 with 3.
    auto finisher = [](std::initializer_list<const char*> lines) {
        const SkillDpsResult r = skillWith("Test Combo", lines);
        for (const auto& c : r.components)
            if (c.name == "combo finisher") return std::pair{c.dps, r.critChance};
        return std::pair{0.0, 0.0};
    };
    const char* point = "Gains 1 Combo Point(s) on Critical Strike from Combo Finishers. Each skill cast can only trigger this effect once. "
                        "During Spell Burst, this effect only takes effect on the first skill cast when Spell Burst is activated";
    const auto [plain, crit] = finisher({});
    REQUIRE(plain > 0.0);
    REQUIRE(crit > 0.0);
    REQUIRE(crit < 1.0);
    const double chance = 1.0 - std::pow(1.0 - crit, 3.0);
    CHECK(finisher({point}).first == Approx(plain * ((1.0 - chance) + chance * (4.0 * 1.9) / (3.0 * 1.6))));
    // With a second Finisher charge the point lands at once (owner's counter clip, 2026-11-20): the 1st charge has the
    // carried point (chance c), the 2nd that and the 1st charge's (0, 1 or 2 points: 5 hits and x2.2 with 4).
    const char* charge = "+1 Combo Finisher charge(s)";
    const double c = chance, two = 3.0 * 1.6, three = 4.0 * 1.9, four = 5.0 * 2.2;
    const double first = (1.0 - c) * two + c * three;
    const double second = (1.0 - c) * (1.0 - c) * two + 2.0 * c * (1.0 - c) * three + c * c * four;
    CHECK(finisher({point, charge}).first == Approx(finisher({charge}).first * (first + second) / 2.0 / two));
}

TEST_CASE("Legendary rulings of 2026-11-05: Ash and the constellations") {
    GameData data = attackData();
    data.skills["Test Flame"] = data.skills["Test Bolt"];
    data.skills["Test Flame"]["name"] = "Test Flame";
    data.skills["Test Flame"]["tags"] = {"Spell", "Fire"};
    data.skills["Test Dew"] = {{"name", "Test Dew"}, {"tags", {"Persistent", "Elixir"}}, {"stats", nlohmann::json::object()},
                               {"levels", nlohmann::json::array({nlohmann::json{{"level", 1}, {"text", {"Casts this skill and gains an Elixir Effect:", "+50% Damage", "Lasts for 3s"}}}})}};
    auto build = [&](const char* skill, std::initializer_list<const char*> lines, int corroded = 0) {
        nlohmann::json b = attackBuild(false, false);
        b["skills"]["main"] = skill;
        b["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        b["items"].push_back(ring);
        nlohmann::json purple = nlohmann::json::array();
        for (int i = 0; i < corroded; ++i) purple.push_back({{"corroded", true}, {"values", nlohmann::json::array()}});
        purple.push_back({{"corroded", false}, {"values", nlohmann::json::array()}});
        b["items"].push_back({{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", nlohmann::json::array()},
                              {"craft", {{"kind", "legendary"}, {"legendary", {{"lines", purple}}}}}});
        return loadBuild(data, b);
    };
    auto dps = [&](const char* skill, std::initializer_list<const char*> lines, int corroded = 0) {
        return calculateMainSkillDps(build(skill, lines, corroded));
    };

    // Hot Night's Embrace: every 5 casts, Ash for 1 s, so with c casts a second it starts every max(5 / c, 1 + 1 / c) s.
    const char* ash = "Every 5 time(s) a Fire Skill is cast, gains Ash for 1 s";
    const SkillDpsResult flame = dps("Test Flame", {});
    REQUIRE(flame.hitDps > 0.0);
    const SkillDpsResult burning = dps("Test Flame", {"Cannot inflict Critical Strike", "+30% additional Fire Damage"});
    REQUIRE(burning.critChance == 0.0);
    const double share = 1.0 / std::max(5.0 / flame.castsPerSecond, 1.0 + 1.0 / flame.castsPerSecond);
    CHECK(dps("Test Flame", {ash}).hitDps == Approx((1.0 - share) * flame.hitDps + share * burning.hitDps));
    // At 20 casts a second it comes back on the first cast after it drops: 1 s of each 1.05 s.
    const char* fast = "+1900% Cast Speed";
    const SkillDpsResult quick = dps("Test Flame", {fast});
    const SkillDpsResult quickAsh = dps("Test Flame", {fast, "Cannot inflict Critical Strike", "+30% additional Fire Damage"});
    const double quickShare = 1.0 / (1.0 + 1.0 / quick.castsPerSecond);
    CHECK(dps("Test Flame", {fast, ash}).hitDps == Approx((1.0 - quickShare) * quick.hitDps + quickShare * quickAsh.hitDps));
    CHECK(dps("Test Bolt", {ash}).hitDps == Approx(dps("Test Bolt", {}).hitDps));   // not a Fire Skill

    // Realm Beyond Reach: a stack for each purple line. Hercules: -2 Empower Skill Level a stack.
    const char* hercules = "Gains 1 stack of Hercules for each Corrosion affix on equipped Legendary Gear. Gains Hercules Flash when having at least 8 stack(s) of Hercules";
    const char* aquarius = "Gains 1 stack of Aquarius for each Corrosion affix on equipped Legendary Gear. Gains Aquarius Flash when having at least 8 stack(s) of Aquarius";
    const BuildState three = build("Test Strike", {hercules}, 3);
    CHECK(three.config.var("corrosion affixes").value_or(0.0) == 3.0);
    CHECK(three.mods.sum(ModType::Base, {"SkillLevel"}, EvalContext{bit(SkillTag::Empower), 0, &three.config}) == -6.0);
    const BuildState twelve = build("Test Strike", {hercules}, 12);   // up to 10 stacks
    CHECK(twelve.mods.sum(ModType::Base, {"SkillLevel"}, EvalContext{bit(SkillTag::Empower), 0, &twelve.config}) == -20.0);
    // Aquarius Flash at 8 stacks: a Dew lasting 3 s x 1.8 in each 6 s, its Effect at -56%, so +50% x 0.9 x 0.44.
    const double strike = dps("Test Strike", {}).hitDps;
    CHECK(dps("Test Strike", {aquarius}, 7).hitDps == Approx(strike));
    CHECK(dps("Test Strike", {aquarius}, 8).hitDps == Approx(strike * (1.0 + 0.5 * 0.9 * 0.44)));
    // Hercules Flash triggers Empower Skills: Test Aim's buff for Projectile skills.
    const double arrows = dps("Test Arrows", {}).averageHit;
    CHECK(dps("Test Arrows", {hercules}, 7).averageHit == Approx(arrows));
    CHECK(dps("Test Arrows", {hercules}, 8).averageHit > arrows);
}

TEST_CASE("Hercules Flash triggers only Empower Skills a player can have (owner, 2026-12-31)") {
    // The Spirit Magi's own (Blazing Spin, Frost Release), Youga's and the followers' stay out.
    const nlohmann::json build = {
        {"skills", {{"main", "Fire Burst"}, {"active", {{{"name", "Fire Burst"}}}}}},
        {"config", {{"vars", {{"corrosion affixes", 8}}}}},
        {"extra_lines", {"Gains 1 stack of Hercules for each Corrosion affix on equipped Legendary Gear. Gains Hercules Flash when having at least 8 stack(s) of Hercules"}}};
    const BuildState state = loadBuild(gameData(), build);
    std::set<std::string> triggered;
    for (const Mod& m : state.mods.mods())
        if (m.stat == "TriggeredSkill" && m.source == "Flash") triggered.insert(m.group);
    CHECK(triggered.contains("Aim"));
    CHECK(triggered.contains("Mana Boil"));
    for (const char* name : {"Blazing Spin", "Frost Release", "Gold Rush", "Thundercloud Surge", "Withering Payback", "Stasis Vault", "Selves of All Realms"})
        CHECK_FALSE(triggered.contains(name));
    CHECK(std::ranges::none_of(triggered, [](const std::string& n) { return n.find("Tartarus") != std::string::npos; }));
}

TEST_CASE("Legendary rulings of 2026-11-05: minions") {
    const GameData& data = gameData();
    auto guardBuild = [](std::initializer_list<const char*> lines) {
        nlohmann::json skill = {{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", "Summon Machine Guard"}, {"active", {skill}}}}, {"items", nlohmann::json::array()}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return build;
    };
    auto dps = [&](const nlohmann::json& build) { return calculateMainSkillDps(loadBuild(data, build)).dps; };
    const double guard = dps(guardBuild({}));
    REQUIRE(guard > 0.0);

    // Contained Mind: 1 minion a troop skill (Machine Guard's 4 become 1), +55% (multiplies) for each troop out.
    const char* contained = "The Max Minion Quantity for each Synthetic Troop Skill is 1, but +55% additional Synthetic Troop Minion "
                            "Damage for each Synthetic Troop Minion (multiplies)";
    CHECK(dps(guardBuild({contained})) == Approx(guard / 4 * 1.55));
    nlohmann::json two = guardBuild({contained});
    two["skills"]["active"].push_back({{"name", "Summon Spider Tank"}, {"level", 20}, {"supports", nlohmann::json::array()}});
    CHECK(dps(two) == Approx(guard / 4 * 1.55 * 1.55));

    // A troop skill that is not the main skill: +65% for each empty Support slot, added up; never the main skill.
    const char* empty = "+65% additional damage for a Non-Main Synthetic Troop Skill for each empty Support Skill slot this skill has";
    auto tankPart = [&](std::initializer_list<const char*> lines, bool support) {
        nlohmann::json both = guardBuild(lines);
        nlohmann::json tank = {{"name", "Summon Spider Tank"}, {"level", 20}, {"supports", nlohmann::json::array()}, {"full_dps", true}};
        if (support) tank["supports"].push_back({{"name", "Defense Form"}, {"level", 20}});
        both["skills"]["active"].push_back(tank);
        return calculateFullDps(data, both).dps - dps(both);
    };
    CHECK(dps(guardBuild({empty})) == Approx(guard));
    CHECK(tankPart({empty}, false) == Approx(tankPart({}, false) * (1.0 + 0.65 * 5)));
    CHECK(tankPart({empty}, true) == Approx(tankPart({}, true) * (1.0 + 0.65 * 4)));

    // Iron and Bloom: an additional increment multiplies the minions' Multistrike increment. Chance 100%: two attacks a
    // chain, the second at (1 + increment) and +20% Attack Speed.
    const char* chance = "+100% Minion Multistrike chance";
    const char* increasing = "Minions' Multistrikes deal 50% increasing damage";
    const char* iron = "The damage of Minion Multistrikes increments by an additional 100%";
    const double time = 1.0 + 1.0 / 1.2;
    CHECK(dps(guardBuild({iron})) == Approx(guard));
    CHECK(dps(guardBuild({chance, increasing})) == Approx(guard * 2.5 / time));
    CHECK(dps(guardBuild({chance, increasing, iron})) == Approx(guard * 3.0 / time));
    CHECK(dps(guardBuild({chance, increasing, iron, "+1 to the initial Multistrike Count for Synthetic Troops"})) ==
          Approx(guard * 4.0 / time));
}

TEST_CASE("Legendary rulings of 2026-11-06: your own lines") {
    const double spark = skillWith("Test Spark", {}).hitDps;

    // Rat King's Escape Show: 0 stacks unless Config sets them, up to 5, and they multiply.
    const char* evasions = "For every 1 Evasion(s) in the last 10s, +10% additional damage (multiplies). Stacks up to 5 times";
    CHECK(skillWith("Test Spark", {evasions}).hitDps == Approx(spark));
    CHECK(skillWith("Test Spark", {evasions}, {{"evasions in the last 10 s", 3}}).hitDps == Approx(spark * std::pow(1.1, 3)));
    CHECK(skillWith("Test Spark", {evasions}, {{"evasions in the last 10 s", 9}}).hitDps == Approx(spark * std::pow(1.1, 5)));

    // Grasp of Truth: the enemy gains the resistance only within reach, by Config "metres from the dummy".
    const char* grasp = "+20% Elemental Resistance for enemies within 12m";
    CHECK(skillWith("Test Spark", {grasp}).hitDps < spark);
    CHECK(skillWith("Test Spark", {grasp}, {{"metres from the dummy", 12}}).hitDps < spark);
    CHECK(skillWith("Test Spark", {grasp}, {{"metres from the dummy", 13}}).hitDps == Approx(spark));

    // Combo Lightning: 10% off the enemy's Lightning Resistance, for attackers, whatever the chance.
    const char* combo = "50% for Attacks chance to trigger Combo Lightning";
    const char* lightning = "Converts 100% of Physical Damage to Lightning Damage";
    CHECK(skillWith("Test Strike", {lightning, combo}).hitDps > skillWith("Test Strike", {lightning}).hitDps);
    CHECK(skillWith("Test Strike", {combo}).hitDps == Approx(skillWith("Test Strike", {}).hitDps));
    CHECK(skillWith("Test Spark", {combo}).hitDps == Approx(spark));

    // Cover the Sun: on the enemy, a cut for each stack while it is Cursed.
    const ParseResult sun = parseModLine("Tenacity Blessing applied gains an additional effect: -8% Fire Resistance, -2% Max Fire Resistance", "test");
    REQUIRE(sun.ok);
    REQUIRE_FALSE(sun.inert);
    CHECK(sun.mods.at(0).stat == "Penetration");
    CHECK(sun.mods.at(0).value == Approx(8.0));
    CHECK(sun.mods.at(0).group == kEnemyDebuffGroup);
    CHECK(sun.mods.at(0).per->var == "tenacity blessing on enemy");

    // Steel Stagnation: every other Restoration Speed line stops counting.
    const char* set = "Demolisher Charge's Restoration Speed is set to 150% of the default value";
    CHECK(skillWith("Savage Charge", {set, "-80% Demolisher Charge Restoration Speed"}).hitDps > skillWith("Savage Charge", {"-80% Demolisher Charge Restoration Speed"}).hitDps);
    CHECK(skillWith("Savage Charge", {set, "+300% Demolisher Charge Restoration Speed"}).hitDps == Approx(skillWith("Savage Charge", {set}).hitDps));

    // Solid River: its trigger is tested in test_build_skills.cpp; Evil Heart Armor cuts the Base Ailment Damage lines.
    const ParseResult river = parseModLine("When Burst Charge Recovery Speed is at least 240% of the base value, reaching the Max Spell Burst Charge triggers the Main Skill on the nearest enemy within 25m and attempts to activate the Main Spell Skill's Spell Burst", "test");
    REQUIRE(river.ok);
    REQUIRE_FALSE(river.inert);
    CHECK(river.mods.at(0).stat == "FullBurstTriggersMainAt");
    CHECK(river.mods.at(0).value == Approx(240.0));
    const char* ignite = "Adds 100 - 100 Base Ignite Damage";
    const char* always = "+100% Ignite chance";
    const SkillDpsResult burning = skillWith("Test Spark", {ignite, always});
    const SkillDpsResult cut = skillWith("Test Spark", {ignite, always, "Adds -99% additional Base Ailment Damage"});
    REQUIRE(burning.dps > burning.hitDps);
    CHECK(cut.dps - cut.hitDps == Approx((burning.dps - burning.hitDps) * 0.01));

    // Torturer's Touch: Reaping takes Affliction away, so a low Affliction per second loses DoT and Reaps.
    const char* reap = "Reaps 1.5 s of Damage Over Time from Nearby enemies within 10 m that have full Affliction. The effect has a 1 s Recovery Time against the same target";
    const char* removes = "Reaping removes enemy's Affliction";
    const double slow = skillWith("Test Spark", {ignite, always, reap, removes, "+10 Affliction inflicted per second"}).dps;
    const double fast = skillWith("Test Spark", {ignite, always, reap, removes, "+1000 Affliction inflicted per second"}).dps;
    const double kept = skillWith("Test Spark", {ignite, always, reap, "+10 Affliction inflicted per second"}).dps;
    CHECK(slow < fast);
    CHECK(slow < kept);
    CHECK(skillWith("Test Spark", {ignite, always, reap, "Reaping removes 50% Affliction from enemies", "+10 Affliction inflicted per second"}).dps > slow);
    // Each of those Reaps lands at full Affliction (x2), however low the average the damage over time runs at: 50 a second
    // takes 2 s to refill, 50 on average (x1.5): a 1.5 s Reap of the x2 damage every 2 s.
    const SkillDpsResult waits = skillWith("Test Spark", {ignite, always, reap, removes, "+50 Affliction inflicted per second"});
    const double noAffliction = skillWith("Test Spark", {ignite, always}).ailments.at(0).dps;
    CHECK(waits.ailments.at(0).dps == Approx(noAffliction * 1.5));
    CHECK(waits.reapingDps == Approx(noAffliction * 2.0 * 1.5 / 2.0));
}

TEST_CASE("Legendary rulings of 2026-11-06: gear with a turn, a limit or a cost") {
    // Illusory Chimera: the three buffs share the time; only the ones of the hit's type count.
    const double spark = skillWith("Test Spark", {}).hitDps;
    CHECK(skillWith("Test Spark", {"Gains the following buffs by turns. Each buff lasts for 8 s:", "+50% additional Erosion Damage",
                                   "+50% additional Elemental Damage", "+50% additional Physical Damage"}).hitDps == Approx(spark * (1.0 + 0.5 / 3.0)));

    // One affix: the game's single line, and the Crafter's, read the same.
    CHECK(skillWith("Test Spark", {"Gains the following buffs by turns. Each buff lasts for 8 s: | +50% additional Erosion Damage | "
                                   "+50% additional Elemental Damage | +50% additional Physical Damage"}).hitDps == Approx(spark * (1.0 + 0.5 / 3.0)));
    CHECK(skillWith("Test Spark", {"Gains the following buffs by turns. Each buff lasts for 8 s: +50% additional Erosion Damage "
                                   "+50% additional Elemental Damage +50% additional Physical Damage"}).hitDps == Approx(spark * (1.0 + 0.5 / 3.0)));

    // Illusory Chimera: Lucky for Lightning only, against an Ignited enemy.
    auto luck = [](const char* skill, bool ignited) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Lightning Damage has Luck effect against Ignited enemies"}}});
        if (ignited) build["config"]["flags"].push_back("ignited");
        return calculateMainSkillDps(loadBuild(attackData(), build)).averageHit;
    };
    CHECK(luck("Test Spark", true) == Approx(luck("Test Spark", false) * 200.0 / 150.0));
    const ParseResult wilt = parseModLine("Damage dealt is guaranteed to inflict Wilt while an Elixir Skill is active", "test");
    REQUIRE(wilt.ok);
    CHECK(wilt.mods.at(0).stat == "AilmentChance");

    // Hekate's Vision: two Curses and an extra slot, cut back to the one that hits hardest.
    auto curses = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"] = {{{"name", "Test Bolt"}}, {{"name", "Test Hex"}}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    const double bolt = skillWith("Test Bolt", {}).hitDps;
    const char* timid = "Triggers Lv. 20 Timid Curse upon dealing damage to enemies. Cooldown: 0.2 s";
    CHECK(curses({timid, "You can cast 1 additional Curses"}) == Approx(bolt * 1.39 * 1.20));
    CHECK(curses({timid, "You can cast 1 additional Curses", "You can only cast 1 Curses"}) == Approx(bolt * 1.39));

    // Awakening Skull: from the skill's Life costs, or Config "life consumed recently".
    const char* skull = "+50% Armor DMG Mitigation Penetration for Attack Skills if you have consumed more than 120% of Max Life recently";
    const double strike = skillWith("Test Strike", {}).hitDps;
    CHECK(skillWith("Test Strike", {skull}).hitDps == Approx(strike));
    CHECK(skillWith("Test Strike", {skull}, {{"life consumed recently", 120}}).hitDps == Approx(strike));
    CHECK(skillWith("Test Strike", {skull}, {{"life consumed recently", 121}}).hitDps > strike);
    CHECK(skillWith("Test Strike", {skull, "[Arcane] Converts 100% of Mana Cost to Life Cost", "+100000 Skill Cost"}).hitDps > strike);
    CHECK(skillWith("Test Strike", {skull, "+100000 Skill Cost"}).hitDps == Approx(strike));   // a Mana cost consumes no Life

    // Blade-dancer's Fingers: "for every 3300 Life consumed recently" counts Life points (owner, 2026-12-04: it read the %
    // of Max Life before, so never a stack). A stack each time another 3300 has been consumed, each lasting 4 s (owner's
    // clip, 2026-12-04: 1.39 stacks on average), so the average is the Life of the last 4 s / 3300, fractions too.
    // Config "life points consumed recently" sets it.
    const char* fingers = "Adds 19 - 26 Physical Damage to Attacks for every 3300 Life consumed recently. Stacks up to 170 time(s)";
    REQUIRE(parseModLine(fingers).ok);
    REQUIRE(parseModLine(fingers).mods.at(0).per);
    CHECK(parseModLine(fingers).mods.at(0).per->var == "life points consumed recently");
    CHECK(parseModLine(fingers).mods.at(0).per->exact);
    const double one = skillWith("Test Strike", {fingers}, {{"life points consumed recently", 3300}}).hitDps;
    CHECK(one > strike);
    CHECK(skillWith("Test Strike", {fingers}, {{"life points consumed recently", 1650}}).hitDps - strike == Approx(0.5 * (one - strike)));
    CHECK(skillWith("Test Strike", {fingers}, {{"life points consumed recently", 4620}}).hitDps - strike == Approx(1.4 * (one - strike)));

    // Mana consumed recently (Tyrant's Iron Fist, Compensatory Life): the skill's cost over the last 4 s, or Config; a Life cost is no Mana.
    const char* mana = "+6% Spell Damage for every 100 Mana consumed recently, up to 216%";
    const SkillDpsResult sparks = skillWith("Test Spark", {});
    CHECK(skillWith("Test Spark", {mana}).hitDps == Approx(sparks.hitDps));
    CHECK(skillWith("Test Spark", {mana, "+100 Skill Cost"}).hitDps == Approx(sparks.hitDps * (1.0 + 0.06 * 4.0 * sparks.castsPerSecond)));
    CHECK(skillWith("Test Spark", {mana, "+50 Skill Cost", "+100% Skill Cost"}).hitDps == Approx(sparks.hitDps * (1.0 + 0.06 * 4.0 * sparks.castsPerSecond)));
    CHECK(skillWith("Test Spark", {mana}, {{"mana consumed recently", 500}}).hitDps == Approx(sparks.hitDps * 1.3));
    CHECK(skillWith("Test Spark", {mana}, {{"mana consumed recently", 100000}}).hitDps == Approx(sparks.hitDps * 3.16));
    CHECK(skillWith("Test Spark", {mana, "+100 Skill Cost", "[Arcane] Converts 100% of Mana Cost to Life Cost"}).hitDps == Approx(sparks.hitDps));
    // Archmage's Hands (owner, 2026-12-09): "The skill cost is fixed at N" replaces the cost and its cost lines; "Consumes X% of
    // current Mana" still comes on top.
    REQUIRE(parseModLine("The skill cost is fixed at 21").ok);
    CHECK(parseModLine("The skill cost is fixed at 21").mods.at(0).stat == "SkillCostFixed");
    const double fixed = 1.0 + 0.06 * 21.0 * 4.0 * sparks.castsPerSecond / 100.0;
    CHECK(skillWith("Test Spark", {mana, "The skill cost is fixed at 21"}).hitDps == Approx(sparks.hitDps * fixed));
    CHECK(skillWith("Test Spark", {mana, "The skill cost is fixed at 21", "+1000 Skill Cost", "+100% Skill Cost"}).hitDps ==
          Approx(sparks.hitDps * fixed));
    CHECK(skillWith("Test Spark", {mana, "The skill cost is fixed at 21", "[Arcane] Converts 100% of Mana Cost to Life Cost"}).hitDps ==
          Approx(sparks.hitDps));
    const char* tyrant = "+5% Critical Strike Rating and Critical Strike Damage for every 900 Mana consumed recently";
    CHECK(skillWith("Test Spark", {tyrant}, {{"mana consumed recently", 1800}}).hitDps > skillWith("Test Spark", {tyrant}).hitDps);
    // The card's Mana Cost and a support's multiplier.
    nlohmann::json costly = {{"name", "cost"},
                             {"skills", {{"main", "Aim"}, {"active", {{{"name", "Aim"}, {"level", 20}}}}}},
                             {"items", nlohmann::json::array()}};
    CHECK(loadBuild(gameData(), costly).main.manaCost == Approx(15.0));
    costly["skills"]["active"][0]["level"] = 1;
    CHECK(loadBuild(gameData(), costly).main.manaCost == Approx(15.0));
    costly["skills"]["active"][0]["supports"] = {{{"name", "Empowered Element"}, {"level", 20}}};
    CHECK(loadBuild(gameData(), costly).main.manaCost == Approx(16.5));

    // Wind Chasers: the duration of the skill Aim, and of nothing else.
    const ParseResult chasers = parseModLine("+50% Aiming Skill Duration.", "test");
    REQUIRE(chasers.ok);
    REQUIRE_FALSE(chasers.inert);
    CHECK(chasers.mods.at(0).stat == "SkillEffectDuration");
    CHECK(chasers.mods.at(0).skillScope == "Aim");
    auto aiming = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Aimed Shot";
        build["skills"]["active"] = {{{"name", "Aimed Shot"}, {"level", 20}}, {{"name", "Aim"}, {"level", 20}}};
        for (const char* l : lines) build["items"][0]["lines"].push_back(l);
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    CHECK(aiming({"+50% Aiming Skill Duration."}) > aiming({}));

    // Kragol's Roar: the minimum grows with each different Warcry; none in the build, no change.
    const ParseResult roar = parseModLine("For each different Warcry cast, +6 to the minimum number of enemies affected by Warcry for 8 s", "test");
    REQUIRE(roar.ok);
    CHECK(roar.mods.at(0).stat == "WarcryMinEnemies");
    CHECK(roar.mods.at(0).per->var == "different warcries cast");
    const ParseResult effect = parseModLine("+6% additional Warcry Effect and +15% additional Warcry Cooldown Recovery Speed for each different Warcry cast for 8 s (multiplies)", "test");
    REQUIRE(effect.ok);
    CHECK(effect.mods.at(0).per->var == "different warcries cast");

    // Mad Doctor's Silver-Plated Lung: +30% falling to 0 in 3 s, averaged over a 6 s cooldown, is +7.5%.
    const GameData& data = gameData();
    nlohmann::json doctor = {{"name", "doctor"},
                             {"skills", {{"main", "Frost Shield"}, {"active", {{{"name", "Frost Shield"}, {"level", 20}}}}}},
                             {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"},
                                         {"lines", {"When casting a Defensive Skill, +30% Empower Skill Effect and Elixir Skill Effect. The effect gradually falls off to 0 within 3 s"}}}}}};
    const BuildState lung = loadBuild(data, doctor);
    const EvalContext character{0, 0, &lung.config, "", nullptr};
    CHECK(lung.mods.sum(ModType::Increased, {"EmpowerEffect"}, character) == Approx(7.5));
    CHECK(lung.mods.sum(ModType::Increased, {"ElixirEffect"}, character) == Approx(7.5));
}

TEST_CASE("Legendary rulings of 2026-11-06: minions") {
    const GameData& data = gameData();
    auto troops = [&](std::initializer_list<const char*> lines, const nlohmann::json& vars = nlohmann::json::object()) {
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        nlohmann::json build = {{"name", "troops"},
                                {"skills", {{"main", "Summon Machine Guard"},
                                            {"active", {{{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                {"items", {ring}}};
        if (!vars.empty()) build["config"]["vars"] = vars;
        return calculateMainSkillDps(loadBuild(data, build)).dps;
    };
    const double guard = troops({});
    REQUIRE(guard > 0.0);

    // Decayed Mind: added damage now reaches the troops' hits.
    CHECK(troops({"Adds 100% of Physical Damage as Erosion Damage for Minions"}) > guard);

    // Quantum Convergence: the Life consumed makes the steps; Config sets it; the cap holds. Your own skills get none of it.
    const char* lost = "For every 5% Life lost by a Synthetic Troop Minion in the last second, +10% additional damage. Stacks up to 13 time(s)";
    CHECK(troops({lost}) == Approx(guard));
    CHECK(troops({lost, "Consumes 10% of current Life when Synthetic Troop Minions use skills"}) > guard);
    CHECK(troops({lost}, {{"troop life lost", 25}}) == Approx(guard * 1.5));
    CHECK(troops({lost}, {{"troop life lost", 100}}) == Approx(guard * 2.3));
    CHECK(skillWith("Test Spark", {lost}, {{"troop life lost", 25}}).hitDps == Approx(skillWith("Test Spark", {}).hitDps));

    // Warden's Breastpin: more crit from your totals; a restriction removes the other types.
    CHECK(troops({"100% of Critical Strike Rating and Critical Strike Damage are also applied to Minions"}) > guard);
    int none = 0, same = 0;
    for (const char* only : {"Your Minions can only deal Physical Damage", "Your Minions can only deal Elemental Damage", "Your Minions can only deal Erosion Damage"}) {
        const double d = troops({only});
        none += d == 0.0 ? 1 : 0;
        same += d == Approx(guard) ? 1 : 0;
    }
    CHECK(none == 2);
    CHECK(same == 1);

    // Fiend Crown: a crit's roll is Lucky, so only a range of damage gains.
    const char* lucky = "Minions gain Lucky upon a Critical Strike";
    const char* range = "Adds 100 - 900 Physical Damage for Minions summoned by this skill";
    CHECK(troops({lucky}) == Approx(guard));
    CHECK(troops({lucky, range}) > troops({range}));

    // Vortex Heart and Call of Souls.
    const ParseResult vortex = parseModLine("Minions' Area Skills deal up to 32% additional damage to enemies at the center", "test");
    REQUIRE(vortex.ok);
    REQUIRE_FALSE(vortex.inert);
    CHECK(vortex.mods.at(0).value == Approx(32.0));
    CHECK((vortex.mods.at(0).requiredTags & bit(SkillTag::Minion)) != 0);
    const ParseResult souls = parseModLine("Gains 5 Growth for 25s when Minions land a Critical Strike, up to 50.", "test");
    REQUIRE(souls.ok);
    CHECK(souls.mods.at(0).stat == "MagusGrowth");
    CHECK(souls.mods.at(0).value == Approx(50.0));

    // Banishment: Provision: the Elixir's effect leaves you for the minions; its line waits for an Elixir.
    const nlohmann::json empty = nlohmann::json::array();
    const char* progress = "Elixir Skills gain 3 Charging Progress every second";
    const double bolt = skillWith("Test Bolt", {}).hitDps;
    CHECK(elixirWith({progress}, empty).hitDps > bolt);
    CHECK(elixirWith({progress, "Non-Restorative Elixir effects apply to Minions instead of yourself"}, empty).hitDps == Approx(bolt));
    const ParseResult provision = parseModLine("+15% additional damage for Minions affected by Elixir Effect", "test");
    REQUIRE(provision.ok);
    REQUIRE_FALSE(provision.inert);
    CHECK((provision.mods.at(0).requiredTags & bit(SkillTag::Minion)) != 0);
    CHECK(provision.mods.at(0).conditions.size() == 1);
}

TEST_CASE("Sheet: the attributes a line in use reads show on Overall, not only the skill's main stats (2026-12-06)") {
    // Test Spark has no main stat, so it shows none of its own.
    auto shown = [](std::initializer_list<const char*> lines) {
        const SkillDpsResult r = skillWith("Test Spark", lines);
        std::string out;
        for (const char* a : {"Strength", "Dexterity", "Intelligence"})
            if (const SheetStat* row = sheetRow(r, a); row && row->group == "Overall") out += std::string(a) + " ";
        return out;
    };
    CHECK(shown({}).empty());
    CHECK(shown({"+120 Dexterity", "+8% additional Lightning Damage per 10 Dexterity"}) == "Dexterity ");
    CHECK(shown({"+1% damage per 12 stats"}) == "Strength Dexterity Intelligence ");
    CHECK(shown({"+1% damage per 16 of the lowest stat"}) == "Strength Dexterity Intelligence ");
    // Pantheon's Elegy's Goddess of Knowledge Dirge reads all three, whatever the skill scales from.
    CHECK(shown({"+2% additional damage per 3 points of your lowest attribute among Strength, Dexterity, and Intelligence. "
                 "(Up to 80%. If the lowest attributes are tied, the bonuses from each tied attribute multiply with one another)"}) ==
          "Strength Dexterity Intelligence ");
    // The row is the attribute's total, with the lines behind it.
    const SkillDpsResult withDex = skillWith("Test Spark", {"+120 Dexterity", "+8% additional Lightning Damage per 10 Dexterity"});
    const SheetStat* dex = sheetRow(withDex, "Dexterity");
    REQUIRE(dex);
    CHECK(dex->value == "120");
    CHECK(dex->sources.size() == 1);
}

TEST_CASE("False God's Skin: one random line rolled twice counts twice (owner, 2026-12-09, issue #15)") {
    // Its four random lines can roll the same option more than once; each copy counts. The character is level 100
    // by default: +75 Dexterity a copy, +5% damage each through "per 15 stats".
    const char* reader = "+1% damage per 15 stats";
    const char* perLevel = "+3 Dexterity per 4 level(s)";
    const double none = skillWith("Test Spark", {reader}).hitDps;
    CHECK(skillWith("Test Spark", {reader, perLevel}).hitDps == Approx(none * 1.05));
    CHECK(skillWith("Test Spark", {reader, perLevel, perLevel}).hitDps == Approx(none * 1.10));
    CHECK(skillWith("Test Spark", {reader, perLevel, perLevel, perLevel}).hitDps == Approx(none * 1.15));
    const char* lowest = "+1% damage per 16 of the lowest stat";
    const char* stats = "+160 to All Stats";
    CHECK(skillWith("Test Spark", {stats, lowest, lowest}).hitDps == Approx(skillWith("Test Spark", {stats}).hitDps * 1.20));
}

TEST_CASE("Legendary lines that read a value nothing set (2026-11-07)") {
    const double spark = skillWith("Test Spark", {}).hitDps;

    // False God's Skin and Royal Cycle: the lowest and highest of the three attributes.
    const char* lowest = "+1% damage per 16 of the lowest stat";
    const char* stats = "+160 to All Stats";
    CHECK(skillWith("Test Spark", {stats, lowest}).hitDps == Approx(skillWith("Test Spark", {stats}).hitDps * 1.10));
    // A Vorax Neck graft's "per 12 stats": the three attributes added together, as Void Embankment's (2026-11-11: it read
    // nothing in the DPS, only the defences set it).
    CHECK(skillWith("Test Spark", {"+120 Strength", "+120 Dexterity", "+1% damage per 12 stats"}).hitDps ==
          Approx(skillWith("Test Spark", {"+120 Strength", "+120 Dexterity"}).hitDps * 1.20));
    const char* highest = "+1% additional Elemental Damage for every 30 of the highest stat among Strength, Dexterity, and Intelligence, up to +40%";
    CHECK(skillWith("Test Spark", {"+300 Strength", highest}).hitDps == Approx(skillWith("Test Spark", {"+300 Strength"}).hitDps * 1.10));
    CHECK(skillWith("Test Spark", {"+3000 Strength", highest}).hitDps == Approx(skillWith("Test Spark", {"+3000 Strength"}).hitDps * 1.40));

    // Gauze of Phantom Sin: every Blessing held.
    CHECK(skillWith("Test Spark", {"-2% additional damage per stack of Blessing (multiplies)"}, {{"focus blessing", 3}, {"agility blessing", 2}}).hitDps ==
          Approx(skillWith("Test Spark", {}, {{"focus blessing", 3}, {"agility blessing", 2}}).hitDps * std::pow(0.98, 5)));

    // Born in Fire: the character's level.
    CHECK(skillWith("Test Spark", {"+1% Lightning Damage per 1 levels"}, {{"character level", 50}}).hitDps == Approx(spark * 1.5));
    CHECK(skillWith("Test Spark", {"+1% Lightning Damage for every 1 level(s)"}, {{"character level", 50}}).hitDps == Approx(spark * 1.5));

    // Grasp of Truth: the Infiltration Effects the enemy has.
    CHECK(skillWith("Test Spark", {"Upon inflicting damage, +8% additional Elemental Damage for each type of Infiltration Effect the enemy has"},
                    {{"infiltration effects", 2}}).hitDps == Approx(spark * 1.16));

    // Fire Lord's Pyric Stride: Terra Charge Recovery from Fire Resistance, capped.
    const ParseResult stride = parseModLine("+2% Terra Charge Recovery Speed for every +1% Fire Resistance. Stacks up to 200% time(s)", "test");
    REQUIRE(stride.ok);
    REQUIRE_FALSE(stride.inert);
    REQUIRE(stride.mods.at(0).per.has_value());
    CHECK(stride.mods.at(0).per->var == "fire resistance");
    CHECK(*stride.mods.at(0).per->limit == Approx(200.0));

    // Enamor: each skill of the kind beside the main skill.
    nlohmann::json enamor = attackBuild(false, false);
    enamor["skills"]["main"] = "Test Bolt";
    enamor["skills"]["active"] = {{{"name", "Test Bolt"}}, {{"name", "Test Spark"}}};
    const double two = calculateMainSkillDps(loadBuild(attackData(), enamor)).hitDps;
    enamor["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"For every Spell Skill equipped in a non-Main Skill slot, +10% additional damage (multiplies)"}}});
    CHECK(calculateMainSkillDps(loadBuild(attackData(), enamor)).hitDps == Approx(two * 1.10));

    // Necklace of Inverse: the 4 passive slots stand empty, so +4 to the main skill.
    nlohmann::json necklace = attackBuild(false, false);
    const int level = loadBuild(attackData(), necklace).main.level;
    necklace["items"].push_back({{"slot", "Neck"}, {"name", "Test Neck"}, {"lines", {"+1 Main Skill Level for each empty Passive Skill Slot"}}});
    CHECK(loadBuild(attackData(), necklace).main.level == level + 4);

    // Uros's Bond: 3 stacks, on builds that can have Bond.
    const GameData& data = gameData();
    auto troops = [&](std::initializer_list<const char*> lines) {
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        nlohmann::json build = {{"name", "troops"},
                                {"skills", {{"main", "Summon Machine Guard"},
                                            {"active", {{{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                {"items", {ring}}};
        return calculateMainSkillDps(loadBuild(data, build)).dps;
    };
    const char* bond = "+16% additional Minion Damage for each stack of Bond";
    CHECK(troops({bond}) == Approx(troops({})));
    CHECK(troops({bond, "Can obtain Bond"}) == Approx(troops({"Can obtain Bond"}) * 1.48));
}

TEST_CASE("Legendary rulings of 2026-11-06, set 6") {
    const double spark = skillWith("Test Spark", {}).hitDps;

    // Double Rainbow: each pair of equal uncapped resistances is a step, so three equal are 3 and two are 1.
    const char* rainbow = "+18% additional damage for every 2 types of Elemental Resistance with identical values (multiplies)";
    CHECK(skillWith("Test Spark", {rainbow, "+72% Fire Resistance", "+72% Cold Resistance", "+72% Lightning Resistance"}).hitDps == Approx(spark * std::pow(1.18, 3)));
    CHECK(skillWith("Test Spark", {rainbow, "+64% Fire Resistance", "+64% Cold Resistance", "+10% Lightning Resistance"}).hitDps == Approx(spark * 1.18));
    CHECK(skillWith("Test Spark", {rainbow, "+10% Fire Resistance", "+20% Cold Resistance", "+30% Lightning Resistance"}).hitDps == Approx(spark));
    const char* all = "+10% additional damage for every 2 types of Resistance with identical values (multiplies)";
    CHECK(skillWith("Test Spark", {all, "+50% Fire Resistance", "+50% Cold Resistance", "+50% Lightning Resistance", "+50% Erosion Resistance"}).hitDps ==
          Approx(spark * std::pow(1.10, 6)));

    // Void Embankment: the three attributes added together.
    const char* embankment = "+1% Elemental Resistance per 40 stats, up to +20%";
    CHECK(skillWith("Test Spark", {"+40 to All Stats", embankment}).defences.fire.total - skillWith("Test Spark", {"+40 to All Stats"}).defences.fire.total == Approx(3.0));

    // Exemption Thunderhell: no cap on the hits.
    CHECK(skillWith("Test Spark", {"+2% Lightning Damage per recent hit with Thunder Focus"}, {{"recent hit with thunder focus", 100}}).hitDps == Approx(spark * 3.0));

    // Shadow Dance: the Wilt is on you (test_build_defences.cpp).
    const ParseResult dance = parseModLine("Gains 1 stack of Wilt with 30 Base Damage every 0.1s when there is an Elite in Proximity", "test");
    REQUIRE(dance.ok);
    CHECK(dance.mods.at(0).stat == "OwnWilt");

    // "Recently" lines turn on with the skill they name, and Config can turn them off.
    auto pair = [](std::initializer_list<const char*> lines, bool second, const char* off = nullptr) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"] = {{{"name", "Test Spark"}}};
        if (second) build["skills"]["active"].push_back({{"name", "Test Bolt"}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (off) build["config"]["flags_off"].push_back(off);
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    const char* cold = "+100% Lightning Damage if you have used a Cold Skill recently";
    CHECK(pair({cold}, false) == Approx(pair({}, false)));
    CHECK(pair({cold}, true) == Approx(pair({}, true) * 2.0));
    CHECK(pair({cold}, true, "used a cold skill recently") == Approx(pair({}, true)));
    CHECK(skillWith("Test Spark", {"+25% additional Lightning Damage if you have dealt Lightning Damage recently"}).hitDps == Approx(spark * 1.25));
    CHECK(skillWith("Test Spark", {"+25% additional Lightning Damage if you have dealt Cold Damage recently"}).hitDps == Approx(spark));
    CHECK(skillWith("Test Spark", {"+50% additional damage if you have dealt a Critical Strike recently"}).hitDps == Approx(spark * 1.5));
    const nlohmann::json none = nlohmann::json::array();
    const char* elixir = "+50% additional damage if you have cast an Elixir Skill recently";
    const char* progress = "Elixir Skills gain 3 Charging Progress every second";
    CHECK(elixirWith({elixir}, none).hitDps == Approx(elixirWith({}, none).hitDps));
    CHECK(elixirWith({elixir, progress}, none).hitDps == Approx(elixirWith({progress}, none).hitDps * 1.5));
    const char* terra = "+80% Spell Damage for 2s after using a Terra Skill.";
    CHECK(skillWith("Test Terra", {terra}).dps > skillWith("Test Terra", {}).dps);
    CHECK(skillWith("Test Spark", {terra}).hitDps == Approx(spark));

    // Bond: its own effect counts on builds with Bond, and Uros's Bond alone gives none.
    const GameData& data = gameData();
    auto troops = [&](std::initializer_list<const char*> lines) {
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        nlohmann::json build = {{"name", "troops"},
                                {"skills", {{"main", "Summon Machine Guard"},
                                            {"active", {{{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                {"items", {ring}}};
        return calculateMainSkillDps(loadBuild(data, build)).dps;
    };
    CHECK(troops({"Can obtain Bond"}) > troops({}) * 2.2);
    CHECK(troops({"[Boss] Can obtain Bond"}) == Approx(troops({"Can obtain Bond"})));   // Ocean of Rock's wording
}

TEST_CASE("Legendary rulings of 2026-11-07") {
    // Bladerunner's Dirge: 2 with two weapon types, 1 with two the same, while Dual Wielding.
    auto dual = [](const char* main, const char* off, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(true, false);
        build["items"][0]["type"] = main;
        build["items"][1]["type"] = off;
        build["config"]["flags"].push_back("dual wielding");
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    const char* dirge = "+8% additional Attack Damage for each unique type of weapon equipped while Dual Wielding";
    CHECK(dual("One-Handed Sword", "One-Handed Axe", {dirge}) == Approx(dual("One-Handed Sword", "One-Handed Axe", {}) * 1.16));
    CHECK(dual("One-Handed Sword", "One-Handed Sword", {dirge}) == Approx(dual("One-Handed Sword", "One-Handed Sword", {}) * 1.08));
    // Legendary weapons, saved with their name and no type (a player's two Oathkeepers, the second named "(copy)", 2026-12-31).
    auto legendaries = [&](const char* main, const char* off, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(true, false);
        for (const auto& [i, name] : {std::pair{0, main}, {1, off}}) {
            build["items"][i].erase("type");
            build["items"][i]["name"] = std::string(name) + " (copy)";
            build["items"][i]["craft"] = {{"kind", "legendary"}, {"legendary", {{"name", name}}}};
        }
        build["config"]["flags"].push_back("dual wielding");
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", std::vector<std::string>(lines.begin(), lines.end())}});
        GameData named = attackData();
        named.legendaryTypes = gameData().legendaryTypes;
        return calculateMainSkillDps(loadBuild(named, build)).hitDps;
    };
    CHECK(gameData().legendaryTypes.at(looseKey("Oathkeeper")) == "One-Handed Sword");
    CHECK(legendaries("Oathkeeper", "Oathkeeper", {dirge}) == Approx(legendaries("Oathkeeper", "Oathkeeper", {}) * 1.08));
    const char* sword = "+10% additional Attack Damage while wielding a Sword";
    CHECK(legendaries("Oathkeeper", "Oathkeeper", {sword}) == Approx(legendaries("Oathkeeper", "Oathkeeper", {}) * 1.1));

    // Iron and Bloom: a proc gives a strike the last strike's damage. A chain of 1 + 1.5 becomes 1.5 + 1.5 at 100%, half way at 50%.
    const GameData& data = gameData();
    auto troops = [&](std::initializer_list<const char*> lines, double command) {
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        nlohmann::json build = {{"name", "troops"},
                                {"skills", {{"main", "Summon Machine Guard"},
                                            {"active", {{{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                {"items", {ring}}};
        build["config"]["vars"]["command"] = command;
        return calculateMainSkillDps(loadBuild(data, build)).dps;
    };
    const char* chance = "+100% Minion Multistrike chance";
    const char* increasing = "Minions' Multistrikes deal 50% increasing damage";
    const char* proc = "Whenever you have 1 Command, +2% chance for that attack of Synthetic Troop Minions to deal damage equal to the Max Multistrike Count";
    CHECK(troops({chance, increasing, proc}, 50.0) == Approx(troops({chance, increasing}, 50.0) * 3.0 / 2.5));
    CHECK(troops({chance, increasing, proc}, 25.0) == Approx(troops({chance, increasing}, 25.0) * 2.75 / 2.5));
    CHECK(troops({chance, increasing, proc}, 90.0) == Approx(troops({chance, increasing}, 90.0) * 3.0 / 2.5));
    CHECK(troops({proc}, 50.0) == Approx(troops({}, 50.0)));   // no chain, no last strike
    const ParseResult growth = parseModLine("+1% chance for this attack to deal damage equal to the Max Multistrike Count for every 5 Growth that Spirit Magi have", "test");
    REQUIRE(growth.ok);
    REQUIRE_FALSE(growth.inert);
    CHECK(growth.mods.at(0).per->var == "spirit magus growth");
    CHECK((growth.mods.at(0).requiredTags & bit(SkillTag::SpiritMagus)) != 0);

    // Beam Length counts as Skill Area only with the skill's own line.
    const char* mist = "25% of the increase/decrease on Skill Area is also applied to Area Damage, up to +125%";
    const char* link = "100% of the bonuses and additional bonuses for the skill's Beam Length is also applied to the skill's Skill Area";
    const double plain = skillWith("Test Terra", {}).dps;
    CHECK(skillWith("Test Terra", {mist, "+40% Beam Length"}).dps == Approx(plain));
    CHECK(skillWith("Test Terra", {mist, "+40% Beam Length", link}).dps == Approx(plain * 1.10));
}

// Damage lines once passed over as "no effect" (2026-12-26).
TEST_CASE("Wriggling Tango: two pairs of supports on the Main Skill in turn") {
    const auto run = [](const char* skill, std::vector<std::string> lines, std::vector<std::string> supports = {}) {
        nlohmann::json socketed = nlohmann::json::array();
        for (const std::string& s : supports) socketed.push_back({{"name", s}, {"level", 20}});
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", socketed}}}}}},
                                                            {"items", {{{"slot", "Main Hand"}, {"name", "Test Wand"}, {"type", "Wand"},
                                                                        {"lines", {"100 - 100 Physical Damage", "500 Critical Strike Rating", "1.5 Attack Speed"}}},
                                                                       {{"slot", "Boots"}, {"name", "Wriggling Tango"}, {"lines", lines}}}}}));
    };
    const std::string tango = "Every 10 s, gains the following effects in turn: The Main Skill is supported by Lv. 20 Blind and Wind Projectiles. "
                              "Main Skill is supported by Lv. 20 Increased Area and Slow Projectile.";
    // Chromatic Shot is a Projectile and an Area Skill: +25% half the time, +19.8% and +28% the other half.
    const double shot = run("Chromatic Shot", {}).hitDps;
    CHECK(run("Chromatic Shot", {tango}).hitDps / shot == Approx(0.5 * 1.25 + 0.5 * 1.198 * 1.28).epsilon(1e-4));
    // Wind Projectiles already on the skill: only the other pair adds.
    CHECK(run("Chromatic Shot", {tango}, {"Wind Projectiles"}).hitDps / run("Chromatic Shot", {}, {"Wind Projectiles"}).hitDps ==
          Approx(0.5 + 0.5 * 1.198 * 1.28).epsilon(1e-4));
}

TEST_CASE("Steel Vanguard's Dirge: Lv. 20 Swiftness Dew and Resistance Dew are always up") {
    const auto with = [](std::vector<std::string> lines) {
        const BuildState b = loadBuild(gameData(), {{"character_level", 90}, {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}});
        return std::pair{b.mods.sum(ModType::Increased, {"MovementSpeed"}, EvalContext{0, 0, &b.config}), calculateDefences(b).fire.total};
    };
    const auto none = with({}), dews = with({"Steel Vanguard's Dirge"}), half = with({"Steel Vanguard's Dirge", "+50% Elixir Skill Effect"});
    CHECK(dews.first == Approx(none.first + 32.0));
    CHECK(dews.second == Approx(none.second + 16.0));
    CHECK(half.first == Approx(none.first + 48.0));
}

// The Nether King's slate, Banishment (owner, 2026-12-26): each stack +10% additional Projectile Damage, 5 at most.
TEST_CASE("Nether King: Projection raises Projectile Damage at its stacks") {
    const char* line = "Gains 1 stack of Nether King: Projection for 4s when casting a Projectile Skill. Stacks up to 5 time(s)";
    const double without = skillWith("Test Arrows", {}).hitDps;
    CHECK(skillWith("Test Arrows", {line}).hitDps == Approx(without * 1.5));
    CHECK(skillWith("Test Arrows", {line}, {{"nether king: projection", 2}}).hitDps == Approx(without * 1.2));
    CHECK(skillWith("Test Arrows", {line}, {{"nether king: projection", 9}}).hitDps == Approx(without * 1.5));
    CHECK(skillWith("Test Strike", {line}).hitDps == Approx(skillWith("Test Strike", {}).hitDps));   // not a Projectile Skill
}

TEST_CASE("Alloy Covenant grants minion damage only at max Bond stacks") {
    const char* grant = "+25% additional Minion Damage at Max Bond stacks";
    const char* source = "Can obtain Bond";
    const char* cap = "+1 Max Bond Stacks";
    auto run = [](std::initializer_list<const char*> lines, const nlohmann::json& vars = nlohmann::json::object()) {
        nlohmann::json build = {{"skills", {{"main", "Summon Machine Guard"},
                                            {"active", {{{"name", "Summon Machine Guard"}, {"level", 20}}}}}},
                                {"items", {{{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", lines}}}},
                                {"config", {{"vars", vars}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };

    const double plain = run({});
    REQUIRE(plain > 0.0);
    CHECK(run({grant}) == Approx(plain));
    CHECK(run({source, grant}, {{"stack of bond", 0}}) == Approx(plain));
    CHECK(run({source, grant}, {{"stack of bond", 2}}) == Approx(run({source}, {{"stack of bond", 2}})));
    CHECK(run({source, grant}) == Approx(run({source}) * 1.25));

    const double three = run({source}, {{"stack of bond", 3}});
    CHECK(run({source, cap, grant}, {{"stack of bond", 3}}) == Approx(three));
    const double four = run({source}, {{"stack of bond", 4}});
    REQUIRE(four > three);
    CHECK(run({source, cap, grant}, {{"stack of bond", 4}}) == Approx(four * 1.25));
    CHECK(run({source, cap, grant}) == Approx(four * 1.25));
}

// Necklace of Firebird (owner's sheet and dummy, 2026-12-29): Life 1939, Energy Shield 139, Barrier Shield +50% and +20%
// additional: a 748 Barrier. 75% of it x2.05 x1.28 on the dummy (Fire x0.7, armor x0.7) is the 721 a hit shown.
TEST_CASE("Barrier Burst: 75% of the Barrier, triggered by damage you take while it stands (owner, 2026-12-29)") {
    const std::string triggers = "When you have a Barrier, triggers the Main Skill upon taking damage, then removes Barrier";
    const std::string replaces = "Replaces the Main Skill with Lv. 20 Barrier Burst", hurts = "Takes 10 True Damage every 0.1s";
    const std::string timed = "Gains Barrier every 1s", moves = "100% chance to gain a Barrier for every 5 m you move";
    GameData data = attackData();
    data.skills["Barrier Burst"] = {{"name", "Barrier Burst"}, {"tags", {"Spell", "Fire", "Area", "Strength", "Intelligence"}},
                                    {"stats", nlohmann::json::object()},
                                    {"levels", {{{"level", 20}, {"text", {"Deals Spell Fire Damage equal to 75% of Barrier to nearby enemies."}}}}}};
    data.indexSkills();
    auto run = [&](std::vector<std::string> lines, nlohmann::json vars = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        for (const std::string& l : lines) build["extra_lines"].push_back(l);
        for (const auto& [k, v] : vars.items()) build["config"]["vars"][k] = v;
        return calculateMainSkillDps(loadBuild(data, build));
    };
    const SkillDpsResult r = run({triggers, replaces, hurts, timed});
    CHECK(r.castsPerSecond == Approx(1.0 / 1.17));
    CHECK(r.hitsPerCast == Approx(1.0));
    // The owner's clip: with a second charge the next 0.1 s tick casts again.
    CHECK(run({triggers, replaces, hurts, timed, "+1 Max Charges"}).castsPerSecond == Approx(2.0 / 1.17));
    CHECK(run({triggers, replaces, hurts, timed, "+5 Max Charges"}).castsPerSecond == Approx(2.0 / 1.17));
    // Its cooldown holds back Barriers that come faster.
    const std::string fast = "Gains Barrier while standing still. Interval: 0.3 s.";
    CHECK(run({triggers, replaces, hurts, fast, "+1 Max Charges"}).castsPerSecond == Approx(2.0));
    CHECK(run({triggers, replaces, hurts, fast, "+1 Max Charges", "+50% Cooldown Recovery Speed"}).castsPerSecond == Approx(3.0));
    CHECK(r.dps > 0.0);
    // Its size, so its damage, follows the Barrier: +50% and +20% additional.
    CHECK(run({triggers, replaces, hurts, timed, "+50% Barrier Shield", "+20% additional Barrier Shield"}).dps == Approx(r.dps * 1.5 * 1.2));
    // The owner's numbers: the multipliers of the hit on 75% of the Barrier.
    double hit = 0.75 * r.defences.barrierShield;
    for (const DpsFactor& f : r.factors) hit *= f.value;
    CHECK(r.averageHit == Approx(hit).epsilon(0.05));   // with crits
    CHECK(0.75 * 0.2 * (1939 + 139) * 1.5 * 1.2 * 2.05 * 1.28 * 0.7 * 0.7 == Approx(721.0).margin(1.0));
    // Above level 20: the usual level bonus only.
    CHECK(run({triggers, "Replaces the Main Skill with Lv. 25 Barrier Burst", hurts, timed}).dps == Approx(r.dps * skillLevelDamageMultiplier(25)));
    CHECK(run({triggers, replaces, hurts, timed, "+100% Cast Speed"}).dps == Approx(r.dps));
    // Spell Burst (the owner's second clip): 1 Max Spell Burst, a 2 s charge: every other Barrier 3 hits, else 2.
    const SkillDpsResult two = run({triggers, replaces, hurts, timed, "+1 Max Charges"});
    const SkillDpsResult burst = run({triggers, replaces, hurts, timed, "+1 Max Charges", "+1 Max Spell Burst"});
    CHECK(burst.castsPerSecond == Approx(two.castsPerSecond));
    CHECK(burst.spellBurstsPerSecond == Approx(two.castsPerSecond / 4.0));
    CHECK(burst.dps == Approx(two.dps * 5.0 / 4.0));
    // Without "+1 Max Charges" (owner, 2026-12-29): one hit a Barrier, two when Spell Burst is full (every other Barrier).
    const SkillDpsResult one = run({triggers, replaces, hurts, timed, "+1 Max Spell Burst"});
    CHECK(one.castsPerSecond == Approx(1.0 / 1.17));
    CHECK(one.spellBurstCasts == Approx(2.0));
    CHECK(one.dps == Approx(r.dps * 3.0 / 2.0));
    // Damage taken: none on the dummy but your own; an enemy's hits by Config, never more than the Barriers.
    CHECK(run({triggers, replaces, timed}).castsPerSecond == 0.0);
    CHECK(run({triggers, replaces, timed}, {{"seconds between enemy hits", 2.0}}).castsPerSecond == Approx(1.0 / 2.12));
    CHECK(run({triggers, replaces, timed}, {{"seconds between enemy hits", 0.5}}).castsPerSecond == Approx(1.0 / 1.37));
    CHECK(run({triggers, replaces, hurts}).castsPerSecond == 0.0);
    // Barriers from moving: none standing still.
    CHECK(run({triggers, replaces, hurts, moves}).castsPerSecond == 0.0);
    CHECK(run({triggers, replaces, hurts, moves}, {{"metres moved per second", 5.0}}).castsPerSecond == Approx(1.0));
    CHECK(run({triggers, replaces, hurts, timed, moves}, {{"metres moved per second", 5.0}}).castsPerSecond == Approx(1.0));
    // "Constantly moving" is the Movement Speed, attributes counted: twice the base is 13 m/s.
    auto running = [&](std::vector<std::string> lines) {
        nlohmann::json build = attackBuild(false, false);
        for (const std::string& l : {triggers, replaces, hurts, moves}) build["extra_lines"].push_back(l);
        for (const std::string& l : lines) build["extra_lines"].push_back(l);
        build["config"]["flags"].push_back("constantly moving");
        return calculateMainSkillDps(loadBuild(data, build)).castsPerSecond;
    };
    CHECK(running({}) == Approx(6.5 / 5.0));
    CHECK(running({"+100 Dexterity", "+1% Movement Speed for every 1 Dexterity"}) == Approx(running({"+100% Movement Speed"})));
    CHECK(running({"+100% Movement Speed"}) > running({}));
    CHECK(run({triggers, replaces, hurts, "+50% chance to gain a Barrier when taking damage. Interval: 4s."}).castsPerSecond == Approx(1.0 / 4.1));
    // No Barrier while one stands (owner): a second timer of 1 s adds nothing, a shorter one takes over; metres moved help only
    // where they come between two of the timer's.
    CHECK(run({triggers, replaces, hurts, timed, "Gains Barrier every 1s"}).castsPerSecond == Approx(r.castsPerSecond));
    CHECK(run({triggers, replaces, hurts, timed, "Gains Barrier while standing still. Interval: 0.5 s."}).castsPerSecond == Approx(1.0 / 0.67));
    const double both = run({triggers, replaces, hurts, timed, moves}, {{"metres moved per second", 2.0}}).castsPerSecond;
    CHECK(both > 1.01 * r.castsPerSecond);
    CHECK(both < 0.95 * (r.castsPerSecond + 0.4));
    // The Sheet: what the damage and the casts come from, and what holds them back.
    auto row = [](const SkillDpsResult& of, const char* name) {
        const SheetStat* found = sheetRow(of, name);
        // The Barrier is defensive, Barrier Burst's own rows stand with the damage (owner, 2026-12-29).
        const bool burstRow = std::string_view(name).starts_with("Barrier Burst") || std::string_view(name).starts_with("Time between") || std::string_view(name).starts_with("Damages taken");
        return found && found->group == (burstRow ? "Damage" : "Barrier") ? found->value : std::string("none");
    };
    CHECK(row(r, "Barrier Shield") == std::format("{:.0f}", r.defences.barrierShield));
    CHECK(row(r, "Barrier Burst base damage") == std::format("{:.0f}", 0.75 * r.defences.barrierShield));
    CHECK(row(r, "Time between Barriers") == "1.17 s");
    CHECK(row(r, "Barrier Burst casts per Barrier") == "1");
    CHECK(row(r, "Barrier Burst cooldown") == "0.5 s");
    CHECK(row(r, "Damages taken per second") == "10 /s");
    CHECK(row(r, "Barrier Burst is limited by") == "How often you gain a Barrier");
    CHECK(row(two, "Barrier Burst casts per Barrier") == "2");
    CHECK(row(two, "Barrier Burst Max Charges") == "2");
    CHECK(row(run({triggers, replaces, hurts, fast, "+1 Max Charges"}), "Barrier Burst is limited by") == "Its cooldown");
    CHECK(row(run({triggers, replaces, timed}, {{"seconds between enemy hits", 2.0}}), "Barrier Burst is limited by") == "How often you gain a Barrier");
    CHECK(row(run({triggers, replaces, hurts, moves}), "Barrier Burst is limited by") == "Nothing gives you a Barrier");
    CHECK(row(run({triggers, replaces, timed}), "Barrier Burst is limited by") == "Nothing damages you");
    // Any other build with a Barrier: no Barrier Burst rows.
    nlohmann::json other = attackBuild(false, false);
    for (const char* l : {"Gains Barrier every 1s", "+50% Barrier Shield", "+1000 Armor", "Adds 10% of Armor to Barrier Shield"}) other["extra_lines"].push_back(l);
    const SkillDpsResult plain = calculateMainSkillDps(loadBuild(data, other));
    CHECK(row(plain, "Barrier Shield") == std::format("{:.0f}", plain.defences.barrierShield));
    CHECK(row(plain, "Barrier Shield Bonus") == "50%");
    CHECK(row(plain, "Barrier Absorption Rate") == "50%");
    CHECK(row(plain, "Barrier gained again after") == "1 s");
    CHECK(row(plain, "Barrier sources") == "1");
    CHECK(row(plain, "Barrier Burst cooldown") == "none");
    // Your own damage spends the Barrier before an enemy's hit; without it one hit meets it, and only one.
    CHECK(r.defences.barrierAbsorption == 0.0);
    const Defences d = run({triggers, replaces, timed}).defences;
    CHECK(d.barrierAbsorption == Approx(0.5));
    CHECK(d.barrierBreaks == 1.0);
}

// Every source of a Barrier (owner, 2026-12-29), with Barrier Burst: a Barrier each, damage taken every 0.1 s.
TEST_CASE("Barrier sources: Guard, Defensive and Mobility Skills, defeats; Reform's and other Barrier Shield") {
    static const GameData game = GameData::load(TOB_DATA_DIR);
    auto run = [&](std::vector<std::string> lines, nlohmann::json extra = nullptr, nlohmann::json vars = nlohmann::json::object(),
                   std::vector<std::string> flags = {}) {
        nlohmann::json build = {
            {"character", {{"level", 90}}},
            {"extra_lines", {"When you have a Barrier, triggers the Main Skill upon taking damage, then removes Barrier",
                             "Takes 10 True Damage every 0.1s"}},
            {"config", {{"vars", vars}, {"flags", flags}}},
            {"skills", {{"main", "Barrier Burst"}, {"active", {{{"name", "Barrier Burst"}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}}};
        for (const std::string& l : lines) build["extra_lines"].push_back(l);
        if (!extra.is_null()) build["skills"]["active"].push_back(extra);
        return calculateMainSkillDps(loadBuild(game, build));
    };
    auto skill = [](const char* name, std::vector<std::string> supports = {}) {
        nlohmann::json slot = {{"name", name}, {"level", 20}, {"supports", nlohmann::json::array()}};
        for (const std::string& s : supports) slot["supports"].push_back({{"name", s}, {"level", 20}});
        return slot;
    };
    const std::string timed = "Gains Barrier every 1s", defensive = "+100% chance to gain a Barrier upon casting a Defensive Skill";
    CHECK(run({}).dps == 0.0);
    // Guard on a slotted Channeled Skill: 6 s after its last one, once there is none.
    const SkillDpsResult guard = run({}, skill("Path of Flames", {"Guard"}));
    CHECK(guard.castsPerSecond == Approx(1.0 / 6.0));
    CHECK(guard.defences.barrierEvery == Approx(6.0));
    // Every 5 casts of it, at its Cast Speed (owner, 2026-12-29): 3 a second take 1.7 s, so the interval holds; slowed to 0.6 a
    // second they take 8.3 s.
    CHECK(run({"-80% Cast Speed"}, skill("Path of Flames", {"Guard"})).castsPerSecond == Approx(1.0 / (5.0 / 0.6)).epsilon(0.02));
    CHECK(run({"+100% Cast Speed"}, skill("Path of Flames", {"Guard"})).castsPerSecond == Approx(1.0 / 6.0));
    CHECK(run({}, skill("Path of Flames")).castsPerSecond == 0.0);
    const double both = run({timed}, skill("Path of Flames", {"Guard"})).castsPerSecond, one = run({timed}).castsPerSecond;
    CHECK(both > one);
    CHECK(both < one + 1.0 / 6.0);
    // A Defensive Skill's casts, on its 6 s cooldown; none without the line or the skill.
    CHECK(run({defensive}, skill("Reform")).castsPerSecond == Approx(1.0 / 6.0));
    CHECK(run({defensive, "+50% Cooldown Recovery Speed"}, skill("Reform")).castsPerSecond == Approx(1.0 / 4.0));
    CHECK(run({defensive}).castsPerSecond == 0.0);
    CHECK(run({}, skill("Reform")).castsPerSecond == 0.0);
    // Flying Bird: a Mobility Skill every 4 s, once you have moved far enough (none standing on the dummy).
    const std::string bird = "If you have recently moved more than 20 m, gains Barrier when using a Mobility skill";
    CHECK(run({bird}, skill("Blink")).castsPerSecond == 0.0);
    CHECK(run({bird}, skill("Blink"), {{"metres moved per second", 6.0}}).castsPerSecond == Approx(1.0 / 4.0));
    CHECK(run({bird}, skill("Blink"), {{"metres moved per second", 4.0}}).castsPerSecond == 0.0);
    CHECK(run({bird}, nullptr, {{"metres moved per second", 6.0}}).castsPerSecond == 0.0);
    // Defeats, by Config.
    const std::string defeat = "+20% chance to gain a Barrier on defeat";
    CHECK(run({defeat}).castsPerSecond == 0.0);
    CHECK(run({defeat}, nullptr, {{"enemies defeated per second", 2.0}}).castsPerSecond == Approx(0.4));
    // Barrier Shield, whatever gives it, raises the damage; Armor's share too.
    const SkillDpsResult plain = run({timed});
    CHECK(run({timed, "+90% Barrier Shield"}).dps == Approx(plain.dps * 1.9));
    CHECK(run({timed, "+30% additional Barrier Shield", "-40% additional Barrier Shield"}).dps == Approx(plain.dps * 1.3 * 0.6));
    const SkillDpsResult armor = run({timed, "+10000 Armor", "Adds 2% Armor to Barrier Shield"});
    CHECK(armor.dps == Approx(plain.dps * armor.defences.barrierShield / plain.defences.barrierShield));
    CHECK(armor.defences.barrierShield > plain.defences.barrierShield + 100.0);
    const double reform = run({timed}, skill("Reform")).dps / plain.dps;   // up all its 6 s cooldown
    CHECK(reform > 1.05);
    CHECK(reform < 1.25);
    // The in-game sheet's rows (owner's screenshot, 2026-12-29).
    const SkillDpsResult sheet = run({timed, "+50% Barrier Shield", "+20% additional Barrier Shield"});
    auto row = [&](const char* name) {
        for (const SheetStat& x : sheet.sheet)
            if (x.name == name) return x.value;
        return std::string();
    };
    CHECK(row("Barrier Shield Bonus") == "50%");
    CHECK(row("Barrier Shield Additional Bonus") == "20%");
}

// Lines that were read but changed nothing (coverage, 2026-12-30): what they count or need was never filled in.
TEST_CASE("Your Armor, stacks of any Blessing and Spell Bursts reach the damage lines that count them") {
    const auto spark = [](std::initializer_list<const char*> lines, const nlohmann::json& vars = nlohmann::json::object()) {
        return skillWith("Test Spark", lines, vars).hitDps;
    };
    // Unbreakable Armor and Forlorn Crystal.
    const double plain = spark({"+30000 Armor"});
    CHECK(spark({"+30000 Armor", "+40% additional damage when having at least 25000 Armor"}) == Approx(plain * 1.4));
    CHECK(spark({"+20000 Armor", "+40% additional damage when having at least 25000 Armor"}) == Approx(plain));
    CHECK(spark({"+30000 Armor", "+3% additional damage per 10000 Armor, up to +300%"}) == Approx(plain * 1.09));
    CHECK(spark({"+3% additional damage per 10000 Armor, up to +300%"}, {{"armor", 2000000}}) == Approx(plain * 4.0));
    // A Necklace affix: the stacks of all three added together.
    const nlohmann::json stacks = {{"focus blessing", 4}, {"agility blessing", 3}, {"tenacity blessing", 2}};
    CHECK(spark({"+10% damage per stack of any Blessing"}, stacks) == Approx(spark({"+90% damage"}, stacks)));
    CHECK(spark({"+6% damage for each stack of any Blessing you have"}, stacks) == Approx(spark({"+54% damage"}, stacks)));
    // Dual Kismet: Flash Flood: the bursts of the last 4 s, with their fractions, up to 40%.
    const char* flood = "+8% additional Attack and Cast Speed for every Spell Burst triggered recently, up to 40%";
    CHECK(skillWith("Test Spark", {flood}, {{"spell bursts triggered recently", 2.5}}).castsPerSecond ==
          Approx(skillWith("Test Spark", {}).castsPerSecond * 1.2));
    CHECK(skillWith("Test Spark", {flood}, {{"spell bursts triggered recently", 9}}).castsPerSecond ==
          Approx(skillWith("Test Spark", {}).castsPerSecond * 1.4));
    const SkillDpsResult burst = skillWith("Test Spark", {"+3 Max Spell Burst"});
    REQUIRE(burst.spellBurstsPerSecond > 0.0);
    CHECK(skillWith("Test Spark", {"+3 Max Spell Burst", flood}).castsPerSecond > burst.castsPerSecond);
}

TEST_CASE("Split Shot: Collaboration counts every +1 Projectile Quantity") {
    const char* line = "+4% additional damage for the supported skill for every +1 Projectile Quantity";
    const auto hit = [](std::initializer_list<const char*> lines) { return skillWith("Test Shot", lines).hitDps; };
    CHECK(hit({line}) == Approx(hit({})));
    CHECK(hit({"+3 to Projectile Quantity", line}) == Approx(hit({"+3 to Projectile Quantity"}) * 1.12));

    // The owner's clips (2026-12-30): 5 Projectiles a shot, the card's +2 and +2 from gear; 3,198 a hit with the 1-star support
    // and 2,729 without it, so the card's own +2 counts too: 4 x 4.3%.
    const auto shot = [](bool support) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+2 to Projectile Quantity"}}});
        build["skills"]["main"] = "Split Shot";
        build["skills"]["active"] = {{{"name", "Split Shot"}, {"level", 20}}};
        if (support)
            build["skills"]["active"][0]["supports"] = {{{"name", "Split Shot: Collaboration (Noble)"}, {"stars", 1},
                {"lines", {"+4.3% additional damage for the supported skill for every +1 Projectile Quantity"}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).hitDps;
    };
    REQUIRE(shot(false) > 0.0);
    CHECK(shot(true) / shot(false) == Approx(3198.0 / 2729.0).epsilon(0.0005));
}

TEST_CASE("Fiery Oath, Divine Ember and Kismet: Double Blade read as their cards say") {
    // "Fire Spell" is the skill's own tag: a Lightning Spell gets nothing.
    const ParseResult oath = parseModLine("+200 Fire Spell Critical Strike Rating when at max Tenacity Blessing");
    REQUIRE(oath.mods.size() == 1);
    CHECK(oath.mods[0].damageTypes == 0);
    CHECK(oath.mods[0].requiredTags == (bit(SkillTag::Fire) | bit(SkillTag::Spell)));
    // Divine Ember counts Max Life, and only at max Tenacity Blessing.
    const ParseResult ember = parseModLine("+1% additional Attack Fire Damage for every 100 Max Life when at max Tenacity Blessing stacks, up to +30%");
    REQUIRE(ember.mods.size() == 1);
    REQUIRE(ember.mods[0].per);
    CHECK(ember.mods[0].per->var == "max life");
    CHECK(ember.mods[0].per->per == 100.0);
    CHECK(ember.mods[0].per->limit == 30.0);
    REQUIRE(ember.mods[0].conditions.size() == 2);   // and "ailment damage": additional Attack Damage misses ailments (owner, 2027-01-02)
    CHECK(ember.mods[0].conditions[0].flag == "tenacity blessing at max");
    // Double Blade: the crit is the main hand's, the flat damage the off hand's.
    const ParseResult blade = parseModLine("+15% Main-Hand Weapon Critical Strike Rating and adds 12 - 17 Physical Damage to the Off-Hand Weapon while Dual Wielding");
    REQUIRE(blade.mods.size() == 3);
    const auto has = [](const Mod& m, const char* flag) {
        return std::ranges::any_of(m.conditions, [&](const Condition& c) { return c.flag == flag && !c.negate; });
    };
    CHECK((has(blade.mods[0], "main hand") && !has(blade.mods[0], "off hand")));
    CHECK((has(blade.mods[1], "off hand") && !has(blade.mods[1], "main hand")));
    CHECK((has(blade.mods[2], "off hand") && has(blade.mods[2], "dual wielding")));
}

TEST_CASE("Broken Sun Ring: Solar Ring and Corona give +48% Skill Area (tlidb; owner, 2026-12-29)") {
    for (const char* ring : {"Solar Ring", "Corona"}) {
        const ParseResult parsed = parseModLine(ring);
        const auto area = std::ranges::find_if(parsed.mods, [](const Mod& m) { return m.stat == "SkillArea"; });
        REQUIRE(area != parsed.mods.end());
        CHECK(area->value == 48.0);
        CHECK(area->type == ModType::Increased);
        CHECK(area->conditions.empty());
    }
}

TEST_CASE("Counts and conditions lines had left out: Crowd Control, Finisher crits, defeats, Movement Speed (2026-12-30)") {
    const auto run = [](const char* skill, std::vector<std::string> lines, nlohmann::json vars = nlohmann::json::object(), std::vector<const char*> flags = {}) {
        nlohmann::json build = {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}}}}}},
                                {"config", {{"vars", std::move(vars)}}},
                                {"items", {{{"slot", "Main Hand"}, {"name", "Test Blade"}, {"lines", {"100 - 100 Physical Damage", "1.5 Attack Speed"}}},
                                           {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}};
        for (const char* f : flags) build["config"]["flags"].push_back(f);
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    // Illusory Chimera: Numbed, Slow and Blind are three types; Frostbite is both and counts once.
    const std::string types = "+4% additional damage for every type of Ailment or Crowd Control Effect inflicted recently (multiplies)";
    const std::string numbed = "Inflicts Numbed when dealing Hit Lightning Damage";
    CHECK(run("Berserking Blade", {types}, {}, {"slowed", "blinded"}) == Approx(run("Berserking Blade", {}) * 1.04 * 1.04));
    CHECK(run("Chain Lightning", {types, numbed}, {}, {"slowed", "blinded"}) ==
          Approx(run("Chain Lightning", {numbed}, {}, {"slowed", "blinded"}) * 1.04 * 1.04 * 1.04));
    CHECK(run("Berserking Blade", {types}, {}, {"frostbitten"}) == Approx(run("Berserking Blade", {}, {}, {"frostbitten"}) * 1.04));
    // Heart of Animitta: the Finisher's crits only. Nothing without crits, and less than the same damage on every hit.
    const std::string points = "+5% additional damage for every 1 Combo Point consumed on Critical Strike from Combo Finishers";
    CHECK(run("Spectral Slash", {points}) == Approx(run("Spectral Slash", {})));
    const std::string crits = "+3000 Critical Strike Rating";
    CHECK(run("Spectral Slash", {crits, points}) > run("Spectral Slash", {crits}));
    CHECK(run("Spectral Slash", {crits, points}) < run("Spectral Slash", {crits, "+5% additional damage for every 1 Combo Point consumed"}));
    // Nothing dies on the dummy; one enemy a second keeps 4 of the 8 stacks up.
    const std::string defeat = "+5% damage and +1% Movement Speed for 4 s on defeat. Stacks up to 8 time(s)(Max Active Divinity: 1)";
    CHECK(run("Berserking Blade", {defeat}) == Approx(run("Berserking Blade", {})));
    CHECK(run("Berserking Blade", {defeat}, {{"enemies defeated per second", 1.0}}) == Approx(run("Berserking Blade", {"+20% damage"})));
    CHECK(run("Berserking Blade", {defeat}, {{"enemies defeated per second", 9.0}}) == Approx(run("Berserking Blade", {"+40% damage"})));
    // Wriggling Tango: from +200% Movement Speed.
    const std::string tango = "When Movement Speed is not lower than 300% of the base value, -1% Movement Speed and +1% Projectile Speed for every 1m of "
                              "movement made recently, up to 100%.";
    const std::string gale = "60% of the Projectile Speed bonus is also applied to the additional bonus for Projectile Damage";
    const std::vector<const char*> moved = {"moved recently"};
    CHECK(run("Chromatic Shot", {gale, tango, "+190% Movement Speed"}, {}, moved) == Approx(run("Chromatic Shot", {gale}, {}, moved)));
    CHECK(run("Chromatic Shot", {gale, tango, "+200% Movement Speed"}, {}, moved) == Approx(run("Chromatic Shot", {gale, "+100% Projectile Speed"}, {}, moved)));
    // Thea's Artificial Moon: both Blessings together, up to 15%.
    const std::string moon = "+1% additional damage for every stack of Tenacity Blessing or Agility Blessing. Stacks up to 15% time(s)";
    const auto ratio = [&](double tenacity, double agility) {
        const nlohmann::json vars = {{"tenacity blessing", tenacity}, {"agility blessing", agility}};
        return run("Berserking Blade", {moon}, vars) / run("Berserking Blade", {}, vars);
    };
    CHECK(ratio(4, 0) == Approx(1.04));
    CHECK(ratio(4, 3) == Approx(1.07));
}
