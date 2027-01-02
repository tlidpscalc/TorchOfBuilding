// Build tests: ailments and damage over time (Ignite, Wilt, Frostbite, Numbed, Affliction, Reaping, Deterioration, Ill Omen).
#include "build_fixtures.h"

using namespace tob;
using namespace buildtest;
using Catch::Approx;

TEST_CASE("Wilt stacks are limited by hit rate and scale with damage over time") {
    // 1.8 hits/s x 100% chance x 1.5 s = 2.7 stacks of 20 erosion per second, x0.7 for 30% resistance.
    SkillDpsResult r = withLines({"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"});
    CHECK(ailmentDps(r, "wilt") == Approx(20 * 2.7 * 0.7));
    CHECK(r.dps == Approx(r.hitDps + 20 * 2.7 * 0.7));

    // Chance above 100% does nothing; "+50% Damage Over Time" is increased damage for the ailment only.
    SkillDpsResult more = withLines({"Adds 10 - 30 Base Wilt Damage", "+150% Wilt chance", "+50% Damage Over Time"});
    CHECK(ailmentDps(more, "wilt") == Approx(20 * 2.7 * 0.7 * 1.5));
    CHECK(more.hitDps == Approx(r.hitDps));

    // Wilt Duration adds to Ailment Duration for Wilt only (owner): +50% + 50% doubles the stacks.
    CHECK(ailmentDps(withLines({"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", "+50% Wilt Duration",
                                "+50% Ailment Duration"}), "wilt") == Approx(20 * 5.4 * 0.7));
    CHECK(ailmentDps(withLines({"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", "+100% Ignite Duration"}),
                     "wilt") == Approx(20 * 2.7 * 0.7));
}

TEST_CASE("Ailments the main skill inflicts count for every type of Ailment the enemy has (Dirty Tricks)") {
    // Girth, 2026-11-01: his own Wilt and Trauma were left out; only follower and Config ailments counted.
    const char* dirty = "Upon inflicting damage, +12% additional Hit Damage (multiplies) for every type of Ailment the enemy has";
    const double plain = withLines({}).hitDps;
    CHECK(withLines({dirty}).hitDps == Approx(plain));
    CHECK(withLines({dirty, "Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"}).hitDps == Approx(plain * 1.12));
    CHECK(withLines({dirty, "Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", "Adds 10 - 30 Base Trauma Damage",
                     "+100% Trauma chance"}).hitDps == Approx(plain * 1.12 * 1.12));
    // A chance with no base damage inflicts nothing.
    CHECK(withLines({dirty, "+100% Wilt chance"}).hitDps == Approx(plain));
}

TEST_CASE("Config: the enemy's ailment switches put the ailment on it") {
    // Owner, 2026-12-30: "Enemy is Numbed" did nothing on a build that does not Numb.
    const char* dirty = "Upon inflicting damage, +12% additional Hit Damage (multiplies) for every type of Ailment the enemy has";
    auto run = [&](nlohmann::json config, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json gloves = {{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) gloves["lines"].push_back(l);
        build["items"].push_back(gloves);
        build["config"].update(config, true);
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    for (const char* flag : {"numbed", "ignited", "wilted", "traumatized", "frostbitten", "frozen"}) {
        INFO(flag);
        const nlohmann::json on = {{"flags", {flag}}};
        CHECK(run(on, {dirty}) == Approx(run(on, {}) * 1.12));
    }
    const nlohmann::json stacks = {{"vars", {{"numbed stacks", 3}}}};
    CHECK(run(stacks, {dirty}) == Approx(run(stacks, {}) * 1.12));
    const nlohmann::json off = {{"flags_off", {"frostbitten"}}};
    CHECK(run(off, {dirty, "+100% chance to inflict Frostbite"}) == Approx(run(off, {})));
    // Each stack +5% Lightning Damage taken, from one stack on; switched off, High Voltage does not Numb.
    auto lightning = [](nlohmann::json config, bool highVoltage) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Thunder Spike";
        build["skills"]["active"] = {{{"name", "Thunder Spike"}, {"supports", nlohmann::json::array()}}};
        if (highVoltage) build["skills"]["active"][0]["supports"].push_back({{"name", "High Voltage"}, {"level", 20}});
        build["config"].update(config, true);
        const SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), build));
        return std::ranges::find(r.enemyAilments, "Numbed") != r.enemyAilments.end();
    };
    CHECK(lightning(nlohmann::json::object(), true));
    CHECK_FALSE(lightning({{"flags_off", {"numbed"}}}, true));
    CHECK(lightning({{"flags_off", {"numbed"}}, {"vars", {{"numbed stacks", 4}}}}, true));   // a count set wins over the switch
}

TEST_CASE("The Config tab's ailment switches show what the build puts on the enemy") {
    // What the calculation gives the tab for each option the build does not set (owner, 2026-12-30).
    auto shown = [](const GameData& data, const nlohmann::json& build) {
        std::set<std::string> names;
        std::map<std::string, double> values;
        const ConfigReadLog log(names, &values);
        calculateMainSkillDps(loadBuild(data, build));
        return values;
    };
    auto value = [](const std::map<std::string, double>& values, const char* name) {
        const auto it = values.find(name);
        return it == values.end() ? 0.0 : it->second;
    };
    for (const bool support : {false, true}) {
        INFO("High Voltage: " << support);
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json supports = nlohmann::json::array();
        if (support) supports.push_back({{"name", "High Voltage"}, {"level", 20}});
        build["skills"]["active"] = {{{"name", "Berserking Blade"}}};
        build["skills"]["main"] = "Berserking Blade";
        build["skills"]["passive"].push_back({{"name", "Summon Thunder Magus"}, {"level", 20}, {"supports", supports}});
        const auto values = shown(gameData(), build);
        CHECK(value(values, "numbed") == (support ? 1.0 : 0.0));
        CHECK(value(values, "numbed stacks") == (support ? 1.0 : 0.0));
    }
    const std::pair<const char*, const char*> kinds[] = {{"wilted", "Wilt"}, {"traumatized", "Trauma"}, {"ignited", "Ignite"}};
    for (const auto& [flag, ailment] : kinds) {
        INFO(flag);
        nlohmann::json build = attackBuild(false, false);
        CHECK(value(shown(attackData(), build), flag) == 0.0);
        nlohmann::json gloves = {{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", nlohmann::json::array()}};
        gloves["lines"].push_back(std::string("+100% ") + ailment + " chance");
        gloves["lines"].push_back(std::string("Adds 10 - 30 Base ") + ailment + " Damage");
        build["items"].push_back(gloves);
        CHECK(value(shown(attackData(), build), flag) == 1.0);
    }
}

TEST_CASE("High Voltage Numbs with any Lightning in the hit: flat, the weapon's or gained (2027-01-02)") {
    // A player's report: Ice Shot with flat Elemental Damage. Its own Physical is all Cold.
    auto numbs = [](bool main, const char* line, const char* weaponLine = nullptr, bool support = true) {
        nlohmann::json build = attackBuild(false, false);
        build["items"][0]["type"] = "Bow";
        if (weaponLine) build["items"][0]["lines"].push_back(weaponLine);
        nlohmann::json shot = {{"name", "Ice Shot"}, {"level", 20}, {"supports", nlohmann::json::array()}};
        if (support) shot["supports"].push_back({{"name", "High Voltage"}, {"level", 20}});
        build["skills"]["active"] = nlohmann::json::array();
        if (!main) build["skills"]["active"].push_back({{"name", "Shadow Shot"}, {"level", 20}});
        build["skills"]["active"].push_back(shot);
        build["skills"]["main"] = main ? "Ice Shot" : "Shadow Shot";
        if (line) build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {line}}});
        const SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), build));
        return std::ranges::find(r.enemyAilments, "Numbed") != r.enemyAilments.end();
    };
    for (const bool main : {true, false}) {
        INFO("main: " << main);
        CHECK_FALSE(numbs(main, nullptr));
        CHECK(numbs(main, "Adds 5 - 5 Lightning Damage to Attacks"));
        CHECK_FALSE(numbs(main, "Adds 5 - 5 Lightning Damage to Spells"));
        CHECK_FALSE(numbs(main, "Adds 5 - 5 Fire Damage to Attacks"));
        CHECK(numbs(main, nullptr, "Adds 5 - 5 Lightning Damage to the gear"));
        CHECK(numbs(main, "Adds 10% of Physical Damage as Lightning Damage"));
        CHECK_FALSE(numbs(main, "Adds 5 - 5 Lightning Damage to Attacks", nullptr, false));
    }
}

TEST_CASE("High Voltage on a Thunder Magus puts Numbed on the dummy") {
    // A player's report, 2026-12-30: "Inflicts Numbed when the supported skill deals Hit Lightning Damage", with the Magus in
    // a passive slot and another main skill, and with the Magus' own damage worked out.
    auto run = [](const char* magus, const char* slots, bool main, bool support, bool enabled = true) {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json supports = nlohmann::json::array();
        if (support) supports.push_back({{"name", "High Voltage"}, {"level", 20}});
        const nlohmann::json slot = {{"name", magus}, {"level", 20}, {"enabled", enabled}, {"supports", supports}};
        build["skills"]["active"] = {{{"name", main ? magus : "Berserking Blade"}}};
        if (main) build["skills"]["active"][0] = slot;
        else build["skills"][slots].push_back(slot);
        build["skills"]["main"] = main ? magus : "Berserking Blade";
        const SkillDpsResult r = calculateMainSkillDps(loadBuild(gameData(), build));
        return std::pair{std::ranges::find(r.enemyAilments, "Numbed") != r.enemyAilments.end(), r.dps};
    };
    const char* thunder = "Summon Thunder Magus";
    for (const char* slots : {"passive", "active"}) {
        INFO(slots);
        CHECK(run(thunder, slots, false, true).first);
        CHECK_FALSE(run(thunder, slots, false, false).first);
    }
    CHECK_FALSE(run(thunder, "passive", false, true, false).first);
    CHECK_FALSE(run("Summon Frost Magus", "passive", false, true).first);   // no Lightning hits
    // The Magus itself: +16% additional Lightning Damage and one stack's +5%.
    const auto plain = run(thunder, "active", true, false), numbs = run(thunder, "active", true, true);
    CHECK(numbs.first);
    REQUIRE(plain.second > 0.0);
    CHECK(numbs.second == Approx(plain.second * 1.16 * 1.05).epsilon(1e-4));
}

TEST_CASE("Ailment Termination counts every ailment type but Freeze; Dirty Tricks counts Freeze") {
    // Owner's dummy runs, 2026-11-08 (asdasd): Ailment Termination x1.09 with Frostbite alone and x1.094 with
    // Frostbite + Freeze; Dirty Tricks x1.246 with both (two of its 12.72% steps).
    const char* termination = "+10% additional damage for every type of Ailment on enemy (multiplies)";
    const char* dirty = "Upon inflicting damage, +12% additional Hit Damage (multiplies) for every type of Ailment the enemy has";
    CHECK(parseModLine(termination).mods.at(0).per->var == "ailment types without freeze");
    auto run = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        nlohmann::json gloves = {{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) gloves["lines"].push_back(l);
        build["items"].push_back(gloves);
        build["config"]["flags"] = nlohmann::json::array({"frostbitten", "frozen"});
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    const double plain = run({});
    CHECK(run({termination}) == Approx(plain * 1.10));
    CHECK(run({dirty}) == Approx(plain * 1.12 * 1.12));
}

TEST_CASE("Ignite keeps one refreshed stack; Affliction sits at max and scales with its effect") {
    SkillDpsResult r = withLines({"Adds 100 - 100 Base Ignite Damage", "+50% Ignite chance"});
    CHECK(ailmentDps(r, "ignite") == Approx(100 * 0.7));   // 1.8 x 0.5 x 4 s >= 1 -> always up

    SkillDpsResult a = withLines({"Adds 100 - 100 Base Ignite Damage", "+50% Ignite chance",
                                  "+30 Affliction inflicted per second", "+50% Affliction Effect"});
    CHECK(ailmentDps(a, "ignite") == Approx(100 * 0.7 * (1 + 1.0 * 1.5)));
}

TEST_CASE("Ailments do not crit, ignore armor, and need base damage") {
    // Trauma is physical: no resistance and no armor; crit and Double Damage do not apply.
    SkillDpsResult r = withLines({"Adds 50 - 50 Base Trauma Damage", "+100% chance to inflict Trauma",
                                  "+100% chance to deal Double Damage", "+5000 Critical Strike Rating"});
    CHECK(ailmentDps(r, "trauma") == Approx(50));
    CHECK(ailmentDps(withLines({"+100% Wilt chance"}), "wilt") == 0.0);
}

TEST_CASE("Reaping deals seconds of final DoT, limited by each source's cooldown") {
    const double wilt = 20 * 2.7 * 0.7;   // final Wilt DPS from the earlier test setup
    const char* wiltLines[] = {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"};

    // DoT-triggered, 2 s cooldown: 0.5 reaps/s x 0.5 s of DoT.
    SkillDpsResult r = withLines({wiltLines[0], wiltLines[1],
                                  "Reaps 0.5 s of Damage Over Time when dealing Damage Over Time. The effect has a 2 s Recovery Time against the same target"});
    CHECK(r.reapingDps == Approx(0.5 * wilt * 0.5));
    CHECK(r.dps == Approx(r.hitDps + wilt + 0.5 * wilt * 0.5));

    // Dual Kismet: Plague Source: 3 s of it every 99 s, which Reaping Recovery Speed does not shorten.
    const char* plague = "0.5s after dealing Damage Over Time, Reaps 3s of Damage Over Time. Cooldown: 99s";
    CHECK(withLines({wiltLines[0], wiltLines[1], plague}).reapingDps == Approx(wilt * 3.0 / 99.0));
    CHECK(withLines({wiltLines[0], wiltLines[1], plague, "+100% Reaping Recovery Speed"}).reapingDps == Approx(wilt * 3.0 / 99.0));

    // Blur on Reaping (owner, 2026-12-05), run on the reaps' own timing: each reap gains Blur at the chance (back to 100
    // if it is down, or through Valerie's refresh a second or more after the last), then deals its damage with it.
    // Every 2 s with the refresh: 100 -> 80 between reaps, 90 on average, 100 when each lands. Every 3 s without it:
    // gained at 0, ends at 10, back at 12, 500 / 12 on average; 100, 70, 40 and 10 when they land.
    const char* onReap = "+100% chance to gain Blur when Reaping";
    const char* reap2s = "Reaps 0.5 s of Damage Over Time when dealing Damage Over Time. The effect has a 2 s Recovery Time against the same target";
    const char* reap3s = "Reaps 0.5 s of Damage Over Time when dealing Damage Over Time. The effect has a 3 s Recovery Time against the same target";
    SkillDpsResult blurred = withLines({wiltLines[0], wiltLines[1], reap2s, onReap, "Refreshes Blur upon gaining Blur. Interval: 1s"});
    CHECK(blurred.reapsPerSecond == Approx(0.5));
    CHECK(blurred.blurRating == Approx(90.0).epsilon(0.002));
    CHECK(blurred.blurAtReaps == Approx(100.0).epsilon(0.002));
    CHECK(blurred.blurCycle == Approx(2.0).epsilon(0.002));
    SkillDpsResult lapsing = withLines({wiltLines[0], wiltLines[1], reap3s, onReap});
    CHECK(lapsing.blurRating == Approx(500.0 / 12.0).epsilon(0.002));
    CHECK(lapsing.blurAtReaps == Approx(55.0).epsilon(0.002));

    // Reaping Duration lengthens the seconds reaped; Reaping Recovery Speed shortens the cooldown.
    SkillDpsResult scaled = withLines({wiltLines[0], wiltLines[1],
                                       "Reaps 0.5 s of Damage Over Time when dealing Damage Over Time. The effect has a 2 s Recovery Time against the same target",
                                       "+100% Reaping Duration", "+100% Reaping Recovery Speed"});
    CHECK(scaled.reapingDps == Approx(1.0 * wilt * 1.0));

    // Hit-triggered: limited by the hit rate (1.8/s) or the cooldown (1 s), whichever is slower.
    SkillDpsResult onHit = withLines({wiltLines[0], wiltLines[1],
                                      "Reaps 0.2 s of Damage Over Time when the skill hits. The effect has a 1 s Recovery Time against the same target"});
    CHECK(onHit.reapingDps == Approx(0.2 * wilt * 1.0));

    // Beam reaps happen once per channel cycle: none unless the rate is configured.
    nlohmann::json build = attackBuild(false, false);
    build["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"},
                              {"lines", {wiltLines[0], wiltLines[1], "Reaps enemies within the Beam Area, dealing 0.5s of Damage Over Time."}}});
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).reapingDps == 0.0);
    build["config"]["vars"]["beam reaps per second"] = 0.4;
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).reapingDps == Approx(0.5 * wilt * 0.4));

    // No DoT, nothing to reap.
    CHECK(withLines({"Reaps 0.2 s of Damage Over Time when the skill hits"}).reapingDps == 0.0);
}

TEST_CASE("Youga's Twisted Spacetime reap: 1 s every fixed 2 s while Twisted Spacetime is up (owner, 2026-12-06)") {
    const char* wiltLines[] = {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"};
    const char* reap = "When dealing damage to enemies in Twisted Spacetime, Reaps 1s of Damage Over Time. This effect has a 2s "
                       "interval for the same target";
    auto run = [&](std::initializer_list<const char*> extra, bool spacetime) {
        nlohmann::json b = attackBuild(false, false);
        nlohmann::json lines = {wiltLines[0], wiltLines[1], reap};
        for (const char* l : extra) lines.push_back(l);
        b["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", lines}});
        b["config"][spacetime ? "flags" : "flags_off"] = {"twisted spacetime lasts"};
        return calculateMainSkillDps(loadBuild(attackData(), b));
    };
    const double wilt = ailmentDps(withLines({wiltLines[0], wiltLines[1]}), "wilt");
    REQUIRE(wilt > 0.0);
    CHECK(run({}, true).reapingDps == Approx(1.0 * wilt * 0.5));
    // The interval is fixed: Reaping Recovery Speed does not shorten it.
    CHECK(run({"+100% Reaping Recovery Speed"}, true).reapingDps == Approx(1.0 * wilt * 0.5));
    CHECK(run({}, false).reapingDps == 0.0);
    CHECK(parseModLine("The casting interval of Twisted Spacetime is reduced to 1s", "test").inert);
    // A follower's Scorching Pulse, for you: +30% Reaping Duration for each reap of the last 4 s (here 2), up to 10.
    CHECK(run({"For every 1 time Reaped recently, 30% Reaping Duration for you and allies. Stacks up to 10 time(s)"}, true).reapingDps ==
          Approx(1.6 * wilt * 0.5));
}

TEST_CASE("Reaping when inflicting an ailment, typed reaps and Trauma Reaping Duration (owner, 2026-10-29)") {
    const char* wiltLines[] = {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"};
    const char* traumaLines[] = {"Adds 50 - 50 Base Trauma Damage", "+100% chance to inflict Trauma"};
    const SkillDpsResult base = withLines({wiltLines[0], wiltLines[1], traumaLines[0], traumaLines[1]});
    const double w = ailmentDps(base, "wilt"), t = ailmentDps(base, "trauma");
    REQUIRE(w > 0.0);
    REQUIRE(t > 0.0);
    auto reap = [&](std::initializer_list<const char*> extra) {
        std::vector<std::string> lines = {wiltLines[0], wiltLines[1], traumaLines[0], traumaLines[1]};
        for (const char* l : extra) lines.push_back(l);
        nlohmann::json b = attackBuild(false, false);
        b["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", lines}});
        return calculateMainSkillDps(loadBuild(attackData(), b)).reapingDps;
    };
    // "when inflicting Wilt" reaps every DoT on the target (Wilt and Trauma here), once a second: the hits inflict
    // Wilt 1.8 times a second, the 1 s Recovery Time allows one.
    const char* onWilt = "Reaps 0.2 s of Damage Over Time when inflicting Wilt. The effect has a 1 s Recovery Time against the same target";
    CHECK(reap({onWilt}) == Approx(0.2 * (w + t)));
    CHECK(reap({"Reaps 0.2 s of Damage Over Time when inflicting an Ailment. The effect has a 1 s Recovery Time against "
                "the same target"}) == Approx(0.2 * (w + t)));
    // No Ignite inflicted, so it never triggers.
    CHECK(reap({"Reaps 0.2 s of Damage Over Time when inflicting Ignite. The effect has a 1 s Recovery Time against the "
                "same target"}) == 0.0);
    // Trauma is one instance at a time: a new one is inflicted only by a higher roll or once the current one (4 s) has
    // run out (owner's clips, 2026-12-05). So more than once a Trauma (a few higher rolls follow each fresh one), and the
    // 1 s Recovery Time swallows those too close together: at most one a second.
    {
        const double hits = base.castsPerSecond * base.hitsPerCast;
        REQUIRE(hits > 0.25);
        const double perSecond = reap({"Reaps 0.2 s of Damage Over Time when inflicting Trauma. The effect has a 1 s Recovery "
                                       "Time against the same target"}) / (0.2 * (w + t));
        CHECK(perSecond > 1.0 / (4.0 + 1.0 / hits));
        CHECK(perSecond < 1.0);
        // The same every time (a fixed-seed run).
        CHECK(reap({"Reaps 0.2 s of Damage Over Time when inflicting Trauma. The effect has a 1 s Recovery Time against the "
                    "same target"}) == reap({"Reaps 0.2 s of Damage Over Time when inflicting Trauma. The effect has a 1 s "
                                             "Recovery Time against the same target"}));
    }
    // "Reaps 0.16 s of Trauma Damage when dealing Damage Over Time": only the Trauma part, once a second.
    const char* typed = "Reaps 0.16 s of Trauma Damage when dealing Damage Over Time. The effect has a 1 s Recovery Time "
                        "against the same target";
    CHECK(reap({typed}) == Approx(0.16 * t));
    // Each line keeps its own Recovery Time: both reap.
    CHECK(reap({onWilt, typed}) == Approx(0.2 * (w + t) + 0.16 * t));
    // "+16% Trauma Reaping Duration" lengthens the Trauma part of every reap, adding to the generic Reaping Duration.
    CHECK(reap({onWilt, "+16% Trauma Reaping Duration", "+50% Reaping Duration"}) == Approx(0.2 * (w * 1.5 + t * 1.66)));
    CHECK(reap({typed, "+16% Trauma Reaping Duration"}) == Approx(0.16 * t * 1.16));
    // +10% additional Reaping Duration for each Damaging Ailment type on the enemy: Wilt and Trauma, x1.2.
    CHECK(reap({onWilt, "When Reaping, +10% additional Reaping Duration for each type of Damaging Ailment the enemy has"}) ==
          Approx(0.2 * (w + t) * 1.2));
    // A fixed Reaping Recovery Speed replaces the bonuses: 3.75 reaps a second.
    CHECK(reap({typed, "+100% Reaping Recovery Speed", "Reaping Recovery Speed is fixed at 375% of the default value"}) ==
          Approx(0.16 * t * 3.75));
    CHECK(reap({onWilt, typed, "Cannot inflict Reap"}) == 0.0);
    // Sage's Ingredient (2026-12-25): each reap has a chance of a second one; two sources add up, at most always.
    const char* twice = "When Reaping, +10% chance to Reap 2 times";
    CHECK(reap({onWilt, twice}) == Approx(0.2 * (w + t) * 1.1));
    CHECK(reap({onWilt, twice, "When Reaping, +14% chance to Reap 2 times"}) == Approx(0.2 * (w + t) * 1.24));
    CHECK(reap({onWilt, "When Reaping, +150% chance to Reap 2 times"}) == Approx(0.2 * (w + t) * 2.0));
}

TEST_CASE("Recent Reapings and Critical Strikes dealt recently are counted from the rates (issue #11)") {
    const char* traumaLines[] = {"Adds 50 - 50 Base Trauma Damage", "+100% chance to inflict Trauma"};
    const char* onDot = "Reaps 0.2 s of Damage Over Time when dealing Damage Over Time. The effect has a 1 s Recovery Time "
                        "against the same target";
    const char* slow = "Reaps 0.2 s of Damage Over Time when dealing Damage Over Time. The effect has a 4 s Recovery Time "
                       "against the same target";
    const char* recent = "+4% Reaping Duration for each recent Reaping. Stacks up to 4 time(s)";
    const char* dealt = "+7% Reaping Duration for each Reap dealt, stacking up to 4 times.";
    const double t = ailmentDps(withLines({traumaLines[0], traumaLines[1]}), "trauma");
    REQUIRE(t > 0.0);
    // One reap a second: 4 in the last 4 s, both lines at their 4 stacks (+16% and +28% Reaping Duration).
    CHECK(withLines({traumaLines[0], traumaLines[1], onDot, recent, dealt}).reapingDps == Approx(0.2 * t * 1.44));
    // One reap every 4 s: one stack each.
    CHECK(withLines({traumaLines[0], traumaLines[1], slow, recent, dealt}).reapingDps == Approx(0.2 * t * 1.11 / 4.0));
    // A Config value wins.
    nlohmann::json b = attackBuild(false, false);
    b["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", {traumaLines[0], traumaLines[1], onDot, recent}}});
    b["config"]["vars"]["recent reaping"] = 2;
    CHECK(calculateMainSkillDps(loadBuild(attackData(), b)).reapingDps == Approx(0.2 * t * 1.08));

    // Aeterna Martyr: Critical Strikes of the last 4 s, hits a second x crit chance x 4 s on average; they come at random,
    // so the multiplier is averaged over the Poisson spread, capped at 4 (owner, 2026-12-05).
    const char* perCrit = "+19% additional Trauma Damage (multiplies) for each Critical Strike dealt recently. Stacks up to 4 time(s)";
    const SkillDpsResult critBase = withLines({traumaLines[0], traumaLines[1], "+300% Critical Strike Rating"});
    const SkillDpsResult crits = withLines({traumaLines[0], traumaLines[1], "+300% Critical Strike Rating", perCrit});
    const double mean = crits.castsPerSecond * crits.hitsPerCast * crits.critChance * 4.0;
    REQUIRE(mean >= 1.0);
    auto expected = [](double lambda, int cap, double step) {
        double sum = 0.0, seen = 0.0, term = std::exp(-lambda);
        for (int k = 0; k < cap; ++k) { sum += term * std::pow(step, k); seen += term; term *= lambda / (k + 1); }
        return sum + (1.0 - seen) * std::pow(step, cap);
    };
    CHECK(ailmentDps(crits, "trauma") == Approx(ailmentDps(critBase, "trauma") * expected(mean, 4, 1.19)));
    // A lower cap cuts the windows with more crits.
    CHECK(expected(mean, 3, 1.19) < expected(mean, 4, 1.19));
}

TEST_CASE("Instant Smash counts the Critical Strike Damage bonus (issue #11)") {
    const char* traumaLines[] = {"Adds 50 - 50 Base Trauma Damage", "+100% chance to inflict Trauma"};
    const char* smash = "+1% additional Trauma Damage for every +2% Critical Strike Damage";
    const double plain = ailmentDps(withLines({traumaLines[0], traumaLines[1], "+100% Critical Strike Damage"}), "trauma");
    REQUIRE(plain > 0.0);
    // +100% Critical Strike Damage is 50 steps of 2%: +50% additional (the base 150% is not counted).
    CHECK(ailmentDps(withLines({traumaLines[0], traumaLines[1], "+100% Critical Strike Damage", smash}), "trauma") ==
          Approx(plain * 1.5));
}

TEST_CASE("Psychic's -8% All Resistance at max Affliction lowers the enemy's resistance (owner, 2026-12-05, issue #11)") {
    // The Test Bolt deals Cold; the dummy's 30% Cold Resistance becomes 22% once it is at max Affliction.
    const char* line = "-8% All Resistance when the enemy has max Affliction";
    const double plain = skillWith("Test Bolt", {"+30 Affliction inflicted per second"}).hitDps;
    CHECK(skillWith("Test Bolt", {"+30 Affliction inflicted per second", line}).hitDps == Approx(plain * 0.78 / 0.7));
    // No Affliction, never at max.
    CHECK(skillWith("Test Bolt", {line}).hitDps == Approx(skillWith("Test Bolt", {}).hitDps));
}

TEST_CASE("Channeled Skill Damage lines reach a channelled skill's ailments; Spell ones do not (owner, 2026-12-05)") {
    const char* traumaLines[] = {"Adds 50 - 50 Base Trauma Damage", "+100% chance to inflict Trauma"};
    const double plain = ailmentDps(skillWith("Test Channel", {traumaLines[0], traumaLines[1]}), "trauma");
    REQUIRE(plain > 0.0);
    CHECK(ailmentDps(skillWith("Test Channel", {traumaLines[0], traumaLines[1], "-20% additional Channeled Skill Damage"}), "trauma") ==
          Approx(plain * 0.8));
    CHECK(ailmentDps(skillWith("Test Channel", {traumaLines[0], traumaLines[1], "+50% additional Spell Damage"}), "trauma") ==
          Approx(plain));
}

// The owner's Rosa, 2027-01-02: Flame Focus' Ignite gave DPS to a Thunder Spike with no damage and to Frost Terra, which never hits.
TEST_CASE("A skill whose hits deal nothing inflicts no Ignite, Wilt or Trauma (owner, 2027-01-02)") {
    const char* lines[] = {"Adds 2 - 2 Base Ignite Damage", "+100% chance to Ignite targets", "Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance",
                           "Adds 10 - 30 Base Trauma Damage", "+100% Trauma chance", "+50% additional damage against Ignited enemies"};
    auto run = [&](const char* skill, bool weapon, bool ailments) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        if (!weapon) build["items"][0]["lines"] = {"500 Critical Strike Rating", "1.5 Attack Speed"};
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        if (ailments)
            for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const SkillDpsResult hits = run("Test Strike", true, true);
    for (const char* a : {"ignite", "wilt", "trauma"}) CHECK(ailmentDps(hits, a) > 0.0);
    CHECK(run("Test Strike", false, false).hitDps == 0.0);
    CHECK(run("Test Strike", false, true).dps == 0.0);
    // Its hits still land: True Body's Numbed comes all the same (owner's clip, 2027-01-02: Thunder Spike, no damage, on a 0.9 s Rhythm).
    lines[0] = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
               "of the enemy hit. Interval: 1 s";
    const SkillDpsResult numbs = run("Test Strike", false, true);
    CHECK(numbs.dps == 0.0);
    CHECK(numbs.numbInflictsPerSecond > 0.0);
    lines[0] = "Adds 2 - 2 Base Ignite Damage";
    // Damage Over Time only: its own is left, with nothing for "against Ignited enemies".
    const SkillDpsResult drain = run("Test Drain", true, false);
    REQUIRE(drain.dps > 0.0);
    CHECK(run("Test Drain", true, true).dps == Approx(drain.dps));
}

TEST_CASE("A skill's own damage over time: constant, scaled like a hit but no Hit-only or Ailment-only bonuses") {
    auto run = [](const std::string& skill, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const SkillDpsResult plain = run("Test Drain", {});
    REQUIRE(plain.dps > 0.0);
    CHECK(plain.hitDps == 0.0);
    // No crit: Critical Strike Rating changes nothing.
    CHECK(run("Test Drain", {"+1000 Critical Strike Rating"}).dps == Approx(plain.dps));
    // Spell, type, generic and Damage Over Time bonuses apply.
    CHECK(run("Test Drain", {"+50% Spell Damage"}).dps == Approx(plain.dps * 1.5));
    CHECK(run("Test Drain", {"+50% Erosion Damage"}).dps == Approx(plain.dps * 1.5));
    CHECK(run("Test Drain", {"+50% additional Damage Over Time"}).dps == Approx(plain.dps * 1.5));
    CHECK(run("Test Drain", {"+50% additional damage"}).dps == Approx(plain.dps * 1.5));
    // Hit-only and Ailment-only ones do not.
    CHECK(run("Test Drain", {"+50% additional Hit Damage"}).dps == Approx(plain.dps));
    CHECK(run("Test Drain", {"+50% Ailment Damage"}).dps == Approx(plain.dps));
    // Main stats scale it like a hit.
    CHECK(run("Test Drain", {"+100 Intelligence"}).dps > plain.dps);
    // Wilting-Beam style: the beam's damage over time is constant and reaped once per trip to max (2 rounds/s over
    // 5 rounds), 0.5 s of it each time.
    const SkillDpsResult beam = run("Test Wither Beam", {});
    CHECK(beam.reapingDps == Approx(beam.dps / 1.2 * 0.5 * 0.4));
    // The card's "Cooldown: 5s." under the reap line limits it to 0.2 reaps/s.
    const SkillDpsResult slow = run("Test Slow Wither Beam", {});
    CHECK(slow.reapingDps == Approx(slow.dps / 1.1 * 0.5 * 0.2));
}

TEST_CASE("Deterioration: 60% of erosion hit damage per stack, only Deterioration mods scale it") {
    auto rot = [](const std::string& skill, std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    // Base chance is 0%.
    CHECK(rot("Test Rot", {}).deteriorationDps == 0.0);

    SkillDpsResult r = rot("Test Rot", {"+50% Deterioration Chance"});
    CHECK(r.deteriorationDps == Approx(r.hitDps * 0.5 * 0.6));
    CHECK(r.dps == Approx(r.hitDps + r.deteriorationDps));

    // Deterioration Damage mods scale it; generic damage only changes it through the hit.
    SkillDpsResult scaled = rot("Test Rot", {"+50% Deterioration Chance", "+100% additional Deterioration Damage"});
    CHECK(scaled.deteriorationDps == Approx(r.deteriorationDps * 2));

    // Extra stacks: 50% chance for 2 more -> 1 expected stack per hit at 50% chance.
    SkillDpsResult extra = rot("Test Rot", {"+50% Deterioration Chance",
                                            "There is a 50% chance for the supported skill to inflict 2 additional stack(s) of Deterioration"});
    CHECK(extra.deteriorationDps == Approx(r.hitDps * 1.0 * 0.6));

    // 99-stack cap: 2 hits/s x 0.5 x 101 s = 101 stacks -> only 99 apply.
    SkillDpsResult capped = rot("Test Rot", {"+50% Deterioration Chance", "+10000% Deterioration Duration"});
    CHECK(capped.deteriorationDps == Approx(r.deteriorationDps * 99.0 / 101.0));

    // Only erosion hits inflict it.
    CHECK(rot("Test Bolt", {"+50% Deterioration Chance"}).deteriorationDps == 0.0);
}

TEST_CASE("Spell damage mods do not apply to ailments from spells") {
    auto spellBuild = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    SkillDpsResult plain = spellBuild({"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"});
    SkillDpsResult spelly = spellBuild({"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", "+100% Spell Damage",
                                        "+50% additional Spell Damage"});
    // 2 casts/s x 1.5 s = 3 stacks of 20 erosion, x0.7 resistance; spell mods change the hit only.
    CHECK(ailmentDps(plain, "wilt") == Approx(20 * 3 * 0.7));
    CHECK(ailmentDps(spelly, "wilt") == Approx(ailmentDps(plain, "wilt")));
    CHECK(spelly.hitDps == Approx(plain.hitDps * 2 * 1.5));

    // Skill level and main stats scale ailments like hits (confirmed).
    SkillDpsResult scaled = spellBuild({"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", "+100 Intelligence",
                                        "+5 Main Skill Level"});
    CHECK(ailmentDps(scaled, "wilt") == Approx(20 * 3 * 0.7 * 1.5 * std::pow(1.1, 5)));

    // "-50% additional Intelligence" (Fool's Crown) multiplies the attribute total: 100 -> 50.
    SkillDpsResult halved = spellBuild({"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", "+100 Intelligence",
                                        "-50% additional Intelligence"});
    CHECK(ailmentDps(halved, "wilt") == Approx(20 * 3 * 0.7 * 1.25));
}

TEST_CASE("Ill Omen: True Damage from the Damage Over Time an Ominous-cursed Elite takes") {
    auto omen = [](std::initializer_list<const char*> lines, bool elite = true) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"},
                               {"lines", {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"}}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        build["config"]["flags"] = elite ? nlohmann::json::array({"ill omen"})
                                         : nlohmann::json::array({"ill omen", "not fighting an elite"});
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const SkillDpsResult plain = omen({});
    CHECK(plain.illOmenDps == 0.0);
    const double wilt = ailmentDps(plain, "wilt");
    REQUIRE(wilt > 0.0);
    const char* cursed = "Cursed enemies can gain Ill Omen";
    // A stack per 5% of Max Life in DoT, 20% of Max Life at 10 stacks: 0.4 x the DoT.
    const SkillDpsResult one = omen({cursed});
    CHECK(one.illOmenDps == Approx(wilt * 0.4));
    CHECK(one.dps == Approx(plain.dps + wilt * 0.4));
    // Cumulative Efficiency scales the damage counted (ASSUMED).
    CHECK(omen({cursed, "+50% Ill Omen Cumulative Efficiency"}).illOmenDps == Approx(wilt * 0.6));
    // At least 4 stacks: 6 stacks a round.
    CHECK(omen({cursed, "Elite enemies within 15m have at least 4 stack(s) of Ill Omen"}).illOmenDps == Approx(wilt * 20.0 / 30.0));
    // Reap Purification: 2.5% of Max Life per stack, with its -50% efficiency.
    CHECK(omen({cursed, "-50% Ill Omen Cumulative Efficiency",
                "Ill Omen Effect is converted to: Enemies take True Damage equal to 2.5% of Max Life when gaining 1 stack of Ill Omen"})
              .illOmenDps == Approx(wilt * 0.25));
    // Efficiency stops at 100% (the game's Help).
    CHECK(omen({cursed, "+150% Ill Omen Cumulative Efficiency"}).illOmenDps == Approx(wilt * 0.8));
    // Its extra damage taken is per stack: 0-9 stacks a round, 4.5 on average -> +9% (ASSUMED: they add up). It raises
    // the DoT, and Ill Omen with it. With at least 4 stacks: 4-9, 6.5 on average.
    const SkillDpsResult taken = omen({cursed, "Ill Omen gains an additional effect: +2% additional damage taken"});
    CHECK(ailmentDps(taken, "wilt") == Approx(wilt * 1.09));
    CHECK(taken.illOmenDps == Approx(wilt * 1.09 * 0.4));
    CHECK(ailmentDps(omen({cursed, "Ill Omen gains an additional effect: +2% additional damage taken",
                           "Elite enemies within 15m have at least 4 stack(s) of Ill Omen"}), "wilt") == Approx(wilt * 1.13));
    CHECK(omen({"Ill Omen gains an additional effect: +2% additional damage taken"}).dps == Approx(plain.dps));
    // Black Hole's Endless Malice: the stack after 8 comes free, so 9 DoT stacks a round (20 / 45); with at least 4,
    // 5 (20 / 25). Stacks held: 0-7 and 9, 37 / 9 on average.
    const char* blackHole = "Within Black Hole, inflicts 1 stack of Ill Omen when an enemy has 8 stacks of Ill Omen";
    CHECK(omen({cursed, blackHole}).illOmenDps == Approx(wilt * 20.0 / 45.0));
    CHECK(omen({cursed, blackHole, "Elite enemies within 15m have at least 4 stack(s) of Ill Omen"}).illOmenDps ==
          Approx(wilt * 20.0 / 25.0));
    CHECK(ailmentDps(omen({cursed, blackHole, "Ill Omen gains an additional effect: +9% additional damage taken"}), "wilt") ==
          Approx(wilt * (1.0 + 0.09 * 37.0 / 9.0)).epsilon(1e-4));
    // Reaping counts too (tlidb's hover).
    const SkillDpsResult reap = omen({cursed, "Reaps 0.5 s of Damage Over Time when dealing Damage Over Time. The effect "
                                              "has a 2 s Recovery Time against the same target"});
    REQUIRE(reap.reapingDps > 0.0);
    CHECK(reap.illOmenDps == Approx((wilt + reap.reapingDps) * 0.4));
    // Dual Kismet: Banshee's buff after a trigger needs the enemy's Max Life: unsupported with a reason (owner).
    {
        const ParseResult banshee = parseModLine("+15% additional Reaping Duration after triggering Ill Omen, Lasts 2s");
        CHECK_FALSE(banshee.ok);
        CHECK(banshee.error.find("Max Life") != std::string::npos);
    }
    // Non-Elites are eliminated at max stacks: nothing for a sustained DPS.
    CHECK(omen({cursed}, false).illOmenDps == 0.0);
    // The damage cap leaves Ill Omen's True Damage alone (owner): 30T with 10T of it Ill Omen -> 15T + 10T.
    {
        SkillDpsResult big;
        big.dps = 30e12;
        big.illOmenDps = 10e12;
        Config cfg;
        cfg.flags["damage cap"] = true;
        CHECK(withDamageCap(big, cfg).dps == Approx(15e12));   // not counted: the 30T has no Ill Omen in it
        cfg.flags["ill omen"] = true;
        CHECK(withDamageCap(big, cfg).dps == Approx(25e12));
        CHECK(withDamageCap(big, cfg).uncappedDps == Approx(30e12));
    }
    // Not counted by default: the dummy's life is infinite, so it never gains a stack (owner).
    {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", cursed,
                                             "Ill Omen gains an additional effect: +2% additional damage taken"}}});
        const SkillDpsResult dummy = calculateMainSkillDps(loadBuild(attackData(), build));
        const double dummyWilt = ailmentDps(dummy, "wilt");
        // Shown as a prediction, left out of the DPS, and no stacks for the per-stack damage taken.
        CHECK(dummy.illOmenDps == Approx(dummyWilt * 0.4));
        CHECK(dummy.dps == Approx(dummy.hitDps + dummyWilt));
        CHECK(ailmentDps(dummy, "wilt") == Approx(ailmentDps(withLines({"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance"}), "wilt")));
    }
}

TEST_CASE("Deep Chill's nova: a 25% chance to hit again against Frozen enemies") {
    const char* nova = "There is a 25% chance for the supported skill to release a nova of secondary Icy Blades centered around "
                       "the target that always Penetrate upon defeating Frost-Sealed enemies or hitting Frost-Sealed Elites";
    auto run = [&](bool frozen, bool withNova, double sealUptime = -1.0) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        if (withNova) ring["lines"].push_back(nova);
        build["items"].push_back(ring);
        build["config"]["flags"] = frozen ? nlohmann::json::array({"frozen"}) : nlohmann::json::array();
        if (sealUptime >= 0.0) build["config"]["vars"] = {{"frost-seal uptime", sealUptime}};
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    // Owner: the secondary Icy Blades are effectively another hit, at most once per cast, and only while the target
    // is Frost-Sealed (1 s every 3 s; 1-bolt dummy test x1.085). Test Bolt fires one hit per cast.
    CHECK(run(true, true) == Approx(run(true, false) * (1.0 + 0.25 / 3.0)));
    CHECK(run(true, true, 1.0) == Approx(run(true, false) * 1.25));   // "frost-seal uptime" overrides
    CHECK(run(false, true) == Approx(run(false, false)));
}

TEST_CASE("Magmaskull: Affliction's extra Hit Fire Damage taken, scaled by Affliction Effect up to +160%") {
    // Owner, 2026-10-28: a flat +29% while the enemy has Affliction, scaled by Affliction Effect, capped at +160%.
    const char* fire = "Converts 100% of Cold Damage to Fire Damage";
    const char* afflict = "+30 Affliction inflicted per second";
    const char* skull = "Affliction gains an additional effect: + 29% additional Hit Fire Damage taken, up to +160%";
    const double plain = skillWith("Test Bolt", {fire, afflict}).hitDps;
    CHECK(skillWith("Test Bolt", {fire, afflict, skull}).hitDps == Approx(plain * 1.29));
    CHECK(skillWith("Test Bolt", {fire, afflict, skull, "+100% Affliction Effect"}).hitDps ==
          Approx(skillWith("Test Bolt", {fire, afflict, "+100% Affliction Effect"}).hitDps * 1.58));
    CHECK(skillWith("Test Bolt", {fire, afflict, skull, "+900% Affliction Effect"}).hitDps ==
          Approx(skillWith("Test Bolt", {fire, afflict, "+900% Affliction Effect"}).hitDps * 2.6));
    // No Affliction on the enemy, no bonus; a Cold hit is not Fire.
    CHECK(skillWith("Test Bolt", {fire, skull}).hitDps == Approx(skillWith("Test Bolt", {fire}).hitDps));
    CHECK(skillWith("Test Bolt", {afflict, skull}).hitDps == Approx(skillWith("Test Bolt", {afflict}).hitDps));
    CHECK(parseModLine("Changes the initially inflicted Affliction to 100", "test").mods.at(0).stat == "AfflictionInitial");
}

TEST_CASE("True Flame: 65% of Affliction's Damage Over Time taken bonus on Fire hits while the enemy is Ignited") {
    // Core talent (owner, 2026-10-28): a separate additional Fire Hit Damage multiplier.
    const char* fire = "Converts 100% of Cold Damage to Fire Damage";
    const char* afflict = "+30 Affliction inflicted per second";
    const char* base = "Adds 100 - 100 Base Ignite Damage";
    const char* chance = "+100% Ignite chance";
    const char* flame = "When an enemy is Ignited, 65% of the additional bonus to Damage Over Time taken from Affliction is "
                        "also applied to your Fire Hit Damage";
    const double plain = skillWith("Test Bolt", {fire, afflict, base, chance}).hitDps;
    CHECK(skillWith("Test Bolt", {fire, afflict, base, chance, flame}).hitDps == Approx(plain * 1.65));
    // Affliction Effect raises the bonus: +100% Affliction is +200% DoT taken, 65% of it is +130%.
    CHECK(skillWith("Test Bolt", {fire, afflict, base, chance, flame, "+100% Affliction Effect"}).hitDps ==
          Approx(skillWith("Test Bolt", {fire, afflict, base, chance, "+100% Affliction Effect"}).hitDps * 2.3));
    // Not Ignited, no Affliction, or a Cold hit: nothing.
    CHECK(skillWith("Test Bolt", {fire, afflict, flame}).hitDps == Approx(skillWith("Test Bolt", {fire, afflict}).hitDps));
    CHECK(skillWith("Test Bolt", {fire, base, chance, flame}).hitDps ==
          Approx(skillWith("Test Bolt", {fire, base, chance}).hitDps));
    CHECK(skillWith("Test Bolt", {afflict, base, chance, flame}).hitDps ==
          Approx(skillWith("Test Bolt", {afflict, base, chance}).hitDps));
}

TEST_CASE("An Igniting build keeps the enemy Ignited for lines against Ignited enemies") {
    // Warlord's nodes (owner, 2026-10-29, Mia's tree). ASSUMED: her own Ignite keeps the dummy Ignited.
    const char* fire = "Converts 100% of Cold Damage to Fire Damage";
    const char* base = "Adds 100 - 100 Base Ignite Damage";
    const char* chance = "+100% Ignite chance";
    const char* infiltrate = "Inflicts Fire Infiltration when dealing Fire Damage to Ignited enemies";
    const char* pen = "+6% Fire Penetration against Ignited enemies";
    const double plain = skillWith("Test Bolt", {fire, base, chance}).hitDps;
    // Fire Infiltration: +13% additional Fire Damage taken.
    CHECK(skillWith("Test Bolt", {fire, base, chance, infiltrate}).hitDps == Approx(plain * 1.13));
    CHECK(skillWith("Test Bolt", {fire, base, chance, pen}).hitDps > plain);
    // No Ignite (no base Ignite damage): neither line counts.
    CHECK(skillWith("Test Bolt", {fire, chance, infiltrate}).hitDps == Approx(skillWith("Test Bolt", {fire, chance}).hitDps));
    CHECK(skillWith("Test Bolt", {fire, chance, pen}).hitDps == Approx(skillWith("Test Bolt", {fire, chance}).hitDps));
}

TEST_CASE("Ignite Chance against enemies that haven't been Ignited keeps the enemy Ignited, one Ignite at a time") {
    // Warlord's +40% (issue #72: True Flame counted only once a belt added a plain chance to Ignite).
    const char* fire = "Converts 100% of Cold Damage to Fire Damage";
    const char* afflict = "+30 Affliction inflicted per second";
    const char* base = "Adds 100 - 100 Base Ignite Damage";
    const char* fresh = "+40% Ignite Chance against enemies that haven't been Ignited";
    const char* flame = "When an enemy is Ignited, 65% of the additional bonus to Damage Over Time taken from Affliction is "
                        "also applied to your Fire Hit Damage";
    const double plain = skillWith("Test Bolt", {fire, afflict, base}).hitDps;
    CHECK(skillWith("Test Bolt", {fire, afflict, base, flame}).hitDps == Approx(plain));
    CHECK(skillWith("Test Bolt", {fire, afflict, base, fresh, flame}).hitDps == Approx(plain * 1.65));
    // Its own damage: one Ignite, less the wait for the hit that brings the next; more stacks at once do not build up.
    const auto ignite = [&](const char* one, const char* two = "+0 Strength") {
        const SkillDpsResult r = skillWith("Test Bolt", {fire, base, one, two});
        return r.dps - r.hitDps;
    };
    const double always = ignite("+100% Ignite chance"), some = ignite(fresh);
    CHECK(some > 0.0);
    CHECK(some < always);
    CHECK(ignite("+100% Ignite chance", fresh) == Approx(always));
    CHECK(ignite(fresh, "+5 Ignite limit") == Approx(some));
}

TEST_CASE("Deep Chill's +80 Crit Rating against Frozen enemies is multiplied by increased Crit Rating") {
    const char* frozen[] = {"Inflicts Frostbite when dealing Hit Cold Damage", "+90 to Max Frostbite Rating"};
    const char* deepChill = "+80 Critical Strike Rating against Frozen enemies for the supported skill";
    // Spells start at 500 rating; +100% increased doubles it to 1000 (10%), and the +80 to 1160 (11.6%). Owner,
    // 2026-10-25: at 97.41% sheet crit and +664% bonus, the Frozen dummy showed no normal hits in a minute (flat
    // would have left 1.8%).
    const double without = skillWith("Test Bolt", {frozen[0], frozen[1], "+100% Critical Strike Rating"}).critChance;
    const double with = skillWith("Test Bolt", {frozen[0], frozen[1], "+100% Critical Strike Rating", deepChill}).critChance;
    CHECK(without == Approx(0.10));
    CHECK(with == Approx(0.116));
    // Not against a target that isn't Frozen.
    CHECK(skillWith("Test Bolt", {"+100% Critical Strike Rating", deepChill}).critChance == Approx(0.10));
}

TEST_CASE("A target at exactly 100 Frostbite Rating is Frozen") {
    const char* frostbite = "Inflicts Frostbite when dealing Hit Cold Damage";
    const char* vsFrozen = "+50% additional damage against Frozen enemies";
    // Base 10 + 89 = 99: not Frozen; base 10 + 90 = 100: Frozen (owner, 2026-10-25).
    const SkillDpsResult at99 = skillWith("Test Bolt", {frostbite, "+89 to Max Frostbite Rating", vsFrozen});
    const SkillDpsResult at99Plain = skillWith("Test Bolt", {frostbite, "+89 to Max Frostbite Rating"});
    CHECK(at99.frostbiteRating == 99);
    CHECK(at99.hitDps == Approx(at99Plain.hitDps));
    const SkillDpsResult at100 = skillWith("Test Bolt", {frostbite, "+90 to Max Frostbite Rating", vsFrozen});
    const SkillDpsResult at100Plain = skillWith("Test Bolt", {frostbite, "+90 to Max Frostbite Rating"});
    CHECK(at100.frostbiteRating == 100);
    CHECK(at100.hitDps == Approx(at100Plain.hitDps * 1.5));
    // Frostbite switched on in the Config keeps the build's rating (it was left at 0).
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Test Bolt";
    build["skills"]["active"][0]["name"] = "Test Bolt";
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"+20 to Max Frostbite Rating"}}});
    build["config"]["flags"] = nlohmann::json::array({"frostbitten"});
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).frostbiteRating == 30);
    // Focus Blessing "upon inflicting damage to a Frostbitten enemy" counts whoever Frostbites it (Girth, 2026-11-01:
    // Thunder Spike's): 4 stacks, +5% additional damage each.
    const double plain = calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    build["items"].back()["lines"].push_back(
        "+100% chance to gain a stack of Focus Blessing upon inflicting damage to a Frostbitten enemy. Interval: 0.1s");
    CHECK(calculateMainSkillDps(loadBuild(attackData(), build)).hitDps == Approx(plain * 1.2));
}

TEST_CASE("Numbed: one stack on the dummy plus additional stacks, +5% additional Lightning Damage taken each, scaled by Numbed Effect") {
    auto spark = [](std::initializer_list<const char*> lines, double stacks = -1.0) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (stacks >= 0.0) build["config"]["vars"] = {{"numbed stacks", stacks}};
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    const char* numb = "Inflicts Numbed when dealing Hit Lightning Damage";
    const double plain = spark({});
    // The dummy never loses Life, so a skill's Numb is 1 stack, applied again as it times out (owner, 2026-11-10).
    CHECK(spark({numb}) == Approx(plain * 1.05));
    CHECK(spark({numb, "Inflicts 3 additional stack(s) of Numbed"}) == Approx(plain * 1.2));   // 4 stacks, one multiplier
    CHECK(spark({numb}, 4.0) == Approx(plain * 1.2));                                 // Config "numbed stacks"
    CHECK(spark({numb, "+20% Numbed Effect", "+50% additional Numbed Effect"}) ==
          Approx(plain * (1.0 + 0.05 * 1.2 * 1.5)));                                  // owner: scales the per-stack value
    CHECK(spark({numb, "[Conductive] Changes the base effect of Numbed to: +11% additional Lightning Damage taken"}) ==
          Approx(plain * 1.11));
    CHECK(spark({numb, "Assassin's Dirge"}) == Approx(plain * 1.08));
    // A Cold skill never Numbs.
    nlohmann::json cold = attackBuild(false, false);
    cold["skills"]["main"] = "Test Bolt";
    cold["skills"]["active"][0]["name"] = "Test Bolt";
    const double bolt = calculateMainSkillDps(loadBuild(attackData(), cold)).hitDps;
    cold["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {numb}}});
    CHECK(calculateMainSkillDps(loadBuild(attackData(), cold)).hitDps == Approx(bolt));
}

TEST_CASE("Numbed: Electric Punishment, at-least-N-stacks lines, crit Numb and buffs on Critical Strike") {
    auto spark = [](std::initializer_list<const char*> lines, double stacks = -1.0) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (stacks >= 0.0) build["config"]["vars"] = {{"numbed stacks", stacks}};
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const char* numb = "Inflicts Numbed when dealing Hit Lightning Damage";
    const char* punish = "+16% additional damage to Numbed enemies. For every stack of Numbed the enemy has, +1% additional damage";
    const double numbed = spark({numb}).hitDps;
    // One line, one multiplier (owner): 1 + 16% + 1 x 1% (the dummy's one stack).
    CHECK(spark({numb, punish}).hitDps == Approx(numbed * 1.17));
    CHECK(spark({punish}).hitDps == Approx(spark({}).hitDps));   // not Numbed: nothing

    // Test Spark rolls 0-300; +50% additional Max Damage only at 10 stacks.
    const char* manip = "+50% additional Max Lightning Damage to an enemy when they have at least 10 stack(s) of Numbed";
    CHECK(spark({numb, manip}, 10.0).averageHit == Approx(spark({numb}, 10.0).averageHit * 225.0 / 150.0));
    CHECK(spark({numb, manip}, 9.0).averageHit == Approx(spark({numb}, 9.0).averageHit));

    // Chaotic Ending: crits Numb while the skill can crit (spells have base crit).
    CHECK(spark({"Critical Strikes are guaranteed to inflict Numbed."}).hitDps == Approx(numbed));

    // A buff on Critical Strike for 2 s is up while a crit lands within 2 s: 1 - (1 - c)^(hits/s x 2) (owner).
    const SkillDpsResult buffed = spark({numb, "+50% additional Numbed Effect on Critical Strike with Lightning Damage for 2 s"});
    const double c = buffed.critChance, hits = buffed.castsPerSecond * buffed.hitsPerCast;
    const double up = 1.0 - std::pow(1.0 - c, hits * 2.0);
    REQUIRE(up > 0.0);
    REQUIRE(up < 1.0);
    CHECK(buffed.hitDps == Approx(numbed / 1.05 * (1.0 + 0.05 * (1.0 + 0.5 * up))));
}

TEST_CASE("Elemental Fusion stops the main skill's Ignite, Frostbite and Numbed, not other sources'") {
    const char* fusion = "Cannot inflict Ignite, Frostbite or Numbed";
    auto run = [](const char* skill, std::vector<const char*> lines, std::vector<const char*> followerAilments = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = skill;
        build["skills"]["active"][0]["name"] = skill;
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (!followerAilments.empty()) build["follower"] = {{"name", "Test Follower"}, {"ailments", followerAilments}};
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const char* numb = "Inflicts Numbed when dealing Hit Lightning Damage";
    const double spark = run("Test Spark", {}).hitDps;
    CHECK(run("Test Spark", {numb}).hitDps == Approx(spark * 1.05));
    CHECK(run("Test Spark", {numb, fusion}).hitDps == Approx(spark));
    // Owner: the follower still Numbs the target.
    CHECK(run("Test Spark", {numb, fusion}, {"Numbed"}).hitDps == Approx(spark * 1.05));

    const double bolt = run("Test Bolt", {}).hitDps;
    CHECK(run("Test Bolt", {"Inflicts Frostbite when dealing Hit Cold Damage"}).hitDps > bolt);
    CHECK(run("Test Bolt", {"Inflicts Frostbite when dealing Hit Cold Damage", fusion}).hitDps == Approx(bolt));

    CHECK(ailmentDps(run("Test Strike", {"Adds 100 - 100 Base Ignite Damage", "+50% Ignite chance"}), "ignite") > 0.0);
    CHECK(ailmentDps(run("Test Strike", {"Adds 100 - 100 Base Ignite Damage", "+50% Ignite chance", fusion}), "ignite") == 0.0);
    // Wilt is not elemental.
    CHECK(ailmentDps(run("Test Strike", {"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance", fusion}), "wilt") > 0.0);
}

TEST_CASE("Ignite limit and additional Ignite stacks let Ignite hold several independent stacks") {
    // Test Strike: 1.8 hits/s x 50% x 4 s = 3.6 Ignites applied per duration; 100 fire per stack x 0.7 resistance.
    const char* base[] = {"Adds 100 - 100 Base Ignite Damage", "+50% Ignite chance"};
    CHECK(ailmentDps(withLines({base[0], base[1]}), "ignite") == Approx(70));                       // 1 stack by default
    CHECK(ailmentDps(withLines({base[0], base[1], "+1 Ignite limit"}), "ignite") == Approx(140));   // 2 stacks
    CHECK(ailmentDps(withLines({base[0], base[1], "+5 Ignite limit"}), "ignite") == Approx(252));   // hit rate: 3.6
    CHECK(ailmentDps(withLines({base[0], base[1], "+5 Ignite limit", "Inflicts 1 additional stack(s) of Ignite"}),
                     "ignite") == Approx(420));                                                    // 7.2, capped at 6

    // "+1 Ignite limit for Numbed enemies": only while the target is Numbed (here by the follower).
    auto withFollower = [&](bool numbed) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"},
                                  {"lines", {base[0], base[1], "+1 Ignite limit for Numbed enemies"}}});
        if (numbed) build["follower"] = {{"name", "Test Follower"}, {"ailments", {"Numbed"}}};
        return ailmentDps(calculateMainSkillDps(loadBuild(attackData(), build)), "ignite");
    };
    CHECK(withFollower(false) == Approx(70));
    CHECK(withFollower(true) == Approx(140));
}

TEST_CASE("Additional Ignite Damage per stack of Ignite on the enemy, and per stack additionally inflicted") {
    const char* base[] = {"Adds 100 - 100 Base Ignite Damage", "+50% Ignite chance"};
    const char* perStack = "For each stack of Ignite an enemy has, +9% additional Ignite Damage to the enemy, up to +27%";
    CHECK(ailmentDps(withLines({base[0], base[1], perStack}), "ignite") == Approx(70 * 1.09));               // 1 stack
    CHECK(ailmentDps(withLines({base[0], base[1], "+1 Ignite limit", perStack}), "ignite") == Approx(140 * 1.18));
    // 3.6 stacks on average count as 3 whole stacks, which already reach the +27% cap.
    CHECK(ailmentDps(withLines({base[0], base[1], "+5 Ignite limit", perStack}), "ignite") == Approx(252 * 1.27));
    CHECK(ailmentDps(withLines({base[0], base[1], "+5 Ignite limit", "Inflicts 1 additional stack(s) of Ignite",
                                "For each stack of Ignite additionally inflicted, +21% additional Ignite Damage"}),
                     "ignite") == Approx(420 * 1.21));
}

TEST_CASE("Burning Shot's explosion: a share of the Ignite DPS once per cooldown, Fiery Blast and Ignition") {
    const char* ignite[] = {"Adds 100 - 100 Base Ignite Damage", "+50% Ignite chance"};
    const char* explode = "This skill causes an explosion upon hitting an Ignited enemy, dealing True Damage equal to 100% of the "
                          "Ignite DPS taken by the enemy to enemies within a 3m radius. This effect's Cooldown for the same enemy: 5s";
    const char* fiery = "When a Projectile of the supported skill hits, +20% additional damage for the explosion for every stack "
                        "of Ignite the enemy has";
    const char* ignition = "When the supported skill's explosions deal damage, +34% additional Ignite Damage taken by enemies for 4 s";

    // Test Strike: Ignite 70 DPS (1 stack); 1.8 hits/s, so one explosion every 5 s: 70 x 1 x 0.2.
    SkillDpsResult r = withLines({ignite[0], ignite[1], explode});
    CHECK(r.explosionDps == Approx(14));
    CHECK(r.dps == Approx(r.hitDps + 70 + 14));
    CHECK(withLines({explode}).explosionDps == 0.0);   // no Ignite, nothing to explode
    CHECK(withLines({ignite[0], ignite[1], explode, "The supported skill no longer causes explosions on hit"}).explosionDps == 0.0);

    // Fiery Blast: +20% per Ignite stack, one multiplier; 2 stacks with +1 Ignite limit.
    CHECK(withLines({ignite[0], ignite[1], explode, fiery}).explosionDps == Approx(14 * 1.2));
    CHECK(withLines({ignite[0], ignite[1], explode, fiery, "+1 Ignite limit"}).explosionDps == Approx(140 * 1.4 * 0.2));

    // Ignition: +34% for 4 s after each explosion every 5 s: up 80%, so x1.272 on Ignite (and on the explosion).
    SkillDpsResult ign = withLines({ignite[0], ignite[1], explode, ignition});
    CHECK(ailmentDps(ign, "ignite") == Approx(70 * 1.272));
    CHECK(ign.explosionDps == Approx(14 * 1.272));
    CHECK(ailmentDps(withLines({ignite[0], ignite[1], ignition}), "ignite") == Approx(70));   // no explosion, no debuff

    // Combustion: "+15% additional Ignite Duration" multiplies Ignite's duration (3.6 -> 4.14 applied; still 1 stack).
    CHECK(ailmentDps(withLines({ignite[0], ignite[1], "+5 Ignite limit", "+15% additional Ignite Duration"}), "ignite") ==
          Approx(252 * 1.15));

    // Through Fire (owner, 2026-12-31): the trail keeps Ignite at its cap, 6 stacks where the hits alone hold fewer; at the cap already
    // it changes nothing, and without Base Ignite Damage there is no Ignite to hold.
    const char* trail = "The supported skill's Projectiles leave behind them a trail of fire that Ignites enemies in the trail once every 0.06 s";
    CHECK(ailmentDps(withLines({ignite[0], ignite[1], "+5 Ignite limit", trail}), "ignite") == Approx(70 * 6));
    CHECK(ailmentDps(withLines({ignite[0], "+1% Ignite chance", "+5 Ignite limit", trail}), "ignite") == Approx(70 * 6));
    CHECK(ailmentDps(withLines({ignite[0], ignite[1], trail}), "ignite") == Approx(70));
    CHECK(withLines({trail}).dps == Approx(withLines({}).dps));
}

TEST_CASE("Additional Affliction effect, Paralysis for Attacks only, and damage against Elites") {
    // +50% and +30% additional: Affliction 100 x 1.5 x 1.3.
    SkillDpsResult a = withLines({"Adds 100 - 100 Base Ignite Damage", "+50% Ignite chance", "+30 Affliction inflicted per second",
                                  "+50% Affliction Effect", "+30% additional Affliction effect"});
    CHECK(ailmentDps(a, "ignite") == Approx(70 * (1 + 1.5 * 1.3)));

    const char* attacksParalyze = "+100% chance for Attacks to inflict Paralysis on hit";
    CHECK(skillWith("Test Strike", {attacksParalyze}).hitDps == Approx(skillWith("Test Strike", {}).hitDps * 1.15));
    CHECK(skillWith("Test Bolt", {attacksParalyze}).hitDps == Approx(skillWith("Test Bolt", {}).hitDps));

    // "against Elites" always counts on the dummy, an Elite (owner); "not fighting an elite" turns it off.
    auto rot = [](bool elite) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Rot";
        build["skills"]["active"][0]["name"] = "Test Rot";
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {"+20% additional Erosion Damage against Elites"}}});
        if (!elite) build["config"]["flags"] = {"not fighting an elite"};
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    CHECK(rot(true) == Approx(rot(false) * 1.2));
}

TEST_CASE("Ice Puppet's Ice Cage: 4 stacks on a Frostbitten target, up all the time on the dummy (owner)") {
    const char* cage = "Focus energy to create an ice prison Near yourself and the Pact Holder, which debuffs Frostbitten enemies "
                       "inside every second and makes them take +10% additional Cold Damage, up to 4 stacks, for 6s.";
    auto run = [&](std::vector<std::string> pactLines, bool frostbitten, std::vector<std::string> gear = {}) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", gear}});
        build["pactspirits"] = nlohmann::json::array({{{"name", "Ice Puppet"}, {"lines", pactLines}}});
        if (frostbitten) build["config"]["flags"] = nlohmann::json::array({"frostbitten"});
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const double chilled = run({}, true).hitDps;
    // The prison's 6 s and the debuff's 6 s after it cover the fixed 10 s cooldown: +40% additional Cold Damage taken.
    const SkillDpsResult caged = run({cage, "Cooldown: 10s"}, true);
    CHECK(caged.hitDps == Approx(chilled * 1.4));
    CHECK(run({cage, "Cooldown: 10s"}, false).hitDps == Approx(run({}, false).hitDps));   // needs Frostbite
    // A longer cooldown (made-up 20 s) shows the uptime; Cooldown Recovery Speed does not shorten it, Skill Effect
    // Duration lengthens the debuff.
    CHECK(run({cage, "Cooldown: 20s"}, true).hitDps == Approx(chilled * (1.0 + 0.4 * 12.0 / 20.0)));
    CHECK(run({cage, "Cooldown: 20s"}, true, {"+100% Cooldown Recovery Speed"}).hitDps /
              run({}, true, {"+100% Cooldown Recovery Speed"}).hitDps ==
          Approx(1.0 + 0.4 * 12.0 / 20.0));
    CHECK(run({cage, "Cooldown: 20s"}, true, {"+50% Skill Effect Duration"}).hitDps /
              run({}, true, {"+50% Skill Effect Duration"}).hitDps ==
          Approx(1.0 + 0.4 * 15.0 / 20.0));
}

// Other ways of Numbing add on top of the skills' one stack (owner, 2026-11-10; docs/review/numbed-questions.md 8-11):
// "Every N time(s) Lightning Damage is dealt, inflicts K stack(s) of Numbed ... Interval: I s" holds K x 2 s / I
// (durations added). Thunder Spike's True Body: each application its own group (owner's clips, 2026-11-22), on the first
// use at least its 1 s interval after the last; cast here once a second, so 2 groups are held.
TEST_CASE("Numbed: True Body's own stack and the gear line's stacks every interval add to the skills' stack") {
    auto spark = [](std::initializer_list<const char*> lines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        build["config"]["vars"]["triggered casts per second"] = 1.0;
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    const char* numb = "Inflicts Numbed when dealing Hit Lightning Damage";
    const char* trueBody = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
                           "of the enemy hit. Interval: 1 s";
    const char* every = "Every 3 time(s) Lightning Damage is dealt, inflicts 2 stack(s) of Numbed on enemies within 10 m nearby. Interval: 1 s";
    const double plain = spark({});
    CHECK(spark({trueBody}) == Approx(plain * 1.10));          // its own 2 groups of 1 alone
    CHECK(spark({numb, trueBody}) == Approx(plain * 1.15));    // the skill's stack and its own 2
    CHECK(spark({numb, every}) == Approx(plain * 1.25));       // 1 + 2 x 2 s / 1 s
    CHECK(spark({numb, every, "+50% Numbed Duration"}) == Approx(plain * 1.35));   // 1 + 2 x 3 s / 1 s
    // True Body's groups take the additional stacks too (owner, 2026-11-22): 2 x (1 + 2), on top of the hit's 1 + 2.
    const char* extra = "Inflicts 2 additional stack(s) of Numbed";
    CHECK(spark({trueBody, extra}) == Approx(plain * 1.30));
    CHECK(spark({numb, trueBody, extra}) == Approx(plain * 1.45));
}

// Owner, 2026-12-29: the hits' Numb counts only when it is new (it cannot be refreshed); special effects and Thunder Spike: Numb can.
TEST_CASE("Numbed inflicted recently: the hits' Numb when it is new, every one of the other sources'") {
    const char* numb = "Inflicts Numbed when dealing Hit Lightning Damage";
    const char* trueBody = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
                           "of the enemy hit. Interval: 1 s";
    const char* every = "Every 3 time(s) Lightning Damage is dealt, inflicts 2 stack(s) of Numbed on enemies within 10 m nearby. Interval: 1 s";
    const char* amplifier = "+1% additional Max Damage (multiplies) for each time you inflict Numbed recently. Stacks up to 20 time(s)";
    auto spark = [](std::initializer_list<const char*> lines) { return skillWith("Test Spark", lines, {{"triggered casts per second", 1.0}}); };
    CHECK(spark({amplifier}).numbInflictsPerSecond == 0.0);
    CHECK(spark({amplifier}).hitDps == Approx(spark({}).hitDps));
    CHECK(spark({amplifier, numb}).numbInflictsPerSecond == Approx(0.5));   // a hit a second, a new Numb every 2 s
    CHECK(spark({amplifier, trueBody}).numbInflictsPerSecond == Approx(1.0));
    CHECK(spark({amplifier, numb, every}).numbInflictsPerSecond == Approx(1.5));   // 2 stacks at once: one time
    CHECK(spark({amplifier, numb, "+100% Numbed Duration"}).numbInflictsPerSecond == Approx(0.25));
    // In 4 s: 2 times, then 6; Config's count wins.
    const auto counted = [&](std::initializer_list<const char*> lines, double times) {
        return skillWith("Test Spark", lines, {{"triggered casts per second", 1.0}, {"numbed inflicted recently", times}}).hitDps;
    };
    CHECK(spark({amplifier, numb}).hitDps == Approx(counted({amplifier, numb}, 2.0)));
    CHECK(spark({amplifier, numb, every}).hitDps == Approx(counted({amplifier, numb, every}, 6.0)));
    CHECK(counted({amplifier, numb}, 6.0) > counted({amplifier, numb}, 2.0));
}

// Owner's clips, 2026-11-22 (Thunder Spike on Rhythm, the Numbed icon read frame by frame): True Body's stack came every
// 1 s with Rhythm every 0.5 s or 1 s (2 held all the time) and every 1.6 s with Rhythm every 0.8 s (1, and 2 for 0.4 s
// of each 1.6 s): the first use at least its 1 s interval after the last, each stack 2 s.
TEST_CASE("Numbed: True Body lands on the first use an interval after the last") {
    const char* trueBody = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
                           "of the enemy hit. Interval: 1 s";
    auto spark = [&](double usesPerSecond, bool withBody) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", withBody ? nlohmann::json{trueBody} : nlohmann::json::array()}});
        build["config"]["vars"]["triggered casts per second"] = usesPerSecond;
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    CHECK(spark(2.0, true) / spark(2.0, false) == Approx(1.10));     // every 0.5 s: 2 held
    CHECK(spark(1.0, true) / spark(1.0, false) == Approx(1.10));     // every 1 s: 2 held
    CHECK(spark(1.25, true) / spark(1.25, false) == Approx(1.0625)); // every 0.8 s: one every 1.6 s, 1.25 held
}

// Owner, 2026-11-25 (Legolas's clips: Thunder Spike on a 0.8 s Rhythm drops to 5 Numbed for ~0.4 s every ~2.4 s): the
// triggered skill's hits' Numb cannot be renewed until it runs out (2 s), so it comes back on the use 2.4 s after it landed:
// gone 0.4 s of every 2.4 s. True Body's groups land every 1.6 s. With 4 additional stacks each lands 5, up to 10 held.
TEST_CASE("Numbed: a triggered skill's hits' Numb waits for the next use, and the DPS averages the dips") {
    const char* trueBody = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
                           "of the enemy hit. Interval: 1 s";
    const char* numb = "Inflicts Numbed when dealing Hit Lightning Damage";
    auto spark = [](double rate, std::initializer_list<const char*> lines, double stacks = -1.0) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        nlohmann::json own = nlohmann::json::array();
        for (const char* l : lines) own.push_back(l);
        build["skills"]["active"][0]["supports"] = {{{"name", "Test Canvas (Noble)"}, {"stars", 1}, {"lines", own}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Inflicts 4 additional stack(s) of Numbed"}}});
        if (rate > 0.0) build["config"]["vars"]["triggered casts per second"] = rate;
        if (stacks >= 0.0) build["config"]["vars"]["numbed stacks"] = stacks;
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const double plain = spark(1.25, {}).hitDps;
    // The hits' Numb alone: 5 stacks 2 s of every 2.4 s.
    const SkillDpsResult hits = spark(1.25, {numb});
    CHECK(hits.hitDps / plain == Approx(1.0 + 0.25 * 2.0 / 2.4));
    CHECK(hits.numbedCycle.seconds == Approx(2.4));
    // With True Body: 10, and 5 while the hits' Numb is gone and True Body holds one group: 0.4 s of every 2.4 s.
    const SkillDpsResult both = spark(1.25, {numb, trueBody});
    const double at10 = spark(1.25, {numb, trueBody}, 10.0).hitDps, at5 = spark(1.25, {numb, trueBody}, 5.0).hitDps;
    CHECK(at10 / plain == Approx(1.5));
    CHECK(both.hitDps == Approx(at10 * 2.0 / 2.4 + at5 * 0.4 / 2.4));
    CHECK(both.ownNumbStacks == Approx(10.0));
    // A use on the very moment it runs out renews it (every 0.5 s or 1 s), and uses of your own leave no gaps.
    CHECK(spark(2.0, {numb}).numbedCycle.steps.empty());
    CHECK(spark(1.0, {numb, trueBody}).numbedCycle.steps.empty());
    CHECK(spark(0.0, {numb}).numbedCycle.steps.empty());
}

// The same, published by a triggered skill ticked for Full DPS (Test Spark on a 0.8 s Rhythm beside Test Bolt): the dips
// reach the worked-out skill.
TEST_CASE("Numbed: a triggered Full DPS skill's dips reach the worked-out skill") {
    const char* trueBody = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
                           "of the enemy hit. Interval: 1 s";
    auto bolt = [&](double stacks) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Bolt";
        build["skills"]["active"][0]["name"] = "Test Bolt";
        build["skills"]["active"].push_back(
            {{"name", "Test Spark"}, {"full_dps", true},
             {"supports", {{{"name", "Test Canvas (Noble)"}, {"stars", 1},
                            {"lines", {"Triggers the supported skill on the closest enemy within 20m every 0.8s.", trueBody}}}}}});
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {"Inflicts Numbed when dealing Hit Lightning Damage", "Inflicts 4 additional stack(s) of Numbed",
                                             "+16% additional damage to Numbed enemies. For every stack of Numbed the enemy has, +1% additional damage"}}});
        if (stacks >= 0.0) build["config"]["vars"]["numbed stacks"] = stacks;
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const SkillDpsResult r = bolt(-1.0), at10 = bolt(10.0), at5 = bolt(5.0);
    REQUIRE(!r.numbedCycle.steps.empty());
    CHECK(r.numbedCycle.seconds == Approx(4.8));
    CHECK(at10.hitDps / at5.hitDps == Approx(1.26 / 1.21));
    CHECK(r.hitDps == Approx(at10.hitDps * 2.0 / 2.4 + at5.hitDps * 0.4 / 2.4));
}

// Owner, 2026-11-22 (gale slash lego2): a skill's own Numbed Effect (Thunder Spike: Tremble) raises every stack it
// applies: its hits' Numb with the additional stacks, and its own lines' stacks.
TEST_CASE("Numbed: a skill's own Numbed Effect raises its hits' stacks too") {
    auto spark = [](bool own) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        if (own) build["skills"]["active"][0]["supports"] = {{{"name", "Test Canvas (Noble)"}, {"stars", 1}, {"lines", {"+100% Numbed Effect"}}}};
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                                  {"lines", {"Inflicts Numbed when dealing Hit Lightning Damage", "Inflicts 2 additional stack(s) of Numbed"}}});
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    CHECK(spark(true) / spark(false) == Approx(1.30 / 1.15));   // 3 stacks at +10% against +5%
}

// Owner, 2026-11-11 (Killer_Sage_forking: Thunder Spike's Numb and Tremble beside Forking Thunder): each other skill
// ticked for Full DPS gets its own calculation and publishes the Numbed stacks its own lines keep up, at its own strength
// a stack; its Numbed Effect lines raise only those (Tremble). Every calculation adds them, up to 10.
TEST_CASE("Numbed: another Full DPS skill's own stacks reach the worked-out skill at their own strength") {
    const char* trueBody = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
                           "of the enemy hit. Interval: 1 s";
    auto spark = [&](bool tick, std::initializer_list<const char*> boltLines) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        nlohmann::json lines = nlohmann::json::array();
        for (const char* l : boltLines) lines.push_back(l);
        nlohmann::json bolt = {{"name", "Test Bolt"}, {"supports", {{{"name", "Test Canvas (Noble)"}, {"stars", 1}, {"lines", lines}}}}};
        if (tick) bolt["full_dps"] = true;
        build["skills"]["active"].push_back(bolt);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Inflicts Numbed when dealing Hit Lightning Damage"}}});
        build["config"]["vars"]["triggered casts per second"] = 1.0;   // True Body every 1 s: 2 held
        return loadBuild(attackData(), build);
    };
    const double shared = calculateMainSkillDps(spark(false, {trueBody})).hitDps;   // not ticked: its stack is not there
    const BuildState ticked = spark(true, {trueBody, "+72% Numbed Effect"});
    REQUIRE(ticked.fullDpsNumbed.size() == 1);
    CHECK(ticked.fullDpsNumbed[0].skill == "Test Bolt");
    CHECK(ticked.fullDpsNumbed[0].stacks == Approx(2.0));
    CHECK(ticked.fullDpsNumbed[0].perStack == Approx(5.0 * 1.72));
    // Test Spark's own stack at +5%, Test Bolt's 2 at +8.6%.
    CHECK(calculateMainSkillDps(ticked).hitDps == Approx(shared * (1.0 + 0.05 + 0.172) / 1.05));
    CHECK(spark(true, {"+72% Numbed Effect"}).fullDpsNumbed.empty());   // no Numbing of its own: not worked out
}

// Owner, 2026-11-23 (Bmlego_gale2 without the Assassin's "Inflicts Numbed when dealing Hit Lightning Damage"): True Body
// and Thunder Spike: Numb Numb with no way of Numbing, and the worked-out skill gets those stacks without one of its own.
TEST_CASE("Numbed: another Full DPS skill's own stacks need no way of Numbing") {
    const char* trueBody = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
                           "of the enemy hit. Interval: 1 s";
    auto spark = [&](bool tick) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        nlohmann::json bolt = {{"name", "Test Bolt"}, {"supports", {{{"name", "Test Canvas (Noble)"}, {"stars", 1}, {"lines", {trueBody}}}}}};
        if (tick) bolt["full_dps"] = true;
        build["skills"]["active"].push_back(bolt);
        build["config"]["vars"]["triggered casts per second"] = 1.0;   // True Body every 1 s: 2 held
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    CHECK(spark(true) / spark(false) == Approx(1.10));   // Test Bolt's 2 stacks, nothing of Test Spark's
}

// Owner, 2026-11-26 (Grosa2_11_26: the Advanced Dummy's Debuff Timeline showed no Numbed stacks with Thunder Spike's 10 in
// the damage): the Dummy's Numbed row holds every stack on the dummy, the other Full DPS skills' too, from the first hit.
TEST_CASE("Numbed: the Dummy's row holds another Full DPS skill's stacks") {
    const char* trueBody = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
                           "of the enemy hit. Interval: 1 s";
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Test Spark";
    build["skills"]["active"][0]["name"] = "Test Spark";
    build["skills"]["active"].push_back({{"name", "Test Bolt"}, {"full_dps", true},
                                         {"supports", {{{"name", "Test Canvas (Noble)"}, {"stars", 1}, {"lines", {trueBody}}}}}});
    build["config"]["vars"]["triggered casts per second"] = 1.0;   // True Body every 1 s: 2 held
    const SkillDpsResult r = calculateMainSkillDps(loadBuild(attackData(), build));
    const auto row = std::ranges::find_if(r.coldRamps, [](const ColdRamp& c) { return c.var == "numbed stacks"; });
    REQUIRE(row != r.coldRamps.end());
    CHECK(row->held == Approx(2.0));
    CHECK(row->perSecond == 0.0);
}

// Owner, 2026-11-21 (gale slash lego2: Tremble did nothing with "numbed stacks" set): Config's count is the total held,
// and the skills' own stacks within it keep their own strength.
TEST_CASE("Numbed: with Config's count set, another Full DPS skill's own stacks keep their strength") {
    const char* trueBody = "When the skill's Shadow Strike True Body hits an enemy, it inflicts 1 stack of Numbed on enemies within 1000 m "
                           "of the enemy hit. Interval: 1 s";
    auto spark = [&](bool tick) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        nlohmann::json bolt = {{"name", "Test Bolt"},
                               {"supports", {{{"name", "Test Canvas (Noble)"}, {"stars", 1}, {"lines", {trueBody, "+72% Numbed Effect"}}}}}};
        if (tick) bolt["full_dps"] = true;
        build["skills"]["active"].push_back(bolt);
        build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", {"Inflicts Numbed when dealing Hit Lightning Damage"}}});
        build["config"]["vars"] = {{"numbed stacks", 3.0}, {"triggered casts per second", 1.0}};
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    // 3 held either way: all shared at +5%, or Test Bolt's own 2 at +8.6% and 1 shared.
    CHECK(spark(true) / spark(false) == Approx((1.0 + 0.172 + 0.05) / 1.15));
}

// The left-over Numb lines (owner, 2026-11-10; docs/review/numbed-questions.md 13-18).
TEST_CASE("Numbed: Thunderous Blow, Jolt, Tremor, Alarmed Awakening, the Assassin slate and Thunderbolt Overload") {
    auto spark = [](std::initializer_list<const char*> lines, nlohmann::json vars = nlohmann::json::object()) {
        nlohmann::json build = attackBuild(false, false);
        build["skills"]["main"] = "Test Spark";
        build["skills"]["active"][0]["name"] = "Test Spark";
        nlohmann::json ring = {{"slot", "Ring 1"}, {"name", "Test Ring"}, {"lines", nlohmann::json::array()}};
        for (const char* l : lines) ring["lines"].push_back(l);
        build["items"].push_back(ring);
        if (!vars.empty()) build["config"]["vars"] = vars;
        return calculateMainSkillDps(loadBuild(attackData(), build)).hitDps;
    };
    const char* numb = "Inflicts Numbed when dealing Hit Lightning Damage";
    const double plain = spark({});
    // Thundercloud: Thunderous Blow: 3 stacks on hit once a second, 2 s each: 6 more.
    CHECK(spark({numb, "All units within the supported skill's area gains a buff: Inflicts 3 stacks of Numbed on hit. "
                       "The effect has a 1s Interval for each target"}) == Approx(plain * 1.35));
    // Voltaic Ripple: Jolt: 3 held (owner, until a dummy test).
    CHECK(spark({numb, "While the supported skill lasts, inflicts 3 stack(s) of Numbed when Reaping"}) == Approx(plain * 1.20));
    // Thunder Focus: Tremor: 50 Focus consumed = 2 x 2 stacks on each Focus strike, 1 a second, 2 s each: 8 more.
    const char* tremor = "For every 25 Focus Pts consumed by the supported skill, the supported skill inflicts 2 additional "
                         "stack(s) of Numbed on hit";
    CHECK(spark({numb, tremor}, {{"focus pts consumed", 50.0}, {"triggered casts per second", 1.0}}) == Approx(plain * 1.45));
    CHECK(spark({numb, tremor}) == Approx(plain * 1.05));   // no Focus strikes: nothing more
    // Thundercloud: Alarmed Awakening: +42% additional damage while there is a stack, one stack fewer held.
    const char* alarmed = "The supported skill consumes 1 stack of Numbed on the enemy on hit, dealing 42% additional damage "
                          "to the enemy over the next 1s. Interval: 1s";
    CHECK(spark({numb, "Inflicts 3 additional stack(s) of Numbed", alarmed}) == Approx(plain * 1.15 * 1.42));
    // Assassin slate: no Agility Blessing to spend, no Numb from it.
    const char* slate = "Consumes 3 stack(s) of Agility Blessing when dealing Lightning Damage to inflict 2 stack(s) of Numbed "
                        "on enemies within 10m around the target. Interval: 1 s";
    CHECK(parseModLine(slate).ok);
    CHECK(spark({numb, slate}) == Approx(plain * 1.05));
    // Thunderbolt Overload's guaranteed Numb is the skill's own stack.
    CHECK(spark({"This skill is guaranteed to inflict 1 stack(s) of Numbed on hit"}) == Approx(plain * 1.05));
    const ParseResult bolt = parseModLine("While Selves of All Realms is active, this skill is guaranteed to inflict 1 stack(s) of "
                                          "Numbed on hit");
    REQUIRE(bolt.ok);
    CHECK(bolt.mods.at(0).stat == "InflictNumbedOnLightningHit");
    CHECK(bolt.mods.at(0).conditions.size() == 1);
}

TEST_CASE("Frostbite Rating raises Cold damage over time") {
    // "For every 1 Frostbite Rating, +1% additional Cold Damage taken": not hits alone.
    const auto dps = [](const char* skill, std::vector<std::string> lines) {
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                            {"items", {{{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", lines}}}}})).ailments.at(0).dps;
    };
    CHECK(dps("Frost Terra", {"+50 to Max Frostbite Rating"}) == Approx(dps("Frost Terra", {}) * 1.6 / 1.1));
    CHECK(dps("Frost Terra", {"+50 to Max Frostbite Rating", "+100% Frostbite Effect"}) == Approx(dps("Frost Terra", {}) * 2.2 / 1.1));
    CHECK(dps("Path of Flames", {"+50 to Max Frostbite Rating"}) == Approx(dps("Path of Flames", {})));
}

TEST_CASE("Path of Flames counts twice in each Reap, its damage over time once") {
    // Owner's clips, 2027-01-02: 411 a Reap, 821 on top of the dummy; Frost Terra never doubled.
    const auto with = [](const char* skill, bool off, std::vector<std::string> lines) {
        nlohmann::json build = {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                {"items", {{{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", lines}}}}};
        if (off) build["config"]["flags_off"] = {"path of flames reaped twice"};
        return calculateMainSkillDps(loadBuild(gameData(), build));
    };
    const std::vector<std::string> reap = {"Reaps 0.2 s of Damage Over Time when dealing Damage Over Time. The effect has a 1 s "
                                           "Recovery Time against the same target", "+50% Reaping Duration"};
    const SkillDpsResult twice = with("Path of Flames", false, reap), once = with("Path of Flames", true, reap);
    REQUIRE(once.ailments.size() == 1);
    CHECK(once.reapingDps == Approx(once.ailments[0].dps * 0.3));
    CHECK(twice.reapingDps == Approx(once.reapingDps * 2.0));
    CHECK(twice.ailments[0].dps == Approx(once.ailments[0].dps));
    CHECK(twice.reapsPerSecond == once.reapsPerSecond);
    const SkillDpsResult terra = with("Frost Terra", false, reap);
    double dot = 0.0;
    for (const AilmentDps& a : terra.ailments) dot += a.dps;
    CHECK(terra.reapingDps == Approx(dot * 0.3));
    CHECK_FALSE(loadBuild(gameData(), {{"skills", {{"main", "Path of Flames"}, {"active", {{{"name", "Path of Flames"}, {"level", 20}}}}}}})
                    .config.flags.contains("path of flames reaped twice"));   // nothing Reaps: no switch to show
}

TEST_CASE("Sheet: a damage over time skill's Damage Bonus counts Damage Over Time too") {
    // As the game's row and its tooltip (a player's Path of Flames, 2027-01-01). Another skill keeps the two apart.
    const auto with = [](const char* skill, std::vector<std::string> lines) {
        return calculateMainSkillDps(loadBuild(gameData(), {{"skills", {{"main", skill}, {"active", {{{"name", skill}, {"level", 20}, {"supports", nlohmann::json::array()}}}}}},
                                                            {"items", {{{"slot", "Belt"}, {"name", "Test Belt"}, {"lines", lines}}}}}));
    };
    const std::vector<std::string> lines = {"+30% damage", "+45% Damage Over Time", "+20% Fire Damage"};
    const SkillDpsResult path = with("Path of Flames", lines);
    REQUIRE(sheetRow(path, "Damage Bonus"));
    CHECK(sheetRow(path, "Damage Bonus")->value == "75%");
    CHECK(sheetRow(path, "Damage Bonus")->sources.size() == 2);
    CHECK(sheetRow(path, "Fire Damage Bonus")->value == "20%");
    CHECK_FALSE(sheetRow(path, "Damage over Time Bonus"));
    const SkillDpsResult bolt = with("Frost Spike", lines);
    REQUIRE(sheetRow(bolt, "Damage Bonus"));
    CHECK(sheetRow(bolt, "Damage Bonus")->value == "30%");
}

TEST_CASE("Sheet: ailment chances, DoT and ailment bonuses, Affliction, Reaping and Numbed Effect, only when used") {
    // Owner, 2026-11-22: each chance on the Other tab (as the game's Frostbite Chance); the rest in "Not on the in-game sheet".
    const SkillDpsResult plain = withLines({"+30% Ignite Damage", "+20% Damage Over Time", "+50% Affliction Effect"});
    for (const char* name : {"Ignite Chance", "Ignite Damage Bonus", "Damage over Time Bonus", "Affliction Effect",
                             "Reaping Recovery Speed", "Numbed Effect"})
        CHECK_FALSE(sheetRow(plain, name));

    const SkillDpsResult ignite = withLines({"Adds 100 - 100 Base Ignite Damage", "+50% Ignite chance", "+30% Ignite Damage",
                                             "+20% Damage Over Time", "+20% Ailment Damage", "+30 Affliction inflicted per second",
                                             "+50% Affliction Effect"});
    const SheetStat* chance = sheetRow(ignite, "Ignite Chance");
    REQUIRE(chance);
    CHECK(chance->group == "Other");
    CHECK(chance->value == "50%");
    CHECK_FALSE(sheetRow(ignite, "Wilt Chance"));
    for (const auto& [name, value] : {std::pair{"Ignite Damage Bonus", "30%"}, {"Damage over Time Bonus", "20%"},
                                      {"Ailment Damage Bonus", "20%"}, {"Affliction Effect", "50%"},
                                      {"Affliction gained a second", "30"}}) {
        const SheetStat* row = sheetRow(ignite, name);
        REQUIRE(row);
        CHECK(row->group == "Not on the in-game sheet");
        CHECK(row->value == value);
    }

    const SkillDpsResult reap = withLines({"Adds 10 - 30 Base Wilt Damage", "+100% Wilt chance",
                                           "Reaps 0.5 s of Damage Over Time when dealing Damage Over Time. The effect has a 2 s "
                                           "Recovery Time against the same target",
                                           "+100% Reaping Recovery Speed"});
    REQUIRE(sheetRow(reap, "Wilt Chance"));
    REQUIRE(sheetRow(reap, "Reaping Recovery Speed"));
    CHECK(sheetRow(reap, "Reaping Recovery Speed")->value == "100%");

    // Numbed Effect, with the skill's own Numb on the enemy.
    nlohmann::json build = attackBuild(false, false);
    build["skills"]["main"] = "Test Spark";
    build["skills"]["active"][0]["name"] = "Test Spark";
    build["items"].push_back({{"slot", "Ring 1"}, {"name", "Test Ring"},
                              {"lines", {"Inflicts Numbed when dealing Hit Lightning Damage", "+20% Numbed Effect",
                                         "+50% additional Numbed Effect"}}});
    const SkillDpsResult numbed = calculateMainSkillDps(loadBuild(attackData(), build));
    REQUIRE(sheetRow(numbed, "Numbed Effect"));
    CHECK(sheetRow(numbed, "Numbed Effect")->value == "20%");
    REQUIRE(sheetRow(numbed, "Additional Numbed Effect"));
    CHECK(sheetRow(numbed, "Additional Numbed Effect")->value == "50%");
}

TEST_CASE("Coverage Set 3 (owner, 2026-12-04): Trauma rolls, ailment chance for attacks, Warlock, DoT taken by Cursed enemies") {
    const char* base = "Adds 100 - 100 Base Trauma Damage";
    const double plain = ailmentDps(withLines({base, "+100% Trauma chance"}), "trauma");
    REQUIRE(plain > 0.0);
    // Crossbow: "chance to deal double Trauma Damage" is x(1 + chance), capped at double.
    CHECK(ailmentDps(withLines({base, "+100% Trauma chance", "+12% chance to deal double Trauma Damage"}), "trauma") ==
          Approx(plain * 1.12));
    CHECK(ailmentDps(withLines({base, "+100% Trauma chance", "+70% chance to deal double Trauma Damage",
                                "+70% chance to deal double Trauma Damage"}), "trauma") == Approx(plain * 2.0));
    // Shadowdancer: "+12% additional Trauma Damage dealt by Critical Strikes": averaged over the crit chance.
    const SkillDpsResult onCrit = withLines({base, "+100% Trauma chance", "+12% additional Trauma Damage dealt by Critical Strikes"});
    REQUIRE(onCrit.critChance > 0.0);
    CHECK(ailmentDps(onCrit, "trauma") == Approx(plain * (1.0 + 0.12 * onCrit.critChance)));
    // Musket: "+X% chance for Attacks to inflict Damaging Ailments" is that much Ignite, Wilt and Trauma chance for attacks.
    CHECK(ailmentDps(withLines({base, "+50% chance for Attacks to inflict Damaging Ailments"}), "trauma") ==
          Approx(ailmentDps(withLines({base, "+50% Trauma chance"}), "trauma")));
    CHECK_FALSE(parseModLine("+15% chance for Attacks to inflict Damaging Ailments").mods.at(0).requiredTags == 0);
    // Warlock: every +2% chance is +1% damage, past 100% too.
    const char* warlock = "For every +2% Ignite, Wilt, and Trauma Chance, +1% Ignite, Wilt, and Trauma Damage respectively";
    CHECK(ailmentDps(withLines({base, "+150% Trauma chance", warlock}), "trauma") ==
          Approx(ailmentDps(withLines({base, "+150% Trauma chance", "+75% Trauma Damage"}), "trauma")));
    // Entangled Pain: the enemy takes more DoT while cursed, as "+39% additional Damage Over Time" does for you.
    auto cursed = [&](const char* line) {
        nlohmann::json build = attackBuild(false, false);
        build["items"].push_back({{"slot", "Gloves"}, {"name", "Test Gloves"}, {"lines", {base, "+100% Trauma chance", line}}});
        build["config"]["flags"] = nlohmann::json::array({"cursed"});
        return calculateMainSkillDps(loadBuild(attackData(), build));
    };
    const SkillDpsResult taken = cursed("+39% additional Damage Over Time taken by Cursed enemies");
    CHECK(ailmentDps(taken, "trauma") == Approx(ailmentDps(cursed("+39% additional Damage Over Time"), "trauma")));
    CHECK(taken.hitDps == Approx(withLines({base, "+100% Trauma chance"}).hitDps));
}

TEST_CASE("Frost Spike: Offshoot's Max Frostbite Rating reaches your other skills (issue #79)") {
    const auto rating = [](bool own, bool other, const char* medium, bool handCast = true, bool still = true) {
        const nlohmann::json offshoot = {{"name", "Frost Spike: Offshoot (Magnificent)"}, {"stars", 1}, {"tier", "0"}, {"lines", {"+20 Max Frostbite Rating for 2 s after using the supported skill"}}};
        nlohmann::json first = {{"name", "Frost Spike"}, {"supports", nlohmann::json::array()}};
        nlohmann::json second = {{"name", "Frost Spike"}, {"hand_cast", handCast}, {"supports", nlohmann::json::array()}};
        if (*medium) second["supports"].push_back({{"name", medium}});
        if (own) first["supports"].push_back(offshoot);
        if (other) second["supports"].push_back(offshoot);
        nlohmann::json build = {{"skills", {{"main", "Frost Spike"}, {"active", {first, second}}}}};
        build["config"]["flags"] = {"frostbitten"};
        if (!still) build["config"]["flags_off"] = {"standing still while attacking"};
        return calculateMainSkillDps(loadBuild(gameData(), build)).frostbiteRating;
    };
    const double plain = rating(false, false, "");
    CHECK(rating(true, false, "") == plain + 20.0);
    CHECK(rating(false, true, "Activation Medium: Motionless") == plain + 20.0);
    CHECK(rating(false, true, "Activation Medium: Motionless", false) == plain + 20.0);
    CHECK(rating(false, true, "") == plain + 20.0);
    CHECK(rating(true, true, "Activation Medium: Motionless") == plain + 20.0);   // once
    CHECK(rating(false, true, "", false) == plain);   // never used
    CHECK(rating(false, true, "Activation Medium: Motionless", true, false) == plain);   // moving
}
