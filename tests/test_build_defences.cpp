// Build tests: defences, Sealed Mana and EHP.
#include "build_fixtures.h"

#include "../engine/src/CalcPasses.h"

#include "tob/Constants.h"
#include "tob/HitSurvival.h"

using namespace tob;
using namespace buildtest;
using Catch::Approx;

TEST_CASE("Dual wielding's +30% Attack Block reaches the defences, with the lines while Dual Wielding") {
    const Defences one = calculateDefences(loadBuild(attackData(), attackBuild(false, false)));
    const Defences two = calculateDefences(loadBuild(attackData(), attackBuild(true, false)));
    CHECK(two.attackBlock == Approx(one.attackBlock + constants::kDualWieldAttackBlock));
    CHECK(two.spellBlock == Approx(one.spellBlock));
    nlohmann::json build = attackBuild(true, false);
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+10% Attack and Spell Block while Dual Wielding"}}});
    const Defences lined = calculateDefences(loadBuild(attackData(), build));
    CHECK(lined.attackBlock == Approx(two.attackBlock + 10.0));
    CHECK(lined.spellBlock == Approx(two.spellBlock + 10.0));
}

// A player's sheet (owner, 2026-12-26): Armor 14,712 of 12,793 with a "Shielded" buff of 15%, Evasion and Energy Shield the same.
TEST_CASE("Holding a Shield gives +15% Defense; Tradeoff takes it away") {
    auto worn = [](const char* type, std::vector<std::string> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Off Hand"}, {"name", "Test Shield"}, {"type", type}});
        lines.insert(lines.end(), {"+1000 Armor", "+500 Evasion", "+200 Max Energy Shield"});
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(attackData(), build)).defences;
    };
    const Defences none = worn("", {});
    const Defences held = worn("STR Shield", {});
    REQUIRE(none.armor > 0.0);
    CHECK(held.armor == Approx(none.armor * 1.15));
    CHECK(held.evasion == Approx(none.evasion * 1.15));
    CHECK(held.maxEnergyShield == Approx(none.maxEnergyShield * 1.15));
    // A legendary Shield is saved without its type: its base line tells it.
    nlohmann::json legendary = attackBuild(false, false);
    legendary["items"].push_back({{"slot", "Off Hand"}, {"name", "Glacier Caster Shield"}, {"lines", {"+103 gear Energy Shield"}}});
    CHECK(calculateDefences(loadBuild(attackData(), legendary)).maxEnergyShield == Approx(103.0 * 1.15));
    CHECK(worn("STR Shield", {"+10% Armor"}).armor == Approx(none.armor * 1.25));   // additive
    CHECK(worn("STR Shield", {"While holding a Shield, -15% Defense"}).armor == Approx(none.armor));
}

TEST_CASE("Lines while Blur is active reach the defences (Stealth Stab, issue #11)") {
    nlohmann::json build = attackBuild(false, false);
    const double plain = calculateMainSkillDps(loadBuild(attackData(), build)).defences.physicalEhp.taken;
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                              {"lines", {"Has Blur", "[Stealth Stab] -15% additional damage taken while Blur is active"}}});
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).defences.physicalEhp.taken == Approx(plain * 0.85));
    // No Blur source, no Blur.
    build["items"].back()["lines"] = {"[Stealth Stab] -15% additional damage taken while Blur is active"};
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).defences.physicalEhp.taken == Approx(plain));
}

TEST_CASE("Life Regeneration: % of Max Life and flat, times Life Regeneration Speed, Tenacity stacks and a follower's buff") {
    nlohmann::json build = attackBuild(false, false);
    build["items"].push_back({{"slot", "Ring 1"},
                              {"name", "Test Ring"},
                              {"lines",
                               {"Regenerates 1% Life per second", "+3% Life Regeneration Speed per stack of Tenacity Blessing owned",
                                "Regenerate 25 Life per second per stack of Tenacity Blessing owned",
                                "+15% Life Regeneration Speed for this unit and nearby allies for 3s when this skill is used"}}});
    build["config"]["vars"]["tenacity blessing"] = 4;
    const SkillDpsResult r = calculateMainSkillDps(loadBuild(attackData(), build));
    // 4 Tenacity stacks: +100 Life a second and +12%; the follower's +15% is up the whole time.
    CHECK(r.defences.lifeRegenPerSecond == Approx((0.01 * r.defences.maxLife + 100.0) * (1.0 + 0.12 + 0.15)));
}

TEST_CASE("Defences: Max Life, Max Mana and Max Energy Shield from level, flat, increased and additional lines") {
    auto run = [](std::initializer_list<const char*> lines, double level = 0.0) {
        nlohmann::json build = attackBuild(false, false);
        if (level > 0.0) build["config"]["vars"]["character level"] = level;
        nlohmann::json chest = {{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) chest["lines"].push_back(l);
        build["items"].push_back(chest);
        return calculateDefences(loadBuild(attackData(), build));
    };
    // tlidb: 50 Life and 40 Mana, +13 and +5 for every level gained; level 100 by default.
    const Defences base = run({});
    CHECK(base.maxLife == Approx(50 + 13 * 99));
    CHECK(base.maxMana == Approx(40 + 5 * 99));
    CHECK(base.maxEnergyShield == 0.0);
    CHECK(run({}, 1).maxLife == Approx(50));
    // (base + flat) x (1 + increased) x additional.
    CHECK(run({"+100 Max Life", "+20% Max Life", "+10% additional Max Life"}).maxLife ==
          Approx((1337 + 100) * 1.2 * 1.1));
    CHECK(run({"+65 Max Mana", "+50% Max Mana"}).maxMana == Approx(600 * 1.5));
    CHECK(run({"+4% Max Life, Max Mana, and Max Energy Shield"}).maxMana == Approx(535 * 1.04));
    // Gear Energy Shield is local to its item; Max Energy Shield lines scale the total.
    CHECK(run({"+331 gear Energy Shield", "+59% gear Energy Shield"}).maxEnergyShield == Approx(331 * 1.59));
    CHECK(run({"+331 gear Energy Shield", "+59% gear Energy Shield", "+100 Max Energy Shield",
               "+10% Max Energy Shield"}).maxEnergyShield == Approx((331 * 1.59 + 100) * 1.1));
    // "Adds X% of Max Life to Energy Shield" uses the final Max Life.
    CHECK(run({"+20% Max Life", "Adds 10% of Max Life to Energy Shield"}).maxEnergyShield == Approx(1337 * 1.2 * 0.1));
    // Born in Fire: "+5 Max Life per 1 levels" counts the character's level (Config's, else the build's) on the sheet too.
    CHECK(run({"+5 Max Life per 1 levels"}, 54).maxLife == Approx(50 + 13 * 53 + 5 * 54));
    nlohmann::json leveled = attackBuild(false, false);
    leveled["character_level"] = 54;
    leveled["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", {"+5 Max Life per 1 levels"}}});
    CHECK(calculateDefences(loadBuild(attackData(), leveled)).maxLife == Approx(50 + 13 * 53 + 5 * 54));
}

TEST_CASE("Sealed Mana: card % x supports' Mana Cost Multipliers / Sealed Mana Compensation") {
    GameData data = attackData();
    auto table = [](std::vector<std::string> text) {
        nlohmann::json rows = nlohmann::json::array();
        for (int i = 1; i <= 20; ++i) rows.push_back({{"level", i}, {"text", text}});
        return rows;
    };
    data.skills["Test Ward"] = {{"name", "Test Ward"}, {"tags", {"Spell", "Aura", "Persistent"}},
                                {"stats", {{"Sealed Mana", "50%"}}}, {"levels", table({})}};
    data.skills["Test Shield"] = data.skills["Test Ward"];
    data.skills["Test Shield"]["name"] = "Test Shield";
    data.skills["Test Costly"] = {{"name", "Test Costly"}, {"tags", {"Support"}},
                                  {"stats", {{"Mana Cost Multiplier", "110.0%"}}},
                                  {"levels", table({"-20% Sealed Mana Compensation for the supported skill"})}};
    data.skills["Test Lifeward"] = {{"name", "Test Lifeward"}, {"tags", {"Support"}},
                                    {"stats", {{"Mana Cost Multiplier", "100.0%"}}},
                                    {"levels", table({"Replaces Sealed Mana of the supported skill with Sealed Life"})}};
    auto run = [&](nlohmann::json passives, std::initializer_list<const char*> lines = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["passive"] = passives;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateDefences(loadBuild(data, build));
    };
    const nlohmann::json bare = {{{"name", "Test Ward"}}};
    CHECK(run(bare).sealedManaPercent == Approx(50));
    CHECK(run(bare).sealedMana == Approx(535 * 0.5));
    CHECK(run(bare).unsealedMana == Approx(535 * 0.5));
    // The global compensation divides every seal.
    CHECK(run(bare, {"+25% Sealed Mana Compensation"}).sealedManaPercent == Approx(50 / 1.25));
    // A support's multiplier raises the seal; its own compensation line applies to that skill only.
    const nlohmann::json costly = {{{"name", "Test Ward"}, {"supports", {{{"name", "Test Costly"}}}}}};
    CHECK(run(costly).sealedManaPercent == Approx(50 * 1.1 / 0.8));
    CHECK(run(costly, {"+25% Sealed Mana Compensation"}).sealedManaPercent == Approx(50 * 1.1 / 1.05));
    // A seal from gear (Law of Greed, 2026-11-11) adds to the skills' seals, as its own row; compensation does not lower it.
    CHECK(run(bare, {"Seals 10% Max Mana"}).sealedManaPercent == Approx(60));
    CHECK(run(bare, {"Seals 10% Max Mana", "+25% Sealed Mana Compensation"}).sealedManaPercent == Approx(50 / 1.25 + 10));
    CHECK(run(bare, {"Seals 10% Max Life"}).sealedLifePercent == Approx(10));
    CHECK(run(bare, {"Seals 10% Max Mana"}).seals.back().percent == Approx(10));
    // Two seals add up, to at most 100%.
    // (Two different skills: the same one twice is one, owner 2026-11-22.)
    nlohmann::json two = {{{"name", "Test Ward"}, {"supports", {{{"name", "Test Costly"}}}}}, {{"name", "Test Shield"}}};
    CHECK(run(two).sealedManaPercent == Approx(100));
    // More than the game allows. The support's own -20% is Test Ward's only.
    CHECK(run(two).manaSealNeeded == Approx(50 * 1.1 / 0.8 + 50));
    CHECK(run(two).seals.size() == 2);
    // Sealed Life instead of Mana.
    const Defences life = run({{{"name", "Test Ward"}, {"supports", {{{"name", "Test Lifeward"}}}}}});
    CHECK(life.sealedManaPercent == 0.0);
    CHECK(life.sealedLifePercent == Approx(50));
    CHECK(life.sealedLife == Approx(1337 * 0.5));
    REQUIRE(life.seals.size() == 1);
    CHECK(life.seals[0].life);
    // Goddess of Deception's Divinity: on only with both Mana and Life sealed (owner's in-game sheet, 2026-12-05).
    auto hit = [&](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["passive"] = bare;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(data, build)).averageHit;
    };
    const char* both = "+10% additional damage when having both Sealed Mana and Life";
    CHECK(hit({both}) == Approx(hit({})));
    CHECK(hit({both, "Seals 10% Max Life"}) == Approx(hit({"Seals 10% Max Life"}) * 1.1));
}

TEST_CASE("Lines scaling with Max Mana read the calculated value") {
    const double base = withLines({}).hitDps;
    // 535 Max Mana at level 100: +5% additional damage.
    CHECK(withLines({"+1% additional damage for every 100 Max Mana"}).hitDps == Approx(base * 1.05));
    CHECK(withLines({"For every 100 Max Mana, +1% additional damage"}).hitDps == Approx(base * 1.05));
}

TEST_CASE("Off The Beaten Track fixes each support's Mana Multiplier; Ward adds Sealed Mana and Life as Energy Shield") {
    GameData data = attackData();
    auto table = [](std::vector<std::string> text) {
        nlohmann::json rows = nlohmann::json::array();
        for (int i = 1; i <= 20; ++i) rows.push_back({{"level", i}, {"text", text}});
        return rows;
    };
    data.skills["Test Ward"] = {{"name", "Test Ward"}, {"tags", {"Spell", "Aura", "Persistent"}},
                                {"stats", {{"Sealed Mana", "50%"}}}, {"levels", table({})}};
    data.skills["Test Costly"] = {{"name", "Test Costly"}, {"tags", {"Support"}},
                                  {"stats", {{"Mana Cost Multiplier", "110.0%"}}}, {"levels", table({})}};
    data.skills["Test Lifeward"] = {{"name", "Test Lifeward"}, {"tags", {"Support"}},
                                    {"stats", {{"Mana Cost Multiplier", "100.0%"}}},
                                    {"levels", table({"Replaces Sealed Mana of the supported skill with Sealed Life"})}};
    auto run = [&](nlohmann::json passives, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["passive"] = passives;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateDefences(loadBuild(data, build));
    };
    const nlohmann::json two = {{{"name", "Test Ward"}, {"supports", {{{"name", "Test Costly"}}, {{"name", "Test Costly"}}}}}};
    CHECK(run(two, {}).sealedManaPercent == Approx(50 * 1.1 * 1.1));
    CHECK(run(two, {"Support Skill's Mana Multiplier is fixed at 95%."}).sealedManaPercent == Approx(50 * 0.95 * 0.95));
    // Ward: shares of the sealed amounts.
    CHECK(run({{{"name", "Test Ward"}}}, {"Adds 13% of Sealed Mana as Energy Shield"}).maxEnergyShield ==
          Approx(535 * 0.5 * 0.13));
    CHECK(run({{{"name", "Test Ward"}, {"supports", {{{"name", "Test Lifeward"}}}}}},
              {"Adds 13% of Sealed Mana as Energy Shield", "Adds 13% of Sealed Life as Energy Shield"})
              .maxEnergyShield == Approx(1337 * 0.5 * 0.13));
}

TEST_CASE("Defences: Armor, Evasion, resistances and Block by the tlidb manual's rules") {
    auto run = [](std::initializer_list<const char*> lines, nlohmann::json vars = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        if (!vars.empty()) build["config"]["vars"] = vars;
        nlohmann::json chest = {{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) chest["lines"].push_back(l);
        build["items"].push_back(chest);
        return calculateDefences(loadBuild(attackData(), build));
    };
    // Armor: gear and flat lines, scaled; reduction against a level 90 enemy, 60% of it against non-Physical.
    const Defences armor = run({"+1000 Gear Armor", "+500 Armor", "+20% Armor", "+10% additional Armor"});
    CHECK(armor.armor == Approx(1500 * 1.2 * 1.1));
    const double reduction = 1980.0 / (0.9 * 1980.0 + 3000 + 300 * 90);
    CHECK(armor.armorReduction == Approx(reduction));
    CHECK(armor.armorReductionNonPhysical == Approx(reduction * 0.6));
    CHECK(run({"+1000 Armor", "+15% Armor Effective Rate for Non-Physical Damage"}).armorReductionNonPhysical ==
          Approx(1000.0 / (900 + 3000 + 27000) * 0.75));
    CHECK(run({"+1000 Armor"}, {{"enemy level", 50}}).armorReduction == Approx(1000.0 / (900 + 3000 + 15000)));
    CHECK(run({"+10000000 Armor"}).armorReduction == Approx(0.8));   // capped
    // Evasion: 2 per level gained; evade chance against 680 Accuracy, at most 75%.
    const Defences evasion = run({"+1000 gear Evasion", "+50% Evasion"});
    CHECK(evasion.evasion == Approx((2 * 99 + 1000) * 1.5));
    CHECK(evasion.evadeChance ==
          Approx(1.0 - 680 * 1.15 / (680 + 0.5 * std::pow((2 * 99 + 1000) * 1.5, 0.75))));
    CHECK(run({"+100000000 Evasion"}).evadeChance == Approx(0.75));
    // The default Accuracy follows the enemy level (tli-dps-calc's monster table, 2026-12-02): 600 at 80, 130 at 1, 680
    // from 90 on; a set "enemy accuracy" wins.
    auto evadeAgainst = [](double accuracy, double evasion) {
        return 1.0 - accuracy * 1.15 / (accuracy + 0.5 * std::pow(evasion, 0.75));
    };
    const double evasionValue = (2 * 99 + 1000) * 1.5;
    CHECK(run({"+1000 gear Evasion", "+50% Evasion"}, {{"enemy level", 80}}).evadeChance == Approx(evadeAgainst(600, evasionValue)));
    CHECK(run({"+1000 gear Evasion", "+50% Evasion"}, {{"enemy level", 1}}).evadeChance == Approx(evadeAgainst(130, evasionValue)));
    CHECK(run({"+1000 gear Evasion", "+50% Evasion"}, {{"enemy level", 100}}).evadeChance == Approx(evadeAgainst(680, evasionValue)));
    CHECK(run({"+1000 gear Evasion", "+50% Evasion"}, {{"enemy level", 80}, {"enemy accuracy", 400}}).evadeChance ==
          Approx(evadeAgainst(400, evasionValue)));
    // Marksman's "+1% Evasion per 24 Dexterity" reads the Dexterity, and "+39% Defense" raises Armor, Evasion and Energy
    // Shield (owner, 2026-11-10; Killer_Sage_forking's sheet, 2026-11-11: both read nothing before).
    const double plain = run({"+1000 gear Evasion", "+2400 Dexterity"}).evasion;
    CHECK(run({"+1000 gear Evasion", "+2400 Dexterity", "+1% Evasion per 24 Dexterity"}).evasion == Approx(plain * 2.0).epsilon(0.01));
    const Defences defense = run({"+1000 Armor", "+1000 Evasion", "+1000 Max Energy Shield", "+39% Defense"});
    CHECK(defense.armor == Approx(1000 * 1.39));
    CHECK(defense.evasion == Approx((2 * 99 + 1000) * 1.39));
    CHECK(defense.maxEnergyShield == Approx(1000 * 1.39));
    // An Off Hand shield's "+146 gear Energy Shield" counts as any other item's (it was left out in the Off Hand).
    nlohmann::json shielded = attackBuild(false, false);
    shielded["items"].push_back({{"slot", "Off Hand"}, {"name", "Test Shield"}, {"lines", {"+146 gear Energy Shield"}}});
    CHECK(calculateDefences(loadBuild(attackData(), shielded)).maxEnergyShield ==
          Approx(calculateDefences(loadBuild(attackData(), attackBuild(false, false))).maxEnergyShield + 146 * 1.15));   // with a Shield held, +15% Defense
    CHECK(run({}).evadeChance == 0.0);   // too little Evasion evades nothing
    // Resistances: Elemental counts for all three; the effective one stops at the max (60% + lines, at most 90%).
    const Defences res = run({"+40% Elemental Resistance", "+30% Fire and Cold Resistance", "+20% Elemental and Erosion Resistance",
                              "+5% Max Fire Resistance", "+40% Max Cold Resistance"});
    CHECK(res.fire.total == Approx(90));
    CHECK(res.fire.max == Approx(65));
    CHECK(res.fire.effective == Approx(65));
    CHECK(res.cold.max == Approx(90));
    CHECK(res.cold.effective == Approx(90));
    CHECK(res.lightning.effective == Approx(60));
    CHECK(res.erosion.effective == Approx(20));
    CHECK(run({"-30% Erosion Resistance"}).erosion.effective == Approx(-30));
    // Shown as the crit chance row: past the max, the lines' total in brackets.
    CHECK(resistanceText(res.fire) == "65% (90%)");
    CHECK(resistanceText(res.cold) == "90%");
    CHECK(resistanceText(res.erosion) == "20%");
    CHECK(resistanceText(run({"-30% Erosion Resistance"}).erosion) == "-30%");
    // Block: chances up to 100%; the ratio from 30%, up to 60% (+ upper limit lines), never above 80%.
    const Defences block = run({"+30% Attack Block Chance", "+80% Spell Block Chance", "+30% Spell Block Chance", "+20% Block Ratio"});
    CHECK(block.attackBlock == Approx(30));
    CHECK(block.spellBlock == Approx(100));
    CHECK(block.blockRatio == Approx(50));
    CHECK(run({"+50% Block Ratio"}).blockRatio == Approx(60));
    CHECK(run({"+50% Block Ratio", "+50% Block Ratio Upper Limit"}).blockRatio == Approx(80));
    // Crosser: the chance rolled twice (owner, 2026-12-23), 30% -> 51%, the chance shown the same; not with no Tenacity Blessing.
    const char* lucky = "Block Lucky when Tenacity Blessing is active";
    const Defences once = run({"+30% Attack Block Chance"}), twice = run({"+30% Attack Block Chance", lucky});
    CHECK(twice.blockLucky);
    CHECK(twice.attackBlock == Approx(30));
    CHECK(twice.physicalEhp.attackEhp / once.physicalEhp.attackEhp == Approx((1.0 - 0.3 * 0.3) / (1.0 - 0.51 * 0.3)));
    // Cause Without Effect: the Block Ratio only while the two chances are equal.
    const char* cause = "+30% Block Ratio when Attack Block Chance equals Spell Block Chance";
    CHECK(run({"+30% Attack Block Chance", "+30% Spell Block Chance", cause}).blockRatio == Approx(60));
    CHECK(run({"+30% Attack Block Chance", cause}).blockRatio == Approx(30));
    // While they differ the higher one is rolled twice, the lower one as ever.
    const char* higher = "When they differ, the higher one gains Lucky Block";
    const Defences differ = run({"+30% Attack Block Chance", "+20% Spell Block Chance", higher});
    const Defences rolled = run({"+30% Attack Block Chance", "+20% Spell Block Chance"});
    CHECK(differ.physicalEhp.attackEhp / rolled.physicalEhp.attackEhp == Approx((1.0 - 0.3 * 0.3) / (1.0 - 0.51 * 0.3)));
    CHECK(differ.physicalEhp.spellEhp == Approx(rolled.physicalEhp.spellEhp));
    CHECK(run({"+30% Attack Block Chance", "+30% Spell Block Chance", higher}).physicalEhp.attackEhp ==
          Approx(run({"+30% Attack Block Chance", "+30% Spell Block Chance"}).physicalEhp.attackEhp));
    // Last Stand: "Block Ratio is set to 0%" whatever adds to it.
    CHECK(run({"+50% Block Ratio", "Block Ratio is set to 0%"}).blockRatio == Approx(0));
    // Combined lines.
    CHECK(run({"+80 Armor and Evasion"}).armor == Approx(80));
    CHECK(run({"+100 Max Life and Max Energy Shield"}).maxEnergyShield == Approx(100));
    CHECK(run({"+10% Max Life and Max Mana"}).maxMana == Approx(535 * 1.1));
}

TEST_CASE("Sealed Mana Compensation for a named skill or a tag reaches only that skill's seal") {
    GameData data = attackData();
    auto table = [](std::vector<std::string> text) {
        nlohmann::json rows = nlohmann::json::array();
        for (int i = 1; i <= 20; ++i) rows.push_back({{"level", i}, {"text", text}});
        return rows;
    };
    data.skills["Steadfast"] = {{"name", "Steadfast"}, {"tags", {"Aura", "Area"}},
                                {"stats", {{"Sealed Mana", "50%"}}}, {"levels", table({})}};
    data.skills["Precise: Steadfast"] = {{"name", "Precise: Steadfast"}, {"tags", {"Aura", "Area"}},
                                         {"stats", {{"Sealed Mana", "50%"}}}, {"levels", table({})}};
    data.skills["Test Focus"] = {{"name", "Test Focus"}, {"tags", {"Focus", "Persistent"}},
                                 {"stats", {{"Sealed Mana", "20%"}}}, {"levels", table({})}};
    // A skill and its Precise version cannot be on together (owner, 2026-11-22): `precise` slots the Precise one.
    auto run = [&](std::initializer_list<const char*> lines, bool precise = false) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["passive"] = nlohmann::json::array(
            {{{"name", precise ? "Precise: Steadfast" : "Steadfast"}}, {{"name", "Test Focus"}}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateDefences(loadBuild(data, build));
    };
    auto seal = [](const Defences& d, const std::string& skill) {
        for (const Defences::Seal& s : d.seals)
            if (s.skill == skill) return s.percent;
        return -1.0;
    };
    const Defences named = run({"+25% Sealed Mana Compensation for Steadfast"});
    CHECK(seal(named, "Steadfast") == Approx(50 / 1.25));
    CHECK(seal(named, "Test Focus") == Approx(20));
    // An aura's lines cover its Precise version.
    CHECK(seal(run({"+25% Sealed Mana Compensation for Steadfast"}, true), "Precise: Steadfast") == Approx(50 / 1.25));
    const Mod joined = parseModLine("+50% Sealed Mana Compensation for Focus SkillsFocus Skills can be equipped to Active Skill slots(Max Active Divinity: 1)").mods.at(0);
    CHECK(joined.stat == "SealedManaCompensation");   // a slate's two sentences run together (2026-12-30)
    CHECK(joined.requiredTags == bit(SkillTag::Focus));
    const Defences tagged = run({"+25% Sealed Mana Compensation for Focus Skills", "+25% Sealed Mana Compensation for Aura Skills"});
    CHECK(seal(tagged, "Steadfast") == Approx(50 / 1.25));
    CHECK(seal(tagged, "Test Focus") == Approx(20 / 1.25));
}

TEST_CASE("Lone Walker's Aura Effect per Sealed Mana Compensation counts each aura's own compensation") {
    // Owner, 2026-10-30: Restrain on one aura, "for Aura Skills" and "for <aura>" lines all count, each for its aura.
    GameData data = attackData();
    auto aura = [](int value) {
        nlohmann::json rows = nlohmann::json::array();
        for (int i = 1; i <= 20; ++i)
            rows.push_back({{"level", i}, {"text", {"Activates the Aura, you and allies within a certain area gain the following buff:",
                                                    std::format("+{}% additional damage", value)}}});
        return rows;
    };
    data.skills["Test Wrath"] = {{"name", "Test Wrath"}, {"tags", {"Aura", "Area"}},
                                 {"stats", {{"Sealed Mana", "20%"}}}, {"levels", aura(20)}};
    data.skills["Test Calm"] = {{"name", "Test Calm"}, {"tags", {"Aura", "Area"}},
                                {"stats", {{"Sealed Mana", "20%"}}}, {"levels", aura(10)}};
    nlohmann::json restrain = nlohmann::json::array();
    for (int i = 1; i <= 20; ++i)
        restrain.push_back({{"level", i}, {"text", {"Supports Passive Skill.", "+30% Sealed Mana Compensation for the supported skill"}}});
    data.skills["Test Restrain"] = {{"name", "Test Restrain"}, {"tags", {"Support"}},
                                    {"stats", {{"Mana Cost Multiplier", "100.0%"}}}, {"levels", restrain}};
    auto run = [&](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["passive"] = {{{"name", "Test Wrath"}, {"level", 20}, {"supports", {{{"name", "Test Restrain"}}}}},
                                      {{"name", "Test Calm"}, {"level", 20}}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(data, build)).hitDps;
    };
    const double plain = run({}) / (1.2 * 1.1);
    const char* walker = "+1% Aura Effect per +1% Sealed Mana Compensation";
    CHECK(run({walker}) == Approx(plain * 1.26 * 1.1));   // Restrain's +30% only on Test Wrath
    CHECK(run({walker, "+20% Sealed Mana Compensation for Aura Skills"}) == Approx(plain * 1.30 * 1.12));
    CHECK(run({walker, "+25% Sealed Mana Compensation for Test Calm"}) == Approx(plain * 1.26 * 1.125));
}

TEST_CASE("A gear slot's Defense scales that item's own Energy Shield, Armor and Evasion (Dual Kismets)") {
    auto run = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Helmet"}, {"name", "Test Helmet"},
                                  {"lines", {"+120 gear Energy Shield", "+436 gear Energy Shield", "+50% gear Energy Shield"}}});
        build["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", {"+587 gear Energy Shield"}}});
        build["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", {"+300 gear Energy Shield", "+1000 gear Armor"}}});
        build["items"].push_back({{"slot", "Boots"}, {"name", "Test Boots"}, {"lines", {"+1615 gear Evasion"}}});
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+100 Max Energy Shield", "+10% Max Energy Shield"}}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateDefences(loadBuild(attackData(), build));
    };
    const Defences plain = run({});
    REQUIRE(plain.maxEnergyShield == Approx((556 * 1.5 + 587 + 300 + 100) * 1.1));
    // Heartless: the chest's Energy Shield and Armor are gone; the helmet, gloves and boots get x1.3. Flat Max Energy
    // Shield lines are not gear Defense.
    const Defences heartless = run({"-100% additional Chest Armor Defense", "+30% additional Helmet, Glove, and Boot Defense"});
    CHECK(heartless.maxEnergyShield == Approx((556 * 1.5 * 1.3 + 587 * 1.3 + 100) * 1.1));
    CHECK(heartless.armor == Approx(plain.armor - 1000));
    CHECK(heartless.evasion == Approx(plain.evasion + 1615 * 0.3));
    // Headless: increased, added to the item's own "+X% gear Energy Shield".
    const Defences headless = run({"-50% Helmet Defense", "+100% Chest Armor Defense"});
    CHECK(headless.maxEnergyShield == Approx((556 * 1.0 + 587 + 300 * 2 + 100) * 1.1));
    CHECK(headless.armor == Approx(plain.armor + 1000));
    // Slates and talents (issue #51): added to the item's own % (owner, 2026-12-23), two lines adding up.
    const Defences chest = run({"+40% Defense gained from Chest Armor", "+56% Defense gained from Chest Armor"});
    CHECK(chest.maxEnergyShield == Approx((556 * 1.5 + 587 + 300 * 1.96 + 100) * 1.1));
    CHECK(chest.armor == Approx(plain.armor + 960));
    CHECK(run({"+100% Defense gained from Helmet"}).maxEnergyShield == Approx((556 * 2.5 + 587 + 300 + 100) * 1.1));
    // One defence only.
    const Defences helmet = run({"+50% Evasion gained from Boots", "+50% Evasion gained from Helmet"});
    CHECK(helmet.evasion == Approx(plain.evasion + 1615 * 0.5));
    CHECK(helmet.maxEnergyShield == Approx(plain.maxEnergyShield));
}

TEST_CASE("Lone Walker's Aura Effect per Sealed Mana Compensation scales an aura's Energy Shield too") {
    // Energy Fortress's buff is Max Energy Shield: the defences read the aura's own compensation as the DPS does.
    GameData data = attackData();
    nlohmann::json rows = nlohmann::json::array();
    for (int i = 1; i <= 20; ++i)
        rows.push_back({{"level", i}, {"text", {"Activates the Aura, you and allies within a certain area gain the following buff:",
                                                "+100 Max Energy Shield"}}});
    data.skills["Test Fortress"] = {{"name", "Test Fortress"}, {"tags", {"Aura", "Area"}},
                                    {"stats", {{"Sealed Mana", "20%"}}}, {"levels", rows}};
    nlohmann::json restrain = nlohmann::json::array();
    for (int i = 1; i <= 20; ++i)
        restrain.push_back({{"level", i}, {"text", {"Supports Passive Skill.", "+30% Sealed Mana Compensation for the supported skill"}}});
    data.skills["Test Restrain"] = {{"name", "Test Restrain"}, {"tags", {"Support"}},
                                    {"stats", {{"Mana Cost Multiplier", "100.0%"}}}, {"levels", restrain}};
    auto shield = [&](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["passive"] = {{{"name", "Test Fortress"}, {"level", 20}, {"supports", {{{"name", "Test Restrain"}}}}}};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateDefences(loadBuild(data, build)).maxEnergyShield;
    };
    REQUIRE(shield({}) == Approx(100));
    // Restrain's +30%: +20% Aura Effect at 2% per 3%.
    CHECK(shield({"+2% Aura Effect per +3% Sealed Mana Compensation"}) == Approx(120));
    CHECK(shield({"+2% Aura Effect per +3% Sealed Mana Compensation", "+15% Sealed Mana Compensation for Aura Skills"}) ==
          Approx(130));
}

TEST_CASE("Armor against non-Physical Damage: the 80% cap comes after the 60% share (owner)") {
    nlohmann::json build = attackBuild(false, false);
    build["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"},
                              {"lines", {"+10000000 Armor", "+80% Armor Effective Rate for Non-Physical Damage"}}});
    const Defences d = calculateDefences(loadBuild(attackData(), build));
    CHECK(d.armorReduction == Approx(0.8));
    CHECK(d.armorReductionNonPhysical == Approx(0.8));   // 1.11 x 140% before the cap
    nlohmann::json plain = attackBuild(false, false);
    plain["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", {"+10000000 Armor"}}});
    // The share of an uncapped reduction: about 1 / 0.9 x 60%.
    CHECK(calculateDefences(loadBuild(attackData(), plain)).armorReductionNonPhysical == Approx(0.6 / 0.9).epsilon(0.01));
}

TEST_CASE("EHP: the pool, hit damage taken by type, avoidance, and damage over time") {
    auto run = [](std::initializer_list<const char*> lines, nlohmann::json flags = nlohmann::json::array()) {
        nlohmann::json build = attackBuild(false, false);
        if (!flags.empty()) build["config"]["flags"] = flags;
        nlohmann::json chest = {{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) chest["lines"].push_back(l);
        build["items"].push_back(chest);
        return calculateDefences(loadBuild(attackData(), build));
    };
    // Pool: Life + Energy Shield; Mana taken first stretches it until Mana runs out.
    CHECK(run({"+663 Max Energy Shield"}).ehpPool == Approx(1337 + 663));
    CHECK(run({"20% of damage is taken from Mana before Life"}).ehpPool == Approx(1337 / 0.8));   // Mana lasts (334 of 535)
    CHECK(run({"60% of damage is taken from Mana before Life"}).ehpPool == Approx(1337 + 535));   // Mana runs out first
    // Half bypassing Energy Shield: Life goes at half the rate while Energy Shield lasts.
    CHECK(run({"+1000 Max Energy Shield", "Half of the damage taken bypasses Energy Shield"}).ehpPool == Approx(1337 + 1000));
    CHECK(run({"+5000 Max Energy Shield", "Half of the damage taken bypasses Energy Shield"}).ehpPool == Approx(1337 * 2));

    // Hits: Armor for Physical, Armor's non-Physical share and resistance for the rest, damage-taken lines on top.
    const Defences d = run({"+3000 Armor", "+40% Fire Resistance", "-20% additional Physical Damage taken", "+10% damage taken"});
    const double armor = 3000.0 / (0.9 * 3000 + 3000 + 27000);
    CHECK(d.physicalEhp.taken == Approx((1 - armor) * 0.8 * 1.1));
    CHECK(d.fireEhp.taken == Approx((1 - armor * 0.6) * 0.6 * 1.1));
    CHECK(d.fireEhp.maxHit == Approx(1337 / d.fireEhp.taken));
    CHECK(d.erosionEhp.taken == Approx((1 - armor * 0.6) * 1.1));
    // Damage over time: no Armor.
    CHECK(d.fireEhp.dotEhp == Approx(1337 / (0.6 * 1.1)));
    CHECK(d.physicalEhp.dotEhp == Approx(1337 / (0.8 * 1.1)));
    // Taken conversion: converted Physical meets Fire Resistance; "random Elemental" is a third each.
    const Defences conv = run({"+75% Fire Resistance", "Converts 40% of Physical Damage taken to Fire Damage"});
    CHECK(conv.physicalEhp.taken == Approx(0.6 + 0.4 * 0.4));   // fire resistance stops at 60%
    const Defences random = run({"+60% Cold Resistance", "Converts 30% of Physical Damage taken to random Elemental Damage"});
    CHECK(random.physicalEhp.taken == Approx(0.7 + 0.1 + 0.1 * 0.4 + 0.1));
    // Taken conversion applies to every form of damage (tlidb Damage Type Conversion).
    CHECK(random.physicalEhp.dotEhp == Approx(1337 / (0.7 + 0.1 + 0.04 + 0.1)));
    // Avoidance: evade, Damage Avoidance Chance and Block; spells meet 60% of Evasion (owner).
    const Defences avoid = run({"+30000 Evasion", "+40% Attack Block Chance", "+20% Spell Block Chance",
                                "+10% chance to avoid damage"});
    auto evade = [](double e) { return 1.0 - 680 * 1.15 / (680 + 0.5 * std::pow(e, 0.75)); };
    CHECK(avoid.evadeChance == Approx(evade(30000 + 198)));
    CHECK(avoid.spellEvadeChance == Approx(evade((30000 + 198) * 0.6)));
    CHECK(avoid.coldEhp.attackEhp == Approx(avoid.coldEhp.averageHit / ((1 - avoid.evadeChance) * 0.9 * (1 - 0.4 * 0.3))));
    CHECK(avoid.coldEhp.spellEhp == Approx(avoid.coldEhp.averageHit / ((1 - avoid.spellEvadeChance) * 0.9 * (1 - 0.2 * 0.3))));
    CHECK(run({"+30000 Evasion", "Spell Damage will not additionally reduce Evasion by default"}).spellEvadeChance ==
          Approx(evade(30000 + 198)));
    CHECK(run({"+30000 Evasion", "+50% additional Evasion on Spell Damage"}).spellEvadeChance ==
          Approx(evade((30000 + 198) * 0.6 * 1.5)));
    CHECK(run({"+80% chance to avoid damage"}).avoidChance == Approx(0.6));   // capped
    // Lines that read your defences see them.
    CHECK(run({"+60000 Armor", "-35% additional Damage Over Time taken when having at least 50000 Armor"}).erosionEhp.dotEhp ==
          Approx(1337 / 0.65));
}

// No Loose Ends (core talent): "Your Max Energy Shield is fixed at 0" whatever adds to it, and "no energy shield" then holds
// (GRosa2_Mana, 2026-12-05).
TEST_CASE("No Loose Ends fixes Max Energy Shield at 0") {
    auto load = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", nlohmann::json(lines)}});
        return loadBuild(attackData(), build);
    };
    const BuildState with = load({"+331 gear Energy Shield", "+10% Max Energy Shield", "Your Max Energy Shield is fixed at 0"});
    CHECK(calculateDefences(load({"+331 gear Energy Shield", "+10% Max Energy Shield"})).maxEnergyShield > 0.0);
    CHECK(calculateDefences(with).maxEnergyShield == 0.0);
    CHECK(with.config.flag("no energy shield"));
}

TEST_CASE("Recovery residual: missing Life and Shield restored on block", "[recovery-residual]") {
    const auto plain = withLines({"+1000 Max Energy Shield"});
    const auto slate = withLines({"+1000 Max Energy Shield", "+5% Block Ratio",
                                  "Restores 1% Missing Life and Energy Shield when Blocking(Max Active Divinity: 1)"});
    CHECK_FALSE(sheetRow(plain, "Missing Life and Energy Shield restored on block"));
    CHECK(slate.defences.physicalEhp.attackEhp == Approx(plain.defences.physicalEhp.attackEhp));
    const auto* restoration = sheetRow(slate, "Missing Life and Energy Shield restored on block");
    REQUIRE(restoration);
    CHECK(restoration->value == "1%");
}

TEST_CASE("Defences: restore the two missing pools at a Block event") {
    const auto plain = withLines({"+1000 Max Energy Shield"}).defences;
    const auto slate = withLines({"+1000 Max Energy Shield", "Restores 1% Missing Life and Energy Shield when Blocking"}).defences;
    CHECK(plain.restorationOnBlock(400.0, 800.0).first == 0.0);
    const auto [life, shield] = slate.restorationOnBlock(400.0, 800.0);
    CHECK(life == Approx(4.0));
    CHECK(shield == Approx(8.0));
    CHECK(slate.restorationOnBlock(0.0, 0.0).second == 0.0);
}

TEST_CASE("Recovery residual: Energy Shield charge speed and interval modifiers", "[recovery-residual]") {
    const auto result = withLines({"+1000 Max Energy Shield", "3.75% Energy Shield Charge Speed",
                                   "+50% Energy Shield Charge Speed", "-15% additional Energy Shield Charge Interval"});
    const auto* speed = sheetRow(result, "Energy Shield Charge Speed Multiplier");
    const auto* interval = sheetRow(result, "Energy Shield Charge Interval Multiplier");
    REQUIRE(speed);
    REQUIRE(interval);
    CHECK(speed->value == "153.75%");
    CHECK(interval->value == "85%");
}

TEST_CASE("Defences: additional charge speed scales with current Energy Shield") {
    const auto result = skillWith("Test Strike", {"+1000 Max Energy Shield", "+50% Energy Shield Charge Speed",
                                                "-6% additional Energy Shield Charge Speed for every 5% Energy Shield currently owned",
                                                "-20% additional Energy Shield Charge Interval"},
                                   {{"energy shield currently", 25.0}});
    CHECK(result.defences.energyShieldChargeSpeedMultiplier == Approx(1.5 * 0.70));
    CHECK(result.defences.energyShieldChargeIntervalMultiplier == Approx(0.80));

    nlohmann::json build = attackBuild(false, false);
    build["follower"] = {{"player_lines", {{{"text", "+15% Energy Shield Charge Speed for this unit and nearby allies for 3s when this skill is used"},
                                            {"uptime", 0.25}}}}};
    CHECK(calculateDefences(loadBuild(attackData(), build)).energyShieldChargeSpeedMultiplier == Approx(1.0375));
}

TEST_CASE("Recovery residual: Kitty Express loses Life and Shield on cast", "[recovery-residual]") {
    nlohmann::json build = attackBuild(false, false);
    build["pactspirits"] = {{{"name", "Kitty Express"},
                              {"lines", {"When casting a skill, lose 5% of current Life and Energy Shield"}}}};
    const auto result = calculateMainSkillDps(loadBuild(attackData(), build));
    const auto* loss = sheetRow(result, "Current Life and Energy Shield lost per cast");
    REQUIRE(loss);
    CHECK(loss->value == "5%");
    CHECK(result.lifeCostPerCast == 0.0);
}

TEST_CASE("Defences: God's Fall takes a share of what's left at each cast") {
    const auto plain = withLines({"+1000 Max Energy Shield"}).defences;
    const auto kitty = withLines({"+1000 Max Energy Shield",
                                  "When casting a skill, lose 5% of current Life and Energy Shield"}).defences;
    CHECK(plain.poolLossOnCast(800.0, 400.0).first == 0.0);
    const auto [firstLife, firstShield] = kitty.poolLossOnCast(800.0, 400.0);
    CHECK(firstLife == Approx(40.0));
    CHECK(firstShield == Approx(20.0));
    const auto [secondLife, secondShield] = kitty.poolLossOnCast(800.0 - firstLife, 400.0 - firstShield);
    CHECK(secondLife == Approx(38.0));
    CHECK(secondShield == Approx(19.0));
}

TEST_CASE("Sheet: the Defense rows, for every build (owner, 2026-12-29)") {
    // Whether a damage line reads them or not; what the build has none of is left out.
    const SkillDpsResult plain = skillWith("Test Spark", {"+40% Lightning Resistance", "+50000 Evasion", "+100 Max Mana", "15% Life Regain", "-10% additional damage taken"});
    for (const char* name : {"Lightning Resistance", "Total Evasion", "Total Mana", "Total Life", "Attack Evasion Rate", "Additional Damage Taken"}) {
        INFO(name);
        REQUIRE(sheetRow(plain, name));
        CHECK(sheetRow(plain, name)->group == "Defense");
    }
    for (const char* name : {"Fire Resistance", "Damage Block Ratio", "Attack Block Chance", "Injury Buffer", "Barrier Shield", "Energy Shield Charge per Second"})
        CHECK_FALSE(sheetRow(plain, name));
    CHECK(sheetRow(plain, "Additional Damage Taken")->value == "-10%");
    REQUIRE(sheetRow(plain, "Life Regain"));
    CHECK(sheetRow(plain, "Life Regain")->group == "Recovery");
    CHECK(sheetRow(plain, "Life Regain")->value == "15%");
    CHECK(sheetRow(plain, "Life Regain Interval")->value == "0.5 s");
    // The defensive part stands before the engine's own rows, each group in one piece.
    std::vector<std::string> groups;
    for (const SheetStat& row : plain.sheet)
        if (groups.empty() || groups.back() != row.group) groups.push_back(row.group);
    CHECK(std::set<std::string>(groups.begin(), groups.end()).size() == groups.size());

    const SkillDpsResult r = skillWith("Test Spark", {"+75% Lightning Resistance", "For every 1% Lightning Resistance, +1% Attack and Cast Speed, up to +275%",
                                                      "+1000 Evasion", "+1% additional Max Damage for every 600 Evasion you have, up to +200%",
                                                      "+100 Max Mana", "+1% additional damage for every 100 Max Mana",
                                                      "-1% additional Damage Over Time taken for every +2% Block Ratio owned"});
    // Resistances as the Main tab: past the max, the lines' total in brackets.
    const SheetStat* res = sheetRow(r, "Lightning Resistance");
    REQUIRE(res);
    CHECK(res->group == "Defense");
    CHECK(res->value == "60% (75%)");
    const SheetStat* evasion = sheetRow(r, "Total Evasion");
    REQUIRE(evasion);
    CHECK(evasion->value == std::format("{:.0f}", r.defences.evasion));
    const SheetStat* mana = sheetRow(r, "Total Mana");
    REQUIRE(mana);
    CHECK(mana->value == std::format("{:.0f}", r.defences.maxMana));
    // The level base and the line add up to the total.
    REQUIRE(mana->sources.size() == 2);
    CHECK(mana->sources[0].source == "Character level");
    CHECK(std::stod(mana->sources[0].value) + 100.0 == Approx(r.defences.maxMana).margin(1.0));
    const SheetStat* ratio = sheetRow(r, "Damage Block Ratio");
    REQUIRE(ratio);
    CHECK(ratio->value == "30%");
}

// A player's requests (2026-12-31): flat, % and additional apart; Mana before Life; what is left of a hit.
TEST_CASE("Sheet: each total's flat, % and additional lines in rows of their own, and the hits taken") {
    const SkillDpsResult r = skillWith("Test Spark", {"+1000 Armor", "+50% Armor", "+20% additional Armor", "+100 Max Mana", "+30% Max Mana", "+100 Strength", "+10% Strength",
                                                      "+40% Fire Resistance", "-10% additional damage taken", "20% of damage is taken from Mana before Life"});
    const SheetStat* total = sheetRow(r, "Total Armor");
    REQUIRE(total);
    CHECK(total->value == "1800");
    REQUIRE(total->sources.size() == 1);
    CHECK(total->sources[0].value == "+1000");
    for (const auto& [name, value] : {std::pair{"Armor Bonus", "50%"}, {"Additional Armor Bonus", "20%"}, {"Max Mana Bonus", "30%"},
                                      {"Damage taken from Mana before Life", "20%"}}) {
        INFO(name);
        REQUIRE(sheetRow(r, name));
        CHECK(sheetRow(r, name)->value == value);
        CHECK_FALSE(sheetRow(r, name)->sources.empty());
    }
    // A big value in full, never "+1.844e+04".
    const SkillDpsResult big = skillWith("Test Spark", {"+18440 Armor"});
    REQUIRE(sheetRow(big, "Total Armor"));
    CHECK(sheetRow(big, "Total Armor")->sources[0].value == "+18440");
    for (const char* name : {"Evasion Bonus", "Max Life Bonus", "Additional Max Mana Bonus"}) CHECK_FALSE(sheetRow(r, name));
    const SheetStat* fire = sheetRow(r, "Damage taken from a Fire hit");
    REQUIRE(fire);
    CHECK(std::stod(fire->value) == Approx(r.defences.fireEhp.taken * 100.0).epsilon(0.001));
    CHECK(fire->sources.back().value == "x0.900");
    CHECK(sheetRow(r, "Damage taken from an Erosion hit"));
    // A type taken as another lists what moves it, not that type's own Resistance.
    const SkillDpsResult moved = skillWith("Test Spark", {"+40% Fire Resistance", "Converts 50% of Physical Damage taken to Fire Damage"});
    REQUIRE(sheetRow(moved, "Damage taken from a Physical hit"));
    CHECK(sheetRow(moved, "Damage taken from a Physical hit")->value == "80%");
    CHECK(sheetRow(moved, "Damage taken from a Physical hit")->sources.size() == 1);
}

TEST_CASE("Sheet: each Elixir's Skill Effect (a player's request, 2026-12-31)") {
    const SkillDpsResult r = elixirWith({"+30% Elixir Skill Effect", "+10% additional Elixir Skill Effect"}, nlohmann::json::array());
    const SheetStat* bonus = sheetRow(r, "Elixir Skill Effect: Test Elixir");
    const SheetStat* additional = sheetRow(r, "Additional Elixir Skill Effect: Test Elixir");
    REQUIRE(bonus);
    REQUIRE(additional);
    CHECK(bonus->value == "30%");
    CHECK(additional->value == "10%");
}

// Defence lines the steps switch on, Defensive skills and a follower's buff on you (tester's report, 2026-12-07).
TEST_CASE("Defences: Pure Heart, Attack Aggression, Charging Armor and Defensive skills (tester's report, 2026-12-07)") {
    auto run = [](std::vector<std::string> lines, nlohmann::json flags = nlohmann::json::array()) {
        nlohmann::json build = attackBuild(false, false);
        build["config"]["flags"] = flags;
        build["skills"]["active"].push_back({{"name", "Test Leap"}, {"level", 20}});   // Pure Heart needs an Attack Mobility skill
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(attackData(), build)).defences;
    };
    // Azure Gunslinger: "-8% additional damage taken when Pure Heart is active", with Pure Heart up.
    const char* pureHeart = "Gains 1 stack of Pure Heart when using an Attack Mobility Skill";
    const Defences heart = run({pureHeart});
    CHECK(run({pureHeart, "-8% additional damage taken when Pure Heart is active"}).physicalEhp.taken ==
          Approx(heart.physicalEhp.taken * 0.92));
    CHECK(run({"-8% additional damage taken when Pure Heart is active"}).physicalEhp.taken == Approx(run({}).physicalEhp.taken));
    // Nether King: Projection: +5% additional damage taken from enemies in Proximity a stack, 5 stacks.
    const char* projection = "Gains 1 stack of Nether King: Projection for 4s when casting a Projectile Skill. Stacks up to 5 time(s)";
    CHECK(run({projection}).physicalEhp.taken == Approx(run({}).physicalEhp.taken * 1.25));
    CHECK(run({projection}, {"not in proximity of the enemy"}).physicalEhp.taken == Approx(run({}).physicalEhp.taken));
    // Attack Aggression's "Increases Movement Speed by 10%" (tlidb hover): the sheet's Movement Speed Bonus.
    CHECK(run({}, {"attack aggression"}).movementSpeed == Approx(run({}).movementSpeed + 10.0));

    // Amplification's Charging Armor on a follower skill: 5 stacks of -3% multiplying.
    const ParseResult armor = parseModLine("Charging Armor : Applies 1 stack of buff to you when casting this skill, -3% additional "
                                           "damage taken. Lasts 4s. Stacks up to 5 time(s) (multiplies)");
    REQUIRE(armor.mods.size() == 1);
    CHECK(armor.mods[0].stat == "IncomingDamage");
    CHECK(armor.mods[0].value == Approx((std::pow(0.97, 5) - 1.0) * 100.0));

    // Frost Shield with Mighty Bulwark: its defensive effect and the support's line, up 5 s of its 6 s cooldown.
    nlohmann::json shield = {{"skills", {{"main", "Frost Spike"},
                                         {"active", {{{"name", "Frost Spike"}},
                                                     {{"name", "Frost Shield"}, {"supports", {{{"name", "Mighty Bulwark"}}}}}}}}},
                             {"items", {{{"slot", "Main Hand"}, {"name", "Test Claw"}, {"lines", {"100 - 100 Physical Damage", "1.5 Attack Speed"}}}}}};
    const double up = 5.0 / 6.0;
    const Defences withShield = calculateMainSkillDps(loadBuild(gameData(), shield)).defences;
    shield["skills"]["active"].erase(1);
    const Defences plain = calculateMainSkillDps(loadBuild(gameData(), shield)).defences;
    CHECK(withShield.physicalEhp.taken == Approx(plain.physicalEhp.taken * (1.0 - 0.29 * up) * (1.0 - 0.05 * up)));
    CHECK(withShield.coldEhp.taken == Approx(plain.coldEhp.taken * (1.0 - 0.05 * up)));

    // Dual Kismet: Twin Cities (owner, 2026-12-26: it counts): Lv. 12 Frost Shield (22.6%) 5 s of every 8, Delayed Pain the same;
    // a slotted Frost Shield counts instead of it.
    const char* cities = "Every 4s, alternate between gaining Lv. 12 Delayed Pain and Frost Shield for 5s";
    shield["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {cities}}});
    const BuildState twin = loadBuild(gameData(), shield);
    for (const LineReport& l : twin.lines) CHECK(l.ok);
    CHECK(calculateMainSkillDps(twin).defences.physicalEhp.taken == Approx(plain.physicalEhp.taken * (1.0 - 0.226 * 5.0 / 8.0)));
    CHECK(std::ranges::any_of(twin.mods.mods(), [](const Mod& m) { return m.source == "Defensive: Delayed Pain" && m.value == Approx(18.6 * 5.0 / 8.0); }));
    shield["skills"]["active"].push_back({{"name", "Frost Shield"}});
    CHECK(calculateMainSkillDps(loadBuild(gameData(), shield)).defences.physicalEhp.taken == Approx(plain.physicalEhp.taken * (1.0 - 0.29 * up)));
}

TEST_CASE("Resurgence grants Life and Shield Regain while Frost Shield lasts") {
    nlohmann::json build = {{"skills", {{"main", "Frost Spike"},
                                       {"active", {{{"name", "Frost Spike"}}, {{"name", "Frost Shield"}}}}}}};
    auto defences = [&] { return calculateMainSkillDps(loadBuild(gameData(), build)).defences; };
    CHECK(defences().lifeRegain == 0.0);
    CHECK(defences().shieldRegain == 0.0);

    build["skills"]["active"][1]["supports"] = {{{"name", "Resurgence"}, {"level", 27}}};
    const Defences supported = defences();
    CHECK(supported.lifeRegain == Approx(4.17 * 5.0 / 6.0));
    CHECK(supported.shieldRegain == Approx(4.17 * 5.0 / 6.0));
}

TEST_CASE("God of Might's Dirge and Silent Avowal: Max Life and Defense, Block Ratio and its limit") {
    auto with = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateDefences(loadBuild(attackData(), build));
    };
    const char *armor = "+1000 Armor", *shield = "+1000 Max Energy Shield", *block = "+30% Attack Block Chance";
    const Defences plain = with({armor, shield, block});
    const Defences dirge = with({armor, shield, block, "+60% additional Max Life and Defense, +40% Physique"});
    CHECK(dirge.maxLife == Approx(plain.maxLife * 1.6));
    CHECK(dirge.maxEnergyShield == Approx(plain.maxEnergyShield * 1.6));
    CHECK(dirge.armor == Approx(plain.armor * 1.6));
    CHECK(dirge.evasion == Approx(plain.evasion * 1.6));
    // "+39% Defense" is still an increase.
    CHECK(with({armor, "+39% Defense"}).armor == Approx(1390.0));
    const char* avowal = "+10% Block Ratio and Block Ratio Upper Limit";
    CHECK(with({block, avowal, avowal}).blockRatio == Approx(plain.blockRatio + 20.0));
    CHECK(with({block, avowal, avowal, "+60% Block Ratio"}).blockRatio == Approx(80.0));   // the limit is raised from 60%
}

namespace {
// Life 1337, no Energy Shield or Life Regeneration of its own.
Defences wearing(std::initializer_list<const char*> lines, nlohmann::json vars = nlohmann::json::object()) {
    nlohmann::json build = attackBuild(false, false);
    for (const auto& [name, value] : vars.items()) build["config"]["vars"][name] = value;
    nlohmann::json chest = {{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", nlohmann::json::array()}};
    for (const char* l : lines) chest["lines"].push_back(l);
    build["items"].push_back(chest);
    return calculateDefences(loadBuild(attackData(), build));
}
} // namespace

TEST_CASE("Injury Buffer: sources add up to 80%, conditions hold, and the EHP does not read it (owner's test, 2026-12-22)") {
    CHECK(wearing({}).injuryBuffer == 0.0);
    CHECK(wearing({"+20% Injury Buffer", "+5% Injury Buffer"}).injuryBuffer == Approx(25.0));
    CHECK(wearing({"+45% Injury Buffer", "+40% Injury Buffer"}).injuryBuffer == Approx(80.0));
    CHECK(wearing({"+45% Injury Buffer", "Injury Buffer is fixed at 0"}).injuryBuffer == 0.0);
    CHECK(wearing({"Enemies +20% Injury Buffer"}).injuryBuffer == 0.0);
    CHECK(wearing({"When Armor is no lower than 50000 , +50% Injury Buffer"}).injuryBuffer == 0.0);
    CHECK(wearing({"+60000 Armor", "When Armor is no lower than 50000 , +50% Injury Buffer"}).injuryBuffer == Approx(50.0));
    const auto rings = [](std::initializer_list<const char*> slots) {
        nlohmann::json build = attackBuild(false, false);
        for (const char* slot : slots)
            build["items"].push_back({{"slot", slot}, {"name", "Test Ring"},
                                      {"lines", {std::string(slot) == "Ring 1" ? "If only 1 Ring is equipped, +35% Injury Buffer" : "+1 Max Life"}}});
        return calculateDefences(loadBuild(attackData(), build)).injuryBuffer;
    };
    CHECK(rings({"Ring 1"}) == Approx(35.0));
    CHECK(rings({"Ring 1", "Ring 2"}) == 0.0);
    CHECK(wearing({"+30% Injury Buffer"}).physicalEhp.maxHit == Approx(wearing({}).physicalEhp.maxHit));
}

TEST_CASE("Injury Buffer: the delayed part comes every 0.5 s over 4 s, each hit on its own, and can kill (owner's test, 2026-12-22)") {
    const Defences d = wearing({"+80% Injury Buffer"});
    REQUIRE(d.unsealedLife == Approx(1337.0));
    // 1500: 300 at once, then 150 every 0.5 s; the 7th passes 1337.
    CHECK(timeOfDeath(d, 1500.0) == 3.5);
    CHECK_FALSE(timeOfDeath(d, 1336.0));
    // 1338 dies only to the last of its 8 parts, at 4 s.
    CHECK(timeOfDeath(d, 1338.0) == 4.0);
    // Two hits of 1000, 1 s apart: 200 each at once, 100 every 0.5 s each side by side: 1400 by 3 s.
    CHECK(timeOfDeath(d, 1000.0, 1.0, 2.0) == 3.0);
    // Without the buffer the second one kills as it lands.
    CHECK(timeOfDeath(wearing({}), 1000.0, 1.0, 2.0) == 1.0);
}

TEST_CASE("Hits survived with Injury Buffer: on impact, in full with recovery, and repeated") {
    const HitSurvival none = hitSurvival(wearing({}));
    CHECK(none.impact == Approx(1337.0));
    CHECK(none.full == Approx(1337.0));
    CHECK(none.repeated == 0.0);
    // The buffer alone only delays: without recovery the same hit kills.
    const HitSurvival buffer = hitSurvival(wearing({"+30% Injury Buffer"}));
    CHECK(buffer.impact == Approx(1337.0 / 0.7));
    CHECK(buffer.full == Approx(1337.0));
    // 100 Life a second is 400 more over the 4 s.
    const Defences regen = wearing({"+30% Injury Buffer", "Regenerates 100 Life per second"});
    REQUIRE(regen.lifeRegenPerSecond == Approx(100.0));
    CHECK(hitSurvival(regen).full == Approx(1337.0 + 400.0));
    // Energy Shield charges 20% a second from 2 s after the hit; the delayed part does not hold it back (tlidb Shield).
    CHECK(hitSurvival(wearing({"+50% Injury Buffer", "+1000 Max Energy Shield"})).full == Approx(2337.0 + 400.0).epsilon(0.001));
    // Regain gives some back each interval; never past what the impact allows.
    const HitSurvival regain = hitSurvival(wearing({"+50% Injury Buffer", "+10% Life Regain"}));
    CHECK(regain.full > 1337.0);
    CHECK(regain.full <= regain.impact);
    // Mana taken before Life, and Energy Shield bypassed, use the EHP's pool.
    for (const char* line : {"20% of damage is taken from Mana before Life", "60% of damage is taken from Mana before Life"}) {
        const Defences mana = wearing({line});
        CHECK(hitSurvival(mana).full == Approx(mana.ehpPool));
    }
    const Defences bypass = wearing({"+5000 Max Energy Shield", "Half of the damage taken bypasses Energy Shield"});
    CHECK(hitSurvival(bypass).full == Approx(bypass.ehpPool));
}

TEST_CASE("Enemy crits: Malign Embrace while Nearby, or the Config's chance (tlidb; owner's rulings, 2026-12-22)") {
    const char* malign = "Nearby enemies are guaranteed to land Critical Strikes";
    const Defences plain = wearing({"+20% Attack Block Chance"});
    CHECK(plain.enemyCritChance == Approx(0.05));   // owner, 2026-12-25
    const double base = 1.0 + 0.05 * 0.5;
    CHECK(plain.physicalEhp.averageHit == Approx(plain.physicalEhp.maxHit / base));
    // Every hit is a crit of 150%; damage over time never is, and `taken` stays the plain hit's.
    const Defences crit = wearing({"+20% Attack Block Chance", malign});
    CHECK(crit.physicalEhp.maxHit == Approx(plain.physicalEhp.maxHit));
    CHECK(crit.physicalEhp.maxCritHit == Approx(plain.physicalEhp.maxHit / 1.5));
    CHECK(plain.physicalEhp.maxCritHit == Approx(plain.physicalEhp.maxHit / 1.5));   // whatever the chance
    CHECK(crit.fireEhp.attackEhp == Approx(plain.fireEhp.attackEhp * base / 1.5));
    CHECK(crit.fireEhp.spellEhp == Approx(plain.fireEhp.spellEhp * base / 1.5));
    CHECK(crit.fireEhp.dotEhp == Approx(plain.fireEhp.dotEhp));
    CHECK(crit.fireEhp.taken == Approx(plain.fireEhp.taken));
    // Mitigation takes only the part above a normal hit, up to all of it.
    CHECK(wearing({malign, "+60% Critical Strike Damage Mitigation"}).enemyCritMultiplier == Approx(1.2));
    CHECK(wearing({malign, "+120% Critical Strike Damage Mitigation"}).enemyCritMultiplier == Approx(1.0));
    // The Config's chance and damage: the averages weigh the crit by its chance.
    const Defences some = wearing({"+20% Attack Block Chance"},
                                  {{"enemy critical strike chance", 10}, {"enemy critical strike damage", 200}});
    CHECK(some.physicalEhp.maxCritHit == Approx(plain.physicalEhp.maxHit / 2.0));
    CHECK(some.physicalEhp.attackEhp == Approx(plain.physicalEhp.attackEhp * base / 1.1));
    // Out of Nearby (over 6 m, by the distance or the switch) the line does nothing.
    CHECK(wearing({malign}, {{"metres from the dummy", 6}}).enemyCritChance == 1.0);
    CHECK(wearing({malign}, {{"metres from the dummy", 7}}).enemyCritChance == Approx(0.05));
    nlohmann::json away = attackBuild(false, false);
    away["config"]["flags"].push_back("not nearby the enemy");
    away["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", {malign}}});
    CHECK(calculateDefences(loadBuild(attackData(), away)).enemyCritChance == Approx(0.05));
}

TEST_CASE("Injury Buffer's hits are crits only when every enemy hit is one (owner's ruling, 2026-12-22)") {
    CHECK(wearing({}).simulatedCrit() == 1.0);
    CHECK(wearing({}, {{"enemy critical strike chance", 50}}).simulatedCrit() == 1.0);
    CHECK(wearing({}, {{"enemy critical strike chance", 100}}).simulatedCrit() == Approx(1.5));
    CHECK(wearing({"Nearby enemies are guaranteed to land Critical Strikes"}).simulatedCrit() == Approx(1.5));
}

TEST_CASE("Repeated enemy hits: Config \"seconds between enemy hits\" over the fight") {
    // No recovery: the hits share the pool. One every 2 s for 10 s is 5 hits.
    const nlohmann::json every2 = {{"seconds between enemy hits", 2}, {"fight duration", 10}};
    CHECK(hitSurvival(wearing({}, every2)).repeated == Approx(1337.0 / 5));
    CHECK(hitSurvival(wearing({"+30% Injury Buffer"}, every2)).repeated == Approx(1337.0 / 5));
    // With recovery, spreading the damage lets more of it be healed.
    const HitSurvival plain = hitSurvival(wearing({"Regenerates 100 Life per second"}, every2));
    const HitSurvival buffered = hitSurvival(wearing({"Regenerates 100 Life per second", "+60% Injury Buffer"}, every2));
    CHECK(plain.repeated > 1337.0 / 5);
    CHECK(buffered.repeated > plain.repeated);
    CHECK(wearing({}, {{"seconds between enemy hits", 2}}).enemyFightSeconds == Approx(60.0));
}

TEST_CASE("Tenacity Blessing: each stack 4% less damage taken, multiplying (tlidb); Sacrifice replaces it") {
    const auto with = [](std::initializer_list<const char*> lines, double stacks) {
        return skillWith("Test Strike", lines, {{"tenacity blessing", stacks}}).defences;
    };
    const Defences none = with({}, 0.0), four = with({}, 4.0);
    CHECK(four.physicalEhp.taken == Approx(none.physicalEhp.taken * std::pow(0.96, 4)));
    CHECK(four.fireEhp.maxHit == Approx(none.fireEhp.maxHit / std::pow(0.96, 4)));
    CHECK(four.physicalEhp.dotEhp == Approx(none.physicalEhp.dotEhp / std::pow(0.96, 4)));   // all damage, not only hits
    const char* sacrifice = "Changes the base effect of Tenacity Blessing to: +8% additional damage";
    CHECK(with({sacrifice}, 4.0).physicalEhp.taken == Approx(none.physicalEhp.taken));
}

TEST_CASE("Fortitude: each stack 5% less Hit Damage taken, the stacks adding up (tlidb; owner's ruling, 2026-12-25)") {
    const auto with = [](std::initializer_list<const char*> lines, nlohmann::json vars = nlohmann::json::object()) {
        return skillWith("Test Strike", lines, vars);
    };
    const char* gain = "Gains a stack of Fortitude when using a Melee Skill";
    const auto none = with({});
    const auto taken = [&](const SkillDpsResult& r) { return r.defences.physicalEhp.taken / none.defences.physicalEhp.taken; };
    CHECK(taken(with({"+2 Max Fortitude Stacks"})) == Approx(1.0));   // nothing gains it
    CHECK(taken(with({"Gains a stack of Fortitude when casting a Projectile Skill"})) == Approx(1.0));
    const auto three = with({}, {{"fortitude stacks", 3.0}});
    CHECK(taken(three) == Approx(0.85));
    CHECK(three.defences.physicalEhp.dotEhp == Approx(none.defences.physicalEhp.dotEhp));   // Hit Damage only
    CHECK(taken(with({"Owns 1 additional stack(s) of Fortitude"})) == Approx(0.95));
    CHECK(taken(with({gain}, {{"fortitude stacks", 0.0}})) == Approx(1.0));
    // A Melee main skill holds them at max.
    GameData data = attackData();
    nlohmann::json build = attackBuild(false, false);
    build["items"].push_back({{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", {gain, "+2 Max Fortitude Stacks"}}});
    BuildState state = loadBuild(data, build);
    state.main.tags |= bit(SkillTag::Melee);
    const double melee = calculateMainSkillDps(state).defences.physicalEhp.taken;
    CHECK(melee / none.defences.physicalEhp.taken == Approx(0.75));
    // So does another skill ticked for Full DPS, whichever part is worked out (owner, 2026-12-25); not one left unticked.
    data.skills["Test Bow"] = data.skills["Test Strike"];
    data.skills["Test Bow"]["name"] = "Test Bow";
    data.skills["Test Bow"]["tags"] = {"Attack", "Projectile", "Physical"};
    build["skills"]["main"] = "Test Bow";
    build["skills"]["active"].push_back({{"name", "Test Bow"}, {"level", 20}});
    const auto stacksOf = [&](const nlohmann::json& b) {
        const auto lines = calculateMainSkillDps(loadBuild(data, b)).defences.physicalEhp;
        return std::round((1.0 - lines.taken / none.defences.physicalEhp.taken) * 20.0);
    };
    CHECK(stacksOf(build) == 0.0);
    build["skills"]["active"][0]["full_dps"] = true;
    CHECK(stacksOf(build) == 5.0);
    // Triggered by a Medium, it is not used (owner, 2026-12-26); Still Attack uses it.
    build["skills"]["active"][0]["supports"] = {{{"name", "Activation Medium: Rhythm"}}};
    CHECK(stacksOf(build) == 0.0);
    build["skills"]["active"][0]["supports"] = {{{"name", "Activation Medium: Still Attack"}}};
    CHECK(stacksOf(build) == 5.0);
    build["skills"]["active"][0]["enabled"] = false;
    CHECK(stacksOf(build) == 0.0);
    // The melee main skill, while another part is worked out in its place.
    build["skills"]["active"][0] = attackBuild(false, false)["skills"]["active"][0];
    build["skills"]["real_main"] = "Test Strike";
    CHECK(stacksOf(build) == 5.0);
    // "+4% additional damage per 1 stack(s) of Fortitude".
    const char* damage = "+4% additional damage per 1 stack(s) of Fortitude";
    CHECK(with({damage}, {{"fortitude stacks", 3.0}}).dps == Approx(none.dps * 1.12));
}

TEST_CASE("Fortify: +1% Max Elemental Resistance a stack, and United Front's +2% Attack and Cast Speed (owner, 2026-12-26)") {
    const auto with = [](std::vector<const char*> lines, nlohmann::json vars = nlohmann::json::object()) {
        GameData data = attackData();
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", lines}});
        build["config"] = {{"vars", vars}};
        return calculateMainSkillDps(loadBuild(data, build));
    };
    const char* front = "United Front : Fortify gains an additional effect: +2% Attack and Cast Speed";
    const char* gain = "Gains 8 stack(s) of Fortify every 5 s";
    const auto none = with({}), alone = with({front});
    CHECK(alone.castsPerSecond == Approx(none.castsPerSecond));   // no Fortify, no speed
    const auto speed = [&](const SkillDpsResult& r) { return r.castsPerSecond / none.castsPerSecond; };
    CHECK(speed(with({gain})) == Approx(1.0));
    // Ten stacks add 20% to the same increased speed as a line of 20%, eight 16%.
    CHECK(with({front}, {{"fortify stacks", 10.0}}).castsPerSecond == Approx(with({"+20% Attack and Cast Speed"}).castsPerSecond));
    CHECK(with({front, gain}).castsPerSecond == Approx(with({"+16% Attack and Cast Speed"}).castsPerSecond));
    CHECK(with({front, "Gains 8 stack(s) of Fortify every 16 s"}).castsPerSecond == Approx(with({"+8% Attack and Cast Speed"}).castsPerSecond));   // up 8 s of 16
    // "Cannot lose": at the most.
    const char* lose = "You lose 3 stack(s) of Fortify when a skill is cast";
    CHECK(with({front, gain, lose, "Atavistic Colossus : Cannot lose Fortify"}).castsPerSecond ==
          Approx(with({"+20% Attack and Cast Speed"}).castsPerSecond));
    // Lost with each skill the follower casts, not yours: 8, 5 and 2 stacks for a second each, out of 5 s: 3 on average.
    CHECK(with({front, gain, "Loses 3 stack(s) of Fortify every 1 s"}).castsPerSecond == Approx(with({"+6% Attack and Cast Speed"}).castsPerSecond));
    // Focused Slash alone, a Steep Strike every use: 8 more and 3 less every 3 s settle at 10.
    CHECK(with({front, "Gains 8 stack(s) of Fortify every 3 s", lose}).castsPerSecond == Approx(with({"+20% Attack and Cast Speed"}).castsPerSecond));
    // The resistance.
    const auto capped = with({"+200% Elemental Resistance"});
    CHECK(with({"+200% Elemental Resistance"}, {{"fortify stacks", 10.0}}).defences.fire.effective == Approx(capped.defences.fire.effective + 10.0));
}

TEST_CASE("Energy Shield Charge in the hits survived: speed, interval, what starts it and what stops it") {
    // Half of the hit comes over 4 s, so what charges meanwhile adds to what is survived: 200 a second from 2 s on.
    const auto full = [](std::initializer_list<const char*> more) {
        std::vector<const char*> lines{"+50% Injury Buffer", "+1000 Max Energy Shield"};
        lines.insert(lines.end(), more);
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", lines}});
        return hitSurvival(calculateDefences(loadBuild(attackData(), build))).full;
    };
    CHECK(full({}) == Approx(2337.0 + 400.0).epsilon(0.002));
    CHECK(full({"-50% additional Energy Shield Charge Interval"}) == Approx(2337.0 + 600.0).epsilon(0.002));
    CHECK(full({"+50% Energy Shield Charge Speed"}) == Approx(2337.0 + 600.0).epsilon(0.002));
    CHECK(full({"Immediately starts Energy Shield Charge upon entering Low Energy Shield status"}) == Approx(2337.0 + 800.0).epsilon(0.002));

    // Repeated hits: every 1 s the 2 s interval never passes.
    const auto repeated = [](std::initializer_list<const char*> lines, double every) {
        nlohmann::json chest = nlohmann::json::array({"+1000 Max Energy Shield"});
        nlohmann::json build = attackBuild(false, false);
        for (const char* l : lines) chest.push_back(l);
        build["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", chest}});
        build["config"]["vars"] = {{"seconds between enemy hits", every}, {"fight duration", 20.0}};
        return hitSurvival(calculateDefences(loadBuild(attackData(), build))).repeated;
    };
    const char* firm = "Energy Shield charge cannot be interrupted";
    const char* onDamage = "Upon inflicting damage, Energy Shield starts charging immediately. Interval: 0.2s";
    CHECK(repeated({}, 1.0) == Approx(2337.0 / 20));
    CHECK(repeated({firm}, 1.0) == Approx(2337.0 / 20));   // nothing starts it, so there is none to protect
    CHECK(repeated({onDamage}, 1.0) > repeated({}, 1.0) * 1.5);
    // A charge made to start is protected for its line's time too (owner, 2026-12-25): started every 2 s and hit every
    // 0.5 s, it is stopped by the next hit, or runs on.
    const char* every2s = "Upon inflicting damage, Energy Shield starts charging immediately. Interval: 2s";
    const char* firm1s = "Energy Shield Charge cannot be interrupted by damage for 1 s after it starts";
    CHECK(repeated({firm1s}, 0.5) == Approx(repeated({}, 0.5)));
    CHECK(repeated({every2s, firm1s}, 0.5) > repeated({every2s}, 0.5) * 1.2);
    // Every 3.5 s the charge runs 1.5 s between hits, and on through them when they cannot stop it.
    CHECK(repeated({firm}, 3.5) > repeated({}, 3.5) * 1.2);
    CHECK(repeated({"Energy Shield Charge cannot be interrupted by damage for 1 s after it starts"}, 3.5) == Approx(repeated({}, 3.5)));
    CHECK(repeated({"Energy Shield Charge started recently cannot be interrupted by damage"}, 3.5) > repeated({}, 3.5) * 1.2);
}

TEST_CASE("Energy Shield Charge Speed per Energy Shield owned follows what is left, and starts need the build to do them") {
    const Defences girth = wearing({"+1000 Max Energy Shield", "-6% additional Energy Shield Charge Speed for every 5% Energy Shield currently owned"});
    CHECK(girth.shieldCharge.speedAt(0.0) == Approx(1.0));
    CHECK(girth.shieldCharge.speedAt(0.5) == Approx(0.4));
    CHECK(girth.shieldCharge.speedAt(1.0) == 0.0);
    // The max Focus Blessing stacks are known once the Blessings are.
    const auto focus = withLines({"+1000 Max Energy Shield", "+2% Energy Shield Charge Speed for each stack of Max Focus Blessing. Stacks up to 18 time(s)"});
    CHECK(focus.defences.shieldCharge.speed == Approx(1.08));
    CHECK(withLines({"When Reaping, immediately starts Charging Energy Shield. Interval: 2 s"}).defences.shieldCharge.startEvery == 0.0);
    CHECK(withLines({"When consuming Spell Burst, immediately starts Charging Energy Shield. Interval: 2 s"}).defences.shieldCharge.startEvery == 0.0);
    CHECK(withLines({"Immediately starts Charging Energy Shield on attack Critical Strike. Interval: 2 s"}).defences.shieldCharge.startEvery > 2.0);
    // Gemma's Chromatic Shot bursts and Tangles: both lines on its slates, at its own rates after the 2 s.
    std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/Min_Maxed_Gemma2_Chromeshot.json");
    const SkillDpsResult gemma = calculateMainSkillDps(loadBuild(gameData(), nlohmann::json::parse(in)));
    REQUIRE(gemma.defences.shieldCharge.starts.size() >= 2);
    CHECK(gemma.defences.shieldCharge.startEvery >= 2.0);
    CHECK(gemma.defences.shieldCharge.startEvery < 3.0);
    // Reaping with no interval: every reap; "within 2 s" also keeps it 2 s.
    const auto& kept = parseModLine("When Reaping, Energy Shield starts charging immediately and cannot be interrupted within 2 s").mods;
    REQUIRE(kept.size() == 2);
    CHECK(kept[0].group == "Reaping");
    CHECK(kept[1].stat == "ShieldChargeFirm");
    CHECK(kept[1].value == 2.0);
}

TEST_CASE("Restores: what brings each, how much and how often, at the build's own rates") {
    using Of = Defences::Restore::Of;
    using Pool = Defences::Restore::Pool;
    const auto only = [](std::initializer_list<const char*> lines, nlohmann::json vars = nlohmann::json::object()) {
        const auto r = skillWith("Test Strike", lines, vars);
        REQUIRE(r.defences.restores.size() == 1);
        return std::pair{r.defences.restores[0], r};
    };
    const auto [crit, critRun] = only({"Restores 10% of Missing Life on Attack Critical Strike. Interval: 1 s(Max Active Divinity: 1)"});
    CHECK(crit.of == Of::Missing);
    CHECK(crit.amount == 10.0);
    CHECK(crit.every == Approx(1.0 + 1.0 / (critRun.castsPerSecond * critRun.hitsPerCast * critRun.critChance)));
    const auto [use, useRun] = only({"Restores 20 Life when using skills. Interval: 0.2 s"});
    CHECK(use.of == Of::Flat);
    CHECK(use.every == Approx(0.2 + 1.0 / useRun.castsPerSecond));
    CHECK(only({"Restores 2% Life when casting a Spell Skill. Interval: 0.2 s"}).first.every == 0.0);   // an Attack
    CHECK(only({"Restores 4% Energy Shield on Block. Interval: 0.3s"}).first.pool == Pool::Shield);
    CHECK(only({"Restores 4% Energy Shield on Block. Interval: 0.3s"}).first.every == 0.0);   // an enemy's hit brings it
    // The chance counts on average, for each pool.
    const auto all = withLines({"10% chance to restore 15% of Life, Energy Shield, and Mana when Blocking(Max Active Divinity: 1)"}).defences.restores;
    REQUIRE(all.size() == 3);
    CHECK(all[2].pool == Pool::Mana);
    CHECK(all[2].amount == Approx(1.5));
    CHECK(withLines({"Restores 2% Energy Shield per second while moving"}).defences.restores.empty());   // standing still
    // On defeat: never on the dummy (the Config's enemies defeated: below).
    CHECK(only({"Restores 3% of Life on defeat"}).first.every == 0.0);
}

static Defences defencesWith(const std::vector<std::string>& lines, const nlohmann::json& vars = nlohmann::json::object());   // below

TEST_CASE("On defeat: restores, costs and a Barrier, at the Config's enemies defeated per second") {
    auto at = [](const std::vector<std::string>& lines, double defeats) { return defencesWith(lines, {{"enemies defeated per second", defeats}}); };
    const std::string life = "Restores 3% of Life on defeat", nearby = "Restores 5% Max Life and Energy Shield to you and nearby allies when defeating an enemy. Interval: 0.5s",
                      selves = "While Selves of All Realms is active and for 4s after its effect ends, restores 3% Max Life, Energy Shield, and Mana when defeating an enemy";
    CHECK(defencesWith({life}).lifeRecovery(0.5) == defencesWith({}).lifeRecovery(0.5));
    auto gained = [&](const std::string& line, double defeats) { return (at({line}, defeats).lifeRecovery(0.5) - at({}, defeats).lifeRecovery(0.5)) / at({}, 1).maxLife; };
    CHECK(gained(life, 2) == Approx(0.06));
    CHECK(gained(nearby, 2) == Approx(0.05));   // 0.5 s, then the next one
    CHECK(gained(selves, 1) == Approx(0.03));
    CHECK(gained("Instantly restores 9% of Max Life, Energy Shield, and Mana when defeating a Desecrated target", 1) == Approx(0.09));
    CHECK(at({selves}, 1).manaRecovery == Approx(at({}, 1).manaRecovery + 0.03 * at({}, 1).maxMana));
    const Defences spends = at({"Spends (1–2)% Life and Mana on defeat"}, 2);
    CHECK(spends.lifeLoss(0.5) == Approx(0.04 * spends.maxLife));
    CHECK(spends.manaSpent == Approx(at({}, 2).manaSpent + 0.04 * spends.maxMana));
    CHECK(defencesWith({"Spends (1–2)% Life and Mana on defeat"}).lifeLoss(0.5) == 0.0);
    // A Barrier: up once enemies are defeated, for damage lines too.
    const std::string barrier = "(11–15)% chance to gain a Barrier on defeat";
    CHECK(at({barrier}, 0).fireEhp.maxHit == Approx(at({}, 0).fireEhp.maxHit));
    CHECK(at({barrier}, 1).fireEhp.maxHit > 1.01 * at({}, 1).fireEhp.maxHit);
}

TEST_CASE("Gear Armor and gear Evasion %: the item's own, beside its slot's lines") {
    auto worn = [](std::vector<std::string> boots, std::vector<std::string> ring = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Boots"}, {"name", "Test Boots"}, {"lines", boots}});
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", ring}});
        return calculateDefences(loadBuild(attackData(), build));
    };
    const double evasion = worn({}).evasion, armor = worn({}).armor;
    CHECK(worn({"+1000 gear Evasion", "+(30–50)% gear Evasion"}).evasion - evasion == Approx(1500));
    // The owner's corroded Opening Heart (2026-12-25): its card shows 2962 Evasion.
    CHECK(std::round(worn({"+1615 gear Evasion", "+31% gear Evasion", "+646 gear Evasion"}).evasion - evasion) == 2962);
    CHECK(worn({"+1000 Gear Armor", "+500 Gear Armor", "+40% Gear Armor"}).armor - armor == Approx(2100));
    CHECK(worn({"+40% gear Evasion"}, {"+1000 gear Evasion"}).evasion - evasion == Approx(1000));   // not another item's
    CHECK(worn({"+1000 gear Evasion", "+40% gear Evasion"}, {"+50% additional Helmet, Glove, and Boot Defense"}).evasion - evasion == Approx(2100));
}

TEST_CASE("Restores on an enemy under 3 Crowd Control effects; a Module's Life Regeneration for you") {
    const std::string hit = "Restores 3% Max Life every second for 4s upon hitting an enemy under at least 3 control effects.",
                      defeat = "Regenerates (12–15)% of Max Life and Max Mana every second for 4 s upon defeating an enemy under at least 3 Crowd Control Effects";
    auto gained = [](const std::string& line, double types, double defeats) {
        const nlohmann::json vars = {{"crowd control types", types}, {"enemies defeated per second", defeats}};
        const Defences d = defencesWith({line}, vars), none = defencesWith({}, vars);
        return std::pair{(d.lifeRecovery(0.5) - none.lifeRecovery(0.5)) / d.maxLife, (d.manaRecovery - none.manaRecovery) / d.maxMana};
    };
    CHECK(gained(hit, 3, 0).first == Approx(0.03));
    CHECK(gained(hit, 2, 0).first == Approx(0.0).margin(1e-9));
    CHECK(gained(defeat, 3, 0).first == Approx(0.0).margin(1e-9));
    CHECK(gained(defeat, 3, 0.1).first == Approx(0.15 * 0.4));
    CHECK(gained(defeat, 3, 1).second == Approx(0.15));
    CHECK(gained("Minions summoned by this skill grant 3% Life Regeneration to you and allies", 0, 0).first == Approx(0.03));
}

TEST_CASE("Elixir Skills charge from enemies defeated") {
    auto armor = [](double defeats) {
        const nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}, {"level", 20}}, {{"name", "Steadfast Dew"}, {"level", 20}}}}}},
                                      {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+100 Armor"}}}}},
                                      {"config", {{"vars", {{"enemies defeated per second", defeats}}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences.armor;
    };
    CHECK(armor(0) == Approx(100));
    CHECK(armor(1) == Approx(100 + 4500 * 3.0 / 15));   // a charge each 15 s, up 3 s
}

TEST_CASE("Ignite, Trauma and Wilt Damage taken: beside the other damage over time of their type") {
    CHECK(defencesWith({}).ailmentEhp.empty());
    const Defences d = defencesWith({"(-36–-30)% Wilt Damage taken", "(-50–-30)% additional Ignite Damage taken", "-20% Trauma Damage taken", "-10% Trauma Damage taken"});
    REQUIRE(d.ailmentEhp.size() == 3);
    CHECK(d.ailmentEhp[0].ailment == "Ignite");
    CHECK(d.ailmentEhp[0].ehp == Approx(d.fireEhp.dotEhp / 0.7));
    CHECK(d.ailmentEhp[1].ehp == Approx(d.physicalEhp.dotEhp / 0.7));   // they add up
    CHECK(d.ailmentEhp[2].ehp == Approx(d.erosionEhp.dotEhp / 0.7));
    CHECK(d.fireEhp.dotEhp == Approx(defencesWith({}).fireEhp.dotEhp));
    // Boots of Sinned Fire's two lines, as the app writes them.
    const Defences boots = defencesWith({"You cannot deal Fire Damage unless you are Ignited", "+300% additional Ignite Damage taken"});
    REQUIRE(boots.ailmentEhp.size() == 1);
    CHECK(boots.ailmentEhp[0].ehp == Approx(boots.fireEhp.dotEhp / 4));
    // Ignite Effect received: Ignite that much weaker, none at -100% (owner, 2026-12-25).
    const Defences fate = defencesWith({"(-36–-30)% additional Ignite Damage taken", "(-36–-30)% Ignite Effect received"});
    REQUIRE(fate.ailmentEhp.size() == 1);
    CHECK(fate.ailmentEhp[0].ehp == Approx(fate.fireEhp.dotEhp / (0.7 * 0.7)));
    CHECK(fate.immunities.empty());
    const Defences none = defencesWith({"-100% Ignite Effect received"});
    CHECK(none.immunities == std::vector<std::string>{"Ignite"});
    REQUIRE(none.ailmentEhp.size() == 1);
    CHECK(std::isinf(none.ailmentEhp[0].ehp));
    // Numbed, Paralysis, Slow and Weaken alike.
    const Defences others = defencesWith({"(-55–-45)% Slow Effect received", "-30% Weaken Effect received", "-60% Numbed Effect received", "-40% Numbed Effect received"});
    CHECK(others.received("Slow") == Approx(0.55));
    CHECK(others.received("Weaken") == Approx(0.7));
    CHECK(others.immunities == std::vector<std::string>{"Numbed"});
    CHECK(others.ailmentEhp.empty());
    const Defences control = defencesWith({"Effects of Control Effects received +(1–50)%", "-100% Slow Effect received"});
    CHECK(control.received("Crowd Control") == Approx(1.5));
    CHECK(control.received("Paralysis") == Approx(1.5));
    CHECK(control.received("Slow") == Approx(0.5));   // they add up
    CHECK(control.received("Numbed") == 1.0);
    CHECK(control.immunities.empty());
    // What enemies take is not yours.
    CHECK(defencesWith({"When Ignite is inflicted, Ignite spreads and +(15–60)% additional Ignite Damage taken by Nearby enemies"}).ailmentEhp.empty());
}

TEST_CASE("Mana recovery a second against what the main skill spends") {
    const auto costing = withLines({"+10 Skill Cost"});
    CHECK(costing.defences.manaSpent == Approx(10.0 * costing.castsPerSecond));
    CHECK(costing.defences.manaRecovery == Approx(7.0 + 0.0175 * costing.defences.maxMana));
    CHECK(withLines({"+10 Skill Cost", "Converts 100% of Mana Cost to Life Cost"}).defences.manaSpent == 0.0);
    // What your own hits and uses restore counts too.
    const auto using_ = withLines({"Restores 1% of Max Mana when using skills"});
    CHECK(using_.defences.manaRecovery == Approx(7.0 + (0.0175 + 0.01 * using_.castsPerSecond) * using_.defences.maxMana));
}

TEST_CASE("Recovery a second: Regeneration, Regain on the Missing Life with the sealed part, and restores") {
    const Defences plain = wearing({});
    CHECK(plain.lifeRecovery(0.5) == 0.0);
    // 10% of 668.5 missing every 0.5 s, and 50 a second.
    CHECK(wearing({"+10% Life Regain", "Regenerates 50 Life per second"}).lifeRecovery(0.5) == Approx(1337.0 * 0.5 * 0.1 / 0.5 + 50.0));
    CHECK(wearing({"+10% Life Regain", "Double Life Regain"}).lifeRegain == Approx(20.0));
    // Doubled past the 30% cap, and left out of the game's sheet (owner's clip and sheets, 2026-12-31).
    const char* half = "-10% Life Regain and Energy Shield Regain";
    const Defences vorax = wearing({"+27.5% Life Regain", "+23.75% Energy Shield Regain", "Double Life Regain", "Doubled Energy Shield Regain", half});
    CHECK(vorax.lifeRegain == Approx(35.0));
    CHECK(vorax.lifeRegainOnSheet == Approx(17.5));
    CHECK(vorax.shieldRegain == Approx(27.5));
    CHECK(vorax.shieldRegainOnSheet == Approx(13.75));
    CHECK(wearing({"+15% Life Regain", "Double Life Regain", half}).lifeRegainOnSheet == Approx(5.0));
    const Defences below = wearing({"+3.75% Life Regain", "Double Life Regain", half});
    CHECK(below.lifeRegainOnSheet == Approx(-6.25));
    CHECK(below.lifeRegain == 0.0);
    CHECK(wearing({"+45% Life Regain"}).lifeRegain == Approx(30.0));                          // the cap
    CHECK(wearing({"+45% Life Regain", "Double Life Regain"}).lifeRegain == Approx(60.0));   // before the doubling (second clip)
    CHECK(wearing({"+42% Life Regain", "Double Life Regain", half}).lifeRegain == Approx(60.0));
    // Each Regain's share is of what both pools miss, the doubling on all of it (owner's clip, 2026-12-31: 55% of 2998 + 49 is
    // 1675 Energy Shield, 60% of 145 + 10 is 93 Life). Half of 1337 Life and of 1000 Energy Shield gone, every 0.5 s.
    const Defences both = wearing({"+10% Life Regain", "+5% Energy Shield Regain", "Double Life Regain", "+1000 Max Energy Shield",
                                   "Regains additional Life based on Missing Energy Shield", "Regains additional Energy Shield based on Missing Life"});
    CHECK(both.lifeRecovery(0.5) == Approx(0.2 * (668.5 + 500.0) / 0.5));
    CHECK(both.shieldRecovery(0.5) == Approx(0.05 * (668.5 + 500.0) / 0.5));
    CHECK(wearing({"+10% Life Regain", "Life Regain is only effective when Life is lower than 50%"}).lifeRecovery(0.4) == 0.0);
    CHECK(wearing({"+10% Life Regain", "Life Regain is only effective when Life is lower than 50%"}).lifeRecovery(0.6) > 0.0);
    CHECK(wearing({"+10% Life Regain", "Regenerates 50 Life per second", "Cannot restore Life"}).lifeRecovery(0.5) == 0.0);
    CHECK(wearing({"Restores 15% of Missing Life and Energy Shield per second", "+1000 Max Energy Shield"}).shieldRecovery(0.5) == Approx(75.0));
    CHECK(wearing({"+1000 Max Energy Shield", "+10% Energy Shield Regain", "Regains additional Energy Shield based on Missing Life"}).shieldRecovery(0.5) ==
          Approx((500.0 + 668.5) * 0.1 / 0.5));
    // Sealed Life counts as missing (tlidb Life Regain).
    Defences sealed = wearing({"+10% Life Regain"});
    sealed.sealedLife = 800.0;
    sealed.unsealedLife = sealed.maxLife - 800.0;
    CHECK(sealed.lifeRecovery(0.0) == Approx(800.0 * 0.1 / 0.5));
}

TEST_CASE("Hits survived with restores: by themselves, on Block, at Low Life and on a Severe Injury") {
    const auto every2 = [](std::initializer_list<const char*> lines) {
        return hitSurvival(wearing(lines, {{"seconds between enemy hits", 2.0}, {"fight duration", 60.0}})).repeated;
    };
    const double plain = every2({});
    CHECK(plain == Approx(1337.0 / 30));
    CHECK(every2({"Restores 15% Life when not at Full Life. Interval: 1s"}) > plain * 5);
    // Blocked hits only: both Block Chances, as a hit may be either kind.
    const char* onBlock = "Restores 4% Life on Block. Interval: 0.3s";
    CHECK(every2({onBlock}) == Approx(plain));
    CHECK(every2({onBlock, "+100% Attack Block Chance"}) == Approx(plain));
    CHECK(every2({onBlock, "+100% Attack Block Chance", "+100% Spell Block Chance"}) > plain * 1.5);
    CHECK(every2({onBlock, "+100% Attack Block Chance", "+50% Spell Block Chance"}) <
          every2({onBlock, "+100% Attack Block Chance", "+100% Spell Block Chance"}));
    // Low Life every 10 s: six times 534.8 in the minute.
    CHECK(every2({"Restores 40% Max Life at Low Life. Interval: 10 s"}) > plain * 2);
    // A Severe Injury is over half of Max Life and Energy Shield at once: only bigger hits than these set it off.
    CHECK(every2({"Restores 15% Missing Life when suffer a Severe Injury"}) == Approx(plain));
    const auto once = [](std::initializer_list<const char*> lines) { return hitSurvival(wearing(lines)).full; };
    CHECK(once({"+30% Injury Buffer", "Restores 15% Missing Life when suffer a Severe Injury"}) > once({"+30% Injury Buffer"}) * 1.05);
    CHECK(once({"+30% Injury Buffer", "Restores 40% Max Life at Low Life. Interval: 10 s"}) == Approx(1337.0 + 534.8));
}

TEST_CASE("Mana before Life reports the applied share even when Mana limits the pool") {
    auto run = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        return calculateDefences(loadBuild(attackData(), build));
    };
    const Defences half = run({"50% of damage is taken from Mana before Life"});
    const Defences capped = run({"50% of damage is taken from Mana before Life",
                                 "70% of damage is taken from Mana before Life"});
    CHECK(half.ehpPool == Approx(1337 + 535));
    CHECK(capped.ehpPool == Approx(half.ehpPool));

    CHECK(run({}).manaBeforeLife == Approx(0));
    CHECK(half.manaBeforeLife == Approx(0.5));
    CHECK(capped.manaBeforeLife == Approx(1));
}

static Defences magusOriginDefences(const char* magus, std::initializer_list<const char*> lines) {
    nlohmann::json build = {{"character_level", 1}, {"skills", {{"main", "Scorch"},
        {"active", {{{"name", "Scorch"}, {"level", 20}}}},
        {"passive", {{{"name", magus}, {"level", 20}}}}}}};
    build["items"] = {{{"slot", "Helmet"}, {"name", "Test Helmet"},
                       {"lines", {"+50 Max Life", "+100 Max Energy Shield"}}}};
    for (const char* line : lines) build["items"][0]["lines"].push_back(line);
    return calculateDefences(loadBuild(gameData(), build));
}

TEST_CASE("Rock Magus Origin reduces hits and scales up to 50 percent") {
    auto run = [](std::initializer_list<const char*> lines) {
        return magusOriginDefences("Summon Rock Magus", lines).physicalEhp;
    };
    CHECK(run({}).maxHit == Approx(200 / (1 - 0.0805)));
    CHECK(run({"+100% Origin of Spirit Magus Effect"}).maxHit == Approx(200 / (1 - 0.161)));
    CHECK(run({"+1000% Origin of Spirit Magus Effect"}).maxHit == Approx(400));
    CHECK(run({"+1000% Aura Effect"}).maxHit == Approx(200 / (1 - 0.0805)));
    CHECK(run({"+1000% Origin of Spirit Magus Effect"}).dotEhp == Approx(200));
}

TEST_CASE("Erosion Magus Origin reduces damage over time and scales up to 50 percent") {
    auto run = [](std::initializer_list<const char*> lines) {
        return magusOriginDefences("Summon Erosion Magus", lines).physicalEhp;
    };
    CHECK(run({}).dotEhp == Approx(200 / (1 - 0.0915)));
    CHECK(run({"+100% Origin of Spirit Magus Effect"}).dotEhp == Approx(200 / (1 - 0.183)));
    CHECK(run({"+1000% Origin of Spirit Magus Effect"}).dotEhp == Approx(400));
    CHECK(run({"+1000% Aura Effect"}).dotEhp == Approx(200 / (1 - 0.0915)));
    CHECK(run({"+1000% Origin of Spirit Magus Effect"}).maxHit == Approx(200));
}

TEST_CASE("Block Ratio from gear applies below the stated Life threshold") {
    auto with = [](std::initializer_list<const char*> lines, nlohmann::json vars) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Off Hand"}, {"name", "Test Shield"}, {"lines", lines}});
        build["config"]["vars"] = std::move(vars);
        return calculateDefences(loadBuild(attackData(), build)).blockRatio;
    };
    const char* line = "+10% Block Ratio when Life is lower than 75%";
    CHECK(with({line}, {}) == Approx(30.0));
    CHECK(with({line}, {{"life lost", 24.99}}) == Approx(30.0));
    CHECK(with({line}, {{"life lost", 25.0}}) == Approx(30.0));
    CHECK(with({line}, {{"life lost", 25.01}}) == Approx(40.0));
    CHECK(with({"+15% Block Ratio when Life is lower than 75%"}, {{"life lost", 26.0}}) == Approx(45.0));
    CHECK(with({line, "+25% Block Ratio"}, {{"life lost", 26.0}}) == Approx(60.0));
    CHECK(with({line, "Seals 26% Max Life"}, {}) == Approx(40.0));
    CHECK(with({line, "Seals 26% Max Life"}, {{"life lost", 25.0}}) == Approx(30.0));
}

TEST_CASE("Regain and its interval respect the one-ring condition") {
    auto with = [](const char* slot, bool second, const char* regain, const char* interval) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", slot}, {"name", "Test Item"}, {"lines", {regain, interval}}});
        if (second)
            build["items"].push_back({{"slot", "Ring 2"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}});
        return calculateDefences(loadBuild(attackData(), build));
    };
    const char* regain = "If only 1 Ring is equipped, +16% Life Regain";
    const char* interval = "If only 1 Ring is equipped, -20% additional Regain Interval";
    for (const char* slot : {"Ring 1", "Ring 2"}) {
        const Defences one = with(slot, false, regain, interval);
        CHECK(one.lifeRegain == Approx(16.0));
        CHECK(one.shieldRegain == 0.0);
        CHECK(one.lifeRegainInterval == Approx(0.4));
        CHECK(one.shieldRegainInterval == Approx(0.4));
    }
    for (const Defences& other : {with("Ring 1", true, regain, interval), with("Gloves", false, regain, interval)}) {
        CHECK(other.lifeRegain == 0.0);
        CHECK(other.lifeRegainInterval == Approx(0.5));
        CHECK(other.shieldRegainInterval == Approx(0.5));
    }
    const Defences corroded = with("Ring 1", false, "If only 1 Ring is equipped, +20% Life Regain",
                                   "If only 1 Ring is equipped, -30% additional Regain Interval");
    CHECK(corroded.lifeRegain == Approx(20.0));
    CHECK(corroded.lifeRegainInterval == Approx(0.35));
    CHECK(corroded.shieldRegainInterval == Approx(0.35));
}

TEST_CASE("Conditional resistances use the stated minimum Armor") {
    auto with = [](const char* armor, const char* resistance) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", {armor}}});
        build["items"].push_back({{"slot", "Amulet"}, {"name", "Test Amulet"}, {"lines", {"+10% Fire Resistance", resistance}}});
        return calculateDefences(loadBuild(attackData(), build));
    };
    const char* line = "+15% Elemental and Erosion Resistance when Armor is no lower than 100000";
    const Defences below = with("+99999 Gear Armor", line);
    CHECK(below.fire.total == Approx(10.0));
    CHECK(below.erosion.total == 0.0);
    const Defences exact = with("+100000 Gear Armor", line);
    CHECK(exact.fire.total == Approx(25.0));
    CHECK(exact.cold.total == Approx(15.0));
    CHECK(exact.lightning.total == Approx(15.0));
    CHECK(exact.erosion.total == Approx(15.0));

    const char* corroded = "+20% Elemental and Erosion Resistance when Armor is no lower than 80000";
    CHECK(with("+79999 Gear Armor", corroded).erosion.total == 0.0);
    CHECK(with("+80000 Gear Armor", corroded).erosion.total == Approx(20.0));
}

TEST_CASE("Defense from all Armor scales the four armor pieces") {
    auto with = [](const char* bonus) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Helmet"}, {"name", "Test Helmet"}, {"lines", {"+100 gear Energy Shield"}}});
        build["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", {"+300 gear Armor"}}});
        build["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", {"+100 gear Armor"}}});
        build["items"].push_back({{"slot", "Boots"}, {"name", "Test Boots"}, {"lines", {"+200 gear Evasion"}}});
        build["items"].push_back({{"slot", "Off Hand"}, {"name", "Test Shield"}, {"lines", {"+50 gear Energy Shield"}}});
        build["items"].push_back({{"slot", "Amulet"}, {"name", "Test Amulet"}, {"lines", {"+500 Armor", "+100 Max Energy Shield", bonus}}});
        return calculateDefences(loadBuild(attackData(), build));
    };
    const Defences plain = with("+0% Defense from all Armor");
    REQUIRE(plain.armor == Approx(900.0 * 1.15));   // a Shield held: +15% Defense
    REQUIRE(plain.maxEnergyShield == Approx(250.0 * 1.15));
    const Defences boosted = with("+25% Defense from all Armor");
    CHECK(boosted.armor == Approx(1000.0 * 1.15));
    CHECK(boosted.evasion == Approx(plain.evasion + 50.0 * 1.15));
    CHECK(boosted.maxEnergyShield == Approx(275.0 * 1.15));
    CHECK(with("+35% Defense from all Armor").armor == Approx(1040.0 * 1.15));
}

TEST_CASE("Fixed Fire Resistance replaces the summed resistance") {
    auto with = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Chest"}, {"name", "Test Chest"}, {"lines", lines}});
        return calculateDefences(loadBuild(attackData(), build));
    };
    const Defences off = with({"+80% Fire Resistance", "+35% Cold Resistance", "+5% Max Fire Resistance"});
    REQUIRE(off.fire.total == Approx(80.0));
    const Defences normal = with({"+80% Fire Resistance", "+35% Cold Resistance", "+5% Max Fire Resistance",
                                  "Fire Resistance is fixed at 20%"});
    CHECK(normal.fire.total == Approx(20.0));
    CHECK(normal.fire.effective == Approx(20.0));
    CHECK(normal.fire.max == Approx(off.fire.max));
    CHECK(normal.cold.total == Approx(off.cold.total));
    CHECK(normal.fireEhp.maxHit == Approx(with({"+20% Fire Resistance"}).fireEhp.maxHit));

    const Defences corroded = with({"-10% Fire Resistance", "Fire Resistance is fixed at 30%"});
    CHECK(corroded.fire.total == Approx(30.0));
    CHECK(corroded.fire.effective == Approx(30.0));
}

namespace {
double manaRow(const SkillDpsResult& r, const char* name) {
    const SheetStat* row = sheetRow(r, name);
    return row ? std::stod(row->value) : 0.0;
}
} // namespace

TEST_CASE("Mana regen adds flat shield and belt sources") {
    const auto plain = withLines({});
    const auto geared = withLines({"Regenerates 205 Mana per second", "Regenerates 6 Mana per second"});
    REQUIRE(geared.dps > 0.0);
    CHECK(geared.dps == Approx(plain.dps));
    // The rows show only when a line in use changes them.
    CHECK_FALSE(sheetRow(plain, "Flat Mana Regeneration per Second"));
    CHECK_FALSE(sheetRow(plain, "Mana Regeneration % per Second"));
    CHECK_FALSE(sheetRow(geared, "Mana Regeneration % per Second"));
    CHECK(manaRow(geared, "Flat Mana Regeneration per Second") == Approx(218.0));
}

TEST_CASE("Mana restoration caps each on-hit and on-use source at its interval") {
    const auto run = [](const char* skill, double hits, double uses) {
        return skillWith(skill, {"Restores 6 Mana on hit. Interval: 0.1s",
                                 "Restores 12 Mana when using skills. Interval: 0.2 s",
                                 "Restores 2% Mana when casting a Spell Skill. Interval: 0.2 s"},
                         {{"eligible mana restoration hits per second", hits},
                          {"eligible mana restoration uses per second", uses}});
    };
    CHECK(manaRow(run("Test Bolt", 18, 8), "Potential Mana Restoration per Second") == Approx(120.0));
    CHECK(manaRow(run("Test Bolt", 2, 1), "Potential Mana Restoration per Second") == Approx(24.0));
    CHECK(manaRow(run("Test Bolt", 2, 1), "Potential Mana Restoration % per Second") == Approx(2.0));
    CHECK(manaRow(run("Test Bolt", 0, 0), "Potential Mana Restoration per Second") == 0.0);
    CHECK(manaRow(run("Test Strike", 12, 6), "Potential Mana Restoration % per Second") == 0.0);
}

TEST_CASE("Focus Blessing enables its Mana percentage regeneration") {
    const auto run = [](double stacks) {
        return skillWith("Test Bolt",
                         {"Regenerates 0.4% Mana per second while Focus Blessing is active(Max Active Divinity: 1)"},
                         {{"focus blessing", stacks}});
    };
    CHECK_FALSE(sheetRow(run(0), "Mana Regeneration % per Second"));
    CHECK(manaRow(run(1), "Mana Regeneration % per Second") == Approx(2.15));
    CHECK(manaRow(run(3), "Mana Regeneration % per Second") == Approx(2.15));
    CHECK_FALSE(sheetRow(run(3), "Flat Mana Regeneration per Second"));
}

TEST_CASE("Mana regeneration speed adds its bonuses and scales both regen rates") {
    const auto r = skillWith("Test Bolt", {"Regenerates 205 Mana per second", "+50% Mana Regeneration Speed",
                                          "+20% Mana Regeneration Speed",
                                          "Restores 6 Mana on hit. Interval: 0.1s"},
                             {{"eligible mana restoration hits per second", 1}});
    CHECK(manaRow(r, "Flat Mana Regeneration per Second") == Approx(360.4));
    CHECK(manaRow(r, "Mana Regeneration % per Second") == Approx(2.975));
    CHECK(manaRow(r, "Potential Mana Restoration per Second") == Approx(6.0));
}

TEST_CASE("Compensatory Life scales Mana regen with the last four seconds of spend up to its cap") {
    const auto run = [](double spend) {
        return skillWith("Test Bolt", {"Regenerates 205 Mana per second", "+50% Mana Regeneration Speed",
                                      "+4% Mana Regeneration Speed for every 100 Mana consumed recently, up to 360%"},
                         {{"mana consumed recently", spend}});
    };
    CHECK(run(500).manaConsumedPerSecond == Approx(125.0));
    CHECK(manaRow(run(0), "Flat Mana Regeneration per Second") == Approx(318.0));
    CHECK(manaRow(run(500), "Flat Mana Regeneration per Second") == Approx(360.4));
    CHECK(manaRow(run(10000), "Flat Mana Regeneration per Second") == Approx(1081.2));
    const auto cast = skillWith("Test Bolt", {"The skill cost is fixed at 25",
                                             "+4% Mana Regeneration Speed for every 100 Mana consumed recently, up to 360%"},
                                {{"useRate per second", 2}});
    CHECK(cast.manaConsumedPerSecond == Approx(50.0));
    CHECK(manaRow(cast, "Flat Mana Regeneration per Second") == Approx(7.56));
}

// Test Strike's defences after the whole calculation, with a ring of these lines.
static Defences defencesWith(const std::vector<std::string>& lines, const nlohmann::json& vars) {
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Test Strike";
    build["skills"]["active"][0]["name"] = "Test Strike";
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
    for (const auto& [name, value] : vars.items()) build["config"]["vars"][name] = value;
    return calculateMainSkillDps(loadBuild(attackData(), build)).defences;
}

TEST_CASE("Avoidance lines: spells, blocked damage, the evade limit, and Deflection after an evade") {
    const auto run = [](std::vector<std::string> lines) { return defencesWith(lines); };
    const Defences spells = run({"+10% chance to avoid damage", "+30% chance to avoid Spell Damage"});
    CHECK(spells.avoidChance == Approx(0.1));
    CHECK(spells.spellAvoidChance == Approx(0.4));
    CHECK(spells.coldEhp.spellEhp == Approx(spells.coldEhp.averageHit / ((1 - spells.spellEvadeChance) * 0.6)));
    CHECK(run({"+50% chance to avoid damage", "+50% chance to avoid Spell Damage"}).spellAvoidChance == Approx(0.6));   // the same cap
    // Blocked damage: 40% blocked, 30% of it off by the ratio, then a tenth avoided whole.
    const Defences block = run({"+40% Attack Block Chance", "Has a (5–10)% chance to avoid Blocked damage"});
    CHECK(block.blockedAvoidChance == Approx(0.1));
    CHECK(block.fireEhp.attackEhp == Approx(block.fireEhp.averageHit / ((1 - block.evadeChance) * (1 - 0.4 * (1 - 0.7 * 0.9)))));
    CHECK(run({"+40% Attack and Spell Block Chance", "Cannot Block attacks"}).attackBlock == 0.0);
    CHECK(run({"+40% Attack and Spell Block Chance", "Cannot Block attacks"}).spellBlock == Approx(40));
    // Evade.
    CHECK(run({"+100000000 Evasion", "+ (2–3)% Evade Upper limit"}).evadeChance == Approx(0.78));
    CHECK(run({"+100000000 Evasion", "Unable to evade"}).evadeChance == 0.0);
    CHECK(run({"+2,000 Evasion"}).evasion == Approx(run({"+2000 Evasion"}).evasion));
    // Deflection: 6% a stack, 4 stacks (5 with Master Escapist's), on the hits after an evade.
    const Defences plain = run({"+100000000 Evasion"}), deflect = run({"+100000000 Evasion", "Gains max stacks of Deflection on Evade"});
    CHECK(deflect.deflectionLess == Approx(0.24));
    CHECK(deflect.fireEhp.maxHit == Approx(plain.fireEhp.maxHit));
    CHECK(deflect.fireEhp.attackEhp == Approx(plain.fireEhp.attackEhp / (1 - 0.24 * 0.75)));
    CHECK(run({"+1 Max Deflection stacks", "Gains max stacks of Deflection on Evade"}).deflectionLess == Approx(0.30));
}

TEST_CASE("Ailment avoidance and immunities are listed") {
    const auto run = [](std::vector<std::string> lines) { return defencesWith(lines); };
    const Defences d = run({"+14% chance to avoid Elemental Ailments", "+30% Erosion Resistance",
                            "+1% chance to avoidElemental Ailments for every 1% effective Erosion Resistance", "Immune to Trauma, Wilt, and Ignite",
                            "Immune to Freeze while having Energy Shield"});
    CHECK(d.ailmentAvoidance == Approx(44));
    CHECK(d.immunities == std::vector<std::string>{"Ignite", "Trauma", "Wilt"});   // no Energy Shield, no Freeze immunity
    CHECK(run({"Immune to Freeze while having Energy Shield", "+100 Max Energy Shield"}).immunities == std::vector<std::string>{"Freeze"});
    CHECK(run({"+90% chance to avoid Elemental Ailments", "+90% chance to avoid Elemental Ailments"}).ailmentAvoidance == Approx(100));
    CHECK(run({}).immunities.empty());
}

TEST_CASE("Resistances that follow Fire Resistance or the Tenacity stacks") {
    const auto run = [](std::vector<std::string> lines, double tenacity = 0.0) {
        return defencesWith(lines, {{"tenacity blessing", tenacity}});
    };
    const Defences all = run({"+80% Fire Resistance", "+5% Cold Resistance", "Gains Cold and Lightning Resistance equal to 50% of Fire Resistance"});
    CHECK(all.cold.total == Approx(45));   // half of Fire's 80%, past its 60% max too
    CHECK(all.lightning.total == Approx(40));
    CHECK(all.erosion.total == Approx(0));
    const Defences max = run({"+4% Max Fire Resistance", "+2% Max Cold Resistance",
                              "100% of the increase/decrease on Max Fire Resistance is also applied to Max Cold and Max Lightning Resistance"});
    CHECK(max.fire.max == Approx(64));
    CHECK(max.cold.max == Approx(66));
    CHECK(max.lightning.max == Approx(64));
    CHECK(max.erosion.max == Approx(60));
    const std::string stacks = "1.5% Elemental Resistance and Erosion Resistance for each stack of Tenacity Blessing. Stacks up to 18 time(s)";
    CHECK(run({stacks}).fire.total == Approx(0));
    CHECK(run({stacks}, 4).fire.total == Approx(6));
    CHECK(run({stacks}, 4).erosion.total == Approx(6));
    CHECK(run({stacks, "+20 Max Tenacity Blessing Stacks"}, 20).cold.total == Approx(27));
}

TEST_CASE("The stacks a build holds reach the defences that follow them, with no Config set") {
    const auto run = [](std::vector<std::string> lines) { return defencesWith(lines); };
    const std::string held = "Own 4 additional stacks of Tenacity Blessing";
    CHECK(run({held, "+1000 Armor", "+6% Armor per stack of Tenacity Blessing owned"}).armor == Approx(1240));
    CHECK(run({held, "+10% Life Regain", "-30% additional Life Regain Interval while having at least 3 stack(s) of Tenacity Blessing"}).lifeRegainInterval ==
          Approx(0.35));
    CHECK(run({"+10% Life Regain", "-30% additional Life Regain Interval while having at least 3 stack(s) of Tenacity Blessing"}).lifeRegainInterval ==
          Approx(0.5));
    const Defences regen = run({held, "(0.2–0.3)% Life Regeneration per second per stack of Tenacity Blessing owned"});
    CHECK(regen.lifeRegenPerSecond == Approx(regen.maxLife * 0.012));
    // 4 Max Focus Blessing: 4% of Physical and 8% of Erosion taken as Elemental, which 60% resistances meet.
    const std::string convert = "Converts 1% of Physical Damage taken and 2% of Erosion Damage taken to random Elemental Damage for each stack of Max Focus Blessing. Stacks up to 18 time(s)";
    const Defences taken = run({"+60% Elemental Resistance", convert});
    CHECK(taken.physicalEhp.taken == Approx(0.96 + 0.04 * 0.4));
    CHECK(taken.erosionEhp.taken == Approx(0.92 + 0.08 * 0.4));
}

TEST_CASE("Damage taken by the sum of All Stats and by the Kismets installed") {
    const auto run = [](std::vector<std::string> lines, std::map<std::string, double> vars = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        for (const auto& [name, value] : vars) build["config"]["vars"][name] = value;
        return calculateDefences(loadBuild(attackData(), build));
    };
    const std::string few = "When the sum of All Stats is (280–300) or less, -20% additional Elemental Damage taken";
    const std::map<std::string, double> at = {{"strength", 100}, {"dexterity", 100}, {"intelligence", 100}}, above = {{"strength", 101}, {"dexterity", 100}, {"intelligence", 100}};
    CHECK(run({few}, at).fireEhp.taken == Approx(0.8 * run({}, at).fireEhp.taken));
    CHECK(run({few}, at).physicalEhp.taken == Approx(run({}, at).physicalEhp.taken));
    CHECK(run({few}, above).fireEhp.taken == Approx(run({}, above).fireEhp.taken));
    CHECK(run({"Reduces your damage taken by 1% (multiplies) for every unique Kismet installed"}, {{"unique kismets installed", 5}}).coldEhp.taken ==
          Approx(std::pow(0.99, 5) * run({}).coldEhp.taken));
}

TEST_CASE("Light Hunter Belt: Energy Shield is active while you have any (owner, 2026-12-30)") {
    const char* belt = "-25% additional damage taken while Energy Shield is active";
    const auto run = [](std::vector<std::string> lines, const char* list = nullptr) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        if (list) build["config"][list] = {"energy shield is active"};
        return calculateDefences(loadBuild(attackData(), build)).fireEhp.taken;
    };
    const char* shield = "+1000 Max Energy Shield";
    CHECK(run({belt}) == Approx(run({})));                                      // none: nothing
    CHECK(run({shield, belt}) == Approx(0.75 * run({shield})));
    CHECK(run({shield, belt}, "flags_off") == Approx(run({shield})));           // the Config still wins
    CHECK(run({belt}, "flags") == Approx(0.75 * run({})));
}

TEST_CASE("Pools from Max Mana, additional lines for all three, and pools a line fixes") {
    const auto run = [](std::vector<std::string> lines) { return defencesWith(lines); };
    const Defences base = run({});
    CHECK(run({"Adds 100% of Max Mana as Energy Shield, up to (1800–2000)"}).maxEnergyShield == Approx(base.maxMana));
    CHECK(run({"+5000 Max Mana", "Adds 100% of Max Mana as Energy Shield, up to 2000", "Adds 2% of Max Mana as Energy Shield"}).maxEnergyShield ==
          Approx(2000 + 0.02 * (base.maxMana + 5000)));
    const Defences more = run({"+100 Max Energy Shield", "+(5–8)% additional Max Life, Max Mana, and Max Energy Shield"});
    CHECK(more.maxLife == Approx(base.maxLife * 1.08));
    CHECK(more.maxMana == Approx(base.maxMana * 1.08));
    CHECK(more.maxEnergyShield == Approx(108));
    CHECK(run({"+100% Max Life", "Your Max Life is set to 100(Max Active Divinity: 1)"}).maxLife == Approx(100));
    const Defences none = run({"+100 Max Energy Shield", "+5000 Evasion", "Your Evasion and Max Energy Shield are fixed at 0"});
    CHECK(none.maxEnergyShield == 0.0);
    CHECK(none.evasion == 0.0);
    // "+25% Defense from Shield": the Off Hand shield's own, as "gained from Shield".
    nlohmann::json build = attackBuild(false, false);
    build["items"].push_back({{"slot", "Off Hand"}, {"name", "Test Shield"}, {"lines", {"+1000 gear Armor", "+25% Defense from Shield"}}});
    CHECK(calculateDefences(loadBuild(attackData(), build)).armor == Approx(1250 * 1.15));   // with +15% for the Shield held
}

TEST_CASE("Bulwark: a pool of a share of Armor in front of the others, whole again every 10 s") {
    const std::string bulwark = "Gains Bulwark equal to 1.5% of Armor and reduces 100% Non-True Damage taken every 10s. Bulwark is refreshed when gained again";
    Defences plain = defencesWith({"+100000 Armor"}), d = defencesWith({"+100000 Armor", "[Unwavering Fortress] " + bulwark});
    CHECK(d.bulwark == Approx(1500));
    CHECK(d.ehpPool == Approx(plain.ehpPool + 1500));
    CHECK(d.fireEhp.dotEhp == Approx(plain.fireEhp.dotEhp * d.ehpPool / plain.ehpPool));   // damage over time too
    CHECK(hitSurvival(d).full == Approx(d.ehpPool));
    // Hits of 1,400 every 12 s never get through it.
    d.lifeRegenPerSecond = plain.lifeRegenPerSecond = 0.0;
    d.lifeRegain = plain.lifeRegain = 0.0;
    CHECK_FALSE(timeOfDeath(d, 1400, 12.0, 600.0));
    CHECK(timeOfDeath(plain, 1400, 12.0, 600.0));
    CHECK(timeOfDeath(d, 1400, 4.0, 600.0));   // three hits a Bulwark
}

TEST_CASE("Defence lines by the enemies near you: Boss, common, none, in Proximity, and Sentries") {
    const auto with = [](std::vector<std::string> lines, nlohmann::json flags = nlohmann::json::array(), nlohmann::json vars = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        build["config"]["flags"] = flags;
        for (const auto& [name, value] : vars.items()) build["config"]["vars"][name] = value;
        return calculateMainSkillDps(loadBuild(attackData(), build)).defences;
    };
    const std::string boss = "0.8% Block Ratio when there is a Boss Nearby";
    CHECK(with({boss}).blockRatio == Approx(30));
    CHECK(with({boss}, {"a boss is nearby"}).blockRatio == Approx(30.8));
    const std::string none = "+10% chance to avoid damage when there are no enemies nearby", common = "+15% chance to avoid damage, when there are common enemies Nearby";
    CHECK(with({none, common}).avoidChance == 0.0);
    CHECK(with({none}, {"not nearby the enemy"}).avoidChance == Approx(0.10));
    CHECK(with({common}, {"common enemies nearby"}).avoidChance == Approx(0.15));
    const std::string matched = "-15% additional damage taken from enemies in proximity, and this damage reduces as the distance from the enemy grows(Max Active Divinity: 1)";
    CHECK(with({matched}).fireEhp.taken == Approx(0.85 * with({}).fireEhp.taken));
    CHECK(with({matched}, {"not in proximity of the enemy"}).fireEhp.taken == Approx(with({}).fireEhp.taken));
    CHECK(with({matched}, nlohmann::json::array(), {{"metres from the dummy", 2.5}}).fireEhp.taken == Approx(0.925 * with({}).fireEhp.taken));
    // The Mirror: 20% less taken, and 8 stacks of the enemies' Agility Blessing at 2% more damage each.
    CHECK(with({"(-20–-10)% additional damage taken. Nearby enemies have 8 additional stack(s) of Agility Blessing"}).fireEhp.taken ==
          Approx(0.9 * 1.16 * with({}).fireEhp.taken));
    const std::string sentry = "+2% Armor Effective Rate for non-Physical DMG for every nearby Sentry within 10m";
    const Defences armor = with({"+20000 Armor"}, nlohmann::json::array(), {{"sentries", 3}});
    CHECK(with({"+20000 Armor", sentry}, nlohmann::json::array(), {{"sentries", 3}}).armorReductionNonPhysical == Approx(armor.armorReductionNonPhysical * 66 / 60));
    // Mouth of the Spring: only a build that bursts charges.
    const std::string spring = "-5% additional damage taken when Spell Burst Charge is activated";
    CHECK(with({spring}).fireEhp.taken == Approx(with({}).fireEhp.taken));
    CHECK(with({spring, "+1 Max Spell Burst"}).fireEhp.taken == Approx(0.95 * with({}).fireEhp.taken));
    // Born in the Breeze: every hit without Deflection; the ones after an evade have Deflection instead.
    const std::string evasion = "+100000000 Evasion", breeze = "-24% additional damage taken when without Deflection", deflect = "Gains max stacks of Deflection on Evade";
    const Defences plain = with({evasion}), both = with({evasion, breeze, deflect});
    CHECK(both.fireEhp.maxHit == Approx(plain.fireEhp.maxHit / 0.76));
    CHECK(both.fireEhp.attackEhp == Approx(plain.fireEhp.attackEhp / (0.25 * 0.76 + 0.75 * 0.76)));   // 24% either way
}

TEST_CASE("What a cast gives for some seconds counts for its share of the time") {
    const auto with = [](const std::string& skill, const std::vector<std::string>& supports, const std::vector<std::string>& lines = {}) {
        nlohmann::json other = {{"name", skill}, {"supports", nlohmann::json::array()}};
        for (const std::string& s : supports) other["supports"].push_back({{"name", s}, {"level", 20}});
        nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}, other}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    };
    // All In on Frost Shield: +29.5% additional Evasion falling to 0 over 4 s, every 6 s.
    const Defences shield = with("Frost Shield", {}, {"+10000 Evasion"}), allIn = with("Frost Shield", {"All In"}, {"+10000 Evasion"});
    CHECK(allIn.evasion / shield.evasion == Approx(1.0 + 0.295 * 4.0 / 12.0).epsilon(0.01));
    // Inspiring Warcry: 5 s of -4% at each cast of the Warcry.
    const double shout = with("Fearless Warcry", {}).fireEhp.taken, inspired = with("Fearless Warcry", {"Inspiring Warcry"}).fireEhp.taken;
    CHECK(inspired < shout);
    CHECK(inspired >= Approx(shout * 0.95));
    // Safeguard Ring: its Sentry stands 6.1 s of every 6 s.
    CHECK(with("Safeguard Ring", {}).fireEhp.taken == Approx(0.92 * with("Forced Start", {}).fireEhp.taken));
    // Forced Start starts the charge at each cast; Defense Layers keeps it for 1 s.
    const std::string pool = "+1000 Max Energy Shield";
    CHECK(with("Frost Shield", {}, {pool}).shieldCharge.startEvery == 0.0);
    CHECK(with("Forced Start", {}, {pool}).shieldCharge.startEvery == Approx(6.0));
    CHECK(with("Forced Start", {}, {pool}).shieldCharge.firmSeconds == 0.0);
    CHECK(with("Forced Start", {"Defense Layers"}, {pool}).shieldCharge.firmSeconds == Approx(1.0));
    // Resilient: 30% Max Life on a Severe Injury while the skill lasts, for its share of the time (5 s x 0.8 of 6 s).
    const Defences resilient = with("Frost Shield", {"Resilient"});
    REQUIRE(resilient.restores.size() == 1);
    CHECK(resilient.restores[0].need == "Severe");
    CHECK(resilient.restores[0].amount == Approx(30.0 * 4.0 / 6.0));
    // Full Load: 6 s of doubled Regain, at the second cast of a 6 s skill (its interval is 8 s): half of the time.
    const std::string load = "Doubles Life Regain and Shield Regain for 6 s when casting an Empower Skill or Defensive Skill. Interval: 8 s(Max Active Divinity: 1)";
    CHECK(with("Frost Shield", {}, {"+10% Life Regain", load}).lifeRegain == Approx(15));
    CHECK(with("Frost Shield", {}, {"+20% Life Regain", load}).lifeRegain == Approx(30));   // 40% while doubled, past the cap
    CHECK(with("Bull's Rage", {}, {"+10% Life Regain", load}).lifeRegain == Approx(16));      // every 10 s
    CHECK(with("Fearless Warcry", {}, {"+10% Life Regain", load}).lifeRegain == Approx(10));   // a Warcry is neither
    // An Empower Skill's cast: 5% Life a second falling to 0 over 3 s.
    const std::string lung = "When casting an Empower Skill, regenerates (3–5)% Life and Mana per second. The effect gradually falls off to 0 within 3 s.";
    CHECK(with("Frost Shield", {}, {lung}).lifeRegenPerSecond == Approx(with("Frost Shield", {}).lifeRegenPerSecond));
    const Defences empowered = with("Bull's Rage", {}, {lung});   // every 10 s
    CHECK(empowered.lifeRegenPerSecond == Approx(with("Bull's Rage", {}).lifeRegenPerSecond + 0.05 * 3.0 / 20.0 * empowered.maxLife));
    CHECK(with("Bull's Rage", {"Resurgence"}).lifeRegain > 0.0);
}

// Owner, 2026-12-30: "do defensive buffs from gear not work currently?" "Yes, add them".
TEST_CASE("Gear-triggered Defensive Skills count in Defence, with Defensive Skill Level and Effect") {
    const auto load = [](const std::vector<std::string>& lines, const std::vector<std::string>& skills = {}, bool moves = true) {
        nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}};
        for (const std::string& s : skills) build["skills"]["active"].push_back({{"name", s}, {"level", 20}});
        if (!moves) build["config"]["flags_off"] = {"moved recently"};
        return loadBuild(gameData(), build);
    };
    const auto with = [&](const std::vector<std::string>& lines, const std::vector<std::string>& skills = {}, bool moves = true) {
        return calculateMainSkillDps(load(lines, skills, moves)).defences;
    };
    const Defences none = with({});
    // Lv. 20 Frost Shield: 29% less Physical damage taken for 5 s of its 6 s cooldown, which the 4 s interval does not beat.
    const std::string both = "+80% chance to trigger Lv. 20 Frost Shield and Delayed Pain on hit. Cooldown: 4s";
    CHECK(with({both}).physicalEhp.taken == Approx(none.physicalEhp.taken * (1.0 - 0.29 * 5.0 / 6.0)));
    CHECK(with({both}).injuryBuffer == Approx(with({}, {"Delayed Pain"}).injuryBuffer));
    CHECK(with({both}).injuryBuffer > none.injuryBuffer);
    CHECK(with({"Triggers Lv. 20 Frost Shield every 10 s"}).physicalEhp.taken == Approx(none.physicalEhp.taken * (1.0 - 0.29 * 0.5)));
    // The strongest copy alone; Skill Level lines do not raise a gear line's level.
    const std::string low = "Triggers Lv. 12 Frost Shield every 4 s";
    const double slotted = with({}, {"Frost Shield"}).physicalEhp.taken;
    CHECK(with({low}, {"Frost Shield"}).physicalEhp.taken == Approx(slotted));
    CHECK(with({low, "+10 Defensive Skill Level"}).physicalEhp.taken == Approx(with({low}).physicalEhp.taken));
    CHECK(with({"+10 Defensive Skill Level"}, {"Frost Shield"}).physicalEhp.taken < slotted - 0.01);
    CHECK(with({"+20% Defensive Skill Effect"}, {"Frost Shield"}).physicalEhp.taken == Approx(none.physicalEhp.taken * (1.0 - 0.29 * 1.2 * 5.0 / 6.0)));
    CHECK(with({both, "+20% Defensive Skill Effect"}).physicalEhp.taken == Approx(none.physicalEhp.taken * (1.0 - 0.29 * 1.2 * 5.0 / 6.0)));
    // While you move: on unless the Config says not.
    const std::string skin = "Triggers Lv. 20 Stoneskin when moving. Interval: 1 s", wind = "Triggers Lv. 20 Brisk Wind upon starting to move. Interval: 1 s";
    CHECK(with({skin}).stoneskin == Approx(1500));
    CHECK(with({skin}).stoneskinEvery == Approx(6));
    CHECK(with({skin}, {}, false).stoneskin == 0.0);
    CHECK(with({skin, "+20% Defensive Skill Effect"}).stoneskin == Approx(1800));
    CHECK(with({skin, "+20% Defensive Skill Effect"}).stoneskinAbsorption == Approx(0.7));
    CHECK(with({wind}).evasion == Approx(with({}, {"Brisk Wind"}).evasion));
    CHECK(with({wind}).evasion > none.evasion + 2000.0);
    CHECK(with({wind}, {}, false).evasion == Approx(none.evasion));
    // Storm's Command (owner's sheet, 2026-12-31): a level 16 Brisk Wind's +2,380 Evasion became +23.8.
    const std::string storm = "-99% additional Empower Skill and Defensive Skill Effect";
    const auto gained = [&](const std::vector<std::string>& lines) { return with(lines, {"Brisk Wind"}).evasion - none.evasion; };
    CHECK(gained({storm}) / gained({}) == Approx(23.8 / 2380.0));
    // Its Defensive Skill Effect is active, as a slotted one's.
    const std::string evade = "+10000 Evasion while a Defensive Skill Effect is active";
    CHECK(with({both, evade}).evasion > with({both}).evasion + 1000.0);
    for (const LineReport& l : load({both, low, skin, wind, evade, "Triggers Lv. 20 Reform every 4 s"}).lines) CHECK(l.ok);
}

TEST_CASE("Stoneskin absorbs 70% of each hit up to its amount, before a Barrier, renewed by each cast") {
    const auto with = [](bool skin, const std::vector<std::string>& lines = {}, int level = 20) {
        nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}};
        if (skin) build["skills"]["active"].push_back({{"name", "Stoneskin"}, {"level", level}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    };
    const Defences none = with(false), d = with(true);
    CHECK(none.stoneskin == 0.0);
    CHECK(d.stoneskin == Approx(1500));
    CHECK(d.stoneskinAbsorption == Approx(0.7));
    CHECK(d.stoneskinEvery == Approx(6));
    // The biggest hit: the whole amount, or 70% of the hit when that is less.
    CHECK(d.fireEhp.maxHit * d.fireEhp.taken == Approx(std::min(d.ehpPool / 0.3, d.ehpPool + 1500)));
    CHECK(d.fireEhp.dotEhp == Approx(none.fireEhp.dotEhp));   // hits only
    CHECK(hitSurvival(d).full == Approx(d.withBarrier(d.ehpPool)).epsilon(1e-6));
    CHECK(with(true, {}, 30).stoneskin == Approx(1900));
    // Behind it, a Barrier takes half of what is left.
    const Defences both = with(true, {"Gains Barrier every 1s"});
    CHECK(both.withBarrier(100.0) == Approx(100.0 / 0.5 / 0.3));
    // Hits of 1,000 every 6 s: 700 absorbed each time, so the last one dies later than without it.
    Defences renewed = d, once = d, plain = none;
    once.stoneskinEvery = 0.0;
    for (Defences* x : {&renewed, &once, &plain}) x->lifeRegenPerSecond = 0.0;
    const auto dies = [](const Defences& x) { return timeOfDeath(x, 1000.0, 6.0, 600.0).value_or(1e9); };
    CHECK(dies(renewed) > dies(once));
    CHECK(dies(once) > dies(plain));
}

TEST_CASE("Barrier: 20% of Life and Energy Shield, absorbing half of a hit, on a build with a source (tlidb; owner, 2026-12-25)") {
    auto defences = [](std::vector<std::string> own) {
        nlohmann::json build = attackBuild(false, false);
        for (const std::string& l : own) build["extra_lines"].push_back(l);
        return calculateDefences(loadBuild(attackData(), build));
    };
    const Defences none = defences({"+25% Barrier Shield"});
    CHECK(none.barrierShield == 0.0);
    CHECK(none.fireEhp.maxHit == Approx(none.ehpPool / none.fireEhp.taken));
    for (const char* source : {"100% chance to gain a Barrier for every 5 m you move", "Gains Barrier every 1s", "Gains Barrier while standing still. Interval: 0.3 s."}) {
        INFO(source);
        const Defences d = defences({source});
        const double shield = 0.2 * (d.maxLife + d.maxEnergyShield);
        CHECK(d.barrierShield == Approx(shield));
        CHECK(d.barrierAbsorption == Approx(0.5));
        CHECK(d.ehpPool == Approx(none.ehpPool));
        // Half of the biggest hit is more than the Shield holds: all of it goes.
        CHECK(d.fireEhp.maxHit == Approx((d.ehpPool + shield) / d.fireEhp.taken));
        CHECK(d.fireEhp.dotEhp == Approx(none.fireEhp.dotEhp));   // hits only
        const HitSurvival hit = hitSurvival(d);
        CHECK(hit.impact == Approx(d.ehpPool + shield));
        CHECK(hit.full == Approx(d.ehpPool + shield).epsilon(1e-6));
    }
    const char* moves = "100% chance to gain a Barrier for every 5 m you move";
    const Defences plain = defences({moves});
    CHECK(defences({moves, "+25% Barrier Shield", "-40% additional Barrier Shield"}).barrierShield == Approx(plain.barrierShield * 1.25 * 0.6));
    CHECK(defences({moves, "+8% Barrier Absorption Rate"}).barrierAbsorption == Approx(0.58));
    // A Shield bigger than its share of the hit: the hit is halved, no more.
    const Defences big = defences({moves, "+900% Barrier Shield"});
    CHECK(big.fireEhp.maxHit == Approx(big.ehpPool / 0.5 / big.fireEhp.taken));
    const Defences armor = defences({moves, "+10000 Armor", "Adds 0.5% of Armor to Barrier Shield"});
    CHECK(armor.barrierShield == Approx(0.2 * (armor.maxLife + armor.maxEnergyShield) + armor.armor * 0.005));
    CHECK(defences({"(16–20)% chance to gain a Barrier on defeat"}).barrierShield == 0.0);
    // The Config's switch for "while Barrier is active" lines gives it too.
    nlohmann::json ticked = attackBuild(false, false);
    ticked["config"]["flags"] = {"barrier is active"};
    CHECK(calculateDefences(loadBuild(attackData(), ticked)).barrierAbsorption == Approx(0.5));
}

TEST_CASE("Damage taken from Cursed enemies, the share a Minion takes, and lines that need a Barrier") {
    const std::string cursed = "-15% additional damage taken from Cursed enemies(Max Active Divinity: 1)";
    const auto with = [](const std::string& skill, const std::vector<std::string>& lines) {
        nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}, {{"name", skill}}}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    };
    const double plain = with("Frost Shield", {}).fireEhp.taken;
    CHECK(with("Frost Shield", {cursed}).fireEhp.taken == Approx(plain));   // no Curse
    CHECK(with("Biting Cold", {cursed}).fireEhp.taken == Approx(0.85 * with("Biting Cold", {}).fireEhp.taken));
    // Only with a Summon Skill; two lines add up; damage over time stays yours (tlidb Damage Transfer).
    const std::string eight = "8% of damage taken is transferred to a random Minion", sixteen = "16% of damage taken is transferred to a random Minion";
    CHECK(with("Frost Shield", {eight}).toMinion == 0.0);
    const Defences magus = with("Summon Thunder Magus", {}), shared = with("Summon Thunder Magus", {eight, sixteen});
    CHECK(shared.toMinion == Approx(0.24));
    CHECK(shared.fireEhp.taken == Approx(0.76 * magus.fireEhp.taken));
    CHECK(shared.fireEhp.dotEhp == Approx(magus.fireEhp.dotEhp));
    // A line at most 60%, all of them at most 90%.
    const std::string most = "80% of damage taken is transferred to a random Minion";
    CHECK(with("Summon Thunder Magus", {most}).toMinion == Approx(0.6));
    CHECK(with("Summon Thunder Magus", {most, "50% of damage taken is transferred to a random Minion"}).toMinion == Approx(0.9));
    // Nature's Party: to the Rock Magus only.
    const std::string rock = "Rock Magus: Transfers 20% of damage taken to this Minion, and adds Physical Damage equal to 0.05% of Armor per Nourishment stack, up to 70 Physical Damage per stack";
    CHECK(with("Summon Thunder Magus", {rock}).toMinion == 0.0);
    CHECK(with("Summon Rock Magus", {rock}).toMinion == Approx(0.2));
    const std::string bond = "(23–25)% of damage taken is transferred to a random Minion while having Bond";
    CHECK(with("Summon Thunder Magus", {bond}).toMinion == 0.0);
    CHECK(with("Summon Thunder Magus", {bond, "Can obtain Bond"}).toMinion == Approx(0.25));
    // A support's: its skill's Minions take it (Modularization: Shared Burden, as Mia_Sage_2 has it on a Module).
    std::ifstream mia(std::string(TOB_DATA_DIR) + "/builds/Mia_Sage_2.json");
    CHECK(calculateDefences(loadBuild(gameData(), nlohmann::json::parse(mia))).toMinion == Approx(0.043));
    // Barrier: up on a build with a source of it.
    const std::string moves = "100% chance to gain a Barrier for every 5 m you move", bare = "-50% additional Armor when you don't have a Barrier";
    CHECK(defencesWith({"+10000 Armor", bare}).armor == Approx(0.5 * defencesWith({"+10000 Armor"}).armor));
    CHECK(defencesWith({"+10000 Armor", bare, moves}).armor == Approx(defencesWith({"+10000 Armor"}).armor));
    CHECK(defencesWith({"+(11–13)% Energy Shield Regain while Barrier is active"}).shieldRegain == 0.0);
    CHECK(defencesWith({"+(11–13)% Energy Shield Regain while Barrier is active", moves}).shieldRegain == Approx(13));
}

TEST_CASE("Resurrection Warcry: less damage taken for each enemy it affects, for its share of the time") {
    const auto with = [](nlohmann::json vars) {
        nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}, {{"name", "Resurrection Warcry"}}}}}}, {"config", {{"vars", std::move(vars)}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences.fireEhp.taken;
    };
    const double none = with({{"resurrection warcry uptime", 0.0}});
    CHECK(with({{"resurrection warcry uptime", 1.0}}) == Approx(0.90 * none));   // the Elite dummy counts as 5
    CHECK(with({{"resurrection warcry uptime", 1.0}, {"enemies affected by warcry", 20.0}}) == Approx(0.84 * none));   // 8 at most
    CHECK(with({{"resurrection warcry uptime", 0.5}}) == Approx(0.95 * none));
}

TEST_CASE("Stasis Vault holds part of each hit and settles it later") {
    const std::string vault = "Stasis Vault gains an additional base effect: While Stasis Vault is active, 70% of Hit Damage taken is not settled "
                              "immediately, but is settled as 50% of that damage after 4 s";
    nlohmann::json build = attackBuild(false, false);
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {vault}}});
    CHECK(calculateDefences(loadBuild(attackData(), build)).held == 0.0);   // no Stasis Vault
    build["config"]["flags"] = {"stasis vault active"};
    const Defences d = calculateDefences(loadBuild(attackData(), build));
    CHECK(d.held == Approx(0.7));
    CHECK(d.fireEhp.maxHit == Approx(calculateDefences(loadBuild(attackData(), attackBuild(false, false))).fireEhp.maxHit));
    // 30% at once, 35% after 4 s.
    const HitSurvival s = hitSurvival(d);
    CHECK(s.impact == Approx(d.ehpPool / 0.3));
    CHECK(s.full == Approx(d.ehpPool / 0.65).epsilon(1e-3));
    CHECK(timeOfDeath(d, d.ehpPool / 0.6) == 4.0);
    CHECK(timeOfDeath(d, d.ehpPool / 0.29) == 0.0);
}

TEST_CASE("Fatal hits: what keeps you alive works once an interval, over many hits") {
    const std::string ajax = "Instantly restores 100% Max Life to you and -50% additional damage taken for 5s when you take Fatal Damage";
    const Defences plain = defencesWith({}), saved = defencesWith({ajax});
    REQUIRE(saved.fatalSaves.size() == 1);
    CHECK(saved.fatalSaves[0].interval == 60.0);
    CHECK(saved.fireEhp.maxHit == Approx(plain.fireEhp.maxHit));
    CHECK(hitSurvival(saved).full == Approx(hitSurvival(plain).full));   // not against one hit
    const double hit = 0.6 * plain.ehpPool;
    CHECK(timeOfDeath(plain, hit, 2.0, 60.0) == 2.0);
    // Saved at 2 s, half hits (0.3) at 4 and 6 s, then a whole one.
    CHECK(timeOfDeath(saved, hit, 2.0, 60.0) == 8.0);
    // Spacetime Inversion comes again after its cooldown; a chance is shown, not played.
    const std::string inversion = "Stasis Vault gains an additional base effect: While Stasis Vault is active, Clockwork Core triggers Spacetime Inversion "
                                  "when you take Fatal Damage. Cooldown: 16 s";
    nlohmann::json build = attackBuild(false, false);
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {inversion}}});
    build["config"]["flags"] = {"stasis vault active"};
    const Defences vault = calculateDefences(loadBuild(attackData(), build));
    CHECK_FALSE(timeOfDeath(vault, hit, 10.0, 600.0));       // dies every 20 s
    CHECK(timeOfDeath(vault, hit, 7.0, 600.0) == 21.0);      // saved at 7 s, not again at 21 s
    const Defences half = defencesWith({"[Determined] Upon taking fatal damage, you have a 50% chance to keep at least 1 Life"});
    REQUIRE(half.fatalSaves.size() == 1);
    CHECK(half.fatalSaves[0].chance == 50.0);
    CHECK(timeOfDeath(half, hit, 2.0, 60.0) == 2.0);
}

TEST_CASE("Resilient Moss: less damage taken with a Minion out, 60% at most after Elixir Skill Effect") {
    std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/Mia_Sage_2.json");
    nlohmann::json mia = nlohmann::json::parse(in);
    const auto taken = [&](const std::vector<std::string>& ingredients) {
        nlohmann::json b = mia;
        b["skills"]["active"][1]["ingredients"] = ingredients;
        return calculateMainSkillDps(loadBuild(gameData(), b)).defences.fireEhp.taken;
    };
    // Her Elixir Skill Effect is about x7, and her Elixirs are up all the time: past the limit.
    CHECK(taken({"Scattered Spore", "Resilient Moss", "Husk"}) == Approx(0.4 * taken({"Scattered Spore", "Husk"})).epsilon(1e-6));
}

TEST_CASE("Temporary Life is lost first: a follower's Warcry and what is restored at Full Life") {
    const Defences plain = defencesWith({});
    // Vessel of Sin: 2% for each of 5 enemies (the Elite dummy), up half of the time.
    const std::string warcry = "Every 10s, lets out a Warcry if there are enemies within 8m of you. For each enemy affected, grants you Temporary Life "
                               "equal to 2% of current Life for 5s. Stacks up to 8 time(s)";
    const Defences vessel = defencesWith({warcry});
    CHECK(vessel.temporaryLife == Approx(0.05 * plain.unsealedLife));
    CHECK(vessel.ehpPool == Approx(plain.ehpPool + vessel.temporaryLife));
    CHECK(hitSurvival(vessel).full == Approx(vessel.ehpPool));
    CHECK(vessel.maxLife == Approx(plain.maxLife + vessel.temporaryLife));   // counted in it (tlidb Life; owner, 2026-12-30)
    CHECK(defencesWith({warcry}, {{"enemies affected by warcry", 20.0}}).temporaryLife == Approx(0.08 * plain.unsealedLife));
    // Before Energy Shield and Mana, and whole again with the next Warcry.
    CHECK_FALSE(timeOfDeath(vessel, vessel.temporaryLife, 10.0, 6000.0));
    CHECK(timeOfDeath(plain, vessel.temporaryLife, 10.0, 6000.0));
    // Elixir of Immortality: 2 for every 3 restored in 4 s, half of Max Life at most.
    const std::string excess = "Every 3 recent excess Life Restoration is converted to 2 Temporary Life, up to 50% of Base Max Life";
    CHECK(defencesWith({excess}).temporaryLife == 0.0);
    CHECK(defencesWith({excess, "Regenerates 90 Life per second"}).temporaryLife == Approx(240.0));
    CHECK(defencesWith({excess, "Regenerates 9000 Life per second"}).temporaryLife == Approx(0.5 * plain.maxLife));
    // A share of Max Life is one of the Temporary Life too: held = 4 s x 3% x 2/3 x (Max Life + held).
    CHECK(defencesWith({excess, "Restores 3% Max Life per second"}).temporaryLife == Approx(0.08 * plain.maxLife / 0.92));
    CHECK(defencesWith({excess, "Restores 90% Max Life per second"}).temporaryLife == Approx(0.5 * plain.maxLife));
}

TEST_CASE("Indomitable and The Brave's Dirge over many hits; Anthem's additional Life") {
    const Defences plain = defencesWith({});
    const std::string indomitable = "Upon taking Fatal Damage, gains Temporary Life equal to 100% of Max Life and loses 100% Max Life over the next 4s. Interval: 20s";
    const Defences d = defencesWith({indomitable});
    REQUIRE(d.fatalSaves.size() == 1);
    CHECK(d.fatalSaves[0].temporary == 100.0);
    CHECK(d.fatalSaves[0].lostOver == 4.0);
    CHECK(d.ehpPool == Approx(plain.ehpPool));
    // Dies at 2 s without it. With it: 1 Life and all of Max Life more, half of that lost by 4 s, when the next hit comes.
    const double hit = 0.6 * plain.ehpPool;
    CHECK(timeOfDeath(plain, hit, 2.0, 60.0) == 2.0);
    CHECK(timeOfDeath(d, hit, 2.0, 60.0) == 4.0);
    CHECK_FALSE(timeOfDeath(defencesWith({indomitable, "Regenerates 100 Life per second"}), hit, 2.0, 4.0));   // both hits lived through
    // The Brave's Dirge: Life regenerated past 35% makes the next hits 20% smaller for 2 s.
    const std::string dirge = "-20% additional damage taken for 2s upon leaving Low Life", regen = "Regenerates 200 Life per second";
    const double big = 0.7 * plain.ehpPool;
    const Defences without = defencesWith({regen}), with = defencesWith({regen, dirge});
    CHECK(with.fireEhp.maxHit == Approx(without.fireEhp.maxHit));
    CHECK(timeOfDeath(without, big, 2.0, 60.0) == 2.0);
    CHECK(timeOfDeath(with, big, 2.0, 60.0).value_or(1e9) > 2.0);
    CHECK(defencesWith({"+14% additional Life"}).maxLife == Approx(1.14 * plain.maxLife));
}

TEST_CASE("Restoration Skills: a Tonic's heal, its charges and its supports") {
    using Skill = Defences::RestorationSkill;
    const auto with = [](nlohmann::json tonic, const std::vector<std::string>& lines = {}) {
        nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}, std::move(tonic)}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    };
    const auto life = [&](const std::vector<std::string>& supports, const std::vector<std::string>& lines = {}) {
        nlohmann::json tonic = {{"name", "Life Tonic"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        for (const std::string& s : supports) tonic["supports"].push_back({{"name", s}, {"level", 20}});
        const Defences d = with(tonic, lines);
        REQUIRE(d.restorationSkills.size() == 1);
        return std::pair{d.restorationSkills[0], d.maxLife};
    };
    const auto [plain, maxLife] = life({});
    CHECK(plain.life == Approx(0.6 * maxLife));
    CHECK(plain.seconds == Approx(2.0));
    CHECK(plain.every == 0.0);   // charged by enemies defeated only: once against a Boss
    CHECK(plain.charges == 1.0);
    CHECK(plain.below == 35.0);
    // Charging Progress: 15 a charge.
    CHECK(life({}, {"Elixir Skills gain 1.5 Charging Progress every second"}).first.every == Approx(10.0));
    CHECK(life({}, {"+2 Max Restoration Skill Charges"}).first.charges == 3.0);
    // Restoration and Elixir Skill Effect add up; both durations lengthen it.
    CHECK(life({}, {"Restoration Skills: +(30–40)% Restoration Effect", "+20% Elixir Skill Effect"}).first.life == Approx(0.96 * maxLife));
    CHECK(life({}, {"Restoration Skills: (-20–-15)% Restoration Duration"}).first.seconds == Approx(1.7));
    CHECK(life({}, {"-40% Restoration Duration for Restoration Skills"}).first.seconds == Approx(1.2));
    REQUIRE(plain.cooldown > 0.0);
    CHECK(life({}, {"+20% Cooldown Recovery Speed for Restoration Skills"}).first.cooldown == Approx(plain.cooldown / 1.2));
    const Skill emergency = life({"Emergency restoration"}).first, instant = life({"Instant restoration"}).first, fragile = life({"Fragile Resurrection"}).first;
    CHECK(emergency.atLowLife == Approx(1.55));
    CHECK(instant.seconds == 0.0);
    CHECK(instant.life == Approx(0.6 * 0.895 * maxLife));
    CHECK(fragile.life == Approx(0.6 * 1.29 * maxLife));
    CHECK(fragile.seconds == Approx(2.0 * 0.702));
    CHECK(fragile.moreTaken == Approx(10.0));
    CHECK(life({"Residues"}).first.sticky);
    CHECK(life({}, {"The Restoration Effect from Elixir Skills cannot be removed"}).first.sticky);
    CHECK(with({{"name", "Life Tonic"}}, {"Unable to use Restoration Skills"}).restorationSkills.empty());
    // Its Medium says when; Resurrection Warcry heals at each cast.
    CHECK(with({{"name", "Life Tonic"}, {"supports", {{{"name", "Activation Medium: Life"}, {"values", {16.0, 76.0}}}}}}).restorationSkills.at(0).below == 76.0);
    CHECK(with({{"name", "Life Tonic"}, {"supports", {{{"name", "Activation Medium: Rejuvenation"}}}}}).restorationSkills.at(0).below == 50.0);
    // On any other trigger it is cast on that trigger's condition, not at Low Life (owner, 2026-12-25).
    using On = RestorationTrigger::On;
    const auto on = [&](const char* medium, const std::vector<std::string>& lines = {}) {
        return with({{"name", "Life Tonic"}, {"level", 20}, {"supports", {{{"name", medium}, {"values", {16.0, 60.0}}}}}}, lines).restorationSkills;
    };
    CHECK(plain.on == On::Life);
    CHECK(plain.medium.empty());
    CHECK(on("Activation Medium: Rejuvenation").at(0).on == On::Life);
    for (const char* medium : {"Activation Medium: Perpetual Motion", "Activation Medium: Elite", "Activation Medium: Boss", "Activation Medium: Start"}) {
        INFO(medium);
        CHECK(on(medium).at(0).on == On::Ready);
        CHECK(on(medium).at(0).cooldown == 0.5);
    }
    CHECK(on("Activation Medium: Energy Shield").at(0).on == On::Shield);
    CHECK(on("Activation Medium: Energy Shield").at(0).below == 60.0);
    CHECK(on("Activation Medium: Severe Injury").at(0).on == On::Severe);
    CHECK(on("Preparation").at(0).on == On::Ready);
    CHECK(on("Preparation").at(0).cooldown == 8.0);
    CHECK(on("Activation Medium: Lock On").at(0).on == On::Life);   // you cast it
    CHECK(on("Activation Medium: Lock On").at(0).below == 35.0);
    CHECK(on("Activation Medium: Spell Burst").empty());   // Frost Spike activates none
    const Defences warcry = with({{"name", "Resurrection Warcry"}, {"level", 20}});
    REQUIRE(warcry.restorationSkills.size() == 1);
    CHECK(warcry.restorationSkills[0].life == Approx(1160.0));
    CHECK(warcry.restorationSkills[0].seconds == Approx(4.0));
    CHECK(warcry.restorationSkills[0].every == Approx(8.0));
    // Enamor.
    const std::string enamor = "When a Restoration Skill is equipped in the second slot, restores (1–4)% Max Life and Max Energy Shield per second";
    CHECK(with({{"name", "Life Tonic"}}, {enamor}).lifeRecovery(0.5) == Approx(0.04 * maxLife));
    CHECK(with({{"name", "Frost Shield"}}, {enamor}).lifeRecovery(0.5) == 0.0);
}

TEST_CASE("Restoration Skills over many hits: used at their Life, charged again, never against one hit") {
    const Defences plain = defencesWith({});
    const double hit = 0.7 * plain.ehpPool;
    const auto tonic = [&](double seconds, double every, double charges, double below = 35.0, double low = 1.0) {
        Defences d = plain;
        d.restorationSkills.push_back({"Life Tonic", 0.6 * d.maxLife, seconds, every, charges, below, low, false, 0.0});
        return d;
    };
    CHECK(timeOfDeath(plain, hit, 4.0, 600.0) == 4.0);
    CHECK(timeOfDeath(tonic(2.0, 0.0, 1.0), hit, 4.0, 600.0) == 8.0);    // 30% left, 90% after it, 20% at 4 s
    CHECK(timeOfDeath(tonic(2.0, 0.0, 2.0), hit, 4.0, 600.0) == 12.0);   // 80% at 8 s
    CHECK(timeOfDeath(tonic(2.0, 0.0, 1.0, 25.0), hit, 4.0, 600.0) == 4.0);   // never under 25%
    CHECK(timeOfDeath(tonic(8.0, 0.0, 1.0), hit, 4.0, 600.0) == 4.0);    // half of it came in time
    CHECK_FALSE(timeOfDeath(tonic(2.0, 4.0, 1.0, 35.0, 2.0), hit, 4.0, 600.0));   // full again each time
    CHECK(hitSurvival(tonic(0.0, 1.0, 5.0)).full == Approx(hitSurvival(plain).full));
    // A trigger's own condition (owner, 2026-12-25). Hits of 70% of the pool every 4 s. A trigger that needs only a charge used
    // the first before the fight: the next comes `every` s in, or never without Charging Progress.
    using On = RestorationTrigger::On;
    const auto triggered = [&](On on, double every, double below = 100.0) {
        Defences d = tonic(1.0, every, 1.0, below);
        d.restorationSkills[0].on = on;
        return d;
    };
    CHECK(timeOfDeath(triggered(On::Ready, 0.0), hit, 4.0, 600.0) == 4.0);
    CHECK(timeOfDeath(triggered(On::Ready, 3.0), hit, 4.0, 600.0).value_or(1e9) > 4.0);
    CHECK(timeOfDeath(triggered(On::Ready, 4.5), hit, 4.0, 600.0) == 4.0);   // charged after the second hit
    Defences rare = triggered(On::Ready, 3.0);
    rare.restorationSkills[0].cooldown = 5.0;   // Preparation's timer
    CHECK(timeOfDeath(rare, hit, 4.0, 600.0) == 4.0);
    CHECK(timeOfDeath(triggered(On::Severe, 0.0), hit, 4.0, 600.0) == 8.0);   // 70% is one
    const double small = 0.4 * plain.ehpPool;
    CHECK(timeOfDeath(triggered(On::Severe, 0.0), small, 4.0, 600.0) == timeOfDeath(plain, small, 4.0, 600.0));
    CHECK(timeOfDeath(triggered(On::Shield, 0.0, 60.0), hit, 4.0, 600.0) == 4.0);   // no Energy Shield, so never under 60% of it
    // Energy Shield as big as Life, hits of 80% of it: it is at 20%, then gone with 40% Life left.
    const auto shielded = [&](double below) {
        Defences d = triggered(On::Shield, 0.0, below);
        d.maxEnergyShield = d.maxLife;
        return timeOfDeath(d, 0.8 * d.maxLife, 1.5, 600.0);
    };
    CHECK(shielded(10.0) == 4.5);   // cast at the second hit
    CHECK(shielded(60.0) == 3.0);   // at the first, at full Life: wasted
    Defences none = tonic(2.0, 4.0, 1.0);
    none.cannotRestoreLife = true;
    CHECK(timeOfDeath(none, hit, 4.0, 600.0) == 4.0);
}

TEST_CASE("Damage your own gear deals you: taken over many hits, and damage taken recently") {
    using Loss = Defences::Loss;
    const auto perSecond = [](const Defences& d) {
        double out = 0.0;
        for (const Loss& l : d.losses)
            if (l.pool == Loss::Pool::Damage && l.every > 0.0) out += l.amount / l.every;
        return out;
    };
    // Shadow Dance: 1.5 s of a stack every 0.1 s is 15 stacks of 30 Erosion Damage a second.
    const std::string wilt = "Gains 1 stack of Wilt with 30 Base Damage every 0.1s when there is an Elite in Proximity";
    const Defences dance = defencesWith({wilt});
    CHECK(perSecond(dance) == Approx(450.0 * dance.ehpPool / dance.erosionEhp.dotEhp));
    CHECK(perSecond(defencesWith({wilt, "+30% Erosion Resistance"})) < 0.8 * perSecond(dance));
    CHECK(perSecond(defencesWith({wilt, "Immune to Wilt"})) == 0.0);
    // Dual Kismet: Spirit Orb: 5 orbs of 75 on average every 0.5 s.
    const Defences orbs = defencesWith({"Gains Void Orbs every 0.5s while standing still. Stacks up to 5 times"});
    CHECK(perSecond(orbs) == Approx(750.0 * orbs.ehpPool / orbs.physicalEhp.dotEhp));
    // Incorrect Arbitration: once a second or more of crits, the Trauma never ends.
    const std::string trauma = "Inflicts Trauma that deals 200 Damage on yourself on Critical Strike";
    const Defences crits = defencesWith({trauma, "+5000 Critical Strike Rating"});
    CHECK(perSecond(crits) == Approx(200.0 * crits.ehpPool / crits.physicalEhp.dotEhp));
    CHECK(perSecond(defencesWith({trauma, "Cannot inflict Critical Strike"})) == 0.0);
    // Rotted Taboo: True Damage at each cast, at most once in 0.1 s.
    const Defences taboo = defencesWith({"[Rotted Taboo] Takes 100 True Damage when casting a skill. Interval: 0.1s"});
    REQUIRE(taboo.losses.size() == 1);
    CHECK(taboo.losses[0].amount == 100.0);
    CHECK(taboo.losses[0].every > 0.1);
    // Each is damage taken recently; the Config still wins.
    const char* taken = "+36% damage if you have taken damage recently";
    const double plain = skillWith("Test Bolt", {taken}).hitDps, on = skillWith("Test Bolt", {"+36% damage"}).hitDps;
    REQUIRE(on > plain);
    for (const char* line : {"Takes 10 True Damage every 0.1s", "Takes 100 True Damage when casting a skill. Interval: 0.1s",
                             "Gains 1 stack of Wilt with 30 Base Damage every 0.1s when there is an Elite in Proximity",
                             "Gains Void Orbs every 0.5s while standing still. Stacks up to 5 times"}) {
        INFO(line);
        CHECK(skillWith("Test Bolt", {line, taken}).hitDps == Approx(on));
    }
}

TEST_CASE("Your own costs: Life and Energy Shield lost each second, use, hit or Wilt") {
    using Loss = Defences::Loss;
    const auto close = [](double a, double b) { return a == Approx(b).epsilon(1e-6); };
    const std::string shield = "+1000 Max Energy Shield";
    const Defences flat = defencesWith({shield, "Loses 15 Life and 30 Energy Shield every second"});
    CHECK(close(flat.lifeLoss(1.0), 15.0));
    CHECK(close(flat.shieldLoss(0.2), 30.0));
    const Defences dirge = defencesWith({shield, "Loses 15% of current Life and Energy Shield per second"});
    CHECK(close(dirge.lifeLoss(0.5), 0.075 * dirge.unsealedLife));
    CHECK(close(dirge.shieldLoss(0.5), 0.075 * dirge.maxEnergyShield));
    CHECK(close(defencesWith({shield, "Loses 2% Max Life and Energy Shield every second."}).lifeLoss(0.1), 0.02 * dirge.maxLife));
    // Passing of Time takes both; so does God's Fall, at each use (1.8 a second for Test Strike).
    const Defences time = defencesWith({shield, "Consumes 10% of current Life and Energy Shield per second"});
    CHECK(close(time.lifeLoss(1.0), 0.1 * time.unsealedLife));
    CHECK(close(time.shieldLoss(1.0), 0.1 * time.maxEnergyShield));
    const Defences use = defencesWith({shield, "Consumes 10% of current Life on skill use"}), fall = defencesWith({shield, "When casting a skill, lose 5% of current Life and Energy Shield"});
    REQUIRE(use.losses.size() == 1);
    const double uses = 1.0 / use.losses[0].every;
    CHECK(uses > 1.0);
    CHECK(close(use.lifeLoss(1.0), 0.10 * use.unsealedLife * uses));
    CHECK(use.shieldLoss(1.0) == 0.0);
    CHECK(close(fall.shieldLoss(1.0), 0.05 * fall.maxEnergyShield * uses));
    CHECK(defencesWith({"Loses (3–5) Life on hit"}).lifeLoss(1.0) >= 5.0 * uses - 1e-6);
    const std::string wilt = "Loses (8–10)% current Life and Energy Shield when inflicting Wilt. Interval: 0.5 s";
    CHECK(defencesWith({wilt}).lifeLoss(1.0) == 0.0);   // no Wilt
    // The DPS and the max hit do not see them.
    CHECK(dirge.fireEhp.maxHit == Approx(defencesWith({shield}).fireEhp.maxHit));
    CHECK(hitSurvival(dirge).full == Approx(hitSurvival(defencesWith({shield})).full));
    // Over many hits: half of the current Life each second leaves less for the next hit, and never kills by itself.
    Defences plain = defencesWith({}), spends = plain;
    spends.losses.push_back({Loss::Pool::Life, Loss::Of::Current, 50.0, "Time", 1.0, 1.0});
    const double hit = 0.4 * plain.ehpPool;
    CHECK(timeOfDeath(plain, hit, 2.0, 60.0) == 4.0);
    CHECK(timeOfDeath(spends, hit, 2.0, 60.0) == 2.0);
    CHECK_FALSE(timeOfDeath(spends, 0.0, 1.0, 600.0));
    // True Damage of your own can.
    Defences hurts = plain;
    hurts.losses.push_back({Loss::Pool::Damage, Loss::Of::Flat, plain.ehpPool / 100.0, "Time", 0.1, 0.1});
    CHECK(timeOfDeath(hurts, 0.0, 1.0, 600.0).value_or(0.0) == Approx(10.0).margin(0.2));
    // It also keeps Energy Shield from charging; Life lost does not.
    Defences charges = defencesWith({shield}), bled = charges, burnt = charges;
    bled.losses.push_back({Loss::Pool::Life, Loss::Of::Flat, 1.0, "Time", 0.1, 0.1});
    burnt.losses.push_back({Loss::Pool::Damage, Loss::Of::Flat, 0.001, "Time", 0.1, 0.1});
    CHECK_FALSE(timeOfDeath(charges, 900.0, 12.0, 600.0));
    CHECK_FALSE(timeOfDeath(bled, 900.0, 12.0, 600.0));
    CHECK(timeOfDeath(burnt, 900.0, 12.0, 600.0));
}

TEST_CASE("Costs at a full pool, Bull's Rage's Life and Trouble Maker's explosions") {
    using Loss = Defences::Loss;
    const std::string shield = "+1000 Max Energy Shield", magister = "At Full Energy Shield, loses 40% of Max Energy Shield";
    const Defences plain = defencesWith({shield}), dirge = defencesWith({shield, magister});
    // The hit meets the Energy Shield that is always there: 60%.
    CHECK(dirge.maxEnergyShield == Approx(plain.maxEnergyShield));
    CHECK(dirge.ehpPool == Approx(plain.ehpPool - 0.4 * plain.maxEnergyShield));
    CHECK(hitSurvival(dirge).full == Approx(dirge.ehpPool).epsilon(1e-6));
    CHECK(timeOfDeath(dirge, dirge.ehpPool * 0.99, 30.0, 20.0) == std::nullopt);
    // Strange Snow: 20% of Max Life at Full Life; with over 5% sealed you never are.
    const std::string snow = "Consumes 20% of Max Life and inflicts 50 Affliction to nearby enemies when at Full Life. Interval: 1s";
    const Defences cold = defencesWith({snow}), bare = defencesWith({});
    CHECK(cold.ehpPool == Approx(bare.ehpPool - 0.2 * bare.maxLife));
    Defences sealed = cold;
    sealed.unsealedLife = 0.9 * sealed.maxLife;
    CHECK(sealed.lostAtFull(Loss::Pool::Life) == 0.0);
    // Its Affliction comes with each cost: full again after 2 s of its other line.
    const auto affliction = parseModLine(snow).mods;
    REQUIRE(affliction.size() == 2);
    CHECK(affliction[1].stat == "AfflictionPerSecond");
    CHECK(affliction[1].value == Approx(25.0));
    // Regenerating back to Full Life costs it again: a hit that 85% survives meets 80% or more, never 95%.
    const Defences regen = defencesWith({snow, "Regenerates 5000 Life per second"});
    CHECK(timeOfDeath(regen, 0.97 * bare.maxLife, 3.0, 60.0).has_value());
    CHECK_FALSE(timeOfDeath(regen, 0.79 * bare.maxLife, 3.0, 60.0).has_value());
    // Bull's Rage: 15% of Max Life at each cast, every 10 s; its supports' Mana Cost Multipliers count.
    const auto rage = [](nlohmann::json supports) {
        nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}, {{"name", "Bull's Rage"}, {"supports", std::move(supports)}}}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    };
    const Defences bull = rage(nlohmann::json::array());
    CHECK(bull.lifeLoss(0.5) == Approx(0.15 * bull.maxLife / 10.0));
    CHECK(rage({{{"name", "Well-Fought Battle"}}}).lifeLoss(0.5) == Approx(1.1 * bull.lifeLoss(0.5)));
}

TEST_CASE("Blur's Rating avoids damage") {   // tlidb: +0.25% chance a point
    const auto with = [](const std::vector<std::string>& lines, double rating) {
        nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}}}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}},
                                {"config", {{"vars", {{"blur rating", rating}}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    };
    const Defences none = with({}, 0.0), full = with({}, 100.0);
    CHECK(none.avoidChance == 0.0);
    CHECK(full.avoidChance == Approx(0.25));
    CHECK(full.blurAvoid == Approx(0.25));
    CHECK(full.spellAvoidChance == Approx(0.25));
    CHECK(full.physicalEhp.attackEhp == Approx(none.physicalEhp.attackEhp / 0.75));
    CHECK(full.physicalEhp.maxHit == Approx(none.physicalEhp.maxHit));
    CHECK(with({"+50% chance to avoid damage"}, 100.0).avoidChance == Approx(0.6));   // under the 60%
    // Revealed Truth: devoured every 4 s, for 4 s.
    const std::string truth = "After Blur is devoured, cannot avoid damage for the next 4s. 1.5% chance to avoid Ailments, and 1.5% chance to avoid Crowd Control Effects for every 1 Blur Rating devoured";
    CHECK(with({"+50% chance to avoid damage", truth}, 100.0).avoidChance == 0.0);
    CHECK(with({"+50% chance to avoid damage", truth}, 0.0).avoidChance == Approx(0.5));
}

TEST_CASE("Castling and Gargoyle Horn: Block Chance") {
    const std::string castling = "Block Chance equals Block Ratio. The Block Ratio for a corresponding damage type equals its Block Chance";
    const Defences plain = defencesWith({"+80% Attack Block Chance", "+20% Spell Block Chance", "+10% Block Ratio"});
    const Defences swapped = defencesWith({"+80% Attack Block Chance", "+20% Spell Block Chance", "+10% Block Ratio", castling});
    CHECK(swapped.attackBlock == Approx(40.0));
    CHECK(swapped.spellBlock == Approx(40.0));
    CHECK(swapped.blockRatio == Approx(80.0));
    CHECK(swapped.spellBlockRatio == Approx(20.0));
    CHECK(swapped.physicalEhp.attackEhp == Approx(plain.physicalEhp.attackEhp));   // 80% x 40% either way
    CHECK(swapped.physicalEhp.spellEhp == Approx(plain.physicalEhp.spellEhp));

    const std::string horn = "Additionally increases Block Chance by 70% , but you take True Damage equal to 6% of the mitigated damage every second after each successful block";
    const Defences blocked = defencesWith({"+40% Attack Block Chance", "+80% Spell Block Chance", horn}), bare = defencesWith({});
    CHECK(blocked.attackBlock == Approx(68.0));
    CHECK(blocked.spellBlock == Approx(100.0));
    CHECK(blocked.physicalEhp.attackEhp == Approx(bare.physicalEhp.attackEhp / (1.0 - 0.68 * 0.3 * 0.76)));   // 24% of it comes back
}

TEST_CASE("Max Resistance counted as the effective one") {
    const std::string rainbow = "For every 2% excess chance to avoid Elemental Ailments, +0.7% chance to deem your Max Elemental Resistance as the effective Elemental Resistance when taking Elemental Damage";
    const Defences bare = defencesWith({}), some = defencesWith({"+140% chance to avoid Elemental Ailments", rainbow});
    CHECK(some.excessAilmentAvoidance == Approx(40.0));   // 14%, of 60% Resistance
    CHECK(some.fireEhp.attackEhp == Approx(bare.fireEhp.attackEhp / (1.0 - 0.14 * 0.6)));
    CHECK(some.fireEhp.maxHit == Approx(bare.fireEhp.maxHit));   // a chance: not in the biggest hit
    CHECK(some.erosionEhp.attackEhp == Approx(bare.erosionEhp.attackEhp));
    const Defences shield = defencesWith({"When taking damage, +100% chance to count Max Elemental and Erosion Resistance as Effective Elemental and Erosion Resistance",
                                          "-10% Max Elemental and Erosion Resistance"});
    CHECK(shield.coldEhp.maxHit == Approx(bare.coldEhp.maxHit / 0.5));
    CHECK(shield.erosionEhp.maxHit == Approx(bare.erosionEhp.maxHit / 0.5));
}

TEST_CASE("Magister's Dirge: Max Energy Shield for each loss at full") {
    const std::string shield = "+1000 Max Energy Shield", lost = "At Full Energy Shield, loses 40% of Max Energy Shield",
                      gained = "+6% additional Max Energy Shield when losing Full Energy Shield recently. Stacks up to 4 times (multiplies)";
    CHECK(defencesWith({shield, gained}).maxEnergyShield == Approx(1000.0));   // nothing takes it
    CHECK(defencesWith({shield, gained, lost}).maxEnergyShield == Approx(1000.0 * 1.06 * 1.06));   // 40% back in 2 s
    CHECK(defencesWith({shield, gained, lost, "+300% Energy Shield Charge Speed"}).maxEnergyShield == Approx(1000.0 * std::pow(1.06, 4)));
}

TEST_CASE("Emergency Aid: a Severe Injury charges a Tonic") {
    nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {{{"name", "Frost Spike"}},
        {{"name", "Life Tonic"}, {"level", 20}, {"supports", {{{"name", "Emergency Aid"}, {"level", 20}}}}}}}}}};
    const Defences read = calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    REQUIRE(read.restorationSkills.size() == 1);
    CHECK(read.restorationSkills[0].severeCharge == Approx(15.7 / 15.0));
    CHECK(read.restorationSkills[0].severeEvery == Approx(4.0));
    // Hits of 70% of the pool every 4 s: one charge lasts to 8 s; a charge from each hit keeps the Tonic going.
    Defences d = defencesWith({});
    const double hit = 0.7 * d.ehpPool;
    d.restorationSkills.push_back({"Life Tonic", d.maxLife, 2.0, 0.0, 1.0, 35.0});
    CHECK(timeOfDeath(d, hit, 4.0, 600.0) == 8.0);
    d.restorationSkills[0].severeCharge = 1.0;
    d.restorationSkills[0].severeEvery = 4.0;
    CHECK_FALSE(timeOfDeath(d, hit, 4.0, 600.0));
    CHECK(timeOfDeath(d, 0.45 * d.ehpPool, 1.0, 600.0).has_value());   // no Severe Injury
}

namespace {
// Chain Lightning with these lines and Config vars.
SkillDpsResult spellWith(const std::vector<std::string>& lines, const nlohmann::json& vars = nlohmann::json::object(), nlohmann::json second = nullptr,
                         const nlohmann::json& flags = nlohmann::json::array()) {
    nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}}}}},
                            {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}},
                            {"config", {{"vars", vars}, {"flags", flags}}}};
    if (!second.is_null()) build["skills"]["active"].push_back(std::move(second));
    SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), build));
    REQUIRE(r.uncappedDps > 0.0);
    return r;
}
double lossEvery(const Defences& d, const std::string& need) {
    for (const Defences::Loss& l : d.losses)
        if (l.need == need) return l.every;
    return -1.0;
}
}

TEST_CASE("Tide of the Styx: no Energy Shield Charge and no Mana Regeneration") {
    const std::string shield = "+1000 Max Energy Shield", mana = "Regenerates 20 Mana per second";
    const SkillDpsResult plain = spellWith({shield, mana}), styx = spellWith({shield, mana, "Cannot Charge Energy Shield", "Cannot regenerate Mana"});
    CHECK(plain.defences.shieldCharge.speedAt(0.0) == Approx(1.0));
    CHECK(styx.defences.shieldCharge.speedAt(0.0) == 0.0);
    CHECK(plain.defences.manaRecovery > 20.0);
    CHECK(styx.defences.manaRecovery == 0.0);
    // Nothing starts it, and what comes back without charging still does.
    const Defences more = spellWith({shield, "Cannot Charge Energy Shield", "Energy Shield starts to Charge when Blocking", "+50% Energy Shield Charge Speed",
                                     "Cannot regenerate Mana", "Regenerates 2% Life per second", "+10% Energy Shield Regain"}).defences;
    CHECK(more.shieldCharge.speedAt(0.0) == 0.0);
    CHECK_FALSE(more.shieldCharge.startsOnBlock);
    CHECK(more.shieldRegain == Approx(10.0));
    CHECK(more.lifeRegenPerSecond > 0.0);
    // Hits 5 s apart: the charge in between is what the plain build lives on.
    Defences charged = plain.defences, never = styx.defences;
    charged.lifeRegenPerSecond = never.lifeRegenPerSecond = 0.0;
    CHECK(timeOfDeath(never, 300.0, 5.0, 600.0).value_or(1e9) < timeOfDeath(charged, 300.0, 5.0, 600.0).value_or(1e9));
}

TEST_CASE("Scion of Light: an Elemental Shield for Elemental Damage alone") {
    const std::vector<std::string> lines{"You gain an Elemental Shield that absorbs up to 2500 Elemental Damage", "Elemental Shield Absorption Rate: 100%",
                                         "Elemental Shield is restored 8s after it is broken"};
    const Defences none = spellWith({}).defences, d = spellWith(lines).defences;
    CHECK(none.elementalShield == 0.0);
    CHECK(d.elementalShield == Approx(2500));
    CHECK(d.elementalShieldAbsorption == Approx(1.0));
    for (const auto type : {&Defences::fireEhp, &Defences::coldEhp, &Defences::lightningEhp}) {
        CHECK((d.*type).maxHit * (d.*type).taken == Approx(none.ehpPool + 2500));
        CHECK((d.*type).dotEhp > (none.*type).dotEhp);
    }
    CHECK(d.physicalEhp.maxHit == Approx(none.physicalEhp.maxHit));
    CHECK(d.erosionEhp.maxHit == Approx(none.erosionEhp.maxHit));
    // A Physical hit half turned into Fire: only the Fire half of it, so no more than twice the pool.
    std::vector<std::string> half = lines;
    half.push_back("Converts 50% of Physical Damage taken to Fire Damage");
    const Defences turned = spellWith({half.back()}).defences, both = spellWith(half).defences;
    CHECK(both.physicalEhp.maxHit > turned.physicalEhp.maxHit);
    CHECK(both.physicalEhp.maxHit < 3.0 * turned.physicalEhp.maxHit);
    // As the follower's own lines give it.
    nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}}}}},
                            {"follower", {{"name", "Arianrhod"}, {"player_lines", lines}}}};
    CHECK(calculateMainSkillDps(loadBuild(gameData(), build)).defences.elementalShield == Approx(2500));
}

TEST_CASE("Verdant Steps: an Origin turns part of the other damage taken into its own type") {
    const std::string fire = "Origin of Fire gains an additional effect: Converts 12% of Non-Fire Damage taken to Fire Damage";
    const nlohmann::json magus = {{"name", "Summon Fire Magus"}, {"level", 20}};
    const nlohmann::json noVars = nlohmann::json::object();
    const std::string res = "+60% Fire Resistance";
    const Defences without = spellWith({res}, noVars, magus).defences, with = spellWith({res, fire}, noVars, magus).defences;
    // 12% of a Physical, Cold, Lightning or Erosion hit meets the Fire Resistance instead.
    for (const auto type : {&Defences::coldEhp, &Defences::lightningEhp, &Defences::erosionEhp})
        CHECK((with.*type).taken == Approx(0.88 * (without.*type).taken + 0.12 * without.fireEhp.taken));
    CHECK(with.physicalEhp.taken == Approx(0.88 * without.physicalEhp.taken + 0.12 * without.fireEhp.taken));
    CHECK(with.fireEhp.taken == Approx(without.fireEhp.taken));
    // Only with that Origin, and scaled as it is.
    CHECK(spellWith({res, fire}).defences.coldEhp.taken == Approx(spellWith({res}).defences.coldEhp.taken));
    const Defences more = spellWith({res, fire, "+50% Origin of Spirit Magus Effect"}, noVars, magus).defences;
    CHECK(more.coldEhp.taken == Approx(0.82 * without.coldEhp.taken + 0.18 * without.fireEhp.taken));
}

TEST_CASE("Throat-Slasher and Powered Battle Greaves: lines that hold only some of the time") {
    const std::string regain = "-20% additional Life Regain Interval if you haven't used a Main Skill recently";
    CHECK(spellWith({regain}).defences.lifeRegainInterval == Approx(0.5));   // the main skill is in use
    nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}}}}},
                            {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {regain}}}}},
                            {"config", {{"flags_off", {"used main skill recently"}}}}};
    CHECK(calculateMainSkillDps(loadBuild(gameData(), build)).defences.lifeRegainInterval == Approx(0.4));
    // The Config's switch.
    const std::string avoid = "+15% chance to avoid damage while Energy Shield Charge is active";
    CHECK(spellWith({avoid}).defences.avoidChance == 0.0);
    CHECK(spellWith({avoid}, nlohmann::json::object(), nullptr, {"energy shield charge is active"}).defences.avoidChance == Approx(0.15));
}

TEST_CASE("Hits over time: Evade, Block and Avoid on average, and Mana that comes back") {   // owner, 2027-01-02
    const std::string life = "+5000 Max Life";
    const nlohmann::json vars = {{"seconds between enemy hits", 1}};
    const Defences plain = spellWith({life}, vars).defences;
    CHECK(plain.averagedHits == Approx(1.0));
    // The kind you avoid less: Attack Block alone does nothing for a spell.
    CHECK(spellWith({life, "+50% Attack Block Chance"}, vars).defences.averagedHits == Approx(1.0));
    const Defences blocks = spellWith({life, "+50% Attack Block Chance", "+50% Spell Block Chance", "+20% chance to avoid damage"}, vars).defences;
    CHECK(blocks.averagedHits == Approx(0.8 * (1 - 0.5 * 0.3)));
    CHECK(hitSurvival(blocks).repeated == Approx(hitSurvival(plain).repeated / blocks.averagedHits).epsilon(1e-6));
    CHECK(hitSurvival(blocks).full == Approx(hitSurvival(plain).full));   // one hit that lands
    CHECK(spellWith({life, "+20% chance to avoid damage"}).defences.averagedHits == 1.0);   // without the Config's seconds
    // Mana takes half of each hit: what it gains a second less what is spent comes back.
    Defences mana = spellWith({life, "50% of damage is taken from Mana before Life"}, vars).defences;
    mana.manaRecovery = 300.0;
    mana.manaSpent = 300.0;
    const double none = hitSurvival(mana).repeated;
    mana.manaSpent = 500.0;
    CHECK(hitSurvival(mana).repeated == Approx(none));   // never below nothing
    mana.manaSpent = 100.0;
    CHECK(hitSurvival(mana).repeated > none * 1.5);
    mana.manaSpent = 300.0;
    mana.tonicMana = 200.0;
    CHECK(hitSurvival(mana).repeated > none * 1.5);
}

TEST_CASE("Deflection gone only 0.5 s after the hit") {   // owner, 2027-01-02: every hit within it meets all the stacks
    const std::string evasion = "+100000000 Evasion", onEvade = "Gains max stacks of Deflection on Evade",
                      lingers = "Deflection is not consumed immediately when hit, but after 0.5s instead";
    auto held = [&](double every, bool longer) {
        std::vector<std::string> lines{evasion, onEvade};
        if (longer) lines.push_back(lingers);
        return defencesWith(lines, {{"seconds between enemy hits", every}}).deflectionHeld;
    };
    for (const double slow : {1.0, 0.5}) CHECK(held(slow, true) == Approx(held(slow, false)));
    CHECK(held(0.25, false) == Approx(3.0));
    // Two hits within it: after an evade (75%) always 4 stacks; a hit that uses them up is followed by one that meets them still.
    CHECK(held(0.25, true) > 3.0);
    CHECK(held(0.1, true) > held(0.25, true));
    CHECK(held(0.1, true) < 4.0);
}

TEST_CASE("Safeguard Ring: an enemy outside its field, by the Config") {
    const nlohmann::json ring = {{"name", "Safeguard Ring"}, {"level", 20}};
    const nlohmann::json noVars = nlohmann::json::object();
    const Defences in = spellWith({}, noVars, ring).defences, out = spellWith({}, noVars, ring, {"enemy is outside the safeguard field"}).defences;
    CHECK(out.fireEhp.taken == Approx(in.fireEhp.taken * 0.8));
}

TEST_CASE("Crowd control reflected back onto you") {   // owner, 2027-01-02: always, DPS too, unless immune
    const std::string line = "Crowd Control Effects inflicted are reflected back onto you";
    const nlohmann::json noVars = nlohmann::json::object();
    auto run = [&](std::vector<std::string> lines, const nlohmann::json& flags) { return spellWith(lines, noVars, nullptr, flags); };
    for (const auto& [flag, dps, taken] : {std::tuple{"weakened", 0.9, 1.0}, {"blinded", 0.8, 1.0}, {"slowed", 0.7, 1.0}, {"paralyzed", 1.0, 1.15}}) {
        INFO(flag);
        const SkillDpsResult without = run({}, {flag}), with = run({line}, {flag});
        CHECK(with.uncappedDps == Approx(without.uncappedDps * dps));
        CHECK(with.defences.physicalEhp.taken == Approx(without.defences.physicalEhp.taken * taken));
        const SkillDpsResult immune = run({line, "Immune to crowd control effects"}, {flag});
        CHECK(immune.uncappedDps == Approx(without.uncappedDps));
        CHECK(immune.defences.physicalEhp.taken == Approx(without.defences.physicalEhp.taken));
    }
    CHECK(run({line}, nlohmann::json::array()).uncappedDps == Approx(run({}, nlohmann::json::array()).uncappedDps));   // nothing inflicted
    CHECK(run({line, "Immune to Weaken"}, {"weakened"}).uncappedDps == Approx(run({}, {"weakened"}).uncappedDps));
    CHECK(run({line, "-50% Weaken Effect received"}, {"weakened"}).uncappedDps == Approx(run({}, {"weakened"}).uncappedDps * 0.95));
}

TEST_CASE("Ailments reflected back onto you, with their damage") {   // owner, 2027-01-02: none that you are immune to
    const std::string line = "Ailments inflicted are reflected back onto you";
    const std::vector<std::string> ignites{"+100% chance to Ignite targets", "Adds 10 - 10 Base Ignite Damage", "+5000 Max Life"};
    const nlohmann::json vars = {{"seconds between enemy hits", 1}};
    auto with = [&](std::vector<std::string> more, std::vector<std::string> base) {
        base.insert(base.end(), more.begin(), more.end());
        return spellWith(base, vars);
    };
    auto burns = [](const SkillDpsResult& r) {   // a second
        double sum = 0.0;
        for (const Defences::Loss& l : r.defences.losses)
            if (l.pool == Defences::Loss::Pool::Damage && l.every > 0.0) sum += l.amount / l.every;
        return sum;
    };
    const SkillDpsResult none = with({}, ignites), some = with({line}, ignites);
    CHECK(burns(none) == 0.0);
    REQUIRE(some.ailments.size() == 1);
    CHECK(some.uncappedDps == Approx(none.uncappedDps));
    CHECK(burns(some) == Approx(some.ailments[0].dps * some.ailments[0].onYou));
    CHECK(burns(some) > some.ailments[0].dps);   // not the enemy's own resistance
    CHECK(hitSurvival(some.defences).repeated < hitSurvival(none.defences).repeated);
    CHECK(burns(with({line, "+50% Fire Resistance"}, ignites)) == Approx(burns(some) * 0.5));   // yours instead
    CHECK(burns(with({line, "Immune to Ignite"}, ignites)) == 0.0);
    CHECK(burns(with({line, "Immune to Elemental Ailments"}, ignites)) == 0.0);
    CHECK(with({"+100% additional damage if you have taken damage recently"}, ignites).uncappedDps == Approx(none.uncappedDps));
    // Numbed: 5% more Lightning Damage taken a stack.
    const nlohmann::json numbed = {{"numbed stacks", 10}};
    const Defences shocked = spellWith({line}, numbed).defences, plain = spellWith({}, numbed).defences;
    CHECK(shocked.lightningEhp.taken == Approx(plain.lightningEhp.taken * 1.5));
    CHECK(shocked.fireEhp.taken == Approx(plain.fireEhp.taken));
    CHECK(spellWith({line, "Immune to Numbed"}, numbed).defences.lightningEhp.taken == Approx(plain.lightningEhp.taken));
}

TEST_CASE("Witch's Cauldron: Energy Shield gone at full, for Mana and Spell Damage") {
    const std::string shield = "+1000 Max Energy Shield",
                      line = "When at full Energy Shield, removes all Energy Shields, +20% additional Max Mana, and +10% additional Spell Damage for 4s";
    const SkillDpsResult plain = spellWith({shield}), with = spellWith({shield, line}), fast = spellWith({shield, line, "+100% Energy Shield Charge Speed"});
    CHECK(with.defences.shieldFullEvery == Approx(5.0));   // 20% a second
    CHECK(with.defences.maxMana == Approx(plain.defences.maxMana * 1.16));
    CHECK(with.uncappedDps == Approx(plain.uncappedDps * 1.08));
    CHECK(fast.uncappedDps == Approx(plain.uncappedDps * 1.10));   // back in 2.5 s
    CHECK(with.defences.physicalEhp.maxHit < plain.defences.physicalEhp.maxHit);   // no Energy Shield to count on
    CHECK(spellWith({line}).uncappedDps == Approx(spellWith({}).uncappedDps));   // none to fill
}

static double plainLife(const Defences& d) { return d.maxLife - d.temporaryLife; }

TEST_CASE("Elixir of Immortality: damage for the Temporary Life held") {
    const std::string life = "Every 3 recent excess Life Restoration is converted to 2 Temporary Life, up to 20% of Base Max Life",
                      damage = "For every Temporary Life equal to 5% of Base Max Life or Temporary Mana equal to Base Max Mana, +1% additional damage, up to +5%";
    const SkillDpsResult plain = spellWith({}), some = spellWith({life, damage, "Restores 3% Max Life per second"}), most = spellWith({life, damage, "Restores 30% Max Life per second"});
    CHECK(some.uncappedDps == Approx(plain.uncappedDps * (1 + 0.2 * 0.08 / 0.92)));   // 8% of Max Life held, itself counted in it
    CHECK(most.uncappedDps == Approx(plain.uncappedDps * 1.04));    // 20%, the most
    CHECK(spellWith({damage}).uncappedDps == Approx(plain.uncappedDps));
}

TEST_CASE("Elixir of Immortality: Temporary Mana from the Mana restored past full") {
    const std::string mana = "Every 3 recent excess Mana restoration is converted to 2 Temporary Mana, up to 50% of Base Max Mana",
                      damage = "For every Temporary Life equal to 5% of Base Max Life or Temporary Mana equal to Base Max Mana, +3% additional damage, up to +25%",
                      restore = "Restores 10% Max Mana per second";
    const SkillDpsResult plain = spellWith({}), some = spellWith({mana, damage, restore}), most = spellWith({mana, damage, "Restores 90% Max Mana per second"});
    const Defences& d = some.defences;
    const double baseMana = plain.defences.maxMana;
    // Counted in Max Mana (owner, 2026-12-30). 4 s of what comes back past what the skill spends, 2 for every 3.
    CHECK(d.maxMana == Approx(baseMana + d.temporaryMana));
    CHECK(d.temporaryMana == Approx(4.0 * (d.manaRecovery - d.manaSpent) * 2 / 3).epsilon(0.01));
    CHECK(some.uncappedDps == Approx(plain.uncappedDps * (1 + 0.03 * d.temporaryMana / baseMana / 0.05)).epsilon(0.001));
    CHECK(most.defences.temporaryMana == Approx(0.5 * baseMana));
    CHECK(most.uncappedDps == Approx(plain.uncappedDps * 1.25));
    CHECK(spellWith({mana, damage, restore, "+500 Skill Cost"}).defences.temporaryMana == 0.0);   // all of it spent
    // What reads Max Mana sees it: "for every 100 Max Mana" and Mind Focus.
    const std::string perMana = "+1% additional damage for every 1 Max Mana, up to 10000%";
    CHECK(spellWith({mana, restore, perMana}).uncappedDps ==
          Approx(spellWith({perMana}).uncappedDps * (1 + 0.01 * std::floor(d.maxMana)) / (1 + 0.01 * std::floor(baseMana))).epsilon(0.005));
    const std::string focus = "Changes the base effect of Focus Blessing to: Adds Physical Damage equal to 1% of Max Mana to Attacks and Spells";
    const std::map<std::string, double> stacks = {{"focus blessing", 4}};
    CHECK(spellWith({mana, restore, focus}, stacks).uncappedDps > spellWith({restore, focus}, stacks).uncappedDps * 1.001);
    // What takes a share of current Mana takes it of this too.
    const std::string share = "Consumes 4% of current Mana when casting a Main Skill";
    const SkillDpsResult spends = spellWith({mana, "Restores 90% Max Mana per second", share}), without = spellWith({"Restores 90% Max Mana per second", share});
    CHECK(spends.manaConsumedPerSecond - without.manaConsumedPerSecond ==
          Approx(0.04 * spends.castsPerSecond * spends.defences.temporaryMana).epsilon(0.01));
    // More Mana helps only where damage is taken from it.
    CHECK(some.defences.ehpPool == Approx(plain.defences.ehpPool));
    const std::vector<std::string> taken = {"90% of damage is taken from Mana before Life", restore};
    CHECK(spellWith({taken[0], restore, mana}).defences.ehpPool > spellWith(taken).defences.ehpPool + 1);
}

TEST_CASE("Elixir of Immortality: what hits and uses restore, and Tonics that cannot be removed") {   // owner, 2026-12-30
    const std::string mana = "Every 3 recent excess Mana restoration is converted to 2 Temporary Mana, up to 50% of Base Max Mana",
                      life = "Every 3 recent excess Life Restoration is converted to 2 Temporary Life, up to 50% of Base Max Life",
                      plenty = "Restores 10% Max Mana per second";
    const auto held = [&](std::vector<std::string> lines) {
        lines.insert(lines.end(), {mana, life, plenty});
        const SkillDpsResult r = spellWith(lines);
        return std::pair{r.defences.temporaryMana, r.defences.temporaryLife};
    };
    const auto [baseMana, baseLife] = held({});
    const double casts = spellWith({}).castsPerSecond;
    // 2 of every 3 restored in 4 s, a line at most once its interval.
    CHECK(held({"Restores 10 Mana when using skills. Interval: 0.2 s"}).first > baseMana + 4 * 10 * std::min(casts, 5.0) * 2 / 3 * 0.99);
    CHECK(held({"Restores 6 Mana on hit. Interval: 0.1s"}).first > baseMana + 1);
    CHECK(held({"Restores 3% Mana when casting a Spell Skill. Interval: 0.2 s"}).first > baseMana + 1);
    CHECK(held({"Restores 20 Life when using skills. Interval: 0.2 s"}).second > baseLife + 1);
    CHECK(held({"Restores 2% Life when casting a Spell Skill. Interval: 0.2 s"}).second > baseLife + 1);

    // A Tonic on Perpetual Motion: nothing once full, all of it when it cannot be removed.
    const auto tonic = [&](const std::string& name, std::vector<std::string> lines) {
        lines.insert(lines.end(), {mana, life, plenty, "Elixir Skills gain 15 Charging Progress every second"});
        const nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}},
                                                  {{"name", name}, {"supports", {{{"name", "Activation Medium: Perpetual Motion"}}}}}}}}},
                                      {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    };
    const std::string stays = "The Restoration Effect from Elixir Skills cannot be removed";
    CHECK(tonic("Mana Tonic", {}).temporaryMana < tonic("Mana Tonic", {stays}).temporaryMana);
    const Defences full = tonic("Mana Tonic", {stays});
    CHECK(full.temporaryMana == Approx(0.5 * (full.maxMana - full.temporaryMana)));
    CHECK(tonic("Life Tonic", {}).temporaryLife == Approx(0.0).margin(1e-6));
    CHECK(tonic("Life Tonic", {stays}).temporaryLife == Approx(0.5 * plainLife(tonic("Life Tonic", {stays}))));
    CHECK(tonic("Compound Tonic", {stays}).temporaryMana > tonic("Compound Tonic", {}).temporaryMana);

    // The cap is a share of all of the max, the sealed part too.
    const Defences sealed = tonic("Mana Tonic", {stays, "Seals 60% Max Mana"});
    CHECK(sealed.sealedMana > 0.0);
    CHECK(sealed.temporaryMana == Approx(0.5 * (sealed.unsealedMana - sealed.temporaryMana + sealed.sealedMana)));
}

TEST_CASE("The Brave's Dirge: damage after falling into Low Life, by the Life cycle") {   // owner, 2026-12-25
    const std::string dirge = "+30% additional damage for 2s upon entering Low Life", loses = "Loses 70% of max Life and max Energy Shield every second";
    const double plain = spellWith({}).uncappedDps;
    // 70% lost each second and all of it back before the next: Low Life is entered every second, so the 2 s never run out.
    CHECK(spellWith({loses, "Restores 100% Max Life per second"}).uncappedDps == Approx(plain));
    CHECK(spellWith({dirge, loses, "Regenerates 90% Life per second"}).uncappedDps == Approx(plain * 1.3).epsilon(0.002));
    // Nothing takes Life, or it falls once and stays there: never entered again.
    CHECK(spellWith({dirge}).uncappedDps == Approx(plain));
    CHECK(spellWith({dirge, loses}).uncappedDps == Approx(plain));
    CHECK(spellWith({dirge}, {{"entered low life uptime", 0.5}}).uncappedDps == Approx(plain * 1.15));   // Config's own
    // The quick DPS (hovers, Upgrades) counts it too.
    const nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}}}}},
                                  {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {dirge, loses, "Regenerates 90% Life per second"}}}}}};
    CHECK(buildDps(gameData(), build) == Approx(plain * 1.3).epsilon(0.002));
    // Low Life entered every 4 s: half of the time.
    Defences d = spellWith({}).defences;
    d.losses.clear();
    d.restores.clear();
    d.lifeRegenPerSecond = 0.5 * d.maxLife;
    d.losses.push_back({Defences::Loss::Pool::Life, Defences::Loss::Of::Max, 70.0, "Time", 4.0, 4.0});
    calc::LifeLoad load;
    load.rates = &d;
    load.lowWindow = 2.0;
    load.regains = false;
    CHECK(calc::lifeSwing(d, load).enteredShare == Approx(0.5).epsilon(0.03));
    d.unsealedLife = 0.3 * d.maxLife;   // always low
    CHECK(calc::lifeSwing(d, load).enteredShare == 0.0);
}

// A player's clip of a Fury build (2026-12-26), Life read every frame: 32,847 Max Life, a use takes 24%, the Spirit's 54%.
TEST_CASE("Life swing: a frame's costs and Regain are all of the Life it began with") {
    Defences d = spellWith({}).defences;
    d.losses.clear();
    d.restores.clear();
    d.maxLife = d.unsealedLife = 1000.0;
    d.lifeRegenPerSecond = 0.0;
    d.lifeRegain = 15.0;
    d.lifeRegainAsRestoration = 0.0;
    d.lifeRegainInterval = 0.028;   // once a frame
    calc::LifeLoad load;
    load.casts = load.spiritCasts = 30.0;
    load.perCastShare = 24.0;
    load.spiritPerCastShare = 54.0;
    const std::vector<double> life = calc::lifeTimeline(d, load, 1.0, load, 0.0, 0.1, 30, 1.0);
    REQUIRE(life.size() == 3);
    CHECK(life[0] == Approx(220.0));                                 // 24% + 54%, not one of what the other leaves
    CHECK(life[1] == Approx(220.0 * 0.22 + 0.15 * 780.0));           // Regain of what was missing before the costs
    CHECK(life[2] == Approx(life[1] * 0.22 + 0.15 * (1000.0 - life[1])));
}

TEST_CASE("The Life swing with Restoration Skills averages what a long Life timeline does") {
    // 1 use a second takes 12% of current Life; Tonics of 686 of 1492 Life over 2 s, by hand at Low Life.
    Defences d;
    d.maxLife = d.unsealedLife = 1492.0;
    calc::LifeLoad load;
    load.casts = 1.0;
    load.perCastShare = 12.0;
    load.regains = false;
    calc::LifeLoad faster = load;
    faster.casts = 2.0;
    // Missing Life of 3000 s of the timeline without its first fifth, part by part as the cycle has it.
    const auto longRun = [&](const calc::LifeLoad& a, double secondsA, const calc::LifeLoad& b, double secondsB) {
        const int fps = 100;
        const auto life = calc::lifeTimeline(d, a, secondsA, b, secondsB, 3000.0, fps, secondsA);
        double sum = 0.0;
        for (std::size_t i = life.size() / 5; i < life.size(); ++i) sum += (d.maxLife - life[i]) / d.maxLife * 100.0;
        return sum / (life.size() - life.size() / 5);
    };
    const std::vector<std::vector<double>> recharges{{5.0}, {12.0}, {17.65}, {20.0}, {33.3}, {100.0}, {12.0, 20.0}, {20.0, 33.3}};
    for (const auto& set : recharges) {
        d.restorationSkills.clear();
        for (double every : set) d.restorationSkills.push_back({"Life Tonic", 686.0, 2.0, every, 1.0, 35.0});
        CAPTURE(set);
        CHECK(calc::lifeSwing(d, load).missingPercent == Approx(longRun(load, 4000.0, {}, 0.0)).margin(1.0));
        for (const auto& [secondsA, secondsB] : {std::pair{10.0, 8.0}, std::pair{4.3, 6.1}}) {
            const auto [a, b] = calc::lifeCycle(d, load, secondsA, faster, secondsB);
            CHECK((a.missingPercent * secondsA + b.missingPercent * secondsB) / (secondsA + secondsB)
                  == Approx(longRun(load, secondsA, faster, secondsB)).margin(1.0));
        }
    }
}

TEST_CASE("A Restoration Skill the Life swing never casts changes nothing") {
    Defences d;
    d.maxLife = d.unsealedLife = 1492.0;
    d.lifeRegenPerSecond = 40.0;
    calc::LifeLoad load;
    load.casts = 1.7;
    load.perCastShare = 3.0;
    load.regains = false;
    calc::LifeLoad other = load;
    other.casts = 2.3;
    const auto bare = calc::lifeSwing(d, load);
    const auto [bareA, bareB] = calc::lifeCycle(d, load, 0.96, other, 4.94);
    d.restorationSkills.push_back({"Compound Tonic", 686.0, 2.0, 16.7, 1.0, 35.0});
    const auto idle = calc::lifeSwing(d, load);
    const auto [idleA, idleB] = calc::lifeCycle(d, load, 0.96, other, 4.94);
    REQUIRE(bare.missingPercent > 0.0);
    CHECK(idle.missingPercent == bare.missingPercent);
    CHECK(idleA.missingPercent == bareA.missingPercent);
    CHECK(idleB.missingPercent == bareB.missingPercent);
    CHECK(idleB.consumedPerSecond == bareB.consumedPerSecond);
    // At Low Life it is cast, and heals.
    load.perCastShare = other.perCastShare = 30.0;
    const double healed = calc::lifeSwing(d, load).missingPercent;
    d.restorationSkills.clear();
    CHECK(healed < calc::lifeSwing(d, load).missingPercent);
}

TEST_CASE("Ice Pulse: part of the Mana Cost is Life") {
    const double all = spellWith({"Converts 100% of Mana Cost to Life Cost"}).lifeCostPerCast;
    REQUIRE(all > 0.0);
    const SkillDpsResult half = spellWith({"Converts 50% of Mana Cost to Life Cost"});
    CHECK(half.lifeCostPerCast == Approx(all / 2.0));
    CHECK(half.manaConsumedPerSecond == Approx(spellWith({}).manaConsumedPerSecond / 2.0));
    CHECK(spellWith({"Converts Spell Skills' Mana Cost to Life Cost"}).lifeCostPerCast == Approx(all));
}

TEST_CASE("Preparation: Max Energy Shield for the Mana consumed recently") {
    const SkillDpsResult r = spellWith({"Adds 1 Max Energy Shield for every 50 Mana consumed recently"}, {{"mana consumed recently", 1020.0}});
    CHECK(r.defences.maxEnergyShield == Approx(20.0));
    const SkillDpsResult own = spellWith({"Adds 1 Max Energy Shield for every 2 Mana consumed recently"});
    CHECK(own.defences.maxEnergyShield == Approx(std::floor(own.manaConsumedPerSecond * 4.0 / 2.0 + 1e-9)));
    CHECK(own.defences.maxEnergyShield > 0.0);
}

TEST_CASE("Ghost Slaughter: Fervor Rating becomes Life at Low Life") {
    const std::string line = "Consumes all Fervor Rating when at Low Life. Restores 0.5% Life for every Fervor Rating consumed. Interval: 4s.";
    const auto restore = [](const SkillDpsResult& r) { return r.defences.restores.empty() ? Defences::Restore{} : r.defences.restores[0]; };
    const SkillDpsResult healthy = spellWith({"Have Fervor", line}), low = spellWith({"Have Fervor", line}, nlohmann::json::object(), nullptr, {"low life"});
    CHECK(restore(healthy).need == "Low");
    CHECK(restore(healthy).amount == Approx(50.0));
    CHECK(healthy.uncappedDps == Approx(spellWith({"Have Fervor"}).uncappedDps));   // only hits bring it there
    CHECK(restore(low).need == "Time");
    CHECK(restore(low).interval == Approx(4.0));
    CHECK(spellWith({line}).defences.restores.empty());   // no Fervor
    // Gained 4 a hit, it is still filling when it is taken: less Critical Strike Rating.
    const std::string gain = "Gains 4 Fervor Rating when this skill hits an enemy";
    CHECK(spellWith({"Have Fervor", gain, line}, nlohmann::json::object(), nullptr, {"low life"}).critChance <
                                     spellWith({"Have Fervor", gain}, nlohmann::json::object(), nullptr, {"low life"}).critChance);
}

TEST_CASE("Obscure and Lich: Blur from casting, avoiding and the Energy Shield Charge") {
    const nlohmann::json obscure = {{"name", "Obscure"}, {"level", 20}};
    // Has Blur alone: 100 to 0 over 10 s, 50 on average. Obscure gives 15.25 every 6 s.
    CHECK(spellWith({"Has Blur"}).blurRating == Approx(50.0));
    CHECK(spellWith({"Has Blur"}, nlohmann::json::object(), obscure).blurCycle == Approx(100.0 / (10.0 - 15.25 / 6.0)));
    CHECK(spellWith({}, nlohmann::json::object(), obscure).blurRating == 0.0);   // nothing gives Blur itself
    // A hit a second, always avoided at most 60%: 3 Rating a second more.
    const double cycle = spellWith({"Has Blur", "+60% chance to avoid damage"}, {{"seconds between enemy hits", 1.0}}, obscure).blurCycle;
    CHECK(cycle == Approx(100.0 / (10.0 - 15.25 / 6.0 - 5.0 * 0.6)).epsilon(0.02));
    // The charge starts each time Magister's Dirge takes 40%, every 2 s: Blur is back at once when it ends.
    const std::string shield = "+1000 Max Energy Shield", lich = "Gains Blur when Energy Shield starts to Charge", lost = "At Full Energy Shield, loses 40% of Max Energy Shield";
    CHECK(spellWith({shield, lich}).blurRating == 0.0);   // full: it never starts
    CHECK(spellWith({shield, lich, lost}).blurRating == Approx(50.0));
    CHECK(spellWith({shield, lich}, {{"seconds between enemy hits", 4.0}}).blurCycle == Approx(12.0));   // a hit every 4 s: the third after 10 s
}

TEST_CASE("Interlocking Soul: Life for Summon Skills and Minions' attacks") {
    nlohmann::json build = {{"skills", {{"main", "Summon Spider Tank"}, {"active", {{{"name", "Summon Spider Tank"}, {"level", 20}}}}}},
                            {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Consumes 5% of Max Life when Minions attack", "Consumes 5% of Max Life when you use Summon Skills"}}}}}};
    const SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), build));
    REQUIRE(r.minionAttacksPerSecond > 0.0);
    CHECK(lossEvery(r.defences, "MinionAttack") == Approx(1.0 / r.minionAttacksPerSecond));
    CHECK(lossEvery(r.defences, "Summon") == 0.0);   // summoned once
    CHECK(r.defences.lifeLoss(1.0) == Approx(0.05 * r.defences.maxLife * r.minionAttacksPerSecond));
    build["config"]["vars"]["troop skill casts per second"] = 0.5;
    CHECK(lossEvery(calculateMainSkillDps(loadBuild(gameData(), build)).defences, "Summon") == Approx(2.0));
    // Fuel War with War triggers the skill, so you do not use it (owner's clip, 2027-01-01).
    build["items"][0]["lines"].push_back("Triggers the Main Summon Skill on the closest enemy within 20m every 0.2 s");
    CHECK(lossEvery(calculateMainSkillDps(loadBuild(gameData(), build)).defences, "Summon") == 0.0);
}

TEST_CASE("Defences from what you do and wear: Spell Burst, Terra, Origins, Enamor and others") {
    auto of = [](const std::vector<std::string>& lines, const nlohmann::json& vars = nlohmann::json::object()) { return spellWith(lines, vars).defences; };
    const std::string life = "+1000 Max Life", shield = "+1000 Max Energy Shield";
    // Tranquil Stir, Illusory Chimera: only on a build with Spell Burst.
    const std::string charging = "Regenerates 10% of Life per second when Spell Burst is charging", burst = "+2 to Max Spell Burst";
    CHECK(of({charging}).lifeRegenPerSecond == 0.0);
    const Defences bursting = of({charging, burst});
    CHECK(bursting.lifeRegenPerSecond == Approx(0.1 * bursting.maxLife));
    const std::string refills = "Restores 7% Energy Shield per second while Spell Burst is charging";
    CHECK(of({shield, refills, burst}).shieldRecovery(0.5) == Approx(70.0));
    CHECK(of({shield, refills}).shieldRecovery(0.5) == 0.0);
    // Torment, with what gives it.
    const std::string torment = "Restores 6% of Missing Life and Energy Shield when gaining Torment. Interval: 0.5 s";
    CHECK(of({torment}).lifeRecovery(0.5) == 0.0);
    const Defences tormented = of({torment, "Gains a stack of Torment when dealing Damage Over Time"});
    CHECK(tormented.lifeRecovery(0.5) == Approx(0.06 * 0.5 * tormented.maxLife / 0.5).epsilon(0.01));
    // Chaotic Ending, Dawn Break, Verdant Steps.
    auto immune = [](const Defences& d, const char* to) { return std::ranges::find(d.immunities, to) != d.immunities.end(); };
    const std::string freeze = "Immune to Freeze when Focus Blessing reaches max stacks";
    CHECK_FALSE(immune(of({freeze}), "Freeze"));
    CHECK(immune(of({freeze, "Gains 1 stack of Focus Blessing on hit"}), "Freeze"));
    CHECK_FALSE(immune(of({freeze, "Gains 1 stack of Focus Blessing on hit"}, {{"focus blessing", 1}}), "Freeze"));
    const std::string fervent = "Immune to Trauma while Fervor is active";
    CHECK_FALSE(immune(of({fervent}), "Trauma"));
    CHECK(immune(of({fervent, "Gains Fervor when there are enemies Nearby"}), "Trauma"));
    const std::string origins = "When simultaneously affected by Origin of Rock and Origin of Erosion, you and your Minions are immune to Wilt and Trauma";
    auto magi = [&](std::vector<const char*> summons) {
        nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}}}, {"passive", nlohmann::json::array()}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {origins}}}}}};
        for (const char* s : summons) build["skills"]["passive"].push_back({{"name", s}, {"level", 20}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    };
    CHECK_FALSE(immune(magi({"Summon Rock Magus"}), "Wilt"));
    CHECK(immune(magi({"Summon Rock Magus", "Summon Erosion Magus"}), "Wilt"));
    // Enamor: the slot a Defensive Skill is in.
    auto slot = [&](const char* where) {
        nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}, {{"name", "Bubble Shield"}}}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {std::string("When a Defensive Skill is equipped in the ") + where + " slot, +20% Elemental Resistance"}}}}}};
        build["skills"]["active"][1]["name"] = "Frost Shield";
        return calculateDefences(loadBuild(gameData(), build)).lightning.total;
    };
    CHECK(slot("second") == Approx(slot("third") + 20.0));
    // Webbed Arcane Headscarf: in place of the Barrier's 50%.
    const std::string gains = "Gains Barrier while standing still. Interval: 0.5 s.", web = "When Max Life is higher than 1800 , creates a Barrier that aborbs 63% damage";
    CHECK(of({gains, web}).barrierAbsorption == Approx(0.5));
    CHECK(of({gains, web, life}).barrierAbsorption == Approx(0.63));
    // Over many hits a Barrier that comes back by itself does so once it is gone. The Headscarf's breaks after some hits at a low
    // Energy Shield, so a new one comes sooner than when it lasts until it is used up.
    const Defences back = of({gains, life});
    CHECK(back.barrierEvery == Approx(0.5));
    CHECK(of({"Gains Barrier every 1s"}).barrierEvery == Approx(1.0));
    CHECK(of({"100% chance to gain a Barrier for every 5 m you move"}).barrierEvery == 0.0);
    auto repeated = [](Defences d, double every, double breaks, double below) {
        d.enemyHitEvery = 1.0, d.barrierEvery = every, d.barrierBreaks = breaks, d.barrierBreaksBelow = below;
        return hitSurvival(d).repeated;
    };
    CHECK(repeated(back, 0.5, 0, 0) > repeated(back, 0, 0, 0));
    CHECK(repeated(back, 0, 1, 5000) <= repeated(back, 0, 0, 0));
    CHECK(repeated(back, 0.5, 1, 5000) >= repeated(back, 0.5, 0, 0));
    CHECK(repeated(back, 0, 1, 0) == Approx(repeated(back, 0, 0, 0)));   // the Energy Shield is not under 0
    const Defences breaks = of({gains, "When the Energy Shield is lower than (2000–4000) , Barrier breaks after blocking Hit Damage (2–6) times"});
    CHECK(breaks.barrierBreaks == 6.0);
    CHECK(breaks.barrierBreaksBelow == 4000.0);
    // Piece for the Crown: Lucky Evading, its limit 10 lower.
    const std::string crown = "While having Extremity, gains Lucky Evading and -10% Evade Upper Limit when dealing Max Damage. Lasts 8s";
    CHECK(of({"+200000 Evasion"}).evadeChance == Approx(0.75));
    CHECK(of({"+200000 Evasion", crown}).evadeChance == Approx(1.0 - 0.35 * 0.35));
    CHECK(of({crown}).evadeChance == Approx(of({}).evadeChance));
    // Ancestral Hate: Energy Shield Regain Interval's additional bonuses on Life's, 65% at most.
    const std::string hate = "[Ancestral Hate] Additional bonuses to Energy Shield Regain Interval also apply to Life Regain Interval, up to -65%";
    CHECK(of({"-40% additional Energy Shield Regain Interval"}).lifeRegainInterval == Approx(0.5));
    CHECK(of({hate, "-40% additional Energy Shield Regain Interval"}).lifeRegainInterval == Approx(0.3));
    CHECK(of({hate, "-90% additional Energy Shield Regain Interval"}).lifeRegainInterval == Approx(0.175));
    // The bonuses to both intervals count again (a player's sheet, owner 2026-12-26: 0.028 s, its Hero Memories x0.42).
    CHECK(of({hate, "-50% additional Regain Interval", "-16% additional Regain Interval"}).lifeRegainInterval == Approx(0.5 * 0.42 * 0.42));
    CHECK(of({hate, "-50% additional Regain Interval", "-16% additional Regain Interval"}).shieldRegainInterval == Approx(0.21));
    // Regain fires once a frame (1/30 s) at most: a shorter interval shows on the sheet and is wasted (owner, 2026-12-26).
    CHECK(of({"-98% additional Regain Interval"}).lifeRegainInterval == Approx(0.01));
    CHECK(regainSeconds(0.01) == Approx(1.0 / 30.0));
    CHECK(regainSeconds(0.05) == Approx(0.05));
    CHECK(of({"+20% Life Regain", "-98% additional Regain Interval"}).lifeRecovery(0.5) ==
          Approx(of({"+20% Life Regain", "-90% additional Regain Interval"}).lifeRecovery(0.5) * 1.5));
    // Divine Ember.
    const std::string ember = "You cannot restore Life or Mana if you have gained Agility Blessing recently";
    CHECK_FALSE(of({ember}).cannotRestoreLife);
    CHECK(of({ember, "Gains 1 stack of Agility Blessing on hit"}).cannotRestoreLife);
    // Breakthrough: Adaptive Armor counts the follower's other skills, not its Frost Shield nor yours (owner, 2026-12-25).
    auto adaptive = [&](std::vector<const char*> others) {
        nlohmann::json lines = nlohmann::json::array(), skills = nlohmann::json::array({{{"name", "Origin Tartarus: Frost Shield III"}, {"tempered", "Breakthrough"}}});
        for (const std::string type : {"Cold", "Fire", "Lightning", "Erosion"})
            lines.push_back("For each " + type + " Skill, grants +10% Max " + type + " Resistance to you and causes you to take -5% additional " + type + " Damage");
        for (std::size_t i = 1; i < others.size(); ++i) skills.push_back({{"name", others[i]}});
        nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}}}}},
                                {"follower", {{"name", "Test Follower"}, {"player_lines", lines}, {"skills", skills}}}};
        if (!others.empty()) build["follower"]["innate"] = {{"name", others[0]}};
        return calculateDefences(loadBuild(gameData(), build));
    };
    const Defences alone = adaptive({}), twoCold = adaptive({"Tartarus: Ice Lances III", "Tartarus: Frost Terra III"}),
                   mixed = adaptive({"Tartarus: Ice Lances III", "Tartarus: Black Hole III"});
    CHECK(alone.cold.max == 60.0);
    CHECK(alone.lightning.max == 60.0);
    CHECK(twoCold.cold.max == 80.0);
    CHECK(twoCold.fire.max == 60.0);
    CHECK(twoCold.coldEhp.taken == Approx(0.9 * alone.coldEhp.taken));
    CHECK(twoCold.fireEhp.taken == Approx(alone.fireEhp.taken));
    CHECK(mixed.cold.max == 70.0);
    CHECK(mixed.erosion.max == 70.0);
    CHECK(mixed.erosionEhp.taken == Approx(0.95 * alone.erosionEhp.taken));
    // Iris in Vigilant.
    auto vigilant = [&](bool in) {
        nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"While in Vigilant, Iris -36% additional damage taken"}}}}},
                                {"config", {{"flags", nlohmann::json::array()}}}};
        if (in) build["config"]["flags"].push_back("in vigilant");
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences.physicalEhp.taken;
    };
    CHECK(vigilant(true) == Approx(0.64 * vigilant(false)));
    // Mind Control: 0.5% of Max Life a second for its link.
    nlohmann::json mind = {{"skills", {{"main", "Mind Control"}, {"active", {{{"name", "Mind Control"}, {"level", 20}}}}}}};
    const Defences linked = calculateMainSkillDps(loadBuild(gameData(), mind)).defences;
    CHECK(linked.lifeRecovery(0.5) == Approx(0.005 * linked.maxLife));
    // Beneath the Styx: with an excess stack of Min Channeled Stacks.
    const std::string styx = "Immune to Trauma, Ignite, and Wilt when there are at least 1 excess stack(s) of Min Channeled Stacks";
    auto channelled = [&](const char* min) {
        nlohmann::json build = mind;
        build["items"] = nlohmann::json::array({{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {styx, min}}}});
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences;
    };
    CHECK(immune(channelled("Min Channeled Stacks +30"), "Wilt"));
    CHECK_FALSE(immune(channelled("Min Channeled Stacks +0"), "Wilt"));
    // Thornfield: 20% of Max Life and Energy Shield every second, True Damage; only while it is used.
    nlohmann::json thorns = {{"skills", {{"main", "Thornfield"}, {"active", {{{"name", "Thornfield"}, {"level", 20}}}}}},
                             {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {shield}}}}}};
    const Defences field = calculateMainSkillDps(loadBuild(gameData(), thorns)).defences;
    REQUIRE(field.losses.size() == 1);
    CHECK(field.losses[0].of == Defences::Loss::Of::MaxPools);
    CHECK(field.losses[0].amount == 20.0);
    CHECK(field.losses[0].every == 1.0);
    Defences taking = field;
    taking.enemyHitEvery = 1.0;
    Defences spared = taking;
    spared.losses.clear();
    CHECK(hitSurvival(taking).repeated < hitSurvival(spared).repeated);
}

TEST_CASE("Defences that grow with what you use: channelled stacks, Mobility Skills, Combo Finishers, Blocks, Movement Speed") {
    auto run = [](const char* skill, const std::vector<std::string>& lines, const nlohmann::json& active = nlohmann::json::array(), bool jumps = true) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        for (const auto& a : active) build["skills"]["active"].push_back(a);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        if (!jumps) build["config"]["flags_off"] = nlohmann::json::array({"used mobility skill recently"});
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    // Wind Barrier: at 5 stacks held, at most 8; nothing without channelling.
    const std::string wind = "When the supported skill is channeled, +2% chance to avoid damage for every channeled stack, up to 8 time(s)";
    CHECK(run("Test Channel", {wind}).defences.avoidChance == Approx(0.10));
    CHECK(run("Test Channel", {wind, "+5 Max Channeled Stacks"}).defences.avoidChance == Approx(0.16));
    CHECK(run("Test Beam", {wind}).defences.avoidChance == Approx(0.06));   // (1 + 5) / 2 on average
    CHECK(run("Test Strike", {wind}).defences.avoidChance == 0.0);
    // Emergency Avoidance: one use in 4 s holds a stack, a Mobility main skill all 4.
    const std::string flee = "Gains a stack of buff when you use the supported skill: 10% Evasion per stack of buffs", evasion = "+10000 Evasion";
    const nlohmann::json leap = nlohmann::json::array({{{"name", "Test Leap"}}});
    const double still = run("Test Strike", {evasion}).defences.evasion;
    CHECK(run("Test Strike", {evasion, flee}, leap).defences.evasion == Approx(1.1 * still));
    CHECK(run("Test Strike", {evasion, flee}, leap, false).defences.evasion == Approx(still));
    CHECK(run("Test Strike", {evasion, flee}).defences.evasion == Approx(still));
    CHECK(run("Test Leap", {evasion, flee}).defences.evasion == Approx(1.4 * still));
    // Vajra Handguards: one attack of a combo's three is the Finisher.
    const std::string vajra = "+15% Life Regain and Shield Regain for Combo Finishers";
    CHECK(run("Test Combo", {vajra}).defences.lifeRegain == Approx(5.0));
    CHECK(run("Test Combo", {vajra}).defences.shieldRegain == Approx(5.0));
    CHECK(run("Test Strike", {vajra}).defences.lifeRegain == 0.0);
    // Arcane Shield: the Block Chance's share of 500 at each hit, lowered as a Physical hit; only in hits over time.
    const std::string life = "+20000 Max Life", block = "+50% Attack and Spell Block Chance", hurts = "You take 500 Secondary Physical Damage when Blocking";
    auto survived = [&](const std::vector<std::string>& lines) {
        Defences d = run("Test Strike", lines).defences;
        d.enemyHitEvery = 1.0;
        return hitSurvival(d).repeated;
    };
    CHECK(survived({life, block, hurts}) < survived({life, block}));
    CHECK(survived({life, hurts}) == Approx(survived({life})));
    // The follower's Life Tonic.
    CHECK(run("Test Strike", {"Restores 3% Max Life per second while the skill lasts"}).defences.lifeRecovery(0.5) ==
          Approx(0.03 * run("Test Strike", {}).defences.maxLife));
    // Red Shoes of Cruelty: +100% Movement Speed is 8% of both pools a second and +38% damage; capped at 15% and 75%.
    const std::string shoes = "[Red Shoes of Cruelty] While Main Terra Skill is active, takes True Damage equal to a percentage of Max Life and Energy Shield. "
                              "This percentage equals 8% of Movement Speed bonus, up to 15%";
    const std::string harder = "While Main Terra Skill is active, additionally increases the damage taken by enemies within the Terra Skill Area by a percentage "
                               "that equals 38% of Movement Speed bonus, up to 75%";
    const double terra = run("Test Terra", {"+100% Movement Speed"}).dps;
    const SkillDpsResult running = run("Test Terra", {shoes, harder, "+100% Movement Speed"});
    REQUIRE(terra > 0.0);
    CHECK(running.dps == Approx(1.38 * terra));
    REQUIRE(running.defences.losses.size() == 1);
    CHECK(running.defences.losses[0].amount == Approx(8.0));
    CHECK(running.defences.losses[0].of == Defences::Loss::Of::MaxPools);
    CHECK(run("Test Terra", {shoes, harder, "+300% Movement Speed"}).dps == Approx(1.75 * terra));
    CHECK(run("Test Terra", {shoes, harder, "+300% Movement Speed"}).defences.losses.at(0).amount == Approx(15.0));
    CHECK(run("Test Strike", {shoes, harder, "+100% Movement Speed"}).defences.losses.empty());
}

TEST_CASE("Alloy Covenant and United Stand: a share of the troops' Regain is yours; a support's Evasion reaches you") {
    const std::string theirs = "+20% Life Regain and Energy Shield Regain for Minions",
                      yours = "20% of the Life and Energy Shield Regain Effect of Synthetic Troop Minions is also applied to you";
    auto regain = [](const char* skill, const std::vector<std::string>& lines) {
        nlohmann::json build = {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}}}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}}};
        const Defences d = calculateMainSkillDps(loadBuild(gameData(), build)).defences;
        CHECK(d.lifeRegain == Approx(d.shieldRegain));
        return d.lifeRegain;
    };
    CHECK(regain("Summon Machine Guard", {theirs}) == 0.0);
    CHECK(regain("Summon Machine Guard", {theirs, yours}) == Approx(4.0));
    CHECK(regain("Chain Lightning", {theirs, yours}) == 0.0);
    // Emergency Avoidance as a support, on the Mobility Skill cast every 4 s.
    auto evasion = [](bool supported) {
        nlohmann::json blink = {{"name", "Blink"}, {"level", 20}};
        if (supported) blink["supports"] = {{{"name", "Emergency Avoidance"}, {"level", 20}}};
        nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}, blink}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+10000 Evasion"}}}}}};
        return calculateMainSkillDps(loadBuild(gameData(), build)).defences.evasion;
    };
    CHECK(evasion(true) > evasion(false) * 1.04);
    CHECK(evasion(true) < evasion(false) * 1.07);
}

TEST_CASE("Deflection from every source, and what keeps a hit from using it up, by the time between two enemy hits") {
    const std::string evasion = "+100000000 Evasion", onEvade = "Gains max stacks of Deflection on Evade", hurt = "Gains 1 stack(s) of Deflection every 0.5 s if you have been hit recently";
    auto every = [](const std::vector<std::string>& lines, double seconds, nlohmann::json vars = nlohmann::json::object()) {
        vars["seconds between enemy hits"] = seconds;
        return defencesWith(lines, vars);
    };
    // On Evade: 75% of the hits that land come after an evade, whatever their pace.
    CHECK(every({evasion, onEvade}, 1).deflectionHeld == Approx(3.0));
    CHECK(every({evasion, onEvade}, 1).fireEhp.attackEhp == Approx(defencesWith({evasion, onEvade}).fireEhp.attackEhp));
    // Hits over time are as big as they are on average (owner, 2027-01-02): the spells' here, 75% of them evaded too.
    CHECK(every({evasion, onEvade}, 1).averagedHits == Approx(0.25 * (1 - 0.06 * 3.0)));
    // Adaptive Defense: a stack each 0.5 s while hits come within 4 s; nothing without the Config's seconds.
    CHECK(every({hurt}, 1).averagedHits == Approx(1 - 0.12));
    CHECK(every({hurt}, 3).averagedHits == Approx(1 - 0.24));
    CHECK(every({hurt}, 5).averagedHits == Approx(1.0));
    CHECK(defencesWith({hurt}).averagedHits == 1.0);
    CHECK(every({hurt}, 1).fireEhp.maxHit == Approx(every({}, 1).fireEhp.maxHit));
    CHECK(hitSurvival(every({hurt, "+20000 Max Life"}, 1)).repeated > hitSurvival(every({"+20000 Max Life"}, 1)).repeated);
    // Master Escapist: max when no hit came for 4 s.
    const std::string calm = "Gains max stacks of Deflection if you haven't been hit recently";
    CHECK(every({calm, "+1 Max Deflection stacks"}, 5).averagedHits == Approx(1 - 0.30));
    CHECK(every({calm}, 2).averagedHits == Approx(1.0));
    // Moving: 6.5 m a second, only while you move.
    CHECK(every({"For every 5 m moved, gains 1 stack(s) of Deflection"}, 1).averagedHits == 1.0);
    // Into the Night: hits leave it, it lasts 3 s.
    CHECK(every({evasion, onEvade, "+2 to Max Deflection", "Deflection is no longer consumed when hit, but Deflection now only lasts for 3s"}, 1).deflectionHeld ==
          Approx(4.5 / (1 - 0.25 * 2.0 / 3.0)));
    // 10 stacks of Agility Blessing in its place, every 3 s: more often than a hit lands.
    // The follower's Emergency Evasion: a stack every so many seconds, so each second hit meets one here.
    CHECK(every({"Gains 1 stack(s) of Deflection every 4 s"}, 2).averagedHits == Approx(1 - 0.03));
    // Kismet: Evasion for the stacks held, 3 on average, or as many as the Config says.
    const std::string kismet = "+8% Evasion for every 1 stack of Deflection";
    const std::vector<std::string> some = {"+1000 Evasion", hurt};
    CHECK(every({"+1000 Evasion", hurt, kismet}, 3).evasion == Approx(every(some, 3).evasion * (1 + 0.08 * every(some, 3).deflectionHeld)));
    CHECK(every({"+1000 Evasion", hurt, kismet}, 3, {{"stack of deflection", 2}}).evasion == Approx(every(some, 3).evasion * 1.16));
    const std::string agile = "When hit while having at least 10 stack(s) of Agility Blessing, consumes 10 stack(s) of Agility Blessing instead of losing Deflection. Interval: 3 s";
    CHECK(every({evasion, onEvade, agile, "+10 to Max Agility Blessing Stacks"}, 1, {{"agility blessing", 10}}).deflectionHeld == Approx(4.0));
    CHECK(every({evasion, onEvade, agile, "+10 to Max Agility Blessing Stacks"}, 1, {{"agility blessing", 9}}).deflectionHeld == Approx(3.0));
    // Falling Stars: as many hits each 4 s as stacks of Agility Blessing devoured.
    const std::string stars = "After a stack of Agility Blessing is devoured, the next certain instances of Hit Damage taken do not lose Deflection. +1 to the number of instances "
                              "for every 1 stack of Agility Blessing devoured",
                      god = "The new god is devouring Six Gods' blessings";
    CHECK(every({evasion, onEvade, stars, god, "Gains 1 stack of Agility Blessing on hit"}, 1).deflectionHeld == Approx(4.0));
    CHECK(every({evasion, onEvade, stars, god}, 1).deflectionHeld == Approx(3.0));
}

TEST_CASE("Thrill Barrier and Hardened Barrier, and the immunity after a Restoration Skill") {
    auto run = [](const std::vector<std::string>& lines, const nlohmann::json& flags = nlohmann::json::array(), bool numbed = false) {
        nlohmann::json build = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}}}}},
                                {"items", {{{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}}}},
                                {"config", {{"flags", flags}}}};
        if (numbed) build["follower"] = {{"name", "Test Follower"}, {"ailments", {"Numbed"}}};
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const std::string chimera = "Gains Thrill Barrier and Hardened Barrier simultaneously for 5 s when gaining Barrier";
    const double plain = run({}).hitDps;
    CHECK(run({chimera}).hitDps == Approx(plain));
    CHECK(run({chimera}, {"barrier is active"}).hitDps == Approx(1.2 * plain));   // Lightning
    CHECK(run({"+20% chance to gain Hardened Barrier when suffering a Severe Injury. Lasts for 4 s"}, {"hardened barrier is active"}).hitDps == Approx(plain));
    // By chance, on hits that inflict an Elemental Ailment.
    const std::string thrill = "+20% chance to gain a 4 s Thrill Barrier upon inflicting Elemental Ailments";
    CHECK(run({thrill}).hitDps == Approx(plain));
    const SkillDpsResult base = run({}, nlohmann::json::array(), true), up = run({thrill}, nlohmann::json::array(), true);
    CHECK(up.hitDps == Approx(base.hitDps * (1 + 0.2 * (1 - std::pow(0.8, 4 * base.castsPerSecond * base.hitsPerCast)))));
    // Precise: Harmony on Life Tonic.
    nlohmann::json tonic = {{"skills", {{"main", "Chain Lightning"}, {"active", {{{"name", "Chain Lightning"}}, {{"name", "Life Tonic"}, {"level", 20}}}}}}};
    CHECK(calculateMainSkillDps(loadBuild(gameData(), tonic)).defences.immunities.empty());
    tonic["skills"]["active"][1]["supports"] = {{{"name", "Precise: Harmony"}, {"level", 20}}};
    const auto immune = calculateMainSkillDps(loadBuild(gameData(), tonic)).defences.immunities;
    REQUIRE(immune.size() == 1);
    CHECK(immune[0] == "Elemental Ailments (for 4 s after Life Tonic)");
}

TEST_CASE("A source of a Barrier turns damage lines on too, unless Config switches Barrier off (owner, 2026-12-25)") {
    auto run = [](const std::vector<std::string>& lines, bool off = false) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Strike";
        build["skills"]["active"][0]["name"] = "Test Strike";
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        if (off) build["config"]["flags_off"] = {"barrier is active"};
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const std::string moves = "100% chance to gain a Barrier for every 5 m you move", more = "+20% additional damage while Barrier is active",
                      chimera = "Gains Thrill Barrier and Hardened Barrier simultaneously for 5 s when gaining Barrier";
    const double plain = run({}).hitDps;
    CHECK(run({more}).hitDps == Approx(plain));
    CHECK(run({more, moves}).hitDps == Approx(1.2 * plain));
    CHECK(run({chimera, moves}).hitDps == Approx(1.2 * plain));
    CHECK(run({more, "(16–20)% chance to gain a Barrier on defeat"}).hitDps == Approx(plain));
    CHECK(run({more, "Every 5 time(s) the supported skill is used, gains a Barrier if there's no Barrier. Interval: 6 s"}).hitDps == Approx(1.2 * plain));   // Guard
    // Switched off, it is gone from the defences as well.
    CHECK(run({more, moves}, true).hitDps == Approx(plain));
    CHECK(run({moves}).defences.barrierShield > 0.0);
    CHECK(run({moves}, true).defences.barrierShield == 0.0);
    // Tenacity Blessing gained each second with a Barrier.
    const std::string tenacity = "Gains 1 stack(s) of Tenacity Blessing every 1 s when having Barrier";
    CHECK(run({tenacity, moves}).defences.physicalEhp.taken < run({moves}).defences.physicalEhp.taken);
    CHECK(run({tenacity}).defences.physicalEhp.taken == Approx(run({}).defences.physicalEhp.taken));
}

TEST_CASE("Lines while a Defensive Skill is up and per evaded hit (coverage, 2026-12-29)") {
    const auto run = [](bool shield, std::vector<std::string> lines, nlohmann::json vars = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"] = {{"main", "Berserking Blade"}, {"active", {{{"name", "Berserking Blade"}, {"level", 20}}}}};
        if (shield) build["skills"]["active"].push_back({{"name", "Frost Shield"}, {"level", 20}});
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", lines}});
        for (const auto& [k, v] : vars.items()) build["config"]["vars"][k] = v;
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const char* evasion = "+10000 Evasion while a Defensive Skill Effect is active";
    const double plain = run(true, {}).defences.evasion, with = run(true, {evasion}).defences.evasion;
    CHECK(with > plain + 1000.0);
    CHECK(run(false, {evasion}).defences.evasion == Approx(run(false, {}).defences.evasion));
    // An Illusory Chimera: no hits by default, so nothing evaded; hit twice a second, 5 are evaded within the 60 s.
    const char* chimera = "-5% Physique and +10% additional damage (multiplies) for every 1 Evasion(s) in the last 60s. Stacks up to 5 times";
    const double base = run(false, {"+20000 Evasion"}).dps;
    CHECK(run(false, {"+20000 Evasion", chimera}).dps == Approx(base));
    CHECK(run(false, {"+20000 Evasion", chimera}, {{"seconds between enemy hits", 0.5}}).dps == Approx(base * std::pow(1.1, 5)));
}
