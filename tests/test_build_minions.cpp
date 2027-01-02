// Build tests: Synthetic Troops, Modules, Spirit Magi and the follower.
#include "build_fixtures.h"

#include "tob/Dummy.h"
#include "tob/MinionDefence.h"

#include <format>
#include <optional>
#include <tuple>

using namespace tob;
using namespace buildtest;
using Catch::Approx;

TEST_CASE("Spirit Magus Origin buffs the summoner, scaled by Origin of Spirit Magus effect") {
    nlohmann::json build = attackBuild(false, false);
    const double plain = calculateMainSkillDps(loadBuild(attackData(), build)).dps;
    build["skills"]["passive"] = nlohmann::json::array({{{"name", "Test Magus"}, {"supports", {{{"name", "Test Superpower"}}}}}});
    // x(1 + 8.25% x 1.52) damage and x(1 + 6% x 1.52) attack speed.
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).dps == Approx(plain * 1.1254 * 1.0912));
}

TEST_CASE("Synthetic Troop Module affixes: what the minions give you counts, their own stats do not (owner)") {
    auto run = [](const nlohmann::json& module) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"] = {{{"name", "Test Bolt"}}, module};
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const nlohmann::json bare = {{"name", "Module: Test Captain"}};
    const SkillDpsResult plain = run(bare);
    // Agile Protocol: +30% Attack and Cast Speed for you.
    nlohmann::json agile = bare;
    agile["module_affixes"] = {"Agile Protocol"};
    CHECK(run(agile).castsPerSecond == Approx(plain.castsPerSecond * 1.3));
    // The same from a game import's affix id.
    nlohmann::json byId = bare;
    byId["module_affix_ids"] = {772000026};
    CHECK(run(byId).castsPerSecond == Approx(plain.castsPerSecond * 1.3));
    // Cold Protocol: the minions' Cold Infiltration on the enemy (+13% additional Cold Damage taken).
    nlohmann::json cold = bare;
    cold["module_affixes"] = {"Cold Protocol"};
    CHECK(run(cold).hitDps == Approx(plain.hitDps * 1.13));
    // A minion's own stat does nothing for you.
    nlohmann::json crit = bare;
    crit["module_affixes"] = {"Critical Strike Program"};
    CHECK(run(crit).hitDps == Approx(plain.hitDps));
    // Weakness Infiltration's "+30% Infiltration Effect taken by enemies" is a debuff on the enemy: the Module's copy
    // counts for your hits and stacks with the main skill's (owner).
    const nlohmann::json weakness = {{"name", "Weakness Infiltration"}, {"stars", 1},
                                     {"lines", {"+30% Infiltration Effect taken by enemies for 4 s when the supported skill deals damage"}}};
    nlohmann::json weakModule = cold;
    weakModule["supports"] = nlohmann::json::array({weakness});
    CHECK(run(weakModule).hitDps == Approx(plain.hitDps * (1.0 + 0.13 * 1.3)));
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Test Bolt";
    build["skills"]["active"] = {{{"name", "Test Bolt"}, {"supports", nlohmann::json::array({weakness})}}, weakModule};
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).hitDps == Approx(plain.hitDps * (1.0 + 0.13 * 1.6)));
    // Game bug (owner, 2026-10-31): on a Module, each minion applies the +30% and the copies add up (4 minions: +120%).
    // Config "weakness infiltration minion bug" (on by default) switches the extra copies off.
    nlohmann::json squad = weakModule;
    squad["name"] = "Module: Test Squad";
    CHECK(run(squad).hitDps == Approx(plain.hitDps * (1.0 + 0.13 * 2.2)));
    nlohmann::json squadBuild = attackBuild(false, false);
    squadBuild["skills"]["main"] = "Test Bolt";
    squadBuild["skills"]["active"] = {{{"name", "Test Bolt"}}, squad};
    squadBuild["config"]["flags_off"] = {"weakness infiltration minion bug"};
    CHECK(calculateMainSkillDps(loadBuild(attackData(), squadBuild)).hitDps == Approx(plain.hitDps * (1.0 + 0.13 * 1.3)));
    // Modularization: Sever (Noble): "+1.2% additional damage for the summoner" is yours (the minion is always there);
    // the minions' immunity and -99% damage stay theirs.
    const nlohmann::json sever = {{"name", "Modularization: Sever (Noble)"}, {"stars", 1},
                                  {"lines", {"Minions summoned by the supported skill are immune to damage",
                                             "-99% additional damage for Minions summoned by the supported skill",
                                             "+1.2% additional damage for the summoner when there is at least 1 Minion summoned by the supported skill"}}};
    nlohmann::json severModule = bare;
    severModule["supports"] = nlohmann::json::array({sever});
    CHECK(run(severModule).hitDps == Approx(plain.hitDps * 1.012));
    // Aura Overwrite: a granted Aura.
    const ParseResult aura = parseModLine("Minions summoned by this skill grant a Lv. 1 Precise: Charged Flames to you and allies", "test");
    REQUIRE(aura.ok);
    CHECK(aura.mods.at(0).stat == "GrantSkill");
    CHECK(aura.mods.at(0).group == "precise: charged flames");
}

TEST_CASE("Hyper Metabolism and Follower Paralysis and Affliction lines") {
    const ParseResult charging = parseModLine("The supported skill gains 0.95 Charging Progress every second.");
    REQUIRE(charging.ok);
    REQUIRE(charging.mods.size() == 1);
    CHECK(charging.mods[0].stat == "ElixirChargingProgress");
    CHECK(charging.mods[0].value == Approx(0.95));
    const ParseResult paralysis = parseModLine("Inflicts Paralysis on enemies within 10m of this unit when casting the supported skill");
    REQUIRE(paralysis.ok);
    REQUIRE(paralysis.mods.size() == 1);
    CHECK(paralysis.mods[0].stat == "InflictParalysis");
    const ParseResult affliction = parseModLine("+8% additional Affliction Effect for allies for 4 s when this skill deals damage");
    REQUIRE(affliction.ok);
    REQUIRE(affliction.mods.size() == 1);
    CHECK(affliction.mods[0].stat == "AfflictionEffect");
    CHECK(affliction.mods[0].type == ModType::Additional);
}

TEST_CASE("Groundslam's buff protects you and your Minions, on average over its cooldown") {   // owner, 2027-01-02
    auto run = [](const char* module, std::vector<std::string> lines = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Berserking Blade";
        build["skills"]["active"] = {{{"name", "Berserking Blade"}}, {{"name", module}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        const BuildState b = loadBuild(gameData(), build);
        const SkillDpsResult r = calculateMainSkillDps(b);
        return std::tuple{r.defences.physicalEhp.taken, minionDefences(b, r.defences).at(0).types[0].taken, r.dps};
    };
    const auto [you, minion, dps] = run("Module: Huge Ember Automaton");
    const auto [youLess, minionLess, sameDps] = run("Module: Medium Ember Automaton");
    CHECK(youLess == Approx(you * 0.875));   // 25% for 5 s of each 10 s
    CHECK(minionLess == Approx(minion * 0.875));
    CHECK(sameDps == Approx(dps));
    // Their own Cooldown Recovery Speed, not yours.
    CHECK(std::get<0>(run("Module: Medium Ember Automaton", {"+50% additional Cooldown Recovery Speed for Minions"})) == Approx(you * (1 - 0.25 * 0.75)));
    CHECK(std::get<0>(run("Module: Medium Ember Automaton", {"+300% additional Cooldown Recovery Speed for Minions"})) == Approx(you * 0.75));
    CHECK(std::get<0>(run("Module: Medium Ember Automaton", {"+50% Cooldown Recovery Speed"})) == Approx(youLess));
}

TEST_CASE("Synthetic Troop Modules can be picked for an active skill slot") {
    // Alpha feedback (Mia, 2026-11-01): a Module could not be set as a skill. tlidb's Active and Passive Skill pages
    // leave Modules out, so the scraper's skilltypes step marks them active (they sit in an active slot in game).
    int modules = 0;
    for (const auto& [name, card] : gameData().skills.items()) {
        if (!name.starts_with("Module:")) continue;
        ++modules;
        CHECK(card.value("category", "") == "active");
    }
    CHECK(modules >= 18);
}

TEST_CASE("Synthetic Troops: more summonable troops add Module minions; fixed at 1 holds one (owner, 2026-11-03)") {
    const nlohmann::json weakness = {{"name", "Weakness Infiltration"}, {"stars", 1},
                                     {"lines", {"+30% Infiltration Effect taken by enemies for 4 s when the supported skill deals damage"}}};
    auto run = [&](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"] = {{{"name", "Test Bolt"}},
                                     {{"name", "Module: Test Squad"}, {"module_affixes", {"Cold Protocol"}},
                                      {"supports", nlohmann::json::array({weakness})}}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    // The minion bug: +30% Infiltration Effect per minion. 4 minions, then 6, then 1.
    const double four = run({});
    CHECK(run({"+2 to Max Summonable Synthetic Troops"}) == Approx(four / (1.0 + 0.13 * 2.2) * (1.0 + 0.13 * 2.8)));
    CHECK(run({"The number of Max Synthetic Troops In Map is fixed at 1"}) == Approx(four / (1.0 + 0.13 * 2.2) * (1.0 + 0.13 * 1.3)));
    // "+1 Synthetic Troop Skill Level" reaches skills tagged Synthetic Troop.
    const Mod level = parseModLine("+1 Synthetic Troop Skill Level").mods.at(0);
    CHECK(level.stat == "SkillLevel");
    CHECK(level.requiredTags == bit(SkillTag::SyntheticTroop));
}

TEST_CASE("Synthetic Troops deal their minions' damage (owner, 2026-11-03)") {
    const GameData& data = gameData();
    auto troopBuild = [](const char* main, int level = 20, std::initializer_list<const char*> supports = {},
                         std::initializer_list<const char*> lines = {}) {
        nlohmann::json skill = {{"name", main}, {"level", level}, {"supports", nlohmann::json::array()}};
        for (const char* sup : supports) skill["supports"].push_back({{"name", sup}, {"level", 20}});
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", main}, {"active", {skill}}}}, {"items", nlohmann::json::array()}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return build;
    };
    auto dps = [&](const nlohmann::json& build) { return calculateMainSkillDps(loadBuild(data, build)).dps; };

    // Machine Guard: 4 troops using Overpower (54% of the Lv. 20 Base Damage 300, cast speed 1.43); Onslaught Punch is a
    // gap closer, used only when far from the enemy, never on the dummy (owner). The dummy's armor takes half; 500
    // Critical Strike Rating is 5% at x1.5.
    // A troop's use takes whole 1/15 s (owner's clips, 2026-11-10): 1.43 a second is 11 ticks, 15/11 a second.
    REQUIRE(loadBuild(data, troopBuild("Summon Machine Guard")).main.minions.skills.size() == 1);
    const double guard = 4 * (15.0 / 11) * 300 * 0.54 * 0.5 * (0.95 + 0.05 * 1.5);
    CHECK(dps(troopBuild("Summon Machine Guard")) == Approx(guard));
    // Above Lv. 20 the Base Damage stays and each level adds +10% additional damage (multiplies) up to Lv. 30.
    CHECK(dps(troopBuild("Summon Machine Guard", 25)) == Approx(guard * std::pow(1.1, 5)));

    // Your lines reach the troops only when they name Minions; debuffs on the enemy count for them.
    CHECK(dps(troopBuild("Summon Machine Guard", 20, {}, {"+100% damage"})) == Approx(guard));
    CHECK(dps(troopBuild("Summon Machine Guard", 20, {}, {"+20% Minion Damage"})) == Approx(guard * 1.2));
    CHECK(dps(troopBuild("Summon Machine Guard", 20, {}, {"Enemies take +20% additional damage"})) == Approx(guard * 1.2));
    CHECK(dps(troopBuild("Summon Machine Guard", 20, {}, {"+50% Minion Critical Strike Damage"})) ==
          Approx(guard / (0.95 + 0.05 * 1.5) * (0.95 + 0.05 * 2.0)));

    // Command, one multiplier of +3% a point, settles where its return (13 a second, +7 for every whole 10 points) catches
    // up with the gains. It moves in 0.1 s ticks, return then gain, and shows the lower value two thirds of a tick (the
    // owner's recording, 2026-11-04): 5.5 a second holds none, 15 averages 8.9, 21 averages 18.3.
    CHECK(loadBuild(data, troopBuild("Summon Machine Guard", 20, {}, {"+ 5.5 Command per second"})).config.var("command") == 0.0);
    CHECK(dps(troopBuild("Summon Machine Guard", 20, {}, {"+ 15 Command per second"})) == Approx(guard * (1 + 0.03 * 8.9)).epsilon(0.002));
    CHECK(dps(troopBuild("Summon Machine Guard", 20, {}, {"+ 21 Command per second"})) == Approx(guard * (1 + 0.03 * 18.3)).epsilon(0.002));
    // The recording: 38 a second flickers 40, 36, 39, 36 and averages 37.6; 42 climbs past 40 and averages 46.9.
    CHECK(loadBuild(data, troopBuild("Summon Machine Guard", 20, {}, {"+ 38 Command per second"})).config.var("command").value_or(0.0) ==
          Approx(37.57).epsilon(0.005));
    CHECK(loadBuild(data, troopBuild("Summon Machine Guard", 20, {}, {"+ 42 Command per second"})).config.var("command").value_or(0.0) ==
          Approx(46.9).epsilon(0.005));
    CHECK(dps(troopBuild("Summon Machine Guard", 20, {}, {"+ 21 Command per second", "-90 Max Command"})) == Approx(guard * (1 + 0.03 * 8.67)).epsilon(0.002));

    // Mechanical Modification: half the troops (rounding up), +150% additional damage for each.
    const BuildState halved = loadBuild(data, troopBuild("Summon Machine Guard", 20, {"Mechanical Modification"}));
    CHECK(halved.main.minions.troops == 2);
    CHECK(calculateMainSkillDps(halved).dps == Approx(guard / 2 * 2.5));
    // At most 6 Synthetic Troops in a map.
    CHECK(loadBuild(data, troopBuild("Summon Machine Guard", 20, {}, {"+4 to Max Summonable Synthetic Troops"})).main.minions.troops == 6);

    // Grim Phantom: its Destructive Light Cannon (157%, cast speed 1) comes with each of your casts of the skill, High
    // Energy Beam (46%, 1.25) in between. Their Physical Damage is converted to Lightning, taken through the dummy's 30%
    // resistance and 30% non-Physical armor. At 0.5 recasts a second each phantom spends half its time on the Cannon.
    nlohmann::json phantomBuild = troopBuild("Summon Grim Phantom");
    phantomBuild["config"]["vars"]["troop skill casts per second"] = 0.5;
    const BuildState phantom = loadBuild(data, phantomBuild);
    REQUIRE(phantom.main.minions.skills.size() == 2);
    CHECK(calculateMainSkillDps(phantom).dps ==
          Approx(phantom.main.minions.troops * 300 * 0.7 * 0.7 * (0.95 + 0.05 * 1.5) * (0.5 * 1.57 + 0.5 * 1.25 * 0.46)));
    phantomBuild["config"]["vars"]["troop skill casts per second"] = 0.0;
    CHECK(dps(phantomBuild) == Approx(phantom.main.minions.troops * 1.25 * 300 * 0.46 * 0.7 * 0.7 * (0.95 + 0.05 * 1.5)));

    // A Module's affixes for its own minions: Damage Boost Program: Fire on Ratlin Stormer Captains, whose damage is Fire.
    nlohmann::json ratlin = troopBuild("Module: Ratlin Stormer Captain");
    const double plainRatlin = dps(ratlin);
    CHECK(plainRatlin > 0.0);
    ratlin["skills"]["active"][0]["module_affixes"] = {"Damage Boost Program: Fire"};
    CHECK(dps(ratlin) == Approx(plainRatlin * 1.15));
    ratlin["skills"]["active"][0]["module_affixes"] = {"Damage Boost Program: Cold"};
    CHECK(dps(ratlin) == Approx(plainRatlin));

    // Max Life, as any Life: base x increased x additional (the nearest troop's, for Spell Tangle).
    CHECK(loadBuild(data, troopBuild("Summon Machine Guard")).config.var("synthetic troop max life") == Approx(1500));
    CHECK(loadBuild(data, troopBuild("Summon Machine Guard", 20, {"Defense Form"}, {"+20% Minion Max Life"}))
              .config.var("synthetic troop max life") == Approx(1500 * 1.2 * 1.1475));

    // Full DPS: a second troop skill ticked adds its troops' damage.
    nlohmann::json both = troopBuild("Summon Machine Guard");
    both["skills"]["active"].push_back({{"name", "Summon Spider Tank"}, {"level", 20}, {"supports", nlohmann::json::array()}, {"full_dps", true}});
    nlohmann::json tank = troopBuild("Summon Spider Tank");
    const FullDpsResult full = calculateFullDps(data, both);
    CHECK(full.dps == Approx(dps(both) + dps(tank)));
}

TEST_CASE("Synthetic Troops, set 2: shotguns, cast buffs, Blitz Strike, resistance cuts, Minion Skill Level (owner, 2026-11-03)") {
    const GameData& data = gameData();
    auto troopBuild = [](const char* main, std::initializer_list<const char*> lines = {}) {
        nlohmann::json skill = {{"name", main}, {"level", 20}, {"supports", nlohmann::json::array()}};
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", main}, {"active", {skill}}}}, {"items", nlohmann::json::array()}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return build;
    };
    auto dps = [&](const nlohmann::json& build) { return calculateMainSkillDps(loadBuild(data, build)).dps; };
    const double crit = 0.95 + 0.05 * 1.5;
    const double fire = 0.7 * 0.7;   // the dummy's 30% resistance and 30% non-Physical armor

    // "+N Minion Skill Level" raises the skills that summon Minions (tlidb /cn/): Lv. 25 is x1.1^5.
    const double guard = 4 * (15.0 / 11) * 300 * 0.54 * 0.5 * crit;   // 1.43 a second in whole 1/15 s
    CHECK(dps(troopBuild("Summon Machine Guard", {"+5 Minion Skill Level"})) == Approx(guard * std::pow(1.1, 5)));
    // Your auras reach the troops (owner, 2026-11-07): Weapon Amplification Lv. 20, +35% additional Physical Damage.
    nlohmann::json amplified = troopBuild("Summon Machine Guard");
    amplified["skills"]["passive"] = {{{"name", "Weapon Amplification"}, {"level", 20}, {"supports", nlohmann::json::array()}}};
    CHECK(dps(amplified) == Approx(dps(troopBuild("Summon Machine Guard")) * 1.35));
    // Precise: Selfless cuts the aura only for you (owner, 2026-12-08): the troops take it in full, with its +26% Aura effect.
    amplified["skills"]["passive"][0]["supports"] = {{{"name", "Precise: Selfless"}, {"level", 20}}};
    CHECK(dps(amplified) == Approx(dps(troopBuild("Summon Machine Guard")) * (1.0 + 0.35 * 1.26)));

    // Ratlin Stormer Captain (all Fire): Blitz Strike every 8 s; Burst Hammer in between, its 3 waves hitting with the
    // Shotgun Effect (later ones at 36%), and the Burst Hammer after each Blitz Strike at +100%.
    const double hammers = (1.0 - 0.125 / 0.83) * 0.83;
    const double ratlin = 4 * 300 * crit * fire * (0.125 * 0.75 + hammers * 0.64 * (1 + 2 * 0.36) * (1 + 0.125 / hammers));
    CHECK(dps(troopBuild("Module: Ratlin Stormer Captain")) == Approx(ratlin));
    // A cut to the enemy's resistance is a debuff, so it reaches the troops: 30% becomes -5%.
    CHECK(dps(troopBuild("Module: Ratlin Stormer Captain", {"-35% Elemental Resistance for enemies within 20m"})) ==
          Approx(ratlin / 0.7 * 1.05));

    // Huge Ember Automaton: Searing Crush every 10 s gains "+50% additional damage dealt. Lasts 5 s", up half the time,
    // for both its skills.
    const double crushes = 0.1, strikes = (1.0 - 0.1 / 0.42) * 1.43;
    CHECK(dps(troopBuild("Module: Huge Ember Automaton")) ==
          Approx(4 * 300 * crit * fire * 1.25 * (crushes * 1.49 + strikes * 0.54)));
}

TEST_CASE("Synthetic Troops, set 3: Dark Gate's Command, halving after the cap, Double Damage, ailments (owner, 2026-11-03)") {
    const GameData& data = gameData();
    auto troopBuild = [](const char* main, std::initializer_list<const char*> supports = {},
                         std::initializer_list<const char*> lines = {}) {
        nlohmann::json skill = {{"name", main}, {"level", 20}, {"supports", nlohmann::json::array()}};
        for (const char* sup : supports) skill["supports"].push_back({{"name", sup}, {"level", 20}});
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", main}, {"active", {skill}}}}, {"items", nlohmann::json::array()}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return build;
    };
    auto dps = [&](const nlohmann::json& build) { return calculateMainSkillDps(loadBuild(data, build)).dps; };

    // Mechanical Modification halves after the map's cap: 4 + 4 troops are 6, then 3.
    CHECK(loadBuild(data, troopBuild("Summon Machine Guard", {"Mechanical Modification"}, {"+4 to Max Summonable Synthetic Troops"}))
              .main.minions.troops == 3);

    // Dark Gate's Euphoria "Gains 19.5 Command" once per its 5 s cooldown: Command falls back at 20 a second down to 10,
    // then 13 a second, in 0.1 s ticks: it averages about 1.95 over 5 s.
    nlohmann::json gate = troopBuild("Summon Machine Guard");
    gate["skills"]["active"].push_back({{"name", "Dark Gate"}, {"level", 20}, {"supports", nlohmann::json::array()}});
    CHECK(loadBuild(data, gate).config.var("command").value_or(0.0) == Approx(1.95).epsilon(0.01));

    // Double Damage, as yours: a 20% chance is x1.2.
    const double guard = dps(troopBuild("Summon Machine Guard"));
    CHECK(dps(troopBuild("Summon Machine Guard", {}, {"+20% chance for Minions to deal Double Damage"})) == Approx(guard * 1.2));

    // Ailments, as yours: Ratlin Stormer Captains landing many hits keep the one Ignite up, 10 Base Ignite Damage a
    // second through the dummy's 30% Fire Resistance.
    const double ratlin = dps(troopBuild("Module: Ratlin Stormer Captain"));
    CHECK(dps(troopBuild("Module: Ratlin Stormer Captain", {}, {"+30% Ignite chance for Minions", "Adds 10 - 10 Base Ignite Damage to Minions"})) ==
          Approx(ratlin + 10 * 0.7));
    // Lean Phantom's Sin of the Fallen (every 10 s) Wilts with its own "+100% Wilt Chance ... adds 5 - 5 Base Wilt
    // Damage": 4 troops x 0.1 a second x 1.5 s = 0.6 stacks of 5 Erosion a second.
    const SkillDpsResult lean = calculateMainSkillDps(loadBuild(data, troopBuild("Module: Lean Phantom")));
    REQUIRE(lean.ailments.size() == 1);
    CHECK(lean.ailments[0].name == "wilt");
    CHECK(lean.ailments[0].dps == Approx(0.6 * 5 * 0.7));
    // Flickering Shadow: +75% additional damage on an enemy something else keeps Wilted.
    nlohmann::json wilted = troopBuild("Module: Lean Phantom");
    wilted["config"]["flags"] = {"wilted"};
    CHECK(parseModLine("Removes 1 stack of Wilt and +75% additional damage for this skill when hitting a Wilted enemy").mods.at(0).value == 75.0);
    const double more = dps(wilted) / lean.dps;
    CHECK(more > 1.3);   // the module's other skill takes none of it
    CHECK(more < 1.75);
}

TEST_CASE("Synthetic Troops, set 4: recasts and resummons, Pyromania, Destructive Light Cannon's beams (owner, 2026-11-03)") {
    const GameData& data = gameData();
    auto troopBuild = [](const char* main, std::initializer_list<const char*> lines = {}) {
        nlohmann::json skill = {{"name", main}, {"level", 20}, {"supports", nlohmann::json::array()}};
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", main}, {"active", {skill}}}}, {"items", nlohmann::json::array()}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return build;
    };
    auto dps = [&](const nlohmann::json& build) { return calculateMainSkillDps(loadBuild(data, build)).dps; };
    const double crit = 0.95 + 0.05 * 1.5;
    const double fire = 0.7 * 0.7;   // the dummy's 30% resistance and 30% non-Physical armor

    // Summon Grim Phantom is cast on its 5 s cooldown (it summons the phantoms by itself): each phantom's Destructive
    // Light Cannon comes 0.2 times a second, High Energy Beam fills the rest.
    const BuildState phantom = loadBuild(data, troopBuild("Summon Grim Phantom"));
    const double cannon = 0.2 * 1.57, beam = 0.8 * 1.25 * 0.46;
    CHECK(calculateMainSkillDps(phantom).dps == Approx(phantom.main.minions.troops * 300 * fire * crit * (cannon + beam)));
    // "For every 1 Beam(s), this skill +21.5% additional damage": the phantoms' +2 Beams make it +43%, and add 2
    // beams to High Energy Beam, each at 30% (owner, 2026-12-29).
    CHECK(dps(troopBuild("Summon Grim Phantom", {"+2 Beams for minions summoned by this skill"})) ==
          Approx(phantom.main.minions.troops * 300 * fire * crit * (cannon * 1.43 + beam * 1.6)));

    // Without a recast the troops stay: Ratlin Stormer Captains use Blitz Strike every 8 s (set 2).
    const double hammerHit = 0.64 * (1 + 2 * 0.36);
    auto ratlin = [&](double blitz) {   // Blitz Strikes a second; Burst Hammers (0.83 a second) fill the rest
        const double hammers = (1.0 - blitz / 0.83) * 0.83;
        return 4 * 300 * crit * fire * (blitz * 0.75 + hammers * hammerHit * (1 + std::min(1.0, blitz / std::max(hammers, 1e-9))));
    };
    CHECK(dps(troopBuild("Module: Ratlin Stormer Captain")) == Approx(ratlin(0.125)));
    // Recast twice a second (Config "troop skill casts per second"), they are resummoned one at a time: each troop is new
    // every 2 s, its cooldown starting over, so it uses Blitz Strike once every 2 s.
    nlohmann::json recast = troopBuild("Module: Ratlin Stormer Captain");
    recast["config"]["vars"]["troop skill casts per second"] = 2.0;
    CHECK(dps(recast) == Approx(ratlin(0.5)));
    // Rally's +1 at a time: each troop is new every second, Blitz Strike as often as its 0.83 cast speed allows.
    recast["items"][0]["lines"].push_back("Synthetic Troop Minions summoned at a time +1");
    CHECK(dps(recast) == Approx(4 * 300 * crit * fire * 0.83 * 0.75));
    // An Activation Medium every 0.5 s, or Config "recast troop skills at cast speed", is held to the Module's own 4 s
    // cooldown (ASSUMED): each troop is new every 16 s, two Blitz Strikes a cycle, as often as without recasts.
    const char* rhythm = "Triggers the supported skill on the closest enemy within 20m every 0.5s";
    CHECK(dps(troopBuild("Module: Ratlin Stormer Captain", {rhythm})) == Approx(ratlin(0.125)));
    nlohmann::json fast = troopBuild("Module: Ratlin Stormer Captain");
    fast["config"]["flags"] = {"recast troop skills at cast speed"};
    CHECK(dps(fast) == Approx(ratlin(0.125)));
    // Moto's Order Calling cuts the Modules' cooldown to 0.1 s (owner, 2026-11-04): the 0.5 s Medium recasts it every
    // 0.5 s, each troop is new every 2 s and uses Blitz Strike once in that time.
    CHECK(dps(troopBuild("Module: Ratlin Stormer Captain", {rhythm, "The cooldown of Modularization Skills is reduced to 0.1s"})) ==
          Approx(ratlin(0.5)));
    // A Firebomb every 15 s becomes two every 16 s once Chief Machinists are resummoned every 16 s.
    const double machinist = dps(troopBuild("Module: Chief Machinist"));
    CHECK(dps(troopBuild("Module: Chief Machinist", {rhythm})) > machinist);

    // Chief Machinist: Firebomb every 15 s; Pyromania's Flame Terra in between deals 68% of Base Damage a second as
    // Persistent Fire Damage, through the dummy's resistance, without crit or armor.
    CHECK(machinist == Approx(4 * 300 * (1.0 / 15 * 0.73 * fire * crit + 0.68 * 0.7)));
}

// Spirit Magi: the same rules as Synthetic Troops (owner, 2026-11-04).
TEST_CASE("Legendary lines for every Minion reach only the minions (2026-11-06)") {
    const GameData& data = gameData();
    auto troops = [&](std::initializer_list<const char*> lines, std::optional<double> command = {}) {
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        nlohmann::json build = {{"name", "troops"},
                                {"skills", {{"main", "Summon Machine Guard"},
                                            {"active", {{{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                {"items", {ring}}};
        if (command) build["config"]["vars"]["command"] = *command;
        return calculateMainSkillDps(loadBuild(data, build)).dps;
    };
    for (const char* line : {"+40% Armor DMG Mitigation Penetration for Minions", "+30% Elemental and Erosion Resistance Penetration for Minions",
                             "+8% Cold Penetration for Minions", "Adds 30% of Physical Damage as Erosion Damage for Minions",
                             "Converts 100% of Minion Physical Damage to Erosion Damage",
                             "+40% additional damage for Minions when having at least 70 Command"}) {
        const ParseResult r = parseModLine(line, "test");
        INFO(line);
        REQUIRE(r.ok);
        REQUIRE_FALSE(r.inert);
        for (const Mod& mod : r.mods) CHECK((mod.requiredTags & bit(SkillTag::Minion)) != 0);
    }

    // Iron Nest: at the Command it names, not below it.
    const char* nest = "+40% additional damage for Minions when having at least 70 Command";
    CHECK(troops({nest}, 80.0) == Approx(troops({}, 80.0) * 1.4));
    CHECK(troops({nest}, 60.0) == Approx(troops({}, 60.0)));

    // Illusory Chimera's joined line is Decayed Mind's two lines.
    const ParseResult chimera = parseModLine("Converts 100% of Minion Physical Damage to Erosion Damage and adds 25% of Physical Damage as Erosion Damage for Minions", "test");
    REQUIRE(chimera.ok);
    REQUIRE_FALSE(chimera.inert);
    CHECK(chimera.mods.size() == 2);
    CHECK(troops({"Converts 100% of Minion Physical Damage to Erosion Damage and adds 25% of Physical Damage as Erosion Damage for Minions"}) ==
          Approx(troops({"Converts 100% of Minion Physical Damage to Erosion Damage", "Adds 25% of Physical Damage as Erosion Damage for Minions"})));

    // Troublemaker's rating is the Spirit Magi's.
    const ParseResult magi = parseModLine("+200 Spirit Magi Critical Strike Rating", "test");
    REQUIRE(magi.ok);
    CHECK(magi.mods.at(0).stat == "CritRating");
    CHECK((magi.mods.at(0).requiredTags & bit(SkillTag::SpiritMagus)) != 0);

    // Pale Mist's Embrace: 25% of Skill Area as Area Damage, with its cap.
    const ParseResult mist = parseModLine("25% of the increase/decrease on Skill Area is also applied to Area Damage, up to +125%", "test");
    REQUIRE(mist.ok);
    REQUIRE_FALSE(mist.inert);
    CHECK(mist.mods.at(0).value == Approx(25.0));
    const char* mistLine = "25% of the increase/decrease on Skill Area is also applied to Area Damage, up to +125%";
    const double area = skillWith("Test Terra", {"+40% Skill Area"}).dps;
    CHECK(skillWith("Test Terra", {"+40% Skill Area", mistLine}).dps == Approx(area * 1.10));
    CHECK(skillWith("Test Terra", {"+1000% Skill Area", mistLine}).dps == Approx(skillWith("Test Terra", {"+1000% Skill Area"}).dps * 2.25));
    const ParseResult branch = parseModLine("25% of the increase/decrease on Skill Area is also applied to Projectile Speed", "test");
    REQUIRE(branch.ok);
    REQUIRE_FALSE(branch.inert);
    CHECK(branch.mods.at(0).stat == "ProjectileSpeed");
}

TEST_CASE("Spirit Magi deal their skills' damage (owner, 2026-11-04)") {
    GameData data = attackData();
    data.minions = gameData().minions;
    for (const char* n : {"Summon Frost Magus", "Glacier Ripples", "Permafrost Cast", "Frost Release", "Summon Thunder Magus", "Lightning Star",
                          "Thunderlight Arrow", "Thundercloud Surge", "Summon Fire Magus", "Blazing Dance", "Blazing Incineration", "Blazing Spin",
                          "Summon Rock Magus", "Shattered Stone", "Rock Blast", "Gold Rush", "Elemental Duo", "Nourishment of Life",
                          "Ice Earthshaker", "Molten Rising", "Lightning Surge", "Towering Mountains", "World of Thorns"})
        data.skills[n] = *gameData().skill(n);
    auto magus = [&](const char* name, double growth, std::initializer_list<const char*> lines = {}, nlohmann::json supports = nlohmann::json::array(), int level = 20) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = name;
        build["skills"]["active"][0] = {{"name", name}, {"level", level}, {"supports", supports}};
        if (growth > 0.0) build["config"]["vars"]["spirit magus growth"] = growth;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(data, build));
    };
    auto said = [](const SkillDpsResult& r, const std::string& text) {
        return std::ranges::any_of(r.breakdown.sections.at("Troops"), [&](const std::string& l) { return l.find(text) != std::string::npos; });
    };
    // Stage 1: Frost Release every 10 s at 1.67 casts a second, Glacier Ripples (110%) in the time left at 1.25.
    const SkillDpsResult one = magus("Summon Frost Magus", 100.0);
    REQUIRE(one.dps > 0.0);
    CHECK(said(one, "Stage 1"));
    CHECK(said(one, "Enhanced Skill chance 0%"));
    CHECK(said(one, "Frost Release whenever ready"));
    // The Empower cycle (dummy clips, 2026-11-04, ASSUMED): whole uses fill the 10 s, then its cast: 13 x 0.8 + 0.6 = 11 s, and
    // 19 x 0.533 + 0.4 with 54% cast speed, whose 0.519 s uses round to 16 frames. Euphoria's 5 steps come to 255% over 13 hits.
    const double cycle = 11.0;
    CHECK(said(one, "(cooldown 10 s): 0.0909 a second"));
    CHECK(said(magus("Summon Frost Magus", 100.0, {"+54% Minion Cast Speed"}), "(cooldown 10 s): 0.0949 a second"));
    CHECK(said(one, "Euphoria: 13 uses a cycle take 255% of steps"));
    // The owner's dummy clips (2026-11-04): a hit is Base Damage x card %, so Lv. 16 (124, Shattered Stone 102%) against Lv. 20
    // (300, 107%); increased damage adds up (81%, then 27% more: 1.81 to 2.08).
    CHECK(magus("Summon Rock Magus", 100.0, {}, nlohmann::json::array(), 16).dps == Approx(magus("Summon Rock Magus", 100.0).dps * (124.0 * 102.0) / (300.0 * 107.0)));
    CHECK(magus("Summon Rock Magus", 100.0, {"+108% Minion Damage"}).dps == Approx(magus("Summon Rock Magus", 100.0, {"+81% Minion Damage"}).dps * 2.08 / 1.81));
    // Stage 2: 30% of the uses are Thunderlight Arrow (189%), 3 hits a proc less the one back-to-back procs share.
    const double thunderOne = magus("Summon Thunder Magus", 100.0).dps;
    CHECK(magus("Summon Thunder Magus", 200.0).dps == Approx(thunderOne * (0.7 * 232.0 + 0.3 * 189.0 * 2.7) / 232.0));
    // Stage 5: +50% additional damage on Stage 4.
    CHECK(magus("Summon Frost Magus", 500.0).dps == Approx(magus("Summon Frost Magus", 400.0).dps * 1.5));
    // A slate's conversion reaches them (2026-12-30), and Horn Ring's crits only with an Empower Skill of yours.
    CHECK(magus("Summon Rock Magus", 100.0, {"Converts 100% of Minion Physical Damage to Fire Damage(Max Active Divinity: 1)", "+50% Minion Fire Damage"}).dps >
          magus("Summon Rock Magus", 100.0, {"+50% Minion Fire Damage"}).dps);
    const char* horn = "+200% Critical Strike Rating and 100% Critical Strike Damage for Minions when casting an Empower Skill. Lasts for 6 s";
    CHECK(magus("Summon Thunder Magus", 100.0, {horn}).dps == Approx(thunderOne));
    // Growth starts at 100 and items add to it: +100 is Stage 2, +400 Stage 5; Config sets it.
    CHECK(said(magus("Summon Frost Magus", 0.0), "Stage 1"));
    CHECK(said(magus("Summon Frost Magus", 0.0, {"+100 initial Growth for Spirit Magi"}), "Stage 2"));
    CHECK(said(magus("Summon Frost Magus", 0.0, {"+400 initial Growth for Spirit Magi"}), "Stage 5"));
    CHECK(said(magus("Summon Frost Magus", 300.0, {"+400 initial Growth for Spirit Magi"}), "Stage 3"));
    // "For every 20 Growth ... +1% additional damage, up to +10% additional damage": 100 Growth is +5%, 500 stops at +10%.
    const char* perGrowth = "For every 20 Growth a Spirit Magus has, it deals +1% additional damage, up to +10% additional damage";
    CHECK(magus("Summon Frost Magus", 100.0, {perGrowth}).dps == Approx(one.dps * 1.05));
    CHECK(magus("Summon Frost Magus", 500.0, {perGrowth}).dps == Approx(magus("Summon Frost Magus", 500.0).dps * 1.1));
    // Spirit Magus and Minion Skill Level raise it, past Lv. 20 by the level multiplier.
    CHECK(said(magus("Summon Frost Magus", 100.0, {"+1 Spirit Magus Skill Level"}), "Lv. 21"));
    CHECK(said(magus("Summon Frost Magus", 100.0, {"+2 Minion Skill Level"}), "Lv. 22"));
    // The Summon card's tags count, not its minion skills' (owner, 2026-11-04): Lightning Star is an Attack.
    CHECK(said(magus("Summon Frost Magus", 100.0, {"+1 Spell Skill Level"}), "Lv. 21"));
    CHECK(said(magus("Summon Thunder Magus", 100.0, {"+1 Lightning Skill Level"}), "Lv. 21"));
    CHECK(said(magus("Summon Thunder Magus", 100.0, {"+1 Attack Skill Level"}), "Lv. 20"));
    // Thundercloud Surge's +35% additional Attack Speed, up 6 s of each 11 s cycle, is rounded to whole frames while it is up
    // and while it is down, then the rates averaged (owner, 2026-12-03, as Overload): Lightning Star 18 frames up and 24 down,
    // the Surge's own cast 14 and 18. Rounding the averaged speed gave 21 frames (1.36 hits a second at Lv. 16 against 1.41).
    {
        const double up = 6.0 / 11.0;
        const double star = up * 30.0 / 18.0 + (1.0 - up) * 1.25, surge = up * 30.0 / 14.0 + (1.0 - up) * 30.0 / 18.0;
        CHECK(magus("Summon Thunder Magus", 100.0, {}, nlohmann::json::array(), 16).magusUsesPerSecond ==
              Approx((1.0 - 1.0 / 11.0 / surge) * star + 1.0 / 11.0));
    }
    // Only the Magus' own lines reach it.
    CHECK(magus("Summon Frost Magus", 100.0, {"+30% additional Spirit Magus Skill Damage"}).dps == Approx(one.dps * 1.3));
    CHECK(magus("Summon Frost Magus", 100.0, {"+100% additional damage"}).dps == Approx(one.dps));
    CHECK(said(magus("Summon Frost Magus", 100.0, {"+50% chance for Spirit Magi to use an Enhanced Skill"}), "Enhanced Skill chance 50%"));
    // Enhanced Skill damage reaches only the Enhanced Skill.
    CHECK(magus("Summon Thunder Magus", 200.0, {"+100% additional Spirit Magus Enhanced Skill Damage and Ailment Damage dealt by Enhanced Skills"}).dps ==
          Approx(thunderOne * (0.7 * 232.0 + 0.3 * 378.0 * 2.7) / 232.0));
    // Nourishment (owner, 2026-11-04): +30% additional while any stack is left, whatever the count. A stack every 0.1 s, never
    // lost, is on every use; one every 5 s, always lost on the next use, on 1 use in 5 x 1.2727 a second.
    const char* nourishment = "Nourishment: When using a skill, +30% additional damage dealt by this skill. Lasts 15 s and stacks up to 10 time(s).";
    const double rockOne = magus("Summon Rock Magus", 100.0).dps;
    CHECK(magus("Summon Rock Magus", 100.0, {nourishment, "Grants 4 stack(s) of Nourishment to all Spirit Magi when using Trait Skills. Cooldown: 0.1 s"}).dps == Approx(rockOne * 1.3));
    CHECK(magus("Summon Rock Magus", 100.0, {nourishment, "Grants 1 stack(s) of Nourishment to all Spirit Magi when using Trait Skills. Cooldown: 5 s",
                                             "When a Spirit Magus casts a skill, +100% chance for it to lose 1 stack of Nourishment"}).dps ==
          Approx(rockOne * (1.0 + 0.3 / (5.0 * (10.4 / 11.0 * 1.25 + 1.0 / 11.0)))).epsilon(0.002));
    // Cooldown Recovery Speed shortens the gain: +100% makes it every 2.5 s.
    CHECK(said(magus("Summon Rock Magus", 100.0, {nourishment, "Grants 1 stack(s) of Nourishment to all Spirit Magi when using Trait Skills. Cooldown: 5 s",
                                                  "+100% Cooldown Recovery Speed"}), "every 2.5 s"));
    // Empower Effect and Origin Effect add to it (ASSUMED): 100% of +50% and 60% of +50%: x1.8.
    CHECK(magus("Summon Rock Magus", 100.0, {nourishment, "Grants 4 stack(s) of Nourishment to all Spirit Magi when using Trait Skills. Cooldown: 0.1 s",
                                             "100% of your Empower Skill Effect bonus is also applied to Spirit Magi's Nourishment", "+50% Empower Skill Effect",
                                             "60% of the bonus applied to Origin of Spirit Magus is also applied to Spirit Magi's Nourishment",
                                             "+50% Origin of Spirit Magus Effect"}).dps == Approx(rockOne * (1.0 + 0.3 * 1.8)));
    // Gentle Zephyr: no Nourishment bonus and Enhanced chance fixed at 0%.
    const SkillDpsResult zephyr = magus("Summon Rock Magus", 200.0, {nourishment, "Grants 4 stack(s) of Nourishment to all Spirit Magi when using Trait Skills. Cooldown: 0.1 s",
                                                                     "Spirit Magi do not lose Nourishment when casting non-Ultimates but do not gain Nourishment bonuses",
                                                                     "The chance for Spirit Magi to use an Enhanced Skill is fixed at 0%"});
    CHECK(zephyr.dps == Approx(rockOne));
    // Full Bloom (owner, 2026-11-04): Gentle Zephyr's Magus casts its Ultimate; 10 stacks x 14% take 8 s to 3.33 s, 5 whole uses of
    // 0.8 s. Hits: Molten Rising 4, Towering Mountains 2, Lightning Surge 8. 54% speed is +27% additional damage.
    auto bloom = [&](const char* name, std::initializer_list<const char*> more = {}) {
        std::vector<const char*> lines{nourishment, "Grants 4 stack(s) of Nourishment to all Spirit Magi when using Trait Skills. Cooldown: 5 s",
                                       "When a Spirit Magus casts a skill, +30% chance for it to lose 1 stack of Nourishment",
                                       "Spirit Magi do not lose Nourishment when casting non-Ultimates but do not gain Nourishment bonuses",
                                       "The chance for Spirit Magi to use an Enhanced Skill is fixed at 0%",
                                       "After gaining a total of 10 stacks of Nourishment, Spirit Magi enter Full Bloom for 12 s",
                                       "When a Spirit Magus casts the Ultimate while having Full Bloom, +14% additional Ultimate Cooldown Recovery Speed for every stack of Nourishment"};
        lines.insert(lines.end(), more);
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = name;
        build["skills"]["active"][0] = {{"name", name}, {"level", 20}, {"supports", nlohmann::json::array()}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(data, build));
    };
    const SkillDpsResult iceBloom = bloom("Summon Frost Magus");
    CHECK(said(iceBloom, "Ice Earthshaker whenever ready (cooldown 8 s): 0.25 a second"));
    CHECK(said(iceBloom, "Ice Earthshaker: 2064% of Base Damage"));
    CHECK(said(bloom("Summon Fire Magus"), "Molten Rising: 637% of Base Damage"));
    CHECK(said(bloom("Summon Fire Magus"), "4 hits a use"));
    CHECK(said(bloom("Summon Rock Magus"), "2 hits a use"));
    CHECK(said(bloom("Summon Thunder Magus"), "Lightning Surge: 301% of Base Damage"));
    CHECK(said(bloom("Summon Thunder Magus"), "8 hits a use"));
    CHECK(said(bloom("Summon Frost Magus", {"+54% Minion Cast Speed"}), "Full Bloom: +27.0% additional damage"));
    CHECK(!said(magus("Summon Frost Magus", 100.0), "Ice Earthshaker"));
    CHECK(bloom("Summon Frost Magus", {"+100% additional Spirit Magus Ultimate Damage and Ailment Damage dealt by Ultimate."}).dps > iceBloom.dps);
    // Queen Ant (2026-12-26): 0.25 Ultimates a second are 1 in the last 4 s, so one +3% on the Ultimate alone.
    const char* queenAnt = "+3% additional Ultimate Damage and Ailment Damage dealt by Ultimate (multiplies) for all Spirit Magi for every Ultimate used by a Spirit Magus recently. Stacks up to 3 time(s)";
    CHECK(bloom("Summon Frost Magus", {queenAnt}).dps == Approx(bloom("Summon Frost Magus", {"+3% additional Spirit Magus Ultimate Damage and Ailment Damage dealt by Ultimate"}).dps));
    // Talons of Abyss' second line, at Growth 100: two steps of 40.
    CHECK(said(bloom("Summon Frost Magus", {"For every 40 Growth a Spirit Magus has, it +1% additional Ultimate Attack and Cast Speed"}), "Ice Earthshaker"));
    // Socialite: a second Magus, and with Elemental Duo a third, the map's cap raised to 3.
    const char* socialite[2] = {"+1 to Max Spirit Magi In Map", "Max Summonable Spirit Magi of Spirit Magus Skills +1"};
    CHECK(magus("Summon Rock Magus", 100.0, {socialite[0], socialite[1]}).dps == Approx(rockOne * 2.0));
    CHECK(magus("Summon Rock Magus", 100.0, {socialite[0], socialite[1]}, {{{"name", "Elemental Duo"}}}).dps == Approx(rockOne * 3.0 * 1.25));
    // World Within: the Magus' own element, 1% a point up to its cap; Armor for Rock.
    const char* within = "For every 1% Fire, Cold, Lightning Resistance, or Erosion Resistance, or every 500 Armor, +1% chance for the corresponding Spirit Magi to use an Enhanced Skill, up to +28%";
    CHECK(said(magus("Summon Frost Magus", 100.0, {within, "+10% Cold Resistance", "+40% Fire Resistance"}), "Enhanced Skill chance 10%"));
    CHECK(said(magus("Summon Frost Magus", 100.0, {within, "+40% Cold Resistance"}), "Enhanced Skill chance 28%"));
    CHECK(said(magus("Summon Rock Magus", 100.0, {within, "+5000 Armor"}), "Enhanced Skill chance 10%"));
    // Elemental Duo: a second Magus and +25% additional damage.
    CHECK(magus("Summon Frost Magus", 100.0, {}, {{{"name", "Elemental Duo"}}}).dps == Approx(one.dps * 2.5));
    // Thunder: an Empower buff on speed, no damage of its own, Physical converted to Lightning.
    const SkillDpsResult thunder = magus("Summon Thunder Magus", 100.0);
    CHECK(thunder.dps > 0.0);
    CHECK(said(thunder, "Thundercloud Surge buff"));
    // Rock: Rock Blast lands 6 strikes of 47% a use at half the card's speed (the owner's clip), so 1.25 uses a second as
    // Shattered Stone: Stage 2 against Stage 1 is the 30% of uses at 5.1 strikes (6, less the 3 of a shared use) in place of 107%.
    CHECK(magus("Summon Rock Magus", 200.0).dps == Approx(magus("Summon Rock Magus", 100.0).dps * (0.7 * 107.0 + 0.3 * 47.0 * 5.1) / 107.0));
    // Permafrost Cast and Blazing Incineration: 2 hits a proc, 1.7 a use at 30%.
    CHECK(said(magus("Summon Frost Magus", 200.0), "Permafrost Cast: 300% of Base Damage"));
    CHECK(said(magus("Summon Frost Magus", 200.0), "1.7 hits a use"));
    // Gold Rush: +6% for each of the Elite dummy's 5 enemies, up 6 s of each cycle, against 1 enemy.
    {
        nlohmann::json rock = attackBuild(false, false);
        rock["skills"]["main"] = "Summon Rock Magus";
        rock["skills"]["active"][0] = {{"name", "Summon Rock Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        const double elite = calculateMainSkillDps(loadBuild(data, rock)).dps;
        rock["config"]["vars"]["enemy count"] = 1.0;
        CHECK(elite == Approx(calculateMainSkillDps(loadBuild(data, rock)).dps * (1.0 + 0.3 * 6.0 / cycle) / (1.0 + 0.06 * 6.0 / cycle)));
    }
    // The Sheet's Empower Skill Effect (owner, 2026-11-22: not on the in-game sheet), for a Magus with an Empower Skill.
    {
        const SkillDpsResult empowered = magus("Summon Rock Magus", 100.0, {"Spirit Magi +30% additional Empower Skill Effect"});
        REQUIRE(sheetRow(empowered, "Additional Empower Skill Effect"));
        CHECK(sheetRow(empowered, "Additional Empower Skill Effect")->value == "30%");
        CHECK(sheetRow(empowered, "Additional Empower Skill Effect")->group == "Not on the in-game sheet");
        CHECK_FALSE(sheetRow(magus("Summon Rock Magus", 100.0), "Additional Empower Skill Effect"));
    }
    // Fire: Blazing Spin's Persistent damage for the 6 s of each cycle.
    CHECK(said(magus("Summon Fire Magus", 100.0), "Blazing Spin: 136% of Base Damage a second"));
    // Double and Triple Casting (owner's clip, 2026-12-04: 3 to 6 hits a use): each back-to-back cast doubles on its chance
    // and a double triples on its own, with no time added: 1 + 0.5 x 1.3 = 1.65 castings, so 1.7 x 1.65 hits a use.
    {
        const SkillDpsResult fire = magus("Summon Fire Magus", 200.0);
        const SkillDpsResult doubled = magus("Summon Fire Magus", 200.0,
            {"+20% double casting chance for Minions summoned by the supported skill",
             "When a Minion summoned by the supported skill casts an Enhanced Skill, +30% chance to trigger double casting, which makes the skill generate 2 consecutive explosions",
             "When triggering double casting, +30% chance to trigger triple casting"});
        CHECK(said(doubled, "1.65 castings an Enhanced cast"));
        CHECK(said(doubled, "2.8 hits a use"));
        CHECK(doubled.castsPerSecond == Approx(fire.castsPerSecond));
        CHECK(doubled.dps > fire.dps);
        // Wicked Spirit, per casting landed (owner, 2026-12-04): 15 x (0.5 x 0.7 x 2 x 2 + 0.5 x 0.3 x 3 x 3) / 1.65 = +25%.
        const SkillDpsResult wicked = magus("Summon Fire Magus", 200.0,
            {"+20% double casting chance for Minions summoned by the supported skill",
             "When a Minion summoned by the supported skill casts an Enhanced Skill, +30% chance to trigger double casting, which makes the skill generate 2 consecutive explosions",
             "When triggering double casting, +30% chance to trigger triple casting",
             "When a Minion summoned by the supported skill triggers double casting, the skill +15% additional Critical Strike Damage for each casting"});
        CHECK(said(wicked, "Wicked Spirit: +25.0% additional Critical Strike Damage"));
        CHECK(wicked.dps > doubled.dps);
    }

    // In a Passive slot, ticked for Full DPS, it is one more part.
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["passive"] = {{{"name", "Summon Frost Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}}};
    CHECK(calculateFullDps(data, build).parts.size() == 1);
    build["skills"]["passive"][0]["full_dps"] = true;
    const FullDpsResult full = calculateFullDps(data, build);
    REQUIRE(full.parts.size() == 2);
    CHECK(full.parts[1].dps > 0.0);

    // An Empower Skill's Growth: Nourishment of Life's 107.5 at Lv. 20 is Stage 2 for its 6 s of each 10 s, and it drops
    // back to Stage 1 after: the DPS of each, by the time.
    nlohmann::json nourished = attackBuild(false, false);
    nourished["skills"]["main"] = "Summon Frost Magus";
    nourished["skills"]["active"][0] = {{"name", "Summon Frost Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}};
    nourished["skills"]["active"][1] = {{"name", "Nourishment of Life"}, {"level", 20}, {"supports", nlohmann::json::array()}};
    const SkillDpsResult nourishedDps = calculateMainSkillDps(loadBuild(data, nourished));
    CHECK(said(nourishedDps, "Empower Growth up 60% of the time"));
    CHECK(nourishedDps.dps == Approx(0.6 * magus("Summon Frost Magus", 207.5).dps + 0.4 * one.dps));
    // A Config Growth holds it.
    nourished["config"]["vars"]["spirit magus growth"] = 100.0;
    CHECK(calculateMainSkillDps(loadBuild(data, nourished)).dps == Approx(one.dps));

    // Iris's Active slot: the Origin counts for your own skill as in a Passive slot.
    nlohmann::json passive = attackBuild(false, false);
    passive["skills"]["passive"] = {{{"name", "Summon Fire Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}}};
    nlohmann::json activeSlot = attackBuild(false, false);
    activeSlot["skills"]["active"][1] = {{"name", "Summon Fire Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}};
    auto rating = [&](const nlohmann::json& j) {
        const BuildState state = loadBuild(data, j);
        return state.mods.sum(ModType::Base, {"CritRating"}, EvalContext{bit(SkillTag::Attack) | bit(SkillTag::Spell), 0, &state.config});
    };
    CHECK(rating(passive) > rating(attackBuild(false, false)));
    CHECK(rating(activeSlot) == Approx(rating(passive)));
}

TEST_CASE("Spirit Magus Ultimate and Enhanced Skill damage lines (2026-11-07)") {
    for (const auto& [line, type, tag] : {std::tuple{"+81% Spirit Magus Ultimate Damage and Ailment Damage dealt by Ultimate.", ModType::Increased, SkillTag::Ultimate},
                                          {"+(10–13)% additional Spirit Magus Ultimate Damage and Ailment Damage dealt by Ultimate", ModType::Additional, SkillTag::Ultimate},
                                          {"+12% additional Spirit Magus Enhanced Skill Damage and Ailment Damage dealt by Enhanced Skills", ModType::Additional,
                                           SkillTag::EnhancedSkill}}) {
        const ParseResult p = parseModLine(line, "test");
        REQUIRE(p.ok);
        REQUIRE_FALSE(p.inert);
        CHECK(p.mods.at(0).type == type);
        CHECK((p.mods.at(0).requiredTags & bit(tag)) != 0);
        CHECK((p.mods.at(0).requiredTags & bit(SkillTag::Minion)) != 0);
    }
}

TEST_CASE("Spirit Magi in the map share one cap (owner, 2026-11-07)") {
    GameData data = attackData();
    data.minions = gameData().minions;
    for (const char* n : {"Summon Rock Magus", "Shattered Stone", "Rock Blast", "Gold Rush", "Summon Erosion Magus", "Scattered Mud",
                          "Bleak Grass", "Withering Payback"})
        data.skills[n] = *gameData().skill(n);
    // Rock in an Active slot, Erosion in a Passive one; both can summon 2.
    auto load = [&](std::vector<const char*> lines, int rockOut = -1, int erosionOut = -1) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Summon Rock Magus";
        build["skills"]["active"][0] = {{"name", "Summon Rock Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        build["skills"]["passive"] = {{{"name", "Summon Erosion Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}}};
        if (rockOut >= 0) build["skills"]["active"][0]["magi_out"] = rockOut;
        if (erosionOut >= 0) build["skills"]["passive"][0]["magi_out"] = erosionOut;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Max Summonable Spirit Magi of Spirit Magus Skills +1"}}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return loadBuild(data, build);
    };
    using Out = std::vector<std::pair<std::string, int>>;
    // 2 in the map: the first skill in slot order takes both.
    const BuildState two = load({});
    CHECK(two.magi.cap == 2);
    CHECK(two.magi.inMap == Out{{"Summon Rock Magus", 2}, {"Summon Erosion Magus", 0}});
    CHECK(two.main.minions.troops == 2);
    CHECK(two.config.var("spirit magi") == Approx(2.0));
    // The Alchemist legendary's +1: the third goes to Erosion.
    const BuildState three = load({"+1 to Max Spirit Magi In Map", "-40% additional Spirit Magus Skill Damage"});
    CHECK(three.magi.cap == 3);
    CHECK(three.magi.inMap == Out{{"Summon Rock Magus", 2}, {"Summon Erosion Magus", 1}});
    CHECK(three.config.var("spirit magi") == Approx(3.0));
    // Your choice: 1 Rock leaves room for an Erosion; more than a skill can summon or than fits stays within both.
    CHECK(load({}, 1).magi.inMap == Out{{"Summon Rock Magus", 1}, {"Summon Erosion Magus", 1}});
    CHECK(load({}, 0, 3).magi.inMap == Out{{"Summon Rock Magus", 0}, {"Summon Erosion Magus", 2}});
    CHECK(calculateMainSkillDps(load({}, 1)).dps == Approx(calculateMainSkillDps(two).dps / 2.0));
    CHECK(calculateMainSkillDps(load({}, 0)).dps == Approx(0.0));
}

TEST_CASE("A Spirit Magus in an Active slot is a Passive skill; your auras reach the Magi (owner, 2026-11-07)") {
    GameData data = attackData();
    data.minions = gameData().minions;
    for (const char* n : {"Summon Rock Magus", "Shattered Stone", "Rock Blast", "Gold Rush", "Towering Mountains", "Weapon Amplification"})
        data.skills[n] = *gameData().skill(n);
    auto load = [&](std::vector<const char*> lines, bool aura = false) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Summon Rock Magus";
        build["skills"]["active"][0] = {{"name", "Summon Rock Magus"}, {"level", 13}, {"supports", nlohmann::json::array()}};
        build["skills"]["passive"] = nlohmann::json::array();
        if (aura) build["skills"]["passive"].push_back({{"name", "Weapon Amplification"}, {"level", 20}, {"supports", nlohmann::json::array()}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return loadBuild(data, build);
    };
    // The game's tooltip: Lv. 13+5 with Lady's Tears' "+1 Passive Skill Level" among the five.
    CHECK(load({"+1 Passive Skill Level"}).main.level == load({}).main.level + 1);
    CHECK(load({"+1 Active Skill Level"}).main.level == load({}).main.level);
    // Weapon Amplification's "you and allies": +35% additional Physical Damage (Lv. 20) on the Rock Magus' Physical hits.
    CHECK(calculateMainSkillDps(load({}, true)).dps == Approx(calculateMainSkillDps(load({})).dps * 1.35));
}

TEST_CASE("Synthetic Troop and Spirit Magus sheets: each minion skill's rows and sources (owner, 2026-11-07)") {
    const GameData& data = gameData();
    auto build = [](const char* main, std::initializer_list<const char*> lines, nlohmann::json vars = nlohmann::json::object()) {
        nlohmann::json b = {{"name", "minion sheet"},
                            {"skills", {{"main", main}, {"active", {{{"name", main}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                            {"items", nlohmann::json::array()},
                            {"config", {{"vars", vars}}}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        b["items"].push_back(ring);
        return b;
    };
    auto row = [](const SkillDpsResult& r, const std::string& group, const std::string& name) -> const SheetStat* {
        for (const SheetStat& s : r.sheet)
            if (s.group == group && s.name == name) return &s;
        return nullptr;
    };
    auto fromRing = [](const SheetStat* s) {
        return s && std::ranges::any_of(s->sources, [](const SheetSource& x) { return x.source.find("Test Ring") != std::string::npos; });
    };

    // Machine Guard: 4 troops using Overpower, the minion table's 500 rating (5%) and x1.5 crit damage.
    const SkillDpsResult guard = calculateMainSkillDps(loadBuild(data, build("Summon Machine Guard",
        {"+20% Minion Damage", "+50% Minion Critical Strike Damage", "+100% damage"})));
    REQUIRE(!guard.sheet.empty());
    CHECK(row(guard, "Overall", "Synthetic Troop DPS"));
    REQUIRE(row(guard, "Overall", "Synthetic Troops"));
    CHECK(row(guard, "Overall", "Synthetic Troops")->value == "4");
    const SheetStat* bonus = row(guard, "Overpower", "Damage Bonus");
    REQUIRE(bonus);
    CHECK(bonus->value == "20%");   // your own "+100% damage" names no Minions: it does not reach them
    CHECK(fromRing(bonus));
    CHECK(bonus->sources.size() == 1);
    const SheetStat* uses = row(guard, "Overpower", "Uses per second");
    REQUIRE(uses);
    CHECK(uses->value == "1.36 /s");   // 1.43 a second in whole 1/15 s: 11 ticks
    const auto crit = std::ranges::find_if(guard.sheet, [](const SheetStat& s) { return s.group == "Overpower" && s.name.ends_with("Critical Strike Chance"); });
    REQUIRE(crit != guard.sheet.end());
    CHECK(crit->value == "5.00%");
    const auto critDamage = std::ranges::find_if(guard.sheet, [](const SheetStat& s) { return s.group == "Overpower" && s.name.ends_with("Critical Strike Damage"); });
    REQUIRE(critDamage != guard.sheet.end());
    CHECK(critDamage->value == "200%");
    CHECK(fromRing(&*critDamage));
    CHECK_FALSE(row(guard, "Overpower", "Additional damage on Critical Strike"));
    // "+20% additional damage on Critical Strike" is a row of its own, not in Critical Strike Damage, as in game (owner,
    // 2027-01-01: 409% on the sheet with the line on the weapon).
    nlohmann::json armed = build("Summon Machine Guard", {"+50% Minion Critical Strike Damage", "Minions gain the Main-Hand Weapon's bonuses."});
    armed["items"].push_back({{"slot", "Main Hand"}, {"name", "Test Wand"}, {"type", "Wand"},
                              {"lines", {"100 - 200 Physical Damage", "500 Critical Strike Rating", "1.5 Attack Speed",
                                         "+20% additional damage on Critical Strike"}}});
    const SkillDpsResult onCrit = calculateMainSkillDps(loadBuild(data, armed));
    const SheetStat* multiplier = row(onCrit, "Overpower", "Additional damage on Critical Strike");
    REQUIRE(multiplier);
    CHECK(multiplier->value == "20%");
    CHECK(onCrit.critMultiplier == Approx(2.4));   // what a crit deals has both
    REQUIRE(row(onCrit, "Overpower", critDamage->name.c_str()));
    CHECK(row(onCrit, "Overpower", critDamage->name.c_str())->value == "200%");
    // Rows the build has nothing for are left out.
    CHECK_FALSE(row(guard, "Overpower", "Fire Penetration"));

    // A Spirit Magus: Stage 2 from Growth 200, its 30% Enhanced Skill Chance.
    const SkillDpsResult rock = calculateMainSkillDps(loadBuild(data, build("Summon Rock Magus", {}, {{"spirit magus growth", 200.0}})));
    CHECK(row(rock, "Overall", "Spirit Magus DPS"));
    REQUIRE(row(rock, "Overall", "Stage"));
    CHECK(row(rock, "Overall", "Stage")->value == "2");
    REQUIRE(row(rock, "Overall", "Enhanced Skill Chance"));
    CHECK(row(rock, "Overall", "Enhanced Skill Chance")->value == "30%");
    CHECK(row(rock, "Shattered Stone", "Uses per second"));
    CHECK(row(rock, "Shattered Stone", "Average hit"));

    // Attributes (2026-12-06): the minion skills' main stats (their damage reads yours) and those their lines read.
    auto attributes = [&](const SkillDpsResult& r) {
        std::string out;
        for (const char* a : {"Strength", "Dexterity", "Intelligence"})
            if (row(r, "Overall", a)) out += std::string(a) + " ";
        return out;
    };
    CHECK(attributes(guard) == "Strength Intelligence ");   // Overpower's main stats
    const SkillDpsResult reads = calculateMainSkillDps(loadBuild(data, build("Summon Machine Guard",
        {"+20% Minion Damage", "+50% Minion Critical Strike Damage", "+100% damage", "+1% Minion Physical Damage per 12 Dexterity"})));
    CHECK(attributes(reads) == "Strength Dexterity Intelligence ");
}

TEST_CASE("Synthetic Troops attack in whole 1/15 s steps (owner's Spider Tank clips, 2026-11-10)") {
    // Aimed Shot, 1.43 a second at base, takes 1 / its speed rounded up to whole 1/15 s. The owner's clips: one shot every
    // 8 frames at 164% with Quick Decision, at 164% and at 141% with it; 10 at 141%; 12 at 102%; 6 at 188% with it.
    const GameData& data = gameData();
    auto uses = [&](double increased, bool quickDecision) {
        nlohmann::json skill = {{"name", "Summon Spider Tank"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        if (quickDecision) skill["supports"].push_back({{"name", "Quick Decision"}, {"level", 17}});   // +23% additional
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", "Summon Spider Tank"}, {"active", {skill}}}},
                                {"items", nlohmann::json::array()}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {std::format("+{}% Minion Attack and Cast Speed", increased)}}});
        const SkillDpsResult r = calculateMainSkillDps(loadBuild(data, build));
        for (const SheetStat& s : r.sheet)
            if (s.group == "Aimed Shot" && s.name == "Uses per second") return s.value;
        return std::string("none");
    };
    CHECK(uses(164, true) == "3.75 /s");    // 4.64 a second: 3.2 ticks -> 4, 8 frames
    CHECK(uses(164, false) == "3.75 /s");   // 3.78: 3.97 -> 4
    CHECK(uses(141, false) == "3.00 /s");   // 3.45: 4.35 -> 5, 10 frames
    CHECK(uses(141, true) == "3.75 /s");    // 4.24: 3.54 -> 4
    CHECK(uses(102, false) == "2.50 /s");   // 2.89: 5.19 -> 6, 12 frames
    CHECK(uses(188, true) == "5.00 /s");    // 5.07: 2.96 -> 3, 6 frames
}

TEST_CASE("Overload's speed and damage come together: the troops' average is its uptime's (owner's Moto1 run, 2026-11-10)") {
    // Order Calling with Dark Gate on its 5 s cooldown: Overload up 4 s of every 15, +60% additional damage, and +20%
    // speed while up (1.43 a second is 11 ticks of 1/15 s down, 1.72 is 9 up). The faster uses come with the damage, so
    // the troops deal the uptime's average of up and down, not the average speed times the average damage.
    const GameData& data = gameData();
    auto dps = [&](bool speed, std::optional<double> held) {
        nlohmann::json build = {{"name", "troops"}, {"items", nlohmann::json::array()},
                                {"skills", {{"main", "Summon Machine Guard"}, {"active", nlohmann::json::array()}}}};
        build["skills"]["active"].push_back({{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}});
        build["skills"]["active"].push_back({{"name", "Dark Gate"}, {"level", 20}, {"supports", nlohmann::json::array()}});
        nlohmann::json lines = {"Within 4 s after a Summon Skill is cast, all your Minions will gain Overload. Cooldown: 12 s",
                                "Overload grants +60% additional damage"};
        if (speed) lines.push_back("Minions +20% Attack and Cast Speed when they have Overload");
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        if (held) build["config"]["vars"]["overload up"] = *held;
        return calculateMainSkillDps(loadBuild(data, build)).dps;
    };
    const double up = (dps(false, std::nullopt) / dps(false, 0.0) - 1.0) / 0.6;   // the uptime, from the damage alone
    CHECK(up == Approx(4.0 / 15.0).epsilon(0.02));
    CHECK(dps(true, 1.0) / dps(true, 0.0) == Approx(1.6 * 11 / 9));
    CHECK(dps(true, std::nullopt) == Approx((1.0 - up) * dps(true, 0.0) + up * dps(true, 1.0)));
    // The Sheet's Overload Effect (owner, 2026-11-22: not on the in-game sheet), only with Overload's damage.
    nlohmann::json build = {{"name", "troops"}, {"items", nlohmann::json::array()},
                            {"skills", {{"main", "Summon Machine Guard"}, {"active", nlohmann::json::array()}}}};
    build["skills"]["active"].push_back({{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}});
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+30% Overload Effect"}}});
    CHECK_FALSE(sheetRow(calculateMainSkillDps(loadBuild(data, build)), "Overload Effect"));
    build["items"][0]["lines"].push_back("Overload grants +60% additional damage");
    const SkillDpsResult overload = calculateMainSkillDps(loadBuild(data, build));
    REQUIRE(sheetRow(overload, "Overload Effect"));
    CHECK(sheetRow(overload, "Overload Effect")->value == "30%");
}

TEST_CASE("Command through the fight: the troops' DPS is the average at each moment's Command (owner, 2026-11-10)") {
    // 21 Command a second averages 18.3, moving above and below it (its 0.1 s ticks). +0.55% speed for every whole 2
    // Command lifts Overpower (1.43 a second) past 1.5 from 18 (+4.95%): 10 ticks of 1/15 s in place of 11. Held at the
    // average the troops always have it; through the fight they lose it whenever Command is under 18.
    const GameData& data = gameData();
    auto make = [](std::initializer_list<const char*> lines, std::optional<double> command) {
        nlohmann::json skill = {{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        nlohmann::json build = {{"name", "troops"}, {"items", nlohmann::json::array()},
                                {"skills", {{"main", "Summon Machine Guard"}, {"active", {skill}}}}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (command) build["config"]["vars"]["command"] = *command;
        return build;
    };
    auto dps = [&](std::initializer_list<const char*> lines, std::optional<double> command) {
        return calculateMainSkillDps(loadBuild(data, make(lines, command))).dps;
    };
    const char* gains = "+ 21 Command per second";
    const char* speed = "+0.55% Minion Attack and Cast Speed for every 2 Command owned";
    const double average = loadBuild(data, make({gains}, std::nullopt)).config.var("command").value_or(0.0);
    REQUIRE(average == Approx(18.3).epsilon(0.005));
    // Without a step, Command's damage is a straight line: the fight's average is the build at the average Command.
    CHECK(dps({gains}, std::nullopt) == Approx(dps({gains}, average)).epsilon(0.002));
    // With the step: less than at the average, more than just under 18 the whole time.
    const double fight = dps({gains, speed}, std::nullopt);
    CHECK(dps({gains, speed}, average) / dps({gains, speed}, 17.99) == Approx(11.0 / 10 * (1 + 0.03 * 18.3) / (1 + 0.03 * 17.99)));
    CHECK(fight < dps({gains, speed}, average) * 0.99);
    CHECK(fight > dps({gains, speed}, 17.99));
}

TEST_CASE("Spirit Magi cast in whole frames, rounded up (owner's Fire Magus clips, 2026-11-10)") {
    // Blazing Dance, 1.25 a second at base: one every 13 frames at 96%, 15 at 69%, 16 at 57%, 17 at 48% and 10 at 108% with
    // Quick Decision (12.2, 14.2, 15.3, 16.2 and 9.4 frames unrounded): its time rounded up to whole 1/30 s.
    const GameData& data = gameData();
    auto speed = [&](double increased, bool quickDecision) {
        nlohmann::json skill = {{"name", "Summon Fire Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        if (quickDecision) skill["supports"].push_back({{"name", "Quick Decision"}, {"level", 17}});   // +23% additional
        nlohmann::json build = {{"name", "magus"}, {"skills", {{"main", "Summon Fire Magus"}, {"active", {skill}}}},
                                {"items", nlohmann::json::array()}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {std::format("+{}% Minion Cast Speed", increased)}}});
        const SkillDpsResult r = calculateMainSkillDps(loadBuild(data, build));
        for (const SheetStat& s : r.sheet)
            if (s.group == "Blazing Dance" && s.name == "Uses per second")
                for (const SheetSource& x : s.sources)
                    if (x.source.ends_with("Speed with its bonuses")) return x.value;
        return std::string("none");
    };
    CHECK(speed(96, false) == "2.31 /s");   // 30 / 13
    CHECK(speed(69, false) == "2.00 /s");   // 30 / 15
    CHECK(speed(57, false) == "1.88 /s");   // 30 / 16
    CHECK(speed(48, false) == "1.76 /s");   // 30 / 17
    CHECK(speed(108, true) == "3.00 /s");   // 30 / 10
}

// Moto's Charge Calling (owner, 2026-11-10; docs/review/moto-charge-calling-questions.md 1-8): troops only explode, once
// each per summon, 115% of Base Damage as one Physical hit; new troops come with the troop skill's casts (Fuel War with
// War: every 0.1 s), each cast filling its "at a time" count, +1 with Charge Calling.
TEST_CASE("Charge Calling: Self-Destruct, one explosion per troop summoned, Fuel War with War") {
    const GameData& data = gameData();
    const char* calling = "Allows you to click the Trait Skill to gain Charge Calling for 6 s. Cooldown: 6 s";
    const char* atATime = "During Charge Calling, Synthetic Troop Minions summoned at a time +1 . All Synthetic Troop Minions will "
                          "activate Self-Destruct Protocol and Charge at the enemy in the next 1 s, self-destructing upon colliding "
                          "with an enemy or being defeated to deal Physical Attack Damage to enemies within the area";
    const char* fuel = "Triggers the Main Summon Skill on the closest enemy within 20m every 0.1 s";
    auto troopBuild = [](std::initializer_list<const char*> lines, const nlohmann::json& vars = nlohmann::json::object()) {
        nlohmann::json skill = {{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", "Summon Machine Guard"}, {"active", {skill}}}},
                                {"items", nlohmann::json::array()}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        build["config"]["vars"] = vars;
        if (!vars.contains("self-destruct seconds")) build["config"]["vars"]["self-destruct seconds"] = 0.0;   // the timing has its own test
        return build;
    };
    const double crit = 0.95 + 0.05 * 1.5;
    const BuildState guards = loadBuild(data, troopBuild({calling, atATime, fuel}));
    REQUIRE(guards.main.minions.skills.size() == 1);
    CHECK(guards.main.minions.skills[0].name == "Self-Destruct");
    const double troops = guards.main.minions.troops;
    // Exploding at once: Fuel War's 10 casts a second x 2 at a time = 20 explosions a second,
    // each 115% of 300, half taken by the dummy's armor.
    const double each = 300 * 1.15 * 0.5 * crit;
    CHECK(calculateMainSkillDps(guards).dps == Approx(20.0 * each));
    // Quantum Convergence (owner, 2027-01-01): each exploding troop is a new one at full Life, so the Life its line consumes adds nothing.
    const char* consumes = "Consumes 10% of current Life when Synthetic Troop Minions use skills";
    const char* lost = "For every 5% Life lost by a Synthetic Troop Minion in the last second, +10% additional damage. Stacks up to 13 time(s)";
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime, fuel, consumes, lost}))).dps == Approx(20.0 * each));
    // Spider Egg (owner's clip, 2027-01-01): 2 parts a explosion, each another hit at half damage; +1 Split Quantity a third.
    const char* egg = "After Minions summoned by the supported skill activate Self-Destruct Protocol and self-destruct, they will split into "
                      "2 part(s) and explode again upon landing. The Quantity is affected by Split Quantity";
    const char* half = "After Projectiles generated from the Self-Destruction split, -50% additional damage for the effects of these Projectiles";
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime, fuel, egg, half}))).dps == Approx(2.0 * 20.0 * each));
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime, fuel, egg, half, "+1 Split Quantity"}))).dps == Approx(2.5 * 20.0 * each));
    // Grim Phantoms (owner and clips, 2027-01-01): by themselves every second and a frame, Fuel War with War or not, as many as
    // come at a time (three with Rally too), one with Machine Lord. Flicker: +2.05% for
    // each metre they Blink, 2 m from beside the dummy, 3 m less than your distance from further off; Cooldown Recovery Speed shortens the second.
    auto phantoms = [&](std::initializer_list<const char*> lines, double metres = 2.7) {
        nlohmann::json b = troopBuild(lines, {{"metres from the dummy", metres}});
        b["skills"]["main"] = b["skills"]["active"][0]["name"] = "Summon Grim Phantom";
        return calculateMainSkillDps(loadBuild(data, b)).dps;
    };
    const double phantom = phantoms({calling, atATime});
    REQUIRE(phantom > 0.0);
    CHECK(phantoms({calling, atATime, fuel}) == Approx(phantom));
    CHECK(phantoms({calling, atATime, "Synthetic Troop Minions summoned at a time +1"}) == Approx(phantom * 1.5));
    CHECK(phantoms({calling, atATime, "The number of Max Synthetic Troops In Map is fixed at 1"}) == Approx(phantom / 2.0));
    const char* eachMetre = "For every 1m that Minions summoned by this skill Blink, +2.05% additional damage for the activated Self-Destruct Protocol";
    const char* recovery = "The Interval for this skill to automatically summon Minions is affected by Cooldown Recovery Speed";
    CHECK(phantoms({calling, atATime, eachMetre}) / phantom == Approx(1.041));
    CHECK(phantoms({calling, atATime, eachMetre}, 14.9) / phantoms({calling, atATime}, 14.9) == Approx(1.0 + 0.0205 * 11.9));
    CHECK(phantoms({calling, atATime, "+100% Cooldown Recovery Speed"}) == Approx(phantom));
    CHECK(phantoms({calling, atATime, recovery, "+100% Cooldown Recovery Speed"}) / phantom == Approx(31.0 / 16.0));
    CHECK(phantoms({calling, atATime, recovery, "+11.5% Cooldown Recovery Speed"}) / phantom == Approx(31.0 / 27.0));   // clip _1808
    // The Dummy's Cold Start: nothing explodes until those seconds after the first cast.
    auto started = [&](const nlohmann::json& vars) {
        for (const ColdRamp& c : calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime, fuel}, vars))).coldRamps)
            if (c.var == "self-destruct started") return c.perSecond;
        return 0.0;
    };
    CHECK(started({}) == 0.0);
    CHECK(started({{"self-destruct seconds", 0.5}}) == Approx(2.0));
    // 1 s to explode: the trigger on the frame it hits on is missed, so each troop once every 1.1 s at most.
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime, fuel}, {{"self-destruct seconds", 1.0}}))).dps ==
          Approx(troops * std::min(1.0 / 1.1, 20.0 / troops) * each).epsilon(0.002));
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime, fuel, "+44% additional Self-Destruct Damage triggered by "
                                                                                    "Self-Destruct Protocol"}))).dps ==
          Approx(20.0 * each * 1.44));
    // 0.45 s to explode: Fuel War's next trigger at 0.5 s, each troop twice a second at most.
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime, fuel}, {{"self-destruct seconds", 0.45}}))).dps ==
          Approx(troops * std::min(2.0, 20.0 / troops) * each).epsilon(0.002));
    // Without Fuel War, troops come back only with casts: 0.25 a second, 2 at a time.
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime}, {{"troop skill casts per second", 0.25}}))).dps ==
          Approx(0.25 * 2.0 * each));
    // You recast them by hand at your Cast Speed (owner, 2027-01-01): the card's 1.25 a second, 2 at a time.
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime}))).dps == Approx(1.25 * 2.0 * each));
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({calling, atATime, "+100% Cast Speed"}))).dps == Approx(2.5 * 2.0 * each));
    // Not with the Hand Cast box off: the troops explode once and never come back. Troops that stay up are not recast.
    nlohmann::json boxOff = troopBuild({calling, atATime});
    boxOff["skills"]["active"][0]["hand_cast"] = false;
    CHECK(calculateMainSkillDps(loadBuild(data, boxOff)).dps == Approx(0.0));
    CHECK(calculateMainSkillDps(loadBuild(data, troopBuild({"+100% Cast Speed"}))).dps == Approx(calculateMainSkillDps(loadBuild(data, troopBuild({}))).dps));
    // A Mobility Skill's casts take their share of the time.
    nlohmann::json blink = troopBuild({calling, atATime});
    blink["skills"]["active"].push_back({{"name", "Blink"}, {"level", 20}});
    const double withBlink = calculateMainSkillDps(loadBuild(data, blink)).dps;
    CHECK(withBlink < 1.25 * 2.0 * each * 0.95);
    CHECK(withBlink > 1.25 * 2.0 * each * 0.7);

    // Mechanical Parts (answers 9-11): 30% of explosions drop one, each counted for 4 s: 0.3 x troops x 4 held on
    // average, its fraction too (owner, 2027-01-01). Unstoppable Wave +5% each (up to 10), Guerilla Tactics +3% each on Self-Destruct (up to 20), Artificial
    // Moon +12% for the share of time one came in the last 4 s.
    const char* drop = "+30% chance for a Synthetic Troop Minion to drop 1 Mechanical Part When it initiates Self-Destruct Protocol. "
                       "Mechanical Parts last 1 s";
    const char* wave = "+5% additional Minion Damage for each Mechanical Part picked up recently. Stacks up to 10 time(s)";
    const char* guerilla = "+2% additional Self-Destruct Protocol Charge Speed and +3% additional Self-Destruct Protocol Damage for each "
                           "Mechanical Part collected recently. Stacks up to 20 time(s)";
    const char* moon = "+12% additional Minion Damage if any Mechanical Part is picked up recently. +40% Skill Area for Self-Destruct Protocol";
    const double held = 0.3 * 20.0 * 4.0;
    const double base = calculateMainSkillDps(guards).dps;
    auto with = [&](std::initializer_list<const char*> extra, const nlohmann::json& vars = nlohmann::json::object()) {
        std::vector<const char*> lines{calling, atATime, fuel};
        lines.insert(lines.end(), extra.begin(), extra.end());
        nlohmann::json b = troopBuild({}, vars);
        for (const char* l : lines) b["items"][0]["lines"].push_back(l);
        return calculateMainSkillDps(loadBuild(data, b)).dps;
    };
    CHECK(with({wave}) == Approx(base));   // no drop chance, no parts
    CHECK(with({drop, wave}) == Approx(base * (1.0 + 0.05 * std::min(10.0, held))));
    CHECK(with({drop, guerilla}) == Approx(base * (1.0 + 0.03 * std::min(20.0, held))));
    CHECK(with({drop, moon}) == Approx(base * (1.0 + 0.12 * (1.0 - std::pow(0.7, 20.0 * 4.0)))));
    CHECK(with({drop, wave}, {{"mechanical parts picked up recently", 30.0}}) == Approx(base * 1.5));   // capped at 10
    CHECK(with({drop, wave}, {{"mechanical parts picked up recently", 3.6}}) == Approx(base * 1.18));
    CHECK(with({drop, guerilla}, {{"mechanical parts picked up recently", 3.6}}) == Approx(base * 1.108));

    // Heroic Sacrifice (answer 12): +1% additional Self-Destruct Damage for every whole 40 Max Life and Energy Shield.
    const char* heroic = "For every 40 Max Life and Max Energy Shield a Synthetic Troop Minion has, +1% additional damage for the "
                         "Self-Destruct triggered by Self-Destruct Protocol";
    CHECK(with({heroic}, {{"synthetic troop max life and energy shield", 4030.0}}) == Approx(base * 2.0));
    const double life = loadBuild(data, troopBuild({calling})).config.var("synthetic troop max life").value_or(0.0);
    CHECK(life > 0.0);
    CHECK(with({heroic}) == Approx(base * (1.0 + std::floor(life / 40.0) / 100.0)));
    // Essential Speed (answer 13): 45% of the troop's plain Attack Speed as plain Self-Destruct Damage, each additional one
    // as its own multiplier; the explosions do not come faster.
    const char* essential = "45% of the bonus and additional bonus to Minion Attack Speed is also applied to the bonus and additional "
                            "bonus of Self-Destruct Protocol Damage";
    CHECK(with({"+100% Minion Attack Speed"}) == Approx(base));
    CHECK(with({essential, "+100% Minion Attack Speed"}) == Approx(base * 1.45));
    CHECK(with({essential, "+20% additional Minion Attack Speed"}) == Approx(base * 1.09));
}

// The owner's three clips of 2026-12-31 (Machine Guards, up to 3, 2 at a time): seconds from summon to explosion, and casts
// that fill only the free places.
TEST_CASE("Self-Destruct takes its time: a stand Minion Attack Speed shortens, a charge, and casts into free places (owner, 2026-12-31)") {
    const GameData& data = gameData();
    auto rates = [&](int level, double attackSpeed, double casts, std::optional<double> seconds = {}, bool rally = false, std::initializer_list<const char*> more = {}) {
        nlohmann::json skill = {{"name", "Summon Machine Guard"}, {"level", level}, {"supports", nlohmann::json::array()}};
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", "Summon Machine Guard"}, {"active", {skill}}}}};
        nlohmann::json lines = {"Allows you to click the Trait Skill to gain Charge Calling for 6 s. Cooldown: 6 s",
                                "During Charge Calling, Synthetic Troop Minions summoned at a time +1 . All Synthetic Troop Minions will "
                                "activate Self-Destruct Protocol and Charge at the enemy in the next 1 s, self-destructing upon colliding "
                                "with an enemy or being defeated to deal Physical Attack Damage to enemies within the area"};
        if (attackSpeed != 0.0) lines.push_back(std::format("{:+g}% Minion Attack Speed", attackSpeed));
        if (rally) lines.push_back("Synthetic Troop Minions summoned at a time +1");
        for (const char* l : more) lines.push_back(l);
        build["items"] = {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}};
        build["config"]["vars"]["troop skill casts per second"] = casts;
        if (seconds) build["config"]["vars"]["self-destruct seconds"] = *seconds;
        const BuildState state = loadBuild(data, build);
        const SkillDpsResult r = calculateMainSkillDps(state);
        double toExplode = 0.0;
        for (const ColdRamp& c : r.coldRamps)
            if (c.var == "self-destruct started") toExplode = 1.0 / c.perSecond;

        return std::tuple{toExplode, r.dps, state.main.minions.troops};
    };
    CHECK(std::get<0>(rates(10, -4.0, 1.25)) == Approx(0.44 / 0.96 + 0.18));
    CHECK(std::get<0>(rates(10, 23.0, 1.25)) == Approx(0.44 / 1.23 + 0.18));
    // 3 places and a cast every 0.533 s: with 0.65 s to explode 3 explosions every two casts (2, 1, 2, 1), 2.81 a second;
    // exploding before the next cast, 2 each cast.
    const auto [slow, slowDps, places] = rates(10, 0.0, 1.875, 0.65);
    REQUIRE(places == 3);
    const auto [quick, quickDps, same] = rates(10, 0.0, 1.875, 0.5);
    CHECK(slowDps / quickDps == Approx(3.0 / 4.0));
    // Mechanical Throne's speed on Double Damage does not reach troops summoned after it (owner, 2027-01-01).
    CHECK(std::get<0>(rates(10, 68.0, 2.21, {}, false, {"+100% chance for Synthetic Troop Minions to deal Double Damage",
                                                        "+20% Minion Attack and Cast Speed for 4 s when your Synthetic Troops deal Double Damage"})) ==
          Approx(0.44 / 1.68 + 0.18));
    // At a cast every 0.8 s both fill each cast.
    CHECK(std::get<1>(rates(10, 0.0, 1.25, 0.65)) == Approx(std::get<1>(rates(10, 0.0, 1.25, 0.5))));
    // The owner's two clips of 2027-01-01: 4 places, 3 at a time, a cast every 0.452 s. Close (0.40 s) each cast brings 3; from
    // further off (0.50 s) 3, 1, 3, 1, so 4 every two casts.
    const auto [close, closeDps, four] = rates(20, 0.0, 2.21, 0.40, true);
    REQUIRE(four == 4);
    // At +52% (sheet) the app's own time is just past the gap: 276 explosions in 134 casts, not 3 a cast.
    CHECK(std::get<1>(rates(20, 52.0, 2.21, {}, true)) / closeDps == Approx(4.0 / 6.0));
    CHECK(std::get<1>(rates(20, 0.0, 2.21, 0.50, true)) / closeDps == Approx(4.0 / 6.0));
}

// The owner's clips of 2027-01-01, Machine Lord's one troop at +79% Minion Attack Speed: explosions a second with Fuel War
// with War, whose triggers are missed up to the frame the troop hits on.
TEST_CASE("Fuel War with War: a Machine Guard every third 0.2 s trigger, a Module every second (owner, 2027-01-01)") {
    const GameData& data = gameData();
    auto perSecond = [&](const char* name, double attackSpeed, const char* every, std::optional<double> seconds = {}, int level = 20,
                         const char* troops = "The number of Max Synthetic Troops In Map is fixed at 1") {
        nlohmann::json skill = {{"name", name}, {"level", level}, {"supports", nlohmann::json::array()}};
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", name}, {"active", {skill}}}}};
        build["items"] = {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {
            "Allows you to click the Trait Skill to gain Charge Calling for 6 s. Cooldown: 6 s",
            "During Charge Calling, Synthetic Troop Minions summoned at a time +1 . All Synthetic Troop Minions will activate Self-Destruct "
            "Protocol and Charge at the enemy in the next 1 s, self-destructing upon colliding with an enemy or being defeated to deal "
            "Physical Attack Damage to enemies within the area",
            troops, std::format("{:+g}% Minion Attack Speed", attackSpeed),
            std::format("Triggers the Main Summon Skill on the closest enemy within 20m every {} s", every),
            "Skills triggered this way ignore the cooldown of Modularization Skills"}}}};
        if (seconds) build["config"]["vars"]["self-destruct seconds"] = *seconds;
        for (const SheetStat& row : calculateMainSkillDps(loadBuild(data, build)).sheet)
            if (row.name == "Self-Destructs a second") return std::stod(row.value);
        return 0.0;
    };
    CHECK(perSecond("Summon Machine Guard", 79.0, "0.2") == Approx(1.0 / 0.6).epsilon(0.01));
    CHECK(perSecond("Summon Machine Guard", 79.0, "0.2", 0.4) == Approx(1.0 / 0.6).epsilon(0.01));   // the clip's 12 frames
    CHECK(perSecond("Module: Trog 2nd General", 79.0, "0.2") == Approx(1.0 / 0.4).epsilon(0.01));
    // Faster, the troops of the two nearer places of three catch the second trigger: 3 explosions every 7 (clip _1157).
    CHECK(perSecond("Summon Machine Guard", 110.0, "0.2") == Approx(3.0 / 1.4).epsilon(0.01));
    // A Spider Tank does from every place with you on the dummy, the default (clip _1713); a step away it misses it (_1711).
    CHECK(perSecond("Summon Spider Tank", 110.0, "0.2") == Approx(1.0 / 0.4).epsilon(0.01));
    CHECK(perSecond("Summon Spider Tank", 110.0, "0.2", 0.45) == Approx(1.0 / 0.6).epsilon(0.01));
    // So do Goblin Priest of Elements' (clip _1216); Lean Phantom and Ent Great Elder hit sooner, from every place (_1213, _1214).
    CHECK(perSecond("Module: Goblin Priest of Elements", 110.0, "0.2") == Approx(3.0 / 1.4).epsilon(0.01));
    CHECK(perSecond("Module: Lean Phantom", 110.0, "0.2") == Approx(1.0 / 0.4).epsilon(0.01));
    CHECK(perSecond("Module: Ent Great Elder", 110.0, "0.2") == Approx(1.0 / 0.4).epsilon(0.01));
    // Every 0.18 s is a trigger every 5 frames: a troop that holds its place for 5 takes every second one (a player's clip of
    // 2027-01-01, 217 explosions 10 frames apart).
    CHECK(perSecond("Module: Trog 2nd General", 291.0, "0.18") == Approx(3.0).epsilon(0.001));
    CHECK(perSecond("Module: Trog 2nd General", 291.0, "0.1") == Approx(5.0).epsilon(0.001));   // 3 frames, whole already
    // No Machine Lord, a level 6 Trog's 3 troops and Rally's 3 at a time (clip _1551): all three together, every second trigger.
    CHECK(perSecond("Module: Trog 2nd General", 84.0, "0.2", {}, 6, "Synthetic Troop Minions summoned at a time +1") == Approx(7.5).epsilon(0.001));
}

TEST_CASE("Fuel War with War triggers the Main Summon Skill only, not a second troop skill (owner, 2027-01-01)") {
    auto full = [](bool fuelWar) {
        nlohmann::json main = {{"name", "Module: Trog 2nd General"}, {"level", 20}, {"supports", nlohmann::json::array()}, {"full_dps", true}};
        nlohmann::json second = {{"name", "Module: Lean Phantom"}, {"level", 20}, {"supports", nlohmann::json::array()}, {"full_dps", true}};
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", "Module: Trog 2nd General"}, {"active", {main, second}}}}};
        nlohmann::json lines = {"Allows you to click the Trait Skill to gain Charge Calling for 6 s. Cooldown: 6 s", "+84% Minion Attack Speed"};
        if (fuelWar) {
            lines.push_back("Triggers the Main Summon Skill on the closest enemy within 20m every 0.2 s");
            lines.push_back("Skills triggered this way ignore the cooldown of Modularization Skills");
        }
        build["items"] = {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}};
        return calculateFullDps(gameData(), build);
    };
    const FullDpsResult with = full(true), without = full(false);
    REQUIRE(with.parts.size() == 2);
    REQUIRE(without.parts.size() == 2);
    CHECK(with.parts[0].dps > without.parts[0].dps * 5.0);
    REQUIRE(without.parts[1].dps > 0.0);
    CHECK(with.parts[1].dps == Approx(without.parts[1].dps));
}

TEST_CASE("Knockback Protocol keeps the enemy Paralyzed, for the troops and for you (owner, 2027-01-01)") {
    const std::vector<std::string> protocol{"Knockback Protocol"};
    auto troops = [&](const std::vector<std::string>& affixes) {
        nlohmann::json skill = {{"name", "Module: Lean Phantom"}, {"level", 1}, {"supports", nlohmann::json::array()}, {"module_affixes", affixes}};
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", "Module: Lean Phantom"}, {"active", {skill}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    CHECK(troops(protocol) == Approx(troops({}) * 1.15));
    GameData data = attackData();
    data.moduleAffixes["Knockback Protocol"] = gameData().moduleAffixes["Knockback Protocol"];
    auto yours = [&](const std::vector<std::string>& affixes) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"] = {{{"name", "Test Bolt"}}, {{"name", "Module: Test Captain"}, {"module_affixes", affixes}}};
        return calculateMainSkillDps(loadBuild(data, build)).hitDps;
    };
    CHECK(yours(protocol) == Approx(yours({}) * 1.15));
}

TEST_CASE("Huge Ember Automaton explodes with Searing Crush's +50% additional damage (owner, 2027-01-01)") {
    const GameData& data = gameData();
    auto dps = [&](const char* name) {
        nlohmann::json skill = {{"name", name}, {"level", 20}, {"supports", nlohmann::json::array()}};
        nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", name}, {"active", {skill}}}}};
        build["items"] = {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {
            "Allows you to click the Trait Skill to gain Charge Calling for 6 s. Cooldown: 6 s"}}}};
        return calculateMainSkillDps(loadBuild(data, build)).dps;
    };
    REQUIRE(dps("Module: Dwarven Automaton") > 0.0);   // Fire too, without such a buff
    CHECK(dps("Module: Huge Ember Automaton") == Approx(dps("Module: Dwarven Automaton") * 1.5));
    // High Court Covenant's and Impaling Thrust's buffs do not reach it (owner's clips, the same day).
    CHECK(dps("Module: God of Swords") == Approx(dps("Module: Tyrant")));
    CHECK(dps("Module: Punisher") == Approx(dps("Module: Tyrant")));
}

TEST_CASE("Tendonslicer's damage taken does not reach Self-Destruct, its Physical Damage does (owner, 2027-01-01)") {
    const GameData& data = gameData();
    auto gain = [&](bool calling) {
        auto dps = [&](bool tendon) {
            nlohmann::json skill = {{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}};
            if (tendon) skill["supports"].push_back({{"name", "Tendonslicer"}, {"level", 20}});
            nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", "Summon Machine Guard"}, {"active", {skill}}}}};
            if (calling)
                build["items"] = {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {
                    "Allows you to click the Trait Skill to gain Charge Calling for 6 s. Cooldown: 6 s"}}}};
            return calculateMainSkillDps(loadBuild(data, build)).dps;
        };
        return dps(true) / dps(false);
    };
    CHECK(gain(true) > 1.1);
    CHECK(gain(false) / gain(true) == Approx(1.1));
}

TEST_CASE("Troop and Magus skills are marked so the hero's skill slots leave them out (owner, 2026-12-04)") {
    // The Magi's skills are named on their Summon cards ("Base Skill: Blazing Dance"; "Rising Molten" is Molten Rising).
    for (const char* name : {"Overpower", "Onslaught Punch", "Aimed Shot", "Earthshatter", "Blazing Dance", "Blazing Spin",
                             "Blazing Incineration", "Molten Rising", "Bleak Grass", "Frost Release", "Towering Mountains",
                             "Thunderlight Arrow"}) {
        INFO(name);
        const nlohmann::json* card = gameData().skill(name);
        REQUIRE(card);
        CHECK(card->value("minion_skill", false));
    }
    // Aember Rain is no minion's, but the hero cannot slot it either (owner, 2026-12-04).
    REQUIRE(gameData().skill("Aember Rain"));
    CHECK(gameData().skill("Aember Rain")->value("not_slotted", false));
    for (const char* name : {"Corrosive Throw", "Summon Fire Magus", "Module: Goblin Priest"}) {
        const nlohmann::json* card = gameData().skill(name);
        REQUIRE(card);
        CHECK_FALSE(card->value("minion_skill", false));
    }
}

TEST_CASE("Friend of Spirit Magi raises its Magus' Origin with 2 kinds of Spirit Magus (owner, 2026-12-05)") {
    // Fire Burst's hits with Summon Fire Magus in a Passive slot, its Origin +175 Attack and Spell Critical Strike Rating.
    auto build = [](bool friendOf, bool rock) {
        nlohmann::json fire = {{"name", "Summon Fire Magus"}, {"level", 20}};
        if (friendOf) fire["supports"] = {{{"name", "Friend of Spirit Magi"}, {"level", 20}}};
        nlohmann::json passive = nlohmann::json::array({fire});
        if (rock) passive.push_back({{"name", "Summon Rock Magus"}, {"level", 20}});
        return nlohmann::json{{"skills", {{"main", "Fire Burst"}, {"active", {{{"name", "Fire Burst"}}}}, {"passive", passive}}}};
    };
    auto crit = [](const nlohmann::json& b) {
        const BuildState s = loadBuild(gameData(), b);
        return s.mods.sum(ModType::Base, {"CritRating"}, EvalContext{bit(SkillTag::Spell) | bit(SkillTag::Main), 0, &s.config, "Fire Burst", nullptr});
    };
    const double plain = crit(build(false, true)), oneKind = crit(build(true, false)), friendOf = crit(build(true, true));
    CHECK(oneKind == Approx(crit(build(false, false))));   // one kind of Magus: no bonus
    // The support's Origin Effect (+55% at Lv. 20) on the Fire Magus' +175 only.
    CHECK(friendOf - plain > 0.0);
    CHECK(loadBuild(gameData(), build(true, true)).config.var("spirit magus types").value_or(0.0) == 2.0);
    // Config can say fewer are summoned.
    nlohmann::json fewer = build(true, true);
    fewer["config"]["vars"]["spirit magus types"] = 1;
    CHECK(crit(fewer) == Approx(plain));
}

TEST_CASE("Summon Rock Magus: Unyielding is part of that Magus' Origin, counted once (owner, 2026-12-07)") {
    const std::string origin = "Origin of Spirit Magus provided by the supported skill gains an additional effect: "
                               "+4.4% Armor Effective Rate against non-Physical Damage";
    const std::string sealed = "-50% Sealed Mana Compensation for the supported skill";
    struct Got { double rate, seal; };
    auto got = [](const std::vector<std::string>& lines, bool friendOnRock, bool friendOnFire) {
        auto magus = [](const char* name, bool friendOf) {
            nlohmann::json m = {{"name", name}, {"level", 20}, {"supports", nlohmann::json::array()}};
            if (friendOf) m["supports"].push_back({{"name", "Friend of Spirit Magi"}, {"level", 20}});
            return m;
        };
        nlohmann::json rock = magus("Summon Rock Magus", friendOnRock);
        rock["supports"].push_back({{"name", "Summon Rock Magus: Unyielding (Magnificent)"}, {"stars", 1}, {"lines", lines}});
        const BuildState s = loadBuild(gameData(), {{"skills", {{"main", "Fire Burst"}, {"active", {{{"name", "Fire Burst"}}}},
                                                               {"passive", {rock, magus("Summon Fire Magus", friendOnFire)}}}}});
        for (const LineReport& l : s.lines)
            if (l.source.find("Unyielding") != std::string::npos) CHECK(l.ok);
        return Got{s.mods.sum(ModType::Base, {"ArmorNonPhysicalRate"}, EvalContext{0, 0, &s.config, "", nullptr}),
                   s.mods.sum(ModType::Increased, {"SealedManaCompensation"}, EvalContext{0, 0, &s.config, "Summon Rock Magus", nullptr})};
    };
    // The card's text runs the two lines together, and older saves hold it beside them: each counts once.
    for (const std::vector<std::string>& lines : {std::vector<std::string>{origin, sealed}, {origin + sealed}, {origin + sealed, origin, sealed}}) {
        const Got g = got(lines, false, false);
        CHECK(g.rate == Approx(4.4));
        CHECK(g.seal == Approx(-50.0));
    }
    // Friend of Spirit Magi on the Rock Magus scales it as it does that Origin; on another Magus it does not.
    CHECK(got({origin, sealed}, true, false).rate == Approx(4.4 * 1.55));
    CHECK(got({origin, sealed}, false, true).rate == Approx(4.4));
}

TEST_CASE("Summon Erosion Magus canvas supports: Frequent Quake, Malignant, Malady, Plague Source (owner, 2026-12-07)") {
    // Stage 4 (30% Enhanced chance): Withering Payback every 11 s (13 Scattered Muds of 0.8 s, then its 0.6 s cast), up 6 s
    // of it (54.5%). Its own "triggers ... when taking damage" never fires on the dummy.
    auto run = [](nlohmann::json supports, const char* main = "Summon Erosion Magus") {
        nlohmann::json build = attackBuild(false, false);
        const nlohmann::json magus = {{"name", "Summon Erosion Magus"}, {"level", 20}, {"supports", supports}};
        build["skills"]["main"] = main;
        if (std::string(main) == "Summon Erosion Magus") build["skills"]["active"][0] = magus;
        else build["skills"]["active"] = {{{"name", main}, {"supports", nlohmann::json::array()}}, magus};
        build["config"]["vars"]["spirit magus growth"] = 400;
        const BuildState b = loadBuild(gameData(), build);
        for (const LineReport& l : b.lines)
            if (l.source.find("Erosion Magus") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        return calculateMainSkillDps(b);
    };
    auto said = [](const SkillDpsResult& r, const std::string& text) {
        return std::ranges::any_of(r.breakdown.sections.at("Troops"), [&](const std::string& l) { return l.find(text) != std::string::npos; });
    };
    auto sup = [](const char* name, int stars, nlohmann::json lines) {
        return nlohmann::json{{"name", std::string("Summon Erosion Magus: ") + name}, {"stars", stars}, {"lines", lines}};
    };
    const nlohmann::json none = nlohmann::json::array();
    auto slots = [](const nlohmann::json& third, const nlohmann::json& fifth) {
        return nlohmann::json{nullptr, nullptr, third, nullptr, fifth};
    };
    const SkillDpsResult plain = run(nlohmann::json::array());
    CHECK_FALSE(said(plain, "triggered while"));
    // The card's "+20% additional damage for Minions summoned by the supported skill" is the 5-star bonus, not a fixed line;
    // Plague Source's Origin line is yours, not the Magi's.
    const char* sealed = "-50% Sealed Mana Compensation for the supported skill";
    const char* origin = "Origin of Spirit Magus provided by the supported skill gains an additional effect: +4.6% additional Erosion Damage";
    CHECK(run(slots(sup("Plague Source (Magnificent)", 1, {origin, sealed}), nullptr)).dps == Approx(plain.dps));
    CHECK(run(slots(sup("Plague Source (Magnificent)", 5, {origin, sealed}), nullptr)).dps == Approx(plain.dps * 1.2));
    CHECK(run(slots(sup("Plague Source (Magnificent)", 1, {origin, sealed}), nullptr), "Shadow Swamp").hitDps ==
          Approx(run(slots(nullptr, nullptr), "Shadow Swamp").hitDps * 1.046));
    // The card's two lines run together (an older save): alone it is the two lines, beside them it adds nothing.
    const std::string glued = std::string(origin) + sealed;
    for (const std::vector<std::string>& saved : {std::vector<std::string>{glued}, {glued, origin, sealed}}) {
        nlohmann::json s = sup("Plague Source (Magnificent)", 1, {origin, sealed});
        s["lines"] = saved;
        CHECK(run(slots(s, nullptr), "Shadow Swamp").hitDps == Approx(run(slots(nullptr, nullptr), "Shadow Swamp").hitDps * 1.046));
    }
    // Frequent Quake: every 0.4 s while it is up, 70% Scattered Mud, 30% Bleak Grass (its card's 2 hits); -20% duration: 4.8 s.
    const SkillDpsResult quake = run(slots(sup("Frequent Quake (Magnificent)", 1, none), nullptr));
    CHECK(said(quake, "Scattered Mud triggered while Withering Payback lasts (55% of the time): 0.955 a second, 1 hits each"));
    CHECK(said(quake, "Bleak Grass triggered while Withering Payback lasts (55% of the time): 0.409 a second, 2 hits each"));
    const char* shorter = "-20% additional duration for the Empower Skill of Minions summoned by the supported skill";
    CHECK(said(run(slots(sup("Frequent Quake (Magnificent)", 1, {shorter}), nullptr)), "Scattered Mud triggered while Withering Payback lasts (44% of the time): 0.764"));
    CHECK(quake.dps > plain.dps);
    // Malignant: World of Thorns every 1.4 s instead, with the Empower's +20% Erosion and Stage 4 +50% Ultimate in full.
    const SkillDpsResult malignant = run(slots(sup("Frequent Quake (Magnificent)", 1, none), sup("Malignant (Noble)", 1, none)));
    CHECK(said(malignant, "World of Thorns triggered while Withering Payback lasts (55% of the time): 0.39 a second, 1 hits each, its buffs in full x1.275"));
    CHECK_FALSE(said(malignant, "Scattered Mud triggered"));
    CHECK(said(run(slots(nullptr, sup("Malignant (Noble)", 1, none))), "triggered while") == false);   // nothing to make an Ultimate
    // Malady: the interval over each skill's cast speed gain; Bleak Grass's -20% makes its triggers 0.5 s: 0.43 s on average.
    const SkillDpsResult malady = run(slots(sup("Frequent Quake (Magnificent)", 1, none), sup("Malady (Noble)", 1, none)));
    CHECK(said(malady, "Scattered Mud triggered while Withering Payback lasts (55% of the time): 0.888 a second"));
    CHECK(said(malady, "Bleak Grass triggered while Withering Payback lasts (55% of the time): 0.381 a second"));
}

TEST_CASE("Summon Erosion Magus: Wicked (owner, 2026-12-07)") {
    // Its Magus uses only Scattered Mud; the skill summons exactly 1; +1 to the map's cap; its Origin converts every Magus'
    // Physical and Elemental Damage to Erosion and gives every Magus +X% additional Erosion Damage per Spirit Magus in the map.
    const char* perMinion = "Origin of Spirit Magus provided by the supported skill gains an additional effect: +2.5% additional "
                            "Erosion Damage for all Spirit Magi for each Minion you have";
    auto wicked = [](nlohmann::json lines) {
        return nlohmann::json{{"name", "Summon Erosion Magus: Wicked (Magnificent)"}, {"stars", 1}, {"lines", lines}};
    };
    auto run = [](const char* main, nlohmann::json erosionSupports, std::initializer_list<const char*> ring = {}) {
        nlohmann::json build = attackBuild(false, false);
        const nlohmann::json erosion = {{"name", "Summon Erosion Magus"}, {"level", 20}, {"supports", erosionSupports}};
        build["skills"]["main"] = main;
        if (std::string(main) == "Summon Erosion Magus") build["skills"]["active"][0] = erosion;
        else build["skills"]["active"] = {{{"name", main}, {"level", 20}, {"supports", nlohmann::json::array()}}, erosion};
        build["config"]["vars"]["spirit magus growth"] = 400;
        nlohmann::json item = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : ring) item["lines"].push_back(l);
        build["items"].push_back(item);
        const BuildState b = loadBuild(gameData(), build);
        for (const LineReport& l : b.lines)
            if (l.source.find("Wicked") != std::string::npos) {
                INFO(l.line << " -> " << l.error);
                CHECK(l.ok);
            }
        return calculateMainSkillDps(b);
    };
    auto said = [](const SkillDpsResult& r, const std::string& text) {
        return std::ranges::any_of(r.breakdown.sections.at("Troops"), [&](const std::string& l) { return l.find(text) != std::string::npos; });
    };
    auto slot = [](const nlohmann::json& s) { return nlohmann::json{nullptr, nullptr, s, nullptr, nullptr}; };
    const nlohmann::json none = nlohmann::json::array();
    const SkillDpsResult bare = run("Summon Erosion Magus", slot(wicked(none)));
    CHECK(said(bare, "Enhanced Skill chance 0%"));
    CHECK(said(bare, "Spirit Magi in the map (at most 3): Summon Erosion Magus 1"));
    CHECK(said(run("Summon Erosion Magus", slot(nullptr)), "Enhanced Skill chance 30%"));
    // Fixed at 1, past Elemental Duo's second Magus.
    const nlohmann::json duo = {{{"name", "Elemental Duo"}}};
    CHECK(said(run("Summon Erosion Magus", duo), "Summon Erosion Magus 2"));
    CHECK(said(run("Summon Erosion Magus", {{{"name", "Elemental Duo"}}, nullptr, wicked(none)}), "Summon Erosion Magus 1"));
    // +2.5% a Magus in the map: 1 here, 2 with a Fire Magus out too.
    CHECK(run("Summon Erosion Magus", slot(wicked({perMinion}))).dps == Approx(bare.dps * 1.025));
    const SkillDpsResult fire = run("Summon Fire Magus", slot(wicked(none)));
    CHECK(run("Summon Fire Magus", slot(wicked({perMinion}))).dps == Approx(fire.dps * 1.05));
    // The Fire Magus' damage is Erosion now: Minion Erosion Damage reaches it, as it does not without Wicked.
    const char* erosionLine = "+50% Minion Erosion Damage";
    CHECK(run("Summon Fire Magus", slot(nullptr), {erosionLine}).dps == Approx(run("Summon Fire Magus", slot(nullptr)).dps));
    CHECK(run("Summon Fire Magus", slot(wicked(none)), {erosionLine}).dps > fire.dps * 1.2);
}

TEST_CASE("Whisperwind Leaves: \"recently summoned Minions\" for 4 s after each summon (owner, 2026-12-23)") {
    const char* damage = "+30% additional damage for recently summoned Minions";
    auto dps = [](std::initializer_list<const char*> lines, double casts) {
        nlohmann::json skill = {{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        const nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", "Summon Machine Guard"}, {"active", {skill}}}},
                                      {"items", {ring}}, {"config", {{"vars", {{"troop skill casts per second", casts}}}}}};
        const BuildState b = loadBuild(gameData(), build);
        return std::pair{calculateMainSkillDps(b).dps, static_cast<double>(b.main.minions.troops)};
    };
    // Never resummoned: nothing. Resummoned within 4 s: all the time. Every 8 s: half of it.
    CHECK(dps({damage}, 0.0).first == Approx(dps({}, 0.0).first));
    const double troops = dps({}, 0.0).second;
    REQUIRE(troops >= 1.0);
    CHECK(dps({damage}, 5.0 * troops).first / dps({}, 5.0 * troops).first == Approx(1.3));
    CHECK(dps({damage}, troops / 8.0).first / dps({}, troops / 8.0).first == Approx(1.15));
    CHECK(dps({"+500 Critical Strike Rating for recently summoned Minions"}, 5.0 * troops).first > dps({}, 5.0 * troops).first);
    // Charge Calling's troops explode within 1 s of each summon.
    const char* calling = "Allows you to click the Trait Skill to gain Charge Calling for 6 s. Cooldown: 6 s";
    const char* atATime = "During Charge Calling, Synthetic Troop Minions summoned at a time +1 . All Synthetic Troop Minions will "
                          "activate Self-Destruct Protocol and Charge at the enemy in the next 1 s, self-destructing upon colliding "
                          "with an enemy or being defeated to deal Physical Attack Damage to enemies within the area";
    CHECK(dps({calling, atATime, damage}, 0.25).first / dps({calling, atATime}, 0.25).first == Approx(1.3));
}

TEST_CASE("Troop supports naming one of the troop's skills: Glare, Spur and Dead Silence (2026-12-23)") {
    auto run = [](const char* troop, const char* line, double command, bool calling = false) {
        nlohmann::json skill = {{"name", troop}, {"level", 20}, {"supports", {nullptr, nullptr, {{"name", std::string(troop) + (std::string(troop) == "Summon Grim Phantom" ? ": Glare (Magnificent)" : ": Dead Silence (Noble)")}, {"stars", 1}, {"lines", {line}}}}}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        if (calling) {
            ring["lines"].push_back("Allows you to click the Trait Skill to gain Charge Calling for 6 s. Cooldown: 6 s");
            ring["lines"].push_back("During Charge Calling, Synthetic Troop Minions summoned at a time +1 . All Synthetic Troop Minions will "
                                    "activate Self-Destruct Protocol and Charge at the enemy in the next 1 s, self-destructing upon colliding "
                                    "with an enemy or being defeated to deal Physical Attack Damage to enemies within the area");
        }
        const nlohmann::json build = {{"name", "troops"}, {"skills", {{"main", troop}, {"active", {skill}}}}, {"items", {ring}},
                                      {"config", {{"vars", {{"command", command}, {"troop skill casts per second", 0.5}}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const char* phantom = "Summon Grim Phantom";
    const char* none = "+0% additional damage for Minions summoned by the supported skill";
    const char* glare = "For every 4 time(s) a Minion summoned by the supported skill casts High Energy Beam, +3% additional damage for that cast for every "
                        "1 Command the character has, stacking up to 50 time(s)";
    const char* spur = "+80% additional damage for the Destructive Light Cannon cast by Minions summoned by the supported skill when having at least 30 Command";
    CHECK(run(phantom, glare, 0.0) == Approx(run(phantom, none, 0.0)));
    // Both skills' parts: the Beam's share b gains 40 x 3% / 4 = 30%, the Cannon's 80%.
    const double plain = run(phantom, none, 40.0), beam = run(phantom, glare, 40.0) / plain - 1.0, cannon = run(phantom, spur, 40.0) / plain - 1.0;
    CHECK(beam > 0.0);
    CHECK(cannon > 0.0);
    CHECK(beam / 0.3 + cannon / 0.8 == Approx(1.0));
    CHECK(run(phantom, spur, 20.0) == Approx(run(phantom, none, 20.0)));
    // Past 50 Command Glare's bonus stops.
    CHECK((run(phantom, glare, 80.0) / run(phantom, none, 80.0) - 1.0) / 0.375 == Approx(beam / 0.3));
    const char* silence = "+50% additional damage dealt to enemies in the center of Self-Destruct Protocol activated by Minions summoned by the supported skill";
    CHECK(run("Summon Machine Guard", silence, 0.0, true) / run("Summon Machine Guard", none, 0.0, true) == Approx(1.5));
}

TEST_CASE("Clustering Sand: +50% additional damage while the Rock Magus' Empower Skill lasts (2026-12-29)") {
    auto dps = [](const char* line, double enemies) {
        nlohmann::json skill = {{"name", "Summon Rock Magus"}, {"level", 20}, {"supports", {nullptr, nullptr, nullptr, nullptr, nullptr}}};
        skill["supports"][2] = {{"name", "Summon Rock Magus: Clustering Sand (Magnificent)"}, {"stars", 1}, {"lines", {line}}};
        const nlohmann::json build = {{"name", "magus"}, {"items", nlohmann::json::array()}, {"skills", {{"main", "Summon Rock Magus"}, {"active", {skill}}}},
                                      {"config", {{"vars", {{"enemy count", enemies}}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const char* none = "+0% additional damage for Minions summoned by the supported skill";
    // Gold Rush's own +6% an enemy, up the same share of the time, tells that share.
    const double a = dps(none, 5.0) / dps(none, 1.0), up = (a - 1.0) / (0.30 - 0.06 * a);
    REQUIRE(up > 0.2);
    REQUIRE(up < 1.0);
    CHECK(dps("+50% additional damage while the Empower Skill of Minions summoned by the supported skill lasts", 5.0) / dps(none, 5.0) == Approx(1.0 + 0.5 * up));
}

TEST_CASE("Ice Crusher, Agility, Flowing Flames and Engulfing Flames on Spirit Magi (2026-12-29)") {
    auto make = [](const char* name, const char* support, int slot, const char* line, bool bloom, std::initializer_list<const char*> more = {}, double growth = 100.0) {
        nlohmann::json skill = {{"name", name}, {"level", 20}, {"supports", {nullptr, nullptr, nullptr, nullptr, nullptr}}};
        // A support's own card lines count even when a build has not saved them, so "without" is no support at all.
        if (support) skill["supports"][slot] = {{"name", std::string(name) + support}, {"stars", 1}, {"lines", {line}}};
        nlohmann::json ring = nlohmann::json::array();
        if (bloom)
            for (const char* l : {"The chance for Spirit Magi to use an Enhanced Skill is fixed at 0%",
                                  "After gaining a total of 10 stacks of Nourishment, Spirit Magi enter Full Bloom for 12 s"}) ring.push_back(l);
        for (const char* l : more) ring.push_back(l);
        const nlohmann::json build = {{"name", "magus"}, {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}}},
                                      {"skills", {{"main", name}, {"active", {skill}}}}, {"config", {{"vars", {{"spirit magus growth", growth}}}}}};
        return loadBuild(gameData(), build);
    };
    auto skillNamed = [](const BuildState& b, const std::string& name) {
        for (const auto& m : b.main.minions.skills)
            if (m.name == name) return m;
        return MainSkill::MinionSkill{};
    };
    const char* none = "+0% additional damage for Minions summoned by the supported skill";
    // Ice Crusher: three explosions a cast, so a use's hits x3; the Base Skill as before.
    const char* crusher = "The Enhanced Skill of Minions summoned by the supported skill will generate 2 additional explosion(s)";
    const BuildState frost = make("Summon Frost Magus", nullptr, 2, none, false, {"+100% chance for Spirit Magi to use an Enhanced Skill"}),
                     crushed = make("Summon Frost Magus", ": Ice Crusher (Magnificent)", 2, crusher, false, {"+100% chance for Spirit Magi to use an Enhanced Skill"});
    REQUIRE(skillNamed(frost, "Permafrost Cast").hits > 0.0);
    CHECK(skillNamed(crushed, "Permafrost Cast").hits == Approx(3.0 * skillNamed(frost, "Permafrost Cast").hits));
    CHECK(skillNamed(crushed, "Permafrost Cast").sharedHits == Approx(3.0 * skillNamed(frost, "Permafrost Cast").sharedHits));
    CHECK(skillNamed(crushed, "Glacier Ripples").hits == Approx(skillNamed(frost, "Glacier Ripples").hits));
    CHECK(calculateMainSkillDps(crushed).dps > 1.5 * calculateMainSkillDps(frost).dps);
    // Agility: a Chain every 0.15 s in place of 0.25 s.
    const BuildState bolt = make("Summon Thunder Magus", ": Agility (Noble)", 4, "-0.1 s to the Strike Interval for the Ultimate of Minions summoned by the supported skill", true);
    CHECK(skillNamed(bolt, "Lightning Surge").hits == Approx(8.0 * 0.25 / 0.15));
    CHECK(skillNamed(make("Summon Thunder Magus", nullptr, 4, none, true), "Lightning Surge").hits == Approx(8.0));
    // Flowing Flames: Melting Explosion, 1912% once in place of 4 x 637%, with 350 Base Ignite Damage of its own.
    const char* melting = "Replaces the Ultimate of Minions summoned by the supported skill with Melting Explosion";
    const BuildState melt = make("Summon Fire Magus", ": Flowing Flames (Magnificent)", 2, melting, true, {"+100% chance for Minions to inflict Ignite"});
    CHECK(skillNamed(melt, "Molten Rising").name.empty());
    CHECK(skillNamed(melt, "Melting Explosion").baseDamagePct == Approx(1912.0));
    CHECK(skillNamed(melt, "Melting Explosion").hits == Approx(1.0));
    const SkillDpsResult ignited = calculateMainSkillDps(melt);
    CHECK(std::ranges::any_of(ignited.ailments, [](const AilmentDps& a) { return a.name == "ignite" && a.dps > 0.0; }));
    // Engulfing Flames: 0.015 s for every 30% of the 150% Critical Strike Damage, 0.075 s of the damage over time a critical hit.
    const char* reap = "Minions summoned by the supported skill Reap 0.015 s of Damage Over Time on Critical Strikes for every 30% their Critical Strike Damage";
    auto fire = [&](const char* line, std::initializer_list<const char*> more) {
        return calculateMainSkillDps(make("Summon Fire Magus", ": Engulfing Flames (Noble)", 4, line, false, more));
    };
    const SkillDpsResult plain = fire(none, {}), reaping = fire(reap, {});
    CHECK(plain.reapingDps == 0.0);
    CHECK(reaping.reapingDps > 0.0);
    CHECK(reaping.dps == Approx(plain.dps + reaping.reapingDps));
    // +150% Critical Strike Damage: twice the seconds, for the same critical hits.
    CHECK(fire(reap, {"+150% Minion Critical Strike Damage"}).reapingDps == Approx(2.0 * reaping.reapingDps));
    // The Dummy's runs average it too.
    DummySettings runs;
    runs.seconds = 60.0;
    runs.runs = 100;
    CHECK(simulateDummy({&reaping}, runs).span.mean == Approx(reaping.dps).epsilon(0.02));
}

TEST_CASE("Frost Release's Stage 4 trigger and Blazing Incineration's own lines (2026-12-29)") {
    auto load = [](const char* name, double growth, std::initializer_list<const char*> lines = {}, bool crusher = false) {
        nlohmann::json skill = {{"name", name}, {"level", 20}, {"supports", nlohmann::json::array()}};
        if (crusher)
            skill["supports"] = {nullptr, nullptr, {{"name", "Summon Frost Magus: Ice Crusher (Magnificent)"}, {"stars", 1},
                                 {"lines", {"The Enhanced Skill of Minions summoned by the supported skill will generate 2 additional explosion(s)"}}}};
        nlohmann::json ring = nlohmann::json::array();
        for (const char* l : lines) ring.push_back(l);
        return loadBuild(gameData(), {{"name", "magus"}, {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}}},
                                      {"skills", {{"main", name}, {"active", {skill}}}}, {"config", {{"vars", {{"spirit magus growth", growth}}}}}});
    };
    auto said = [](const SkillDpsResult& r, const std::string& text) {
        return std::ranges::any_of(r.breakdown.sections.at("Troops"), [&](const std::string& l) { return l.find(text) != std::string::npos; });
    };
    // Glacier Ripples alone: 13 uses of 0.8 s and Frost Release's 0.6 s, a cycle of 11 s. From Stage 4 every 5 uses trigger
    // Frost Release again: its hit, its Penetration always up and Euphoria's steps from the start (255% over 5 uses, not 13).
    const char* noEnhanced = "The chance for Spirit Magi to use an Enhanced Skill is fixed at 0%";
    const SkillDpsResult three = calculateMainSkillDps(load("Summon Frost Magus", 300.0, {noEnhanced}));
    const SkillDpsResult four = calculateMainSkillDps(load("Summon Frost Magus", 400.0, {noEnhanced}));
    CHECK(said(three, "Euphoria: 13 uses a cycle take 255% of steps"));
    CHECK_FALSE(said(three, "Frost Release triggered"));
    CHECK(said(four, "Frost Release triggered after every 5 other uses: 0.236 a second"));
    CHECK(said(four, "Euphoria: 5 uses a cycle take 255% of steps: +51.0%"));
    CHECK(said(four, "Frost Release buff (Penetration) up 100%"));
    const double uses = 13.0 / 11.0, own = 1.0 / 11.0;
    CHECK(four.dps == Approx(four.averageHit * (uses + (own + uses / 5.0) * 72.0 / 110.0 / 1.51)));
    // Ice Crusher's three explosions are hits of one use: Euphoria's steps go no faster.
    {
        const SkillDpsResult plain = calculateMainSkillDps(load("Summon Frost Magus", 300.0)), crushed = calculateMainSkillDps(load("Summon Frost Magus", 300.0, {}, true));
        auto line = [&](const SkillDpsResult& r) {
            for (const std::string& l : r.breakdown.sections.at("Troops")) if (l.find("Euphoria: ") != std::string::npos) return l;
            return std::string();
        };
        CHECK_FALSE(line(plain).empty());
        CHECK(line(crushed) == line(plain));
    }
    // Blazing Incineration: +30% additional damage from Stage 3, +10% while one of its hits crit in the last 4 s.
    auto incineration = [](const BuildState& b) {
        for (const auto& m : b.main.minions.skills)
            if (m.name == "Blazing Incineration") return m;
        return MainSkill::MinionSkill{};
    };
    auto thirty = [](const MainSkill::MinionSkill& m) {
        return std::ranges::any_of(m.own, [](const Mod& o) { return o.stat == "Damage" && o.type == ModType::Additional && o.value == 30.0; });
    };
    CHECK_FALSE(thirty(incineration(load("Summon Fire Magus", 200.0))));
    CHECK(thirty(incineration(load("Summon Fire Magus", 300.0))));
    CHECK(incineration(load("Summon Fire Magus", 200.0)).critRecentlyPct == 10.0);
    const SkillDpsResult always = calculateMainSkillDps(load("Summon Fire Magus", 300.0, {"+100000 Minion Critical Strike Rating"}));
    CHECK(said(always, "Blazing Incineration: a Critical Strike of it in the last 4 s 100% of the time: +10.0%"));
    const SkillDpsResult seldom = calculateMainSkillDps(load("Summon Fire Magus", 300.0));
    CHECK(said(seldom, "Blazing Incineration: a Critical Strike of it in the last 4 s"));
    CHECK_FALSE(said(seldom, "Blazing Incineration: a Critical Strike of it in the last 4 s 100%"));
}

TEST_CASE("Harvest Time prepares the Empower Skill and lengthens it from Stage 3 (2026-12-29)") {
    auto run = [](double growth, bool harvest, std::initializer_list<const char*> gear = {}) {
        nlohmann::json skill = {{"name", "Summon Frost Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        if (harvest) skill["supports"].push_back({{"name", "Harvest Time"}, {"level", 20}});
        nlohmann::json ring = {"The chance for Spirit Magi to use an Enhanced Skill is fixed at 0%"};
        for (const char* l : gear) ring.push_back(l);
        return calculateMainSkillDps(loadBuild(gameData(), {{"name", "magus"}, {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}}},
                                                            {"skills", {{"main", "Summon Frost Magus"}, {"active", {skill}}}}, {"config", {{"vars", {{"spirit magus growth", growth}}}}}}));
    };
    auto said = [](const SkillDpsResult& r, const std::string& text) {
        return std::ranges::any_of(r.breakdown.sections.at("Troops"), [&](const std::string& l) { return l.find(text) != std::string::npos; });
    };
    // A Preparation: as the 10 s cooldown ends, in no time of the Magus'; without it every 11 s, whole uses and its own cast.
    const SkillDpsResult two = run(200.0, true);
    CHECK(said(two, "Frost Release prepared every 5 s (cooldown 10 s): 0.1 a second"));
    CHECK(said(two, "Glacier Ripples in between: 1.25 a second"));
    CHECK(said(two, "Frost Release buff (Penetration) up 60%"));
    CHECK(said(run(200.0, false), "Frost Release whenever ready (cooldown 10 s): 0.0909 a second"));
    // From Stage 3 its 6 s are 6.9 s.
    CHECK(said(run(300.0, true), "Frost Release buff (Penetration) up 69%"));
    // Never more often than every 5 s.
    CHECK(said(run(200.0, true, {"Spirit Magi +300% Cooldown Recovery Speed"}), "Frost Release prepared every 5 s (cooldown 2.5 s): 0.2 a second"));
}

TEST_CASE("Summon Frost Magus: Vengeance: no Empower Skill of its own, your Cooldown Recovery Speed (2026-12-29)") {
    auto run = [](double growth, bool vengeance, std::initializer_list<const char*> gear = {}, double hitEvery = 0.0) {
        nlohmann::json skill = {{"name", "Summon Frost Magus"}, {"level", 20}, {"supports", {nullptr, nullptr, nullptr, nullptr, nullptr}}};
        if (vengeance)
            skill["supports"][4] = {{"name", "Summon Frost Magus: Vengeance (Noble)"}, {"stars", 1},
                                    {"lines", {"Minions summoned by the supported skill can no longer actively use Empower Skills",
                                               "100% of the bonus and additional bonus to Cooldown Recovery Speed is also applied to the Cooldown Recovery Speed of Minions summoned by the supported skill",
                                               "When a Minion summoned by the supported skill takes damage, triggers its Empower Skill. Cooldown: 4.5 s"}}};
        nlohmann::json ring = {"The chance for Spirit Magi to use an Enhanced Skill is fixed at 0%"};
        for (const char* l : gear) ring.push_back(l);
        nlohmann::json vars = {{"spirit magus growth", growth}};
        if (hitEvery > 0.0) vars["seconds between enemy hits"] = hitEvery;
        return calculateMainSkillDps(loadBuild(gameData(), {{"name", "magus"}, {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}}},
                                                            {"skills", {{"main", "Summon Frost Magus"}, {"active", {skill}}}}, {"config", {{"vars", vars}}}}));
    };
    auto said = [](const SkillDpsResult& r, const std::string& text) {
        return std::ranges::any_of(r.breakdown.sections.at("Troops"), [&](const std::string& l) { return l.find(text) != std::string::npos; });
    };
    // On the dummy, below Stage 4, Frost Release never comes: no Euphoria, no Penetration.
    const SkillDpsResult three = run(300.0, true);
    CHECK_FALSE(said(three, "Frost Release whenever ready"));
    CHECK_FALSE(said(three, "Euphoria"));
    CHECK(said(three, "Frost Release buff (Penetration) up 0%"));
    CHECK(three.dps == Approx(three.averageHit * 1.25));
    CHECK(said(run(300.0, false), "Frost Release whenever ready"));
    // From Stage 4 its 5-use trigger still comes, with all the Magus' time on Glacier Ripples: 1.25 uses a second.
    const SkillDpsResult four = run(400.0, true);
    CHECK(said(four, "Frost Release triggered after every 5 other uses: 0.25 a second"));
    CHECK(said(four, "Euphoria: 5 uses a cycle take 255% of steps: +51.0%"));
    // Hit once a second (Config): every 5 s, 4.5 s waiting for the next hit; +50% Cooldown Recovery Speed of yours makes it 3 s.
    CHECK(said(run(300.0, true, {}, 1.0), "Frost Release triggered by the damage the Magus takes: 0.2 a second"));
    CHECK(said(run(300.0, true, {"+50% Cooldown Recovery Speed"}, 1.0), "Frost Release triggered by the damage the Magus takes: 0.333 a second"));
    CHECK_FALSE(said(run(300.0, false, {}, 1.0), "triggered by the damage"));
    // The Ultimate's 8 s take your bonus and additional bonus too.
    const char* bloom = "After gaining a total of 10 stacks of Nourishment, Spirit Magi enter Full Bloom for 12 s";
    CHECK(said(run(300.0, true, {bloom, "+50% Cooldown Recovery Speed", "+25% additional Cooldown Recovery Speed"}), "Ice Earthshaker whenever ready (cooldown 4.27 s)"));
    CHECK(said(run(300.0, false, {bloom, "+50% Cooldown Recovery Speed", "+25% additional Cooldown Recovery Speed"}), "Ice Earthshaker whenever ready (cooldown 8 s)"));
}

TEST_CASE("Focus Fire and Shriek: a buff on the troops for 2 s after each Dark Gate (2026-12-29)") {
    auto make = [](const char* troop, bool gate, bool support, const nlohmann::json& vars) {
        nlohmann::json skill = {{"name", troop}, {"level", 20}, {"supports", {nullptr, nullptr, nullptr, nullptr, nullptr}}};
        const bool tank = std::string(troop) == "Summon Spider Tank";
        nlohmann::json lines = {"When casting Dark Gate, Minions summoned by the supported skill gain a buff for 2 s"};
        if (tank) {
            lines.push_back("While the buff is active, 0.5% additional Attack Speed for Minions summoned by the supported skill for every 1 Command the "
                            "summoner has, stacking up to 50 time(s)");
            lines.push_back("While the buff is active, 0.80% additional damage for Minions summoned by the supported skill for every 1 Command the "
                            "summoner has, stacking up to 50 time(s)");
        } else {
            lines.push_back("While the buff is active, +15 base damage coefficient for subsequent effects of Shotgun Effect for High Energy Beam of "
                            "Minions summoned by the supported skill");
            lines.push_back("While the buff is active, +23 additional damage for Minions summoned by the supported skill");
        }
        if (!support) lines = {"+0% additional damage for Minions summoned by the supported skill"};
        skill["supports"][4] = {{"name", std::string(troop) + (tank ? ": Focus Fire (Noble)" : ": Shriek (Noble)")}, {"stars", 1}, {"lines", lines}};
        nlohmann::json build = {{"name", "troops"}, {"items", nlohmann::json::array()}, {"skills", {{"main", troop}, {"active", {skill}}}}};
        if (gate) build["skills"]["active"].push_back({{"name", "Dark Gate"}, {"level", 20}, {"supports", nlohmann::json::array()}});
        build["config"]["vars"] = vars;
        return build;
    };
    auto dps = [&](const char* troop, bool gate, bool support, const nlohmann::json& vars) {
        return calculateMainSkillDps(loadBuild(gameData(), make(troop, gate, support, vars))).dps;
    };
    const char *tank = "Summon Spider Tank", *phantom = "Summon Grim Phantom";
    const nlohmann::json none = nlohmann::json::object(), sixty = {{"command", 60}};
    // Without Dark Gate, nothing.
    CHECK(dps(tank, false, true, sixty) == Approx(dps(tank, false, false, sixty)));
    CHECK(dps(phantom, false, true, sixty) == Approx(dps(phantom, false, false, sixty)));
    // Shriek: +23% for 2 s of every 5.
    CHECK(dps(phantom, true, true, sixty) / dps(phantom, true, false, sixty) == Approx(1.0 + 0.23 * 2 / 5));
    // Focus Fire stops at 50 Command: +40% damage and +25% Attack Speed (Aimed Shot 1.43 a second, 11 ticks of 1/15 s; 1.79, 9).
    const double fire = 1.4 * 11 / 9;
    const double down = dps(tank, true, true, {{"command", 60}, {"dark gate buff up", 0}});   // Config holds it down or up
    CHECK(dps(tank, true, true, {{"command", 60}, {"dark gate buff up", 1}}) / down == Approx(fire));
    CHECK(dps(tank, true, true, sixty) / down == Approx(1.0 + (fire - 1.0) * 2 / 5));

    // Shriek's +15 on a later beam's coefficient, with a weapon's 2 Beams by Isomorphic Arms: 1.9 hits in place of 1.6.
    auto beams = [&](double up) {
        nlohmann::json build = make(phantom, true, true, {{"command", 60}, {"dark gate buff up", up}, {"troop skill casts per second", 0}});
        build["items"] = {{{"slot", "Main Hand"}, {"name", "Test Wand"}, {"type", "Wand"},
                           {"lines", {"1 - 1 Physical Damage", "500 Critical Strike Rating", "1.5 Attack Speed", "+2 Beams"}}},
                          {{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", {"Minions gain the Main-Hand Weapon's bonuses."}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    // Destructive Light Cannon is not cast here (Config: no casts).
    CHECK(beams(1.0) / beams(0.0) == Approx(1.23 * 1.9 / 1.6));

    // Through the fight it comes with Dark Gate's Command, so it is worth more than its share of the time.
    const double plain = dps(phantom, true, false, none), with = dps(phantom, true, true, none);
    CHECK(with / plain > 1.0 + 0.23 * 2 / 5);
    CHECK(with / plain < 1.23);

    // The Dummy: a row of its own, 2 s from each cast, and its runs average the app's DPS.
    const nlohmann::json build = make(phantom, true, true, none);
    const SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), build));
    REQUIRE(r.darkGateBuff);
    DummySettings s;
    s.seconds = 60.0;
    s.runs = 1;
    DummyPlan cold = preBuffedPlan({r});
    cold.coldStart = true;
    addChanceStates(cold, gameData(), build);
    const DummyRun run = simulateDummyRun(cold, s, 0);
    const auto row = std::ranges::find(run.tracks, std::string("Dark Gate's support buff"), &DummyTrack::name);
    REQUIRE(row != run.tracks.end());
    CHECK(row->uptime(60.0) == Approx(2.0 / 5).margin(0.02));
    DummyPlan pre = preBuffedPlan({r});
    addChanceStates(pre, gameData(), build);
    s.runs = 30;
    CHECK(simulateDummy(pre, s).span.mean == Approx(r.dps).epsilon(0.02));
}

namespace {
// `skill` (at Lv. 20) with ring lines, Config vars and other active skills, on the attack fixture's axe.
SkillDpsResult minionRun(const char* skill, std::initializer_list<const char*> ring, const nlohmann::json& vars = nlohmann::json::object(),
                         const nlohmann::json& others = nlohmann::json::array()) {
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = skill;
    build["skills"]["active"] = nlohmann::json::array({{{"name", skill}, {"level", 20}}});
    for (const auto& o : others) build["skills"]["active"].push_back(o);
    nlohmann::json lines = nlohmann::json::array();
    for (const char* l : ring) lines.push_back(l);
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
    if (!vars.empty()) build["config"]["vars"] = vars;
    return calculateMainSkillDps(loadBuild(gameData(), build));
}
std::string troopLine(const SkillDpsResult& r, const std::string& text) {
    const auto at = r.breakdown.sections.find("Troops");
    if (at != r.breakdown.sections.end())
        for (const std::string& l : at->second)
            if (l.find(text) != std::string::npos) return l;
    return {};
}
nlohmann::json growth(double g) { return {{"spirit magus growth", g}}; }
const char* const kNourishment = "Nourishment: When using a skill, +30% additional damage dealt by this skill. Lasts 15 s and stacks up to 10 time(s).";
const char* const kNourishes = "Grants 4 stack(s) of Nourishment to all Spirit Magi when using Trait Skills. Cooldown: 0.1 s";   // 10 stacks held
}   // namespace

// The owner's rulings of 2026-12-23.
TEST_CASE("Spirit Magi: the stacks their hits build, and the rating on the dummy (owner, 2026-12-23)") {
    // Rock Blast at Stage 3: the dummy is 5 enemies within 8 m, so 5 x 3.5%; Config "enemy count" 1 is one.
    const char* enhanced = "+100% chance for Spirit Magi to use an Enhanced Skill";
    auto rock = [&](double g, double enemies) {
        nlohmann::json vars = growth(g);
        vars["enemy count"] = enemies;
        return minionRun("Summon Rock Magus", {enhanced}, vars).dps;
    };
    CHECK(rock(300.0, 1.0) / rock(200.0, 1.0) == Approx(1.035));
    CHECK(minionRun("Summon Rock Magus", {enhanced}, growth(300.0)).dps == Approx(rock(300.0, 5.0)));

    // Permafrost Cast: +1% per 3 of the rating on the dummy; its own Frostbite is there from Stage 2, at the base rating of 10.
    CHECK(minionRun("Summon Frost Magus", {enhanced}, growth(200.0)).frostbiteRating == Approx(10.0));
    CHECK(minionRun("Summon Frost Magus", {enhanced}, growth(100.0)).frostbiteRating == Approx(0.0));
    auto frost = [&](double g, double rating) {
        nlohmann::json vars = growth(g);
        vars["frostbite rating"] = rating;
        return minionRun("Summon Frost Magus", {enhanced}, vars).dps;
    };
    const double at0 = frost(300.0, 0.0), at30 = frost(300.0, 30.0), at90 = frost(300.0, 90.0);
    CHECK(at30 > at0);
    CHECK((at90 - at0) / (at30 - at0) == Approx(3.0));
    CHECK(frost(200.0, 90.0) == Approx(frost(200.0, 0.0)));

    // Blazing Spin at Stage 4: a stack a hit for 2 s, at most 15, while the skill is up.
    const SkillDpsResult fire = minionRun("Summon Fire Magus", {}, growth(400.0));
    CHECK_FALSE(troopLine(fire, "Blazing Spin: ").empty());
    CHECK_FALSE(troopLine(fire, "(CritDamage)").empty());
    CHECK(troopLine(minionRun("Summon Fire Magus", {}, growth(300.0)), "(CritDamage)").empty());
    // Bleak Grass at Stage 3: 4% a stack, multiplying, at most 4 stacks: +17%.
    CHECK(troopLine(minionRun("Summon Erosion Magus", {enhanced}, growth(200.0)), "stacks held on average").empty());
    const SkillDpsResult most = minionRun("Summon Erosion Magus", {enhanced}, growth(300.0));
    CHECK(most.erosionTakenFromMinions == Approx((std::pow(1.04, 4.0) - 1.0) * 100.0).epsilon(0.02));
    const double some = minionRun("Summon Erosion Magus", {}, growth(300.0)).erosionTakenFromMinions;
    CHECK(some > 0.0);
    CHECK(some < most.erosionTakenFromMinions);
}

TEST_CASE("Nature's Party: Nourishment's base effects by Magus (Iris's revived memory)") {
    auto ratio = [](const char* magus, const char* line) {
        return minionRun(magus, {kNourishment, kNourishes, line}, growth(200.0)).dps / minionRun(magus, {kNourishment, kNourishes}, growth(200.0)).dps;
    };
    // Thunder: Numbed on the dummy (+5% Lightning taken) and +2% a stack, 10 held.
    CHECK(ratio("Summon Thunder Magus", "Thunder Magus: Inflicts Numbed on hit. Interval: 0.2s. +2% additional Lightning Damage dealt to Numbed enemies per Nourishment stack") ==
          Approx(1.05 * 1.2));
    CHECK(ratio("Summon Erosion Magus", "Erosion Magus: Inflicts Deterioration on hit") > 1.5);
    CHECK(ratio("Summon Erosion Magus", "Erosion Magus: Inflicts Deterioration on hit") <= 1.6 + 1e-9);
    const char* fire = "Fire Magus: +9% additional Critical Strike Damage and -20% Critical Strike Rating per Nourishment stack";
    const SkillDpsResult burning = minionRun("Summon Fire Magus", {kNourishment, kNourishes, fire}, growth(200.0));
    const SkillDpsResult plain = minionRun("Summon Fire Magus", {kNourishment, kNourishes}, growth(200.0));
    CHECK(burning.critMultiplier == Approx(plain.critMultiplier * 1.9));
    CHECK(burning.critChance < plain.critChance);
    // Frost: +5 Max Frostbite Rating a stack on the base 10.
    CHECK(minionRun("Summon Frost Magus", {kNourishment, kNourishes, "Frost Magus: Restores 5% of Missing Life and Energy Shield to you on hit. Interval: 0.2s. "
                                           "+5 Max Frostbite Rating per Nourishment stack"}, growth(200.0)).frostbiteRating == Approx(60.0));
    // Rock: 0.05% of 20000 Armor is 10 Physical Damage a stack; capped at 70.
    const char* rock = "Rock Magus: Transfers 20% of damage taken to this Minion, and adds Physical Damage equal to 0.05% of Armor per Nourishment stack, up "
                       "to 70 Physical Damage per stack";
    auto armored = [&](const char* armor) {
        return minionRun("Summon Rock Magus", {kNourishment, kNourishes, armor, rock}, growth(200.0)).dps /
               minionRun("Summon Rock Magus", {kNourishment, kNourishes, armor}, growth(200.0)).dps;
    };
    const double little = armored("+20000 Armor"), capped = armored("+400000 Armor");
    CHECK(little > 1.0);
    CHECK((capped - 1.0) / (little - 1.0) == Approx(7.0).epsilon(0.03));
    CHECK(armored("+800000 Armor") == Approx(capped));
}

TEST_CASE("Nourishing Spring Rain: Synthetic Troops by the Magi's Growth, and Nourished too (owner, 2026-12-23)") {
    const nlohmann::json magus = nlohmann::json::array({{{"name", "Summon Rock Magus"}, {"level", 20}}});
    const char* line = "When Spirit Magi are present, +5% additional damage for Synthetic Troop Minions for every 10 Growth, up to +300%";
    const char* troop = "Summon Spider Tank";
    const double plain = minionRun(troop, {}, {}, magus).dps;
    REQUIRE(plain > 0.0);
    CHECK(minionRun(troop, {line}, {}, magus).dps / plain == Approx(1.5));   // the Magi's 100
    CHECK(minionRun(troop, {line, "+900 initial Growth for Spirit Magi"}, {}, magus).dps / plain == Approx(4.0));
    CHECK(minionRun(troop, {line}).dps == Approx(minionRun(troop, {}).dps));   // no Magus, no Growth
    const char* nourished = "Nourishment can be applied to Synthetic Troop Minions";
    CHECK(minionRun(troop, {kNourishment, kNourishes, nourished}, {}, magus).dps / plain == Approx(1.3));
    CHECK(minionRun(troop, {kNourishment, kNourishes}, {}, magus).dps == Approx(plain));
}

TEST_CASE("Machine's Joy: your own hits raise Overload, reset by the Trait Skill; Firebird: a stack a cast (owner, 2026-12-23)") {
    const char* calling = "Within 4 s after a Summon Skill is cast, all your Minions will gain Overload. Cooldown: 12 s";
    const char* grants = "Overload grants +60% additional damage";
    const char* joy = "[Machine's Joy] +3% additional Overload Effect on hit. Stacks up to 30 time(s) (multiplies). Removes all stacks when casting a Trait Skill";
    auto run = [&](double hits) {
        return minionRun("Summon Spider Tank", {calling, grants, joy}, {{"your hits per second", hits}, {"other summon skill casts per second", 0.2}});
    };
    CHECK(troopLine(run(0.0), "Machine's Joy").empty());
    CHECK(run(10.0).dps > run(2.0).dps);
    CHECK(run(2.0).dps > run(0.0).dps);
    CHECK(troopLine(run(100000.0), "Machine's Joy").find("x2.4") != std::string::npos);   // 1.03^30 = 2.427
    const std::string bird = troopLine(minionRun("Module: Goblin Priest", {}), "Firebird: 0");
    INFO(bird);
    CHECK(bird.find("(GainAs)") != std::string::npos);
}

TEST_CASE("Calibrate counts your hits of the last 2 s, up to 15; Fury Program needs a Minion on Low Life") {
    const char* calibrate = "For each hit the summoner landed in the last 2 s, +7% additional damage for Minions summoned by the supported skill. Stacks up to 15 time(s)";
    auto run = [&](const char* line, double hits) { return minionRun("Summon Spider Tank", {line}, {{"your hits per second", hits}}).dps; };
    const double plain = run("+0% additional Minion Damage", 0.0);
    CHECK(run(calibrate, 0.0) / plain == Approx(1.0));
    CHECK(run(calibrate, 2.0) / plain == Approx(1.28));
    CHECK(run(calibrate, 50.0) / plain == Approx(2.05));
    // Worked out from the skills ticked for Full DPS.
    const nlohmann::json strike = nlohmann::json::array({{{"name", "Moon Strike"}, {"level", 20}, {"full_dps", true}}});
    CHECK(minionRun("Summon Spider Tank", {calibrate}, {}, strike).dps > plain);
    const char* fury = "+25% additional damage when a Minion summoned by this skill is at Low Life";
    CHECK(run(fury, 0.0) / plain == Approx(1.0));
    const ParseResult p = parseModLine(fury);
    REQUIRE(p.mods.size() == 1);
    CHECK(p.mods[0].conditions.at(0).flag == "minion at low life");
}

TEST_CASE("Other slotted skills: Bleak Grass' Erosion taken reaches yours, your ticked skills' hits feed Machine's Joy (owner, 2026-12-23)") {
    const nlohmann::json erosion = nlohmann::json::array({{{"name", "Summon Erosion Magus"}, {"level", 20}}});
    const char* toErosion = "Converts 100% of Physical Damage to Erosion Damage";
    const double low = minionRun("Moon Strike", {toErosion}, growth(200.0), erosion).dps, high = minionRun("Moon Strike", {toErosion}, growth(300.0), erosion).dps;
    REQUIRE(low > 0.0);
    CHECK(high > low * 1.02);
    CHECK(high < low * std::pow(1.04, 4.0) + 1e-6);
    CHECK(minionRun("Moon Strike", {}, growth(300.0), erosion).dps == Approx(minionRun("Moon Strike", {}, growth(200.0), erosion).dps));   // Physical
    const char* joy = "[Machine's Joy] +3% additional Overload Effect on hit. Stacks up to 30 time(s) (multiplies). Removes all stacks when casting a Trait Skill";
    auto text = [&](bool ticked) {
        const nlohmann::json strike = nlohmann::json::array({{{"name", "Moon Strike"}, {"level", 20}, {"full_dps", ticked}}});
        return troopLine(minionRun("Summon Spider Tank", {"Within 4 s after a Summon Skill is cast, all your Minions will gain Overload. Cooldown: 12 s",
                                                          "Overload grants +60% additional damage", joy}, {{"other summon skill casts per second", 0.2}}, strike),
                         "Machine's Joy");
    };
    CHECK(text(false).empty());
    CHECK_FALSE(text(true).empty());
}

TEST_CASE("Origin of Thunder gains an additional effect: yours and your Minions', while you have that Origin (2026-12-25)") {
    const char* line = "Origin of Thunder gains an additional effect: +12% additional Lightning Damage for you and your Minions";
    // Chain Lightning with a Magus in a passive slot; `extra` on the gloves.
    auto run = [](const char* main, const char* magus, std::vector<std::string> extra, nlohmann::json supports = nlohmann::json::array()) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = main;
        build["skills"]["active"] = {{{"name", main}, {"level", 20}, {"supports", nlohmann::json::array()}}};
        if (*magus) build["skills"]["passive"] = {{{"name", magus}, {"level", 20}, {"supports", supports}}};
        build["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", extra}});
        const BuildState b = loadBuild(gameData(), build);
        for (const LineReport& l : b.lines)
            if (l.line.starts_with("Origin of")) CHECK(l.ok);
        return calculateMainSkillDps(b);
    };
    const char* bolt = "Chain Lightning";
    const double base = run(bolt, "Summon Thunder Magus", {}).hitDps;
    REQUIRE(base > 0.0);
    CHECK(run(bolt, "Summon Thunder Magus", {line}).hitDps == Approx(base * 1.12));
    // Without Origin of Thunder it does nothing.
    CHECK(run(bolt, "", {line}).hitDps == Approx(run(bolt, "", {}).hitDps));
    CHECK(run(bolt, "Summon Fire Magus", {line}).hitDps == Approx(run(bolt, "Summon Fire Magus", {}).hitDps));
    // Other damage types are not raised.
    CHECK(run(bolt, "Summon Fire Magus", {"Origin of Fire gains an additional effect: +12% additional Fire Damage for you and your Minions"}).hitDps ==
          Approx(run(bolt, "Summon Fire Magus", {}).hitDps));
    // Scaled as the Origin is: by all Origin Effect, and by the summon's own supports.
    const char* effect = "+100% Origin of Spirit Magus Effect";
    CHECK(run(bolt, "Summon Thunder Magus", {line, effect}).hitDps == Approx(run(bolt, "Summon Thunder Magus", {effect}).hitDps * 1.24));
    const nlohmann::json superpower = {{{"name", "Precise: Superpower"}, {"level", 20}, {"lines", {"+50% Origin of Spirit Magus effect for the supported skill"}}}};
    const double with = run(bolt, "Summon Thunder Magus", {line}, superpower).hitDps / run(bolt, "Summon Thunder Magus", {}, superpower).hitDps;
    CHECK(with > 1.12);
    // The Magus' own Lightning hits take it too, once.
    const double magus = run("Summon Thunder Magus", "", {}).dps;
    REQUIRE(magus > 0.0);
    CHECK(run("Summon Thunder Magus", "Summon Thunder Magus", {line}).dps == Approx(run("Summon Thunder Magus", "Summon Thunder Magus", {}).dps * 1.12));
}

TEST_CASE("Minions' own Life and defences") {
    const GameData& data = gameData();
    auto summon = [](const char* name, int level = 20, std::vector<std::string> supports = {}) {
        nlohmann::json skill = {{"name", name}, {"level", level}, {"supports", nlohmann::json::array()}};
        for (const std::string& s : supports) skill["supports"].push_back({{"name", s}, {"level", 20}});
        return skill;
    };
    auto load = [&](std::vector<nlohmann::json> active, std::vector<std::string> lines = {}, nlohmann::json config = nlohmann::json::object(),
                    std::vector<nlohmann::json> passive = {}) {
        return loadBuild(data, {{"skills", {{"main", active[0]["name"]}, {"active", active}, {"passive", passive}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}},
                                {"config", config}});
    };
    auto of = [](const BuildState& b, std::size_t i = 0) { return minionDefences(b, calculateDefences(b)).at(i); };
    enum { Physical, Fire, Cold, Lightning, Erosion };
    const nlohmann::json guard = summon("Summon Machine Guard");

    // tlidb's table: 1,500 Life, 39,130 Armor (60% against a level 90 enemy), 60% to every resistance; no Regeneration.
    const MinionDefences plain = of(load({guard}));
    CHECK(plain.skill == "Summon Machine Guard");
    CHECK(plain.count == 4);
    CHECK(plain.maxLife == 1500.0);
    CHECK(plain.armorReduction == Approx(0.6).epsilon(0.001));
    CHECK(plain.fire.effective == 60.0);
    CHECK(plain.types[Physical].maxHit == Approx(1500 / 0.4).epsilon(0.001));
    CHECK(plain.types[Fire].maxHit == Approx(1500 / (0.4 * (1 - 0.36))).epsilon(0.001));
    CHECK(plain.types[Fire].dot == Approx(1500 / 0.4));
    CHECK(plain.types[Fire].maxCritHit == Approx(plain.types[Fire].maxHit / 1.5));
    CHECK(plain.lifePerSecond == 0.0);
    // Levels past 20 give Armor, not Life: the 80% cap at Lv. 30. A Spirit Magus has three times the Life, and regenerates 4%.
    const MinionDefences high = of(load({summon("Summon Machine Guard", 30)}));
    CHECK(high.maxLife == 1500.0);
    CHECK(high.armorReduction == Approx(0.8).epsilon(0.0001));
    const MinionDefences magus = of(load({guard}, {}, nlohmann::json::object(), {summon("Summon Frost Magus")}), 1);
    CHECK(magus.magus);
    CHECK(magus.maxLife == 4500.0);
    CHECK(magus.lifePerSecond == Approx(180.0));

    // Only lines that name Minions reach them, each kind its own.
    auto with = [&](std::string line) { return of(load({guard}, {std::move(line)})); };
    CHECK(with("+50% Max Life").maxLife == 1500.0);
    CHECK(with("+50% Armor").armor == plain.armor);
    CHECK(with("-20% additional damage taken").types[Fire].maxHit == Approx(plain.types[Fire].maxHit));
    CHECK(with("+20% Minion Max Life").maxLife == Approx(1800.0));
    CHECK(with("-90% additional damage taken by Minions").types[Physical].maxHit == Approx(plain.types[Physical].maxHit * 10));
    CHECK(with("-40% additional damage taken by Synthetic Troop Minions").types[Cold].maxHit == Approx(plain.types[Cold].maxHit / 0.6));
    CHECK(with("-80% additional damage taken by Spirit Magi").types[Cold].maxHit == Approx(plain.types[Cold].maxHit));
    CHECK(std::isinf(with("Minions are immune to Fire Damage").types[Fire].maxHit));
    CHECK(with("Minions are immune to Fire Damage").types[Cold].maxHit == Approx(plain.types[Cold].maxHit));
    CHECK(with("Adds 14% of Max Life to Minion Energy Shield").maxEnergyShield == Approx(210.0));
    CHECK(with("3% Minion Life Regeneration per second").lifePerSecond == Approx(45.0));
    const MinionDefences resisting = with("+20% Minion Elemental Resistance");   // past the 60% max: no use
    CHECK(resisting.fire.total == 80.0);
    CHECK(resisting.fire.effective == 60.0);
    // None of them is yours.
    const Defences yours = calculateDefences(load({guard}, {"-90% additional damage taken by Minions", "+20% Minion Elemental Resistance", "Adds 14% of Max Life to Minion Energy Shield"}));
    CHECK(yours.fire.total == calculateDefences(load({guard})).fire.total);
    CHECK(yours.maxEnergyShield == 0.0);
    CHECK(yours.fireEhp.maxHit == Approx(calculateDefences(load({guard})).fireEhp.maxHit));

    // Command: -2% additional damage taken a point; Bond: -50% a stack; each multiplies (owner, 2026-12-25).
    const nlohmann::json command = {{"vars", {{"command", 30}}}};
    CHECK(of(load({guard}, {}, command)).types[Physical].maxHit == Approx(plain.types[Physical].maxHit / std::pow(0.98, 30)));
    CHECK(of(load({guard}, {}, {{"vars", {{"stack of bond", 3}}}, {"flags", {"having bond"}}})).types[Physical].maxHit == Approx(plain.types[Physical].maxHit * 8));

    // Supports, for their own skill's Minions only, on a skill that is not the main one too.
    const BuildState two = load({guard, summon("Summon Spider Tank", 20, {"Defense Form"})});
    CHECK(of(two, 0).maxLife == 1500.0);
    CHECK(of(two, 1).maxLife == Approx(1500 * 1.1475));
    CHECK(of(two, 1).types[Physical].maxHit == Approx(plain.types[Physical].maxHit * 1.1475 / 0.855));
    nlohmann::json field = guard;
    field["supports"] = {{{"name", "Synthetic Troop: Force Field (Magnificent)"}, {"stars", 1},
                          {"lines", {"+90% Max Life as Energy Shield for Minions summoned by the supported skill when having at least 30 Command"}}}};
    CHECK(of(load({field}, {}, command)).maxEnergyShield == Approx(1350.0));
    CHECK(of(load({field})).maxEnergyShield == 0.0);
}

TEST_CASE("Commander's Gambit: Minions hold three times your Blessings, at the normal bonuses; you get nothing (owner, 2026-12-26)") {
    const auto with = [](std::vector<std::string> lines, nlohmann::json vars) {
        const BuildState b = loadBuild(gameData(), {{"skills", {{"main", "Summon Machine Guard"}, {"active", {{{"name", "Summon Machine Guard"}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                    {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}},
                                                    {"config", {{"vars", vars}}}});
        const SkillDpsResult r = calculateMainSkillDps(b);
        return std::pair{r.dps, minionDefences(b, r.defences).at(0).types[0].taken};
    };
    const std::vector<std::string> gambit = {"-100% additional Tenacity Blessing, Agility Blessing, and Focus Blessing Effect",
                                             "When gaining any Blessing, Minions within 10m also gain it",
                                             "Minions' Max Blessing Stacks are three times your own"};
    const nlohmann::json focus = {{"focus blessing", 4.0}}, tenacity = {{"tenacity blessing", 4.0}}, zero = nlohmann::json::object();
    const auto plain = with({}, zero);
    CHECK(with({}, focus).first == Approx(plain.first));   // yours never reached them
    CHECK(with(gambit, zero).first == Approx(plain.first));
    CHECK(with(gambit, focus).first == Approx(plain.first * 1.6));   // 12 stacks of 5%
    CHECK(with({gambit[0], gambit[1]}, focus).first == Approx(plain.first * 1.2));   // without the third line: 4
    CHECK(with(gambit, tenacity).second == Approx(plain.second * std::pow(0.96, 12)));
    CHECK(with({gambit[0]}, tenacity).second == Approx(plain.second));
    const auto quick = with(gambit, {{"agility blessing", 4.0}});   // +48% speed (whole 1/15 s) and 24% additional damage
    CHECK(quick.first > plain.first * 1.24 * 1.2);
    CHECK(quick.first < plain.first * 1.24 * 1.6);
}

TEST_CASE("Minions' Spell Burst works as yours: the charges and one more cast, each full recharge (owner, 2026-12-26)") {
    const auto with = [](const char* skill, std::vector<std::string> lines, nlohmann::json vars = nlohmann::json::object()) {
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                            {"items", {{{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", lines}}}},
                                                            {"config", {{"vars", vars}}}})).dps;
    };
    // Machine Guards attack: nothing. A Goblin Priest or a Phantom casts Spells.
    CHECK(with("Summon Machine Guard", {"+4 Minion Max Spell Burst"}) == Approx(with("Summon Machine Guard", {})));
    const double plain = with("Summon Grim Phantom", {});
    REQUIRE(plain > 0.0);
    CHECK(with("Summon Grim Phantom", {"+4 Max Spell Burst"}) == Approx(plain));   // yours is not theirs
    // The Phantom casts its cannon (1 s) with each cast of your summon, 0.2 a second, and beams (0.8 s) in the 0.8 s left: 1 a second.
    const double cannon = 0.2 * 157.0 / (0.2 * 157.0 + 46.0), beam = 1.0 - cannon;   // their shares of the damage
    // Both burst, 0.833 s a cast: every second one, x3 with 4 charges. The second cast times come out of the beams.
    const double t = 1.0 / 1.2, kept = (0.8 - t * 0.1) / (0.8 + t * 0.5);
    CHECK(with("Summon Grim Phantom", {"+4 Minion Max Spell Burst"}) == Approx(plain * 3.0 * (cannon + beam * kept)));
    // Charged in half the time: every cast.
    const double fast = (0.8 - t * 0.2) / (0.8 + t);
    CHECK(with("Summon Grim Phantom", {"+4 Minion Max Spell Burst", "+100% Minion Spell Burst Charge Speed"}) == Approx(plain * 5.0 * (cannon + beam * fast)));
    // Golden Rein: +2 for each Summon Skill cast recently, up to 4.
    const char* rein = "+2 to Minion Max Spell Burst every time a Summon Skill is cast recently, up to +4";
    CHECK(with("Summon Grim Phantom", {rein}) == Approx(plain * 3.0 * (cannon + beam * kept)));
    CHECK(with("Summon Grim Phantom", {rein}, {{"summon skills cast recently", 1.0}}) == Approx(plain * 2.0 * (cannon + beam * kept)));
    CHECK(with("Summon Grim Phantom", {rein}, {{"summon skills cast recently", 0.0}}) == Approx(plain));
    // Undercurrent bars the beam: each cannon is a burst, x5, and takes 1 s more from the beams every 5 s.
    CHECK(with("Summon Grim Phantom", {rein, "The High Energy Beam cast by Minions can't activate Spell Burst"}) == Approx(plain * (cannon * 5.0 + beam * 0.75)));
    // The cannon barred: a beam's burst takes 1.6 s of the beams' 0.8 s a second, one each 2 s: 2.5 casts a second.
    CHECK(with("Summon Grim Phantom", {rein, "The Destructive Light Cannon cast by Minions can't activate Spell Burst"}) == Approx(plain * (cannon + beam * 2.5)));
    // Aflame bars a Magus' Enhanced Skill only.
    const char* chance = "+50% chance for Spirit Magi to use an Enhanced Skill";
    const double both = with("Summon Fire Magus", {rein, chance});
    const double basic = with("Summon Fire Magus", {rein, chance, "The Enhanced Skills of Minions can't activate Spell Burst"});
    CHECK(basic < both);
    CHECK(basic > with("Summon Fire Magus", {chance}));
}

TEST_CASE("Isomorphic Arms: Minions gain the main-hand weapon's damage and affixes, not its base speed or crit (tlidb's hover)") {
    const char* arms = "Minions gain the Main-Hand Weapon's bonuses.";
    const auto with = [](const char* skill, const char* slot, std::vector<std::string> weapon, std::vector<std::string> belt) {
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                            {"items", {{{"slot", slot}, {"name", "Test Wand"}, {"type", "Wand"}, {"lines", weapon}},
                                                                       {{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", belt}}}}})).dps;
    };
    const std::vector<std::string> base{"100 - 200 Physical Damage", "500 Critical Strike Rating", "1.5 Attack Speed"};
    const auto and_ = [&](std::vector<std::string> more) {
        more.insert(more.begin(), base.begin(), base.end());
        return more;
    };
    for (const char* skill : {"Summon Grim Phantom", "Summon Machine Guard", "Summon Fire Magus"}) {
        INFO(skill);
        const double none = with(skill, "Main Hand", base, {});
        REQUIRE(none > 0.0);
        const double armed = with(skill, "Main Hand", base, {arms});
        CHECK(armed > none);
        CHECK(with(skill, "Off Hand", base, {arms}) == Approx(none));
        // The weapon's own % Physical Damage is part of its damage; its gear crit and speed are its base's.
        CHECK(with(skill, "Main Hand", and_({"+100% gear Physical Damage"}), {arms}) - none == Approx(2.0 * (armed - none)));
        CHECK(with(skill, "Main Hand", and_({"+50% gear Attack Speed", "+100 gear Critical Strike Rating"}), {arms}) == Approx(armed));
        // An affix counts as a Minion line of the same text would; without the talent it is yours alone, and a Minion line counts once.
        CHECK(with(skill, "Main Hand", and_({"+50% additional damage"}), {}) == Approx(none));
        CHECK(with(skill, "Main Hand", and_({"+50% additional damage"}), {arms}) == Approx(armed * 1.5));
        CHECK(with(skill, "Main Hand", and_({"+50% additional Minion Damage"}), {arms}) == Approx(armed * 1.5));
        CHECK(with(skill, "Main Hand", base, {arms, "+50% additional damage"}) == Approx(armed));
    }
    // A Physical weapon on Physical skills, Spells as Attacks (owner's clip, 2026-12-26): 300 Base Damage and 150 more.
    CHECK(with("Summon Machine Guard", "Main Hand", base, {arms}) == Approx(with("Summon Machine Guard", "Main Hand", base, {}) * 1.5));
    const double none = with("Summon Grim Phantom", "Main Hand", base, {});
    // The weapon's damage is dealt as the skill's type (Blazing Dance: "Deals Spell Fire Damage equal to 111% of Base Damage"): a
    // Physical sword's gains from Fire lines in full, and a Fire one's does as much.
    const double fire = with("Summon Fire Magus", "Main Hand", base, {arms});
    CHECK(fire == Approx(with("Summon Fire Magus", "Main Hand", base, {}) * 1.5));
    CHECK(with("Summon Fire Magus", "Main Hand", base, {arms, "+50% additional Minion Fire Damage"}) == Approx(fire * 1.5));
    CHECK(with("Summon Fire Magus", "Main Hand", {"100 - 200 Fire Damage", "500 Critical Strike Rating", "1.5 Attack Speed"}, {arms}) == Approx(fire));
    // "+N Beams" on the weapon reach the Minion with the talent; your own do not (owner, 2026-12-29).
    CHECK(with("Summon Grim Phantom", "Main Hand", and_({"+2 Beams"}), {arms}) > with("Summon Grim Phantom", "Main Hand", base, {arms}) * 1.4);
    CHECK(with("Summon Grim Phantom", "Main Hand", and_({"+2 Beams"}), {}) == Approx(none));
    CHECK(with("Summon Grim Phantom", "Main Hand", base, {arms, "+2 Beams"}) == Approx(with("Summon Grim Phantom", "Main Hand", base, {arms})));
    // Affixes keep their tags.
    const double armed = with("Summon Grim Phantom", "Main Hand", base, {arms});
    CHECK(armed == Approx(none * 1.5));
    CHECK(with("Summon Grim Phantom", "Main Hand", and_({"+50% additional Spell Damage"}), {arms}) == Approx(armed * 1.5));
    CHECK(with("Summon Grim Phantom", "Main Hand", and_({"+50% additional Attack Damage"}), {arms}) == Approx(armed));
    CHECK(with("Summon Grim Phantom", "Main Hand", base, {arms, "+30% additional Spell Damage for Minions when wielding a Wand or Tin Staff"}) == Approx(armed * 1.3));
}

TEST_CASE("Comradeship, the Minions' own Hasten, Aggression and Affliction, Command Return Speed") {
    const auto with = [](const char* skill, std::vector<std::string> belt, std::vector<std::string> ring = {}) {
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                            {"items", {{{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", belt}},
                                                                       {{"slot", "Left Ring"}, {"name", "Test Ring"}, {"lines", ring}}}}}));
    };
    const char* belts = "[Comradeship] Minions gain the Belt's bonuses.";
    for (const char* skill : {"Summon Grim Phantom", "Summon Fire Magus"}) {
        INFO(skill);
        const double plain = with(skill, {}).dps;
        REQUIRE(plain > 0.0);
        CHECK(with(skill, {"+50% additional damage"}).dps == Approx(plain));
        CHECK(with(skill, {belts, "+50% additional damage"}).dps == Approx(plain * 1.5));
        CHECK(with(skill, {belts, "+50% additional Minion Damage"}).dps == Approx(plain * 1.5));   // once
        CHECK(with(skill, {belts}, {"+50% additional damage"}).dps == Approx(plain));              // the belt's only
    }
    // Attack Aggression: +5% Attack Damage and Attack Speed (whole 1/15 s), more with its Effect; nothing for Spells.
    const double guard = with("Summon Machine Guard", {}).dps, phantom = with("Summon Grim Phantom", {}).dps;
    const char* aggression = "Both you and your Minions have Attack Aggression";
    CHECK(with("Summon Machine Guard", {aggression}).dps >= Approx(guard * 1.05));
    CHECK(with("Summon Machine Guard", {aggression, "+100% Attack Aggression Effect"}).dps > with("Summon Machine Guard", {aggression}).dps);
    CHECK(with("Summon Grim Phantom", {aggression}).dps == Approx(phantom));
    CHECK(with("Summon Machine Guard", {"Minions have Hasten"}).dps > guard);
    CHECK(with("Summon Machine Guard", {"Has Hasten"}).dps == Approx(guard));   // yours is not theirs
    // Their Affliction, at 100 points, doubles their Damage Over Time: a Fire Magus' Blazing Spin, not its hits.
    const double magus = with("Summon Fire Magus", {}).dps;
    const char* affliction = "+8 Affliction inflicted per second by Minions";
    const double spin = with("Summon Fire Magus", {affliction}).dps - magus;
    CHECK(spin > 0.0);
    CHECK(spin < magus);
    CHECK(with("Summon Fire Magus", {affliction, "+50% Minion Affliction Effect"}).dps - magus == Approx(1.5 * spin));
    CHECK(with("Summon Fire Magus", {"+8 Affliction inflicted per second"}).dps == Approx(magus));
    // Iron Nest: a gain of 12 a second only flickers against a return of 13; at 35% of it, it holds.
    CHECK(with("Summon Machine Guard", {"+12 Command per second"}).dps < guard * 1.02);
    CHECK(with("Summon Machine Guard", {"+12 Command per second", "-65% Command Return Speed per second"}).dps > guard * 1.2);
}

TEST_CASE("Minions' Life and Armor in their damage") {
    const GameData& data = gameData();
    // Peril of Synthetic Troops: shares of your own Max Life and Energy Shield on their base.
    nlohmann::json build = {{"skills", {{"main", "Summon Machine Guard"}, {"active", {{{"name", "Summon Machine Guard"}}}}}},
                            {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"},
                                        {"lines", {"+1000 Max Energy Shield", "[Peril of Synthetic Troops] Adds 9% of the player's Max Life to the Base Life of Synthetic Troop Minions",
                                                   "Adds 6% of the player's Max Energy Shield to the Base Energy Shield of Synthetic Troop", "+20% Minion Max Life"}}}}}};
    const BuildState peril = loadBuild(data, build);
    CHECK(peril.config.varOr("synthetic troop max life", 0.0) == Approx((1500 + 0.09 * calculateDefences(peril).maxLife) * 1.2));
    CHECK(peril.config.varOr("synthetic troop max energy shield", 0.0) == Approx(60.0));

    // Stone Refinement: +1% damage for every 2300 Armor the Magus has, your Armor bonuses on it as well (a line its card always gives).
    auto rock = [&](std::vector<std::string> lines, std::vector<std::string> gear) {
        nlohmann::json skill = {{"name", "Summon Rock Magus"}, {"level", 20},
                                {"supports", {{{"name", "Summon Rock Magus: Stone Refinement (Noble)"}, {"stars", 1}, {"lines", lines}}}}};
        nlohmann::json b = {{"skills", {{"main", "Summon Rock Magus"}, {"active", {skill}}}},
                            {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", gear}}}}};
        return calculateMainSkillDps(loadBuild(data, b)).uncappedDps;
    };
    const std::string shared = "100% of the bonus and additional bonus to the Summoner's Armor is also applied to Minions summoned by the supported skill",
                      damage = "+1% additional damage for Minions summoned by the supported skill for every 2300 Armor they have, up to 75%";
    const double none = rock({shared}, {});
    REQUIRE(none > 0.0);
    CHECK(rock({shared, damage}, {}) == Approx(none * (1 + std::floor(39130 / 2300.0) / 100)).epsilon(0.001));
    CHECK(rock({shared, damage}, {"+100% Armor"}) == Approx(none * (1 + std::floor(2 * 39130 / 2300.0) / 100)).epsilon(0.001));
}

TEST_CASE("What costs Minions Life: Friend Nemesis, and Mind Control: Enthrall with its damage for each one") {
    auto run = [](std::vector<std::string> lines, double hitEvery) {
        const BuildState b = loadBuild(gameData(), {{"skills", {{"main", "Summon Machine Guard"}, {"active", {{{"name", "Summon Machine Guard"}, {"level", 20}}}},
                                                                {"passive", {{{"name", "Summon Frost Magus"}, {"level", 20}}}}}},
                                                    {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}},
                                                    {"config", {{"vars", {{"seconds between enemy hits", hitEvery}}}}}});
        return minionDefences(b, calculateDefences(b));
    };
    const std::string takes = "Spirit Magi take 1000 Secondary Physical Damage when they are not at Full Life. Interval: 0.5 s.",
                      removes = "When taking damage, removes (10–20)% Max Life from Spirit Magi. Interval: 0.2 s";
    const auto taken = run({takes}, 0);
    REQUIRE(taken.size() == 2);
    CHECK(taken[0].lifeLostPerSecond == 0.0);   // a Synthetic Troop
    CHECK(taken[1].lifeLostPerSecond == Approx(2000 * taken[1].types[0].taken));
    CHECK(run({removes}, 0)[1].lifeLostPerSecond == 0.0);
    CHECK(run({removes}, 1)[1].lifeLostPerSecond == Approx(0.2 * 4500));
    CHECK(run({removes}, 0.15)[1].lifeLostPerSecond == Approx(0.2 * 4500 / 0.3));   // each second hit

    auto mind = [](bool enthrall, bool guard, double linked = -1.0) {
        nlohmann::json skill = {{"name", "Mind Control"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        if (enthrall)
            skill["supports"].push_back({{"name", "Mind Control: Enthrall (Noble)"}, {"lines", {"The supported skill links to your own Minions whenever possible, removing 10% of Minions' Life per second. "
                                                                                               "This skill deals +(13–14)% additional damage to enemies for every Minion it is linked to, up to 6 Minions"}}});
        nlohmann::json active = nlohmann::json::array({skill});
        if (guard) active.push_back({{"name", "Summon Machine Guard"}, {"level", 20}});
        nlohmann::json build = {{"skills", {{"main", "Mind Control"}, {"active", active}}}};
        if (linked >= 0.0) build["config"]["vars"]["minions linked"] = linked;
        return loadBuild(gameData(), build);
    };
    const BuildState four = mind(true, true);
    CHECK(minionDefences(four, calculateDefences(four)).at(0).lifeLostPerSecond == Approx(150.0));
    CHECK(minionDefences(mind(false, true), calculateDefences(mind(false, true))).at(0).lifeLostPerSecond == 0.0);
    auto dps = [&](double linked) { return calculateMainSkillDps(mind(true, true, linked)).dps; };
    CHECK(calculateMainSkillDps(four).dps / dps(0) == Approx(1 + 4 * 0.14));   // Machine Guards: 4
    CHECK(dps(9) / dps(0) == Approx(1 + 6 * 0.14));
    CHECK(calculateMainSkillDps(mind(true, false)).dps == Approx(dps(0)));
}

TEST_CASE("Minions' Block, Regain and Life while they have Overload") {
    auto load = [](nlohmann::json active, std::vector<std::string> lines = {}, nlohmann::json passive = nlohmann::json::array(), nlohmann::json config = nlohmann::json::object()) {
        return loadBuild(gameData(), {{"skills", {{"main", active["name"]}, {"active", {active}}, {"passive", passive}}},
                                      {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}, {"config", config}});
    };
    auto of = [](const BuildState& b) { return minionDefences(b, calculateDefences(b)).at(0); };
    nlohmann::json module = {{"name", "Module: Ratlin Stormer Captain"}, {"level", 20}};
    const MinionDefences plain = of(load(module));
    CHECK(plain.block == 0.0);
    CHECK(plain.regainPerSecond == 0.0);
    // Block Protocol: every hit blocked, 30% off it; damage over time is not.
    module["module_affixes"] = {"Block Protocol"};
    const MinionDefences blocks = of(load(module));
    CHECK(blocks.block == 100.0);
    CHECK(blocks.types[1].maxHit == Approx(plain.types[1].maxHit / 0.7));
    CHECK(blocks.types[1].dot == Approx(plain.types[1].dot));
    // Restoration Protocol: 10% of what is missing each 0.5 s.
    module["module_affixes"] = {"Restoration Protocol"};
    CHECK(of(load(module)).regainPerSecond == Approx(0.1 * (plain.maxLife + plain.maxEnergyShield) / 2 / 0.5));
    // Nurturing Breeze: your Regain bonuses, twice, on the Magus you are Merged with only.
    const nlohmann::json magus = {{"name", "Summon Rock Magus"}, {"level", 20}};
    const std::string merge = "Merges with Spirit Magi after casting the Trait Skill, entering the Vigilant state. Merged Spirit Magi gain 5 stack(s) of "
                              "Breeze. Casting the Trait Skill again will remove the Vigilant state";
    const std::vector<std::string> regain = {"+4% Life Regain and Energy Shield Regain", "-20% additional Life Regain Interval",
                                             "200% of the bonus and additional bonus to Life Regain, Shield Regain, Life Regain Interval, and Shield Regain Interval is also applied to Merged Spirit Magi"};
    CHECK(of(load(magus, regain)).regainPerSecond == 0.0);
    std::vector<std::string> merged = regain;
    merged.push_back(merge);
    const MinionDefences rock = of(load(magus, merged));
    CHECK(rock.regainPerSecond == Approx(0.08 * rock.maxLife / 2 / (0.5 * 0.6)));

    // Self-Reconstruct: 1% a second for every 5 Command, for the share of the time Overload is up.
    const nlohmann::json guard = {{"name", "Summon Machine Guard"}, {"level", 20}};
    std::vector<std::string> overload = {"Minions with Overload regenerate 1% Max Life per second for every 5 Command owned", "Overload grants +60% additional damage"};
    auto regen = [&](double command, double up) {
        const BuildState b = load(guard, overload, nlohmann::json::array(), {{"vars", {{"command", command}, {"overload up", up}}}});
        return minionDefences(b, calculateMainSkillDps(b).defences).at(0).lifePerSecond;
    };
    CHECK(regen(50, 1) == Approx(0.10 * 1500));
    CHECK(regen(50, 0.5) == Approx(0.05 * 1500));
    CHECK(regen(50, 0) == 0.0);
}

TEST_CASE("Damage transferred to a Minion: the hit on you that kills it") {
    auto run = [](std::vector<std::string> lines, std::vector<std::string> supports = {}) {
        nlohmann::json guard = {{"name", "Summon Machine Guard"}, {"level", 20}}, magus = {{"name", "Summon Frost Magus"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        for (const std::string& s : supports) magus["supports"].push_back({{"name", s}, {"level", 20}});
        const BuildState b = loadBuild(gameData(), {{"skills", {{"main", "Summon Machine Guard"}, {"active", {guard}}, {"passive", {magus}}}},
                                                    {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}});
        const Defences d = calculateDefences(b);
        return std::pair{d, minionDefences(b, d)};
    };
    const std::string tenth = "10% of damage taken is transferred to a random Minion";
    CHECK(std::isinf(run({}).second[0].yourHit[1]));
    // A tenth of what your mitigation leaves, off 1,500 Life or a Magus' 4,500; what lowers the Minion's own hits does not help.
    const auto [d, minions] = run({tenth, "-50% additional damage taken by Minions"});
    REQUIRE(minions.size() == 2);
    const double before = d.fireEhp.taken / 0.9;
    CHECK(minions[0].yourHit[1] == Approx(1500 / (0.1 * before)));
    CHECK(minions[1].yourHit[1] == Approx(4500 / (0.1 * before)));
    // Protection Field: to its own skill's Minions, on top of the other line.
    const auto [field, both] = run({tenth}, {"Protection Field"});
    REQUIRE(field.toMinion > 0.1);
    CHECK(both[0].transferred == Approx(0.1));
    CHECK(both[1].transferred == Approx(field.toMinion));
}

TEST_CASE("Minion lines once passed over as having no effect: flat damage, one type, Penetration, speeds, Max Damage (2026-12-26)") {
    auto run = [](const char* skill, std::vector<std::string> lines, nlohmann::json others = nlohmann::json::array(), nlohmann::json support = nullptr) {
        nlohmann::json main = {{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}};
        if (!support.is_null()) main["supports"].push_back(support);
        nlohmann::json active = nlohmann::json::array({main});
        for (const auto& name : others) active.push_back({{"name", name}, {"level", 20}});
        const nlohmann::json build = {{"name", "minions"}, {"skills", {{"main", skill}, {"active", active}}},
                                      {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}},
                                      {"config", {{"vars", {{"spirit magus growth", 500}, {"command", 0}}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const char *tank = "Summon Spider Tank", *thunder = "Summon Thunder Magus", *storm = "Module: Ichi Storm";
    const double plain = run(tank, {});
    REQUIRE(plain > 0.0);
    CHECK(run(tank, {"+50% Physical Damage for Minions"}) == Approx(plain * 1.5));
    CHECK(run(tank, {"+30% additional Physical Damage for Minions"}) == Approx(plain * 1.3));
    CHECK(run(tank, {"Adds 300 - 300 Physical Damage to Minions"}) == Approx(plain * 2.0));   // Base Damage 300, the same share
    CHECK(run(tank, {"Adds 100 - 100 Fire Damage to Minions"}) > plain * 1.2);
    CHECK(run(tank, {"+12% additional Max Damage for Minions"}) == Approx(plain * 1.06));
    CHECK(run(tank, {"+50% Minion Movement Speed, Attack Speed, and Cast Speed"}) == Approx(run(tank, {"+50% Minion Attack and Cast Speed"})));
    // Your own lines still miss them.
    CHECK(run(tank, {"+50% Physical Damage"}) == Approx(plain));
    // Penetration on what is dealt as an element.
    const double bolt = run(thunder, {});
    CHECK(run(thunder, {"Minion Damage penetrates 15% Elemental Resistance"}) ==
          Approx(run(thunder, {"+15% Elemental and Erosion Resistance Penetration for Minions"})));
    CHECK(run(thunder, {"Minion Damage penetrates 15% Elemental Resistance"}) > bolt * 1.05);
    // Cast recently: a troop skill (on in a fight) and Dark Gate, 4 s of its 5 s cooldown.
    CHECK(run(tank, {"+12% Minion Damage if a Synthetic Troop Skill has been cast recently"}) == Approx(plain * 1.12));
    CHECK(run(thunder, {"+12% Minion Damage if a Synthetic Troop Skill has been cast recently"}) == Approx(bolt));
    const char* gate = "+30% additional Minion Damage if a Dark Gate has been cast recently";
    CHECK(run(tank, {gate}) == Approx(plain));
    CHECK(run(thunder, {gate}, {"Dark Gate"}) == Approx(run(thunder, {}, {"Dark Gate"}) * 1.24));
    // Mechanical Tree: 4 tanks beside the Magus.
    CHECK(run(thunder, {"+8% additional Spirit Magi Damage for every Synthetic Troop"}, {tank}) == Approx(run(thunder, {}, {tank}) * 1.32));
    // The other way round, and the prism's: 1 Thunder Magus beside 4 tanks (2026-12-30: these two counted nothing before).
    CHECK(run(tank, {"+10% additional Synthetic Troop Minion Damage for every Spirit Magus"}) == Approx(plain));
    CHECK(run(tank, {"+10% additional Synthetic Troop Minion Damage for every Spirit Magus"}, {thunder}) == Approx(run(tank, {}, {thunder}) * 1.1));
    CHECK(run(tank, {"2.5% additional Minion Damage per Synthetic Troop Minion you own"}) == Approx(plain * 1.1));
    CHECK(run(thunder, {"2.5% additional Minion Damage per Synthetic Troop Minion you own"}) == Approx(bolt));
    CHECK(run(thunder, {"2.5% additional Minion Damage per Synthetic Troop Minion you own"}, {tank}) == Approx(run(thunder, {}, {tank}) * 1.1));
    // Ichi Storm: your Projectile Speed is its minions', and 45% of theirs is additional Projectile Damage.
    const double ichi = run(storm, {});
    CHECK(run(storm, {"+100% Projectile Speed"}) == Approx(ichi * 1.45));
    CHECK(run(storm, {"+100% Minion Projectile Speed"}) == Approx(ichi * 1.45));
    // Cluster: +4.7% for each of the 4 minions the Module has out.
    const nlohmann::json cluster = {{"name", "Modularization: Cluster (Magnificent)"}, {"stars", 1},
                                    {"lines", {"+4.7% additional Minion Damage for the summoner for every Minion summoned by the supported skill"}}};
    CHECK(run(storm, {}, nlohmann::json::array(), cluster) > ichi * 1.187);
    // Heavy Arrow: one more Projectile of three-tenths a hit while Empowered.
    const nlohmann::json heavy = {{"name", "Summon Thunder Magus: Heavy Arrow (Noble)"}, {"stars", 1}, {"lines", nlohmann::json::array()}};
    CHECK(run(thunder, {}, nlohmann::json::array(), heavy) > bolt * 1.05);   // its fixed line comes from the card
}

TEST_CASE("What your Minions' Critical Strikes and hits give you (2026-12-26)") {
    auto run = [](const char* skill, std::vector<std::string> lines, bool troop) {
        nlohmann::json active = nlohmann::json::array({{{"name", skill}, {"level", 20}}});
        if (troop) active.push_back({{"name", "Summon Spider Tank"}, {"level", 20}});
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", skill}, {"active", active}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const double thrust = run("Double Thrusts", {}, true), shot = run("Chromatic Shot", {}, true);
    CHECK(run("Double Thrusts", {"Gains Attack Aggression when Minions land a Critical Strike"}, true) == Approx(thrust * 1.05 * 1.05));
    CHECK(run("Double Thrusts", {"Gains Attack Aggression when Minions land a Critical Strike"}, false) == Approx(run("Double Thrusts", {}, false)));
    CHECK(run("Chromatic Shot", {"Gains Hasten when Minions land a Critical Strike"}, true) == Approx(shot * 1.08));
    CHECK(run("Chromatic Shot", {"Gains Spell Aggression when Minion Spells land a Critical Strike"}, true) == Approx(shot * 1.07 * 1.07));
    CHECK(run("Chromatic Shot", {"20% chance to gain a stack of a random Blessing when Minions deal damage"}, true) > shot * 1.1);
}

TEST_CASE("Source Code: Power Surge: +20% additional Lightning Damage while the Minions move") {
    const ParseResult surge = parseModLine("+20% additional Lightning Damage to you and allies if Minions summoned by this skill have recently moved more than 10m");
    REQUIRE(surge.mods.size() == 2);
    CHECK(surge.mods[0].requiredTags == 0);
    CHECK(surge.mods[1].requiredTags == bit(SkillTag::Minion));
    const auto run = [](bool affix, bool moving) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        nlohmann::json module = {{"name", "Module: Test Captain"}};
        if (affix) module["module_affixes"] = {"Source Code: Power Surge"};
        build["skills"]["active"] = {{{"name", "Test Spark"}}, module};
        if (moving) build["config"]["flags"] = {"minions moved recently"};
        GameData data = attackData();
        data.moduleAffixes = gameData().moduleAffixes;
        return calculateMainSkillDps(loadBuild(data, build)).hitDps;
    };
    CHECK(run(true, true) == Approx(run(false, false) * 1.2));
    CHECK(run(true, false) == Approx(run(false, false)));   // on the dummy they stand still (owner, 2026-12-26)
}

TEST_CASE("What the Modules count of you and of their Minions (coverage, 2026-12-29)") {
    auto run = [](const char* module, std::vector<std::string> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", module}, {"active", {{{"name", module}, {"level", 20}}}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    // Tyrant: +1% additional damage for every 1% of your Steep Strike chance.
    const double tyrant = run("Module: Tyrant", {}).dps;
    REQUIRE(tyrant > 0.0);
    CHECK(run("Module: Tyrant", {"+40% Steep Strike chance"}).dps == Approx(tyrant * 1.4));
    // Punisher: +2% for every 5% Skill Area of the Minions, not yours.
    const double punisher = run("Module: Punisher", {}).dps;
    CHECK(run("Module: Punisher", {"+50% Minion Skill Area"}).dps == Approx(punisher * 1.2));
    CHECK(run("Module: Punisher", {"+50% Skill Area"}).dps == Approx(punisher));
    CHECK(run("Module: Punisher", {"+50% additional Minion Skill Area"}).dps == Approx(punisher));   // owner's clip, 2027-01-01
    // Trog 2nd General: +1% for every 5 Strength.
    const auto trog = run("Module: Trog 2nd General", {}), strong = run("Module: Trog 2nd General", {"+100 Strength"});
    CHECK(strong.dps > trog.dps * 1.15);
    // God of Swords: its crits raise its own Attack Speed.
    const auto swords = run("Module: God of Swords", {"+3000 Minion Critical Strike Rating"}), none = run("Module: God of Swords", {});
    CHECK(swords.critChance > none.critChance);
    // More than its crits alone are worth: each of the last 4 s is +3% Attack Speed.
    CHECK(swords.minionCritsPerSecond / none.minionCritsPerSecond > swords.critChance / none.critChance * 1.1);
}

TEST_CASE("The Minions you have: Miniature Void Sea and the gear affix for a number of Minions (coverage, 2026-12-29)") {
    auto run = [](std::vector<const char*> skills, std::vector<std::string> lines) {
        nlohmann::json active = nlohmann::json::array();
        for (const char* s : skills) active.push_back({{"name", s}, {"level", 20}});
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", skills.front()}, {"active", active}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    const char* tyrant = "Module: Tyrant";   // 4 troops
    const double plain = run({tyrant}, {});
    REQUIRE(plain > 0.0);
    CHECK(run({tyrant}, {"+20% additional Minion Damage for every Minion you have. Stacks up to 6 times"}) == Approx(plain * 1.8));
    CHECK(run({tyrant}, {"+36% additional Minion Damage when you have 4 Minion(s)"}) == Approx(plain * 1.36));
    CHECK(run({tyrant}, {"+36% additional Minion Damage when you have 1 Minion(s)"}) == Approx(plain * 1.36));   // ASSUMED: or more
    CHECK(run({tyrant}, {"+36% additional Minion Damage when you have 5 Minion(s)"}) == Approx(plain));
    // Another troop skill's count too, 6 in the map at most.
    const double both = run({tyrant, "Module: Punisher"}, {});
    CHECK(run({tyrant, "Module: Punisher"}, {"+20% additional Minion Damage for every Minion you have. Stacks up to 6 times"}) == Approx(both * 2.2));
}

TEST_CASE("\"Damage and Minion Damage\" lines reach your Minions (coverage, 2026-12-29)") {
    auto run = [](const char* skill, std::vector<std::string> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}}}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    // Indomitable: always ready on the dummy, which never deals Fatal Damage.
    const char* indomitable = "+10% additional damage and Minion Damage while this effect is ready or triggered";
    for (const char* skill : {"Module: Tyrant", "Berserking Blade"}) {
        const double plain = run(skill, {});
        REQUIRE(plain > 0.0);
        CHECK(run(skill, {"+20% additional damage and Minion Damage"}) == Approx(plain * 1.2));   // once
        CHECK(run(skill, {indomitable}) == Approx(plain * 1.1));
    }
}

TEST_CASE("Channeled Skill used recently: each round of the channel (owner, 2026-12-29)") {
    auto load = [](bool channel, double castSpeed) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", "Module: Tyrant"}, {"active", {{{"name", "Module: Tyrant"}, {"level", 20}}}}};
        if (channel) build["skills"]["active"].push_back({{"name", "Path of Flames"}, {"level", 20}});
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {std::format("+{:g}% Cast Speed", castSpeed),
                                             "+20% Minion Spell Burst Charge Speed for each time Channeled Skill is used recently, up to 300%."}}});
        return loadBuild(gameData(), build).config.varOr("channeled skill uses recently", -1.0);
    };
    CHECK(load(false, 0.0) == Approx(0.0));
    const double slow = load(true, 0.0);
    CHECK(slow > 1.0);
    CHECK(load(true, 100.0) == Approx(slow * 2.0));
}

TEST_CASE("Horn Ring's crits are your Minions', for 6 s after an Empower Skill of yours (2026-12-30)") {
    auto run = [](const char* main, std::initializer_list<const char*> lines) {
        nlohmann::json ring = nlohmann::json::array();
        for (const char* l : lines) ring.push_back(l);
        nlohmann::json build = {{"items", {{{"slot", "Main Hand"}, {"name", "Test Blade"}, {"lines", {"178 - 178 Physical Damage", "1.5 Attack Speed", "500 Critical Strike Rating"}}},
                                           {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}}},
                                {"skills", {{"main", main}, {"active", {{{"name", main}, {"level", 20}}, {{"name", "Bull's Rage"}, {"level", 20}}}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).dps;
    };
    // Bull's Rage every 10 s: up 60% of the time.
    const char* horn = "+200% Critical Strike Rating and 100% Critical Strike Damage for Minions when casting an Empower Skill. Lasts for 6 s";
    CHECK(run("Summon Thunder Magus", {horn}) == Approx(run("Summon Thunder Magus", {"+120% Minion Critical Strike Rating", "+60% Minion Critical Strike Damage"})));
    CHECK(run("Summon Thunder Magus", {horn}) > run("Summon Thunder Magus", {}));
    CHECK(run("Berserking Blade", {horn}) == Approx(run("Berserking Blade", {})));
}

namespace {
// A troop or Magus skill at Lv. 20 with a main-hand weapon, ring lines and passive skills.
double minionDps(const char* skill, const nlohmann::json& ring, const nlohmann::json& weapon = nullptr, const nlohmann::json& passive = nlohmann::json::array(),
                 const nlohmann::json& vars = nlohmann::json::object()) {
    nlohmann::json items = {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}};
    if (weapon.is_object()) items.push_back(weapon);
    return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"passive", passive},
                                                                    {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                        {"items", items}, {"config", {{"vars", vars}}}})).dps;
}
} // namespace

TEST_CASE("Charge Calling: a cast fills only the free places, one with Machine Lord (owner, 2026-11-10, answer 7)") {
    const std::vector<std::string> calling{
        "Allows you to click the Trait Skill to gain Charge Calling for 6 s. Cooldown: 6 s",
        "During Charge Calling, Synthetic Troop Minions summoned at a time +1 . All Synthetic Troop Minions will activate Self-Destruct Protocol and "
        "Charge at the enemy in the next 1 s, self-destructing upon colliding with an enemy or being defeated to deal Physical Attack Damage to "
        "enemies within the area",
        "Triggers the Main Summon Skill on the closest enemy within 20m every 0.1 s"};
    auto dps = [&](std::vector<std::string> more) {
        more.insert(more.begin(), calling.begin(), calling.end());
        return minionDps("Summon Machine Guard", more, nullptr, nlohmann::json::array(), {{"self-destruct seconds", 0.0}});
    };
    const char* rally = "Synthetic Troop Minions summoned at a time +1";
    const char* machineLord = "The number of Max Synthetic Troops In Map is fixed at 1";
    const double two = dps({});   // 10 casts a second, 2 troops each
    CHECK(dps({rally}) == Approx(two * 1.5));
    CHECK(dps({machineLord}) == Approx(two / 2.0));
    CHECK(dps({machineLord, rally}) == Approx(two / 2.0));
}

TEST_CASE("Isomorphic Arms: the weapon's Base Damage with the lines of other items that change it; a Cudgel is two-handed (2026-12-31)") {
    const std::string arms = "Minions gain the Main-Hand Weapon's bonuses.";
    auto weapon = [](const char* type) {
        return nlohmann::json{{"slot", "Main Hand"}, {"name", "Test Weapon"}, {"type", type},
                              {"lines", {"100 - 100 Physical Damage", "500 Critical Strike Rating", "1.5 Attack Speed", "+100% gear Physical Damage"}}};
    };
    auto dps = [&](const char* type, std::vector<std::string> ring) { return minionDps("Summon Machine Guard", ring, weapon(type)); };
    const double bare = dps("Cudgel", {}), armed = dps("Cudgel", {arms}), twoHanded = dps("Cudgel", {arms, "+50% additional Base Damage for Two-Handed Weapons"});
    CHECK(armed / bare == Approx(500.0 / 300.0));   // 300 Base Damage and the weapon's 200
    CHECK(twoHanded / bare == Approx(600.0 / 300.0));
    CHECK(dps("Two-Handed Axe", {arms, "+50% additional Base Damage for Two-Handed Weapons"}) == Approx(twoHanded));
    CHECK(dps("Wand", {arms, "+50% additional Base Damage for Two-Handed Weapons"}) == Approx(armed));
    // Death's Touch: joins the weapon's flat damage, so its own % Physical Damage scales it.
    CHECK(dps("Cudgel", {arms, "Adds 50 - 50 Physical Damage to the Main-Hand Weapon"}) / bare == Approx(600.0 / 300.0));
    CHECK(dps("Cudgel", {"Adds 50 - 50 Physical Damage to the Main-Hand Weapon", "+50% additional Base Damage for Two-Handed Weapons"}) == Approx(bare));
}

TEST_CASE("Minions: your Aura, Curse and Infiltration Effect scale what reaches them (2026-12-31)") {
    // Radical Order's card marks only its Aggressiveness and Max Life "Not affected by Aura Effects".
    const nlohmann::json order = {{{"name", "Radical Order"}, {"level", 20}, {"supports", nlohmann::json::array()}}};
    for (const char* skill : {"Summon Machine Guard", "Summon Rock Magus"}) {
        INFO(skill);
        const double none = minionDps(skill, nlohmann::json::array());
        const double aura = minionDps(skill, nlohmann::json::array(), nullptr, order) / none - 1.0;
        REQUIRE(aura > 0.1);
        CHECK(minionDps(skill, {"+50% Aura Effect"}, nullptr, order) / none - 1.0 == Approx(aura * 1.5));
        // Lone Walker's Boots, with the aura's own compensation, as for your hits.
        CHECK(minionDps(skill, {"+2% Aura Effect per +3% Sealed Mana Compensation", "+30% Sealed Mana Compensation"}, nullptr, order) / none - 1.0 ==
              Approx(aura * 1.2));
        const char* timid = "Triggers Lv. 20 Timid Curse when Minions deal damage to enemies. Cooldown: 0.2 s";
        const double curse = minionDps(skill, {timid}) / none - 1.0;
        REQUIRE(curse > 0.1);
        CHECK(minionDps(skill, {timid, "+50% Curse Effect"}) / none - 1.0 == Approx(curse * 1.5));
    }
    // A follower's Cold Infiltration, +13%, on a Cold Magus.
    auto frost = [](const nlohmann::json& follower, const nlohmann::json& ring) {
        const char* skill = "Summon Frost Magus";
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                            {"follower", {{"name", "Test"}, {"player_lines", follower}}},
                                                            {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}}}})).dps;
    };
    const nlohmann::json none = nlohmann::json::array(), cold = {"Inflicts Cold Infiltration when this skill deals damage to enemies with 1 or more Frostbite Rating"};
    CHECK(frost(cold, none) / frost(none, none) == Approx(1.13));
    CHECK(frost(cold, {"+100% Cold Infiltration Effect"}) / frost(none, none) == Approx(1.26));
}

// A player's clip (2027-01-01): crits 5.45 times a plain hit, 4.91 in the app until the follower's Mark counted, 5.40 with it.
TEST_CASE("A follower's Forking Thunder Marks the enemy for your Minions and you, in builds saved without the line too") {
    auto run = [](const char* skill, const nlohmann::json& follower) {
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                            {"follower", follower}}));
    };
    const char* fork = "Tartarus: Forking Thunder III";
    const nlohmann::json none = {{"name", "Test"}, {"player_lines", nlohmann::json::array()}};
    nlohmann::json innate = none, second = none, unticked = none;
    innate["innate"] = {{"name", fork}};
    second["skills"] = {{{"name", "Tartarus: Black Hole III"}}, {{"name", fork}}};
    unticked["innate"] = {{"name", fork}};
    unticked["line_choices"] = {{std::string(fork) + "|This skill inflicts Mark on Critical Strike", false}};
    const SkillDpsResult plain = run("Summon Machine Guard", none);
    // 5% crits for x1.5, x1.65 with Mark.
    const double gain = (0.95 + 0.05 * 1.65) / (0.95 + 0.05 * 1.5);
    CHECK(run("Summon Machine Guard", innate).dps == Approx(plain.dps * gain));
    CHECK(run("Summon Machine Guard", second).dps == Approx(plain.dps * gain));
    CHECK(run("Summon Machine Guard", unticked).dps == Approx(plain.dps));
    CHECK(run("Forking Thunder", innate).dps == Approx(run("Forking Thunder", none).dps * gain));
}

// The wide check of 2026-12-31: lines that name your Minions beside you and were counted for you alone.
TEST_CASE("Added damage, Lucky and Spell Aggression for you and your Minions reach your Minions") {
    const nlohmann::json none = nlohmann::json::array();
    // A Rock Magus' Physical hits: the line as the Minion-only wording gives it, and nothing of a line that is yours alone.
    const double plain = minionDps("Summon Rock Magus", none);
    const double both = minionDps("Summon Rock Magus", {"Adds 60 - 60 Physical Damage to your and your Minions' Attacks and Spells"});
    CHECK(both > plain * 1.01);
    CHECK(both == Approx(minionDps("Summon Rock Magus", {"Adds 60 - 60 Physical Damage to Minions"})));
    CHECK(minionDps("Summon Rock Magus", {"Adds 60 - 60 Physical Damage to Attacks and Spells"}) == Approx(plain));
    // Lucky: min + 2/3 of the range instead of the middle, so 0-120 is worth 80 instead of 60; yours alone does nothing.
    const char* range = "Adds 0 - 120 Physical Damage to Minions";
    CHECK(minionDps("Summon Rock Magus", {range, "Your and Minions' damage gains Lucky"}) ==
          Approx(minionDps("Summon Rock Magus", {"Adds 80 - 80 Physical Damage to Minions"})));
    CHECK(minionDps("Summon Rock Magus", {range, "Lucky Damage"}) == Approx(minionDps("Summon Rock Magus", {range})));
    // Spell Aggression: +7% additional Spell Damage and Cast Speed for a Minion that casts Spells, nothing for an attacker.
    const char* aggression = "You and your Minions have Spell Aggression";
    const char* same = "+7% additional Minion Spell Damage";
    CHECK(minionDps("Module: Trog Mage", {aggression}) >= Approx(minionDps("Module: Trog Mage", {same})));
    CHECK(minionDps("Module: Trog Mage", {aggression}) == Approx(minionDps("Module: Trog Mage", {same, "+7% additional Minion Cast Speed"})));
    CHECK(minionDps("Module: Trog Mage", {aggression}) > minionDps("Module: Trog Mage", none) * 1.069);
    CHECK(minionDps("Summon Machine Guard", {aggression}) == Approx(minionDps("Summon Machine Guard", none)));
}

TEST_CASE("Minions are allies: a follower's and the Bond Sentries' buffs for allies reach them (owner, 2026-12-31)") {
    const nlohmann::json none = nlohmann::json::array();
    auto dps = [&](const char* skill, const nlohmann::json& follower, const nlohmann::json& ring = nlohmann::json::array(), const nlohmann::json& more = nullptr) {
        nlohmann::json active = {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}};
        if (more.is_object()) active.push_back(more);
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", active}}},
                                                            {"follower", {{"name", "Test"}, {"player_lines", follower}}},
                                                            {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}}}})).dps;
    };
    // Each as the Minion wording of the same bonus gives it: an attacker, a Spell Module, a Physical and a Projectile Magus.
    const char* guard = "Summon Machine Guard";
    const char* mage = "Module: Trog Mage";
    struct Case { const char* skill; const char* ally; std::vector<std::string> same; };
    for (const Case& c : std::vector<Case>{
             {guard, "+30% Damage for this unit and nearby allies for 3s when this skill is used", {"+30% Minion Damage"}},
             {guard, "+32% Attack Speed for allies", {"+32% Minion Attack Speed"}},
             {mage, "+20% Attack and Cast Speed for this unit and allies for 4s when casting this skill", {"+20% Minion Attack and Cast Speed"}},
             {mage, "This unit and allies gain Hasten for 4s when this skill is used", {"Minions have Hasten"}},
             {guard, "The Follower and nearby allies gain Attack Aggression for 4s for every 3 Steep Strikes cast by this skill",
              {"Both you and your Minions have Attack Aggression"}},
             {mage, "There is a +20% chance for this unit and allies to gain Spell Aggression for 4s when this skill is cast", {"You and your Minions have Spell Aggression"}},
             {guard, "This unit and nearby allies gain Ferocity for 4s when this skill deals damage", {"+10% additional Minion Physical Damage"}},
         }) {
        INFO(c.skill << ": " << c.ally);
        CHECK(dps(c.skill, {c.ally}) > dps(c.skill, none) * 1.01);
        CHECK(dps(c.skill, {c.ally}) == Approx(dps(c.skill, none, c.same)));
    }
    // A line with an uptime counts for that share; one for you alone is not theirs.
    CHECK(dps(guard, {{{"text", "+30% Damage for this unit and nearby allies for 3s when this skill is used"}, {"uptime", 0.5}}}) ==
          Approx(dps(guard, none, {"+15% Minion Damage"})));
    CHECK(dps(guard, {"+30% Damage"}) == Approx(dps(guard, none)));
    // Lucky from a Shocked Terra: only the range matters.
    const char* range = "Adds 0 - 120 Physical Damage to Minions";
    const char* lucky = "Generates a Shocked Terra when casting this skill. Allies on the ground gain Lucky Damage for 5s";
    CHECK(dps("Summon Rock Magus", {lucky}, {range}) == Approx(dps("Summon Rock Magus", none, {"Adds 80 - 80 Physical Damage to Minions"})));
    // Thunderlight Bond's Euphoria is for allies, Lucky for the share of the time it is up; Dark Gate's is at your Empower Effect.
    const nlohmann::json bond = {{"name", "Thunderlight Bond"}, {"level", 20}, {"supports", nlohmann::json::array()}};
    const double plain = dps("Summon Rock Magus", none, {range}), bonded = dps("Summon Rock Magus", none, {range}, bond);
    CHECK(bonded > plain * 1.001);
    CHECK(bonded <= Approx(dps("Summon Rock Magus", {lucky}, {range})));
    const nlohmann::json gate = {{"name", "Dark Gate"}, {"level", 20}, {"supports", nlohmann::json::array()}};
    CHECK(dps("Summon Rock Magus", none, {"+100% Empower Effect"}, gate) > dps("Summon Rock Magus", none, none, gate) * 1.01);
}

TEST_CASE("Minions get Fervor and Blessings from a follower's lines for allies (owner, 2026-12-31)") {
    auto result = [](const nlohmann::json& follower, const nlohmann::json& ring, const nlohmann::json& vars) {
        const char* skill = "Summon Machine Guard";
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                            {"follower", {{"name", "Test"}, {"player_lines", follower}}},
                                                            {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}}}},
                                                            {"config", {{"vars", vars}}}}));
    };
    const nlohmann::json none = nlohmann::json::array(), unset = nlohmann::json::object();
    const char* focus = "This unit and allies gain 3 stack(s) of Focus Blessing when casting this skill";
    const char* tenacity = "This unit and allies gain 3 stack(s) of Tenacity Blessing when casting this skill";
    const char* fervor = "This unit and nearby allies gain Fervor for 4s when this skill launches a Steep Strike";
    const double plain = result(none, none, unset).dps;
    // Each Focus stack is +5% additional damage, the stacks adding up, as Commander's Gambit gives them; not without a source.
    const nlohmann::json three = {{"minion focus blessing", 3}, {"minion tenacity blessing", 3}};
    CHECK(result({focus}, none, three).dps == Approx(plain * 1.15));
    CHECK(result(none, none, three).dps == Approx(plain));
    // Tenacity: no damage, the stacks go to the Minions' defences.
    CHECK(result({tenacity}, none, three).dps == Approx(plain));
    CHECK(result({tenacity}, none, three).defences.minionTenacity == Approx(3.0));
    // Fervor: +2% Critical Strike Rating a point, with the Fervor Effect for allies.
    const nlohmann::json fifty = {{"minion fervor rating", 50}};
    const char* effect = "+20% Fervor Effect for nearby allies for 4s when casting the supported skill";
    CHECK(result({fervor}, none, fifty).dps > plain * 1.001);
    CHECK(result({fervor}, none, fifty).dps == Approx(result(none, {"+100% Minion Critical Strike Rating"}, unset).dps));
    CHECK(result({fervor, effect}, none, fifty).dps == Approx(result(none, {"+120% Minion Critical Strike Rating"}, unset).dps));
    CHECK(result(none, none, fifty).dps == Approx(plain));
    // Without the Config: a Minion that stays holds all 4 stacks and 100 Fervor Rating.
    CHECK(result({focus}, none, unset).dps == Approx(plain * 1.20));
    CHECK(result({tenacity}, none, unset).defences.minionTenacity == Approx(4.0));
    CHECK(result({fervor}, none, unset).dps == Approx(result(none, {"+200% Minion Critical Strike Rating"}, unset).dps));
    // Resummoned, it starts over: with every troop replaced within 3 s, half of 3 stacks by the share of the 3 s it lives.
    for (const double casts : {2.0, 4.0}) {
        INFO(casts);
        const nlohmann::json resummoned = {{"troop skill casts per second", casts}};
        const SkillDpsResult base = result(none, none, resummoned);
        const double gain = result({focus}, none, resummoned).dps / base.dps - 1.0;
        CHECK(gain > 0.0);
        CHECK(gain < 0.15);
        CHECK(result({fervor}, none, resummoned).dps > base.dps);
        CHECK(result({fervor}, none, resummoned).dps < result(none, {"+100% Minion Critical Strike Rating"}, resummoned).dps);
    }
    const double slow = result({focus}, none, {{"troop skill casts per second", 2.0}}).dps / result(none, none, {{"troop skill casts per second", 2.0}}).dps - 1.0;
    const double fast = result({focus}, none, {{"troop skill casts per second", 4.0}}).dps / result(none, none, {{"troop skill casts per second", 4.0}}).dps - 1.0;
    CHECK(slow == Approx(fast * 2.0));   // twice the life
}
