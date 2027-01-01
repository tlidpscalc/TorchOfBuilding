#include "tob/Versions.h"
#include "tob/Loadouts.h"

#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>

// Build versions (owner, 2027-01-01): tob/Versions.h.

using namespace tob;
using json = nlohmann::json;
using Part = VersionChange::Part;

namespace {

json buildFile(const char* name) {
    std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/" + name);
    return json::parse(in);
}

// Three releases of a build played on: a better helmet and a level, then another skill.
struct History {
    json first = json::parse(R"({
      "character_level": 60, "hero": "A|B", "traits": {"tree": "T", "nodes": [{"name": "N", "level": 1}]},
      "inventory": [{"id": 1, "slot": "Helmet", "name": "Cap", "lines": ["+10% damage", "+5 Strength"]}],
      "equipped": {"Helmet": 1}, "items": [{"id": 1, "slot": "Helmet", "name": "Cap", "lines": ["+10% damage", "+5 Strength"]}],
      "skills": {"main": "Bolt", "active": [{"name": "Bolt", "level": 10, "supports": [{"name": "S1", "level": 1}, {"name": "S2"}, null]}, null], "passive": []},
      "config": {"flags": ["cursed"], "vars": {"enemies": 1}}})");
    json second = first, third;
    json versions = json::array();
    History() {
        second["character_level"] = 75;
        second["inventory"][0]["lines"] = {"+20% damage", "+5 Strength"};   // the same item edited: a loadout would follow it
        second["items"][0]["lines"] = {"+20% damage", "+5 Strength"};
        third = second;
        third["skills"]["main"] = "Spike";
        third["skills"]["active"][1] = {{"name", "Spike"}, {"level", 20}, {"supports", json::array()}};
        int day = 0;
        for (const json& b : {first, second, third})
            versions = addVersion(versions, b, {.name = "Day " + std::to_string(++day), .note = {}, .date = "2027-01-01", .level = b["character_level"], .dps = 1000.0 * day});
    }
};

const VersionChange* find(const std::vector<VersionChange>& changes, Part part) {
    const auto it = std::ranges::find_if(changes, [&](const VersionChange& c) { return c.part == part; });
    return it == changes.end() ? nullptr : &*it;
}

} // namespace

TEST_CASE("Versions: each comes back as it was released, and only the first is kept whole") {
    const History h;
    REQUIRE(h.versions.size() == 3);
    CHECK(h.versions[0].contains("build"));
    CHECK_FALSE(h.versions[1].contains("build"));
    CHECK(versionBuild(h.versions, 0) == h.first);
    CHECK(versionBuild(h.versions, 1) == h.second);
    CHECK(versionBuild(h.versions, 2) == h.third);
    CHECK_FALSE(versionBuild(h.versions, 3));
    CHECK_FALSE(versionBuild(h.versions, -1));
    const auto list = versionList(h.versions);
    CHECK(list[1].name == "Day 2");
    CHECK(list[1].level == 75);
    CHECK(list[2].dps == 3000.0);
}

TEST_CASE("Versions: deleting one leaves the others as released") {
    const History h;
    const json noFirst = removeVersion(h.versions, 0), noMiddle = removeVersion(h.versions, 1), noLast = removeVersion(h.versions, 2);
    CHECK(versionBuild(noFirst, 0) == h.second);
    CHECK(versionBuild(noFirst, 1) == h.third);
    CHECK(versionBuild(noMiddle, 0) == h.first);
    CHECK(versionBuild(noMiddle, 1) == h.third);
    CHECK(versionBuild(noLast, 1) == h.second);
    CHECK(removeVersion(h.versions, 9) == h.versions);
}

TEST_CASE("Versions: names stay apart, a note can be edited and taken out") {
    const History h;
    json v = addVersion(h.versions, h.third, {.name = "Day 3"});
    CHECK(versionList(v)[3].name == "Day 3 (2)");
    v = editVersion(v, 3, "Day 1", "new boots");
    CHECK(versionList(v)[3].name == "Day 1 (2)");
    CHECK(versionList(v)[3].note == "new boots");
    CHECK(versionList(editVersion(v, 3, "Day 1 (2)", ""))[3].note.empty());
    CHECK(versionBuild(v, 3) == h.third);
    CHECK(versionList(addVersion(json::array(), h.first, {}))[0].name == "Version 1");
}

TEST_CASE("Versions: taken out of a build and put back, also from a loadout an older app left them in") {
    const History h;
    json file = withVersions(h.third, h.versions);
    CHECK(file.contains("versions"));
    CHECK(takeVersions(file) == h.versions);
    CHECK(file == h.third);
    CHECK_FALSE(withVersions(h.third, json::array()).contains("versions"));
    json old = withVersions(addLoadout(h.third, "B", true), json());
    old["loadouts"]["list"][0]["parts"]["versions"] = h.versions;
    CHECK(takeVersions(old) == h.versions);
    CHECK_FALSE(old["loadouts"]["list"][0]["parts"].contains("versions"));
    json odd = {{"versions", 5}};
    CHECK(takeVersions(odd).empty());
}

TEST_CASE("Versions: one that cannot be read says so and does not stop the rest") {
    const History h;
    json v = h.versions;
    v[1]["patch"] = json::parse(R"([{"op": "copy", "from": "/skills", "path": "/more"}])");   // never ours: copies can double a build
    CHECK(versionBuild(v, 0) == h.first);
    CHECK_FALSE(versionBuild(v, 1));
    CHECK_FALSE(versionBuild(v, 2));
    v[1]["patch"] = json::parse(R"([{"op": "remove", "path": "/not/there"}])");
    CHECK_FALSE(versionBuild(v, 1));
    v = addVersion(v, h.third, {.name = "Again"});   // kept whole after one that cannot be read
    CHECK(versionBuild(v, 3) == h.third);
    v = json::parse(R"([null, 3, {"name": 7, "level": "x", "dps": "y"}])");
    CHECK(versionList(v).size() == 3);
    CHECK_FALSE(versionBuild(v, 2));
    CHECK(removeVersion(v, 0).size() == 2);
}

TEST_CASE("Versions: what changed from one to the next") {
    const History h;
    auto c = versionChanges(h.first, h.second);
    REQUIRE(c.size() == 2);
    CHECK(find(c, Part::Level)->countAfter == 75);
    CHECK(find(c, Part::Gear)->where == "Helmet");
    CHECK(find(c, Part::Gear)->removed == std::vector<std::string>{"+10% damage"});
    CHECK(find(c, Part::Gear)->added == std::vector<std::string>{"+20% damage"});
    c = versionChanges(h.second, h.third);
    REQUIRE(c.size() == 2);
    CHECK(find(c, Part::MainSkill)->after == "Spike");
    CHECK(find(c, Part::ActiveSkill)->before.empty());
    CHECK(find(c, Part::ActiveSkill)->atBefore == -1);
    CHECK(find(c, Part::ActiveSkill)->atAfter == 1);
    CHECK(versionChanges(h.third, h.third).empty());

    json d = h.first;   // supports: one swapped, one levelled; the skill in another slot is no change of its own
    d["skills"]["active"] = json::parse(R"([null, {"name": "Bolt", "level": 10, "supports": [{"name": "S1", "level": 9}, {"name": "S3"}, null]}])");
    d["config"] = json::parse(R"({"flags": [], "vars": {"enemies": 3}})");
    c = versionChanges(h.first, d);
    REQUIRE(c.size() == 2);
    const auto picks = find(c, Part::ActiveSkill)->picks;   // S1 levelled, S3 where S2 was
    REQUIRE(picks.size() == 2);
    CHECK((picks[0].before == "S1" && picks[0].after == "S1" && picks[0].atAfter == 0));
    CHECK((picks[1].before == "S2" && picks[1].after == "S3" && picks[1].atBefore == 1));
    CHECK(find(c, Part::Config)->changed == std::vector<std::string>{"cursed", "enemies"});
}

TEST_CASE("Versions: one thing in the place of another is one change, and a place left empty is too") {
    const json a = json::parse(R"({
      "items": [{"slot": "Belt", "name": "A", "lines": ["+1 x"]}, {"slot": "Boots", "name": "B", "lines": ["+2 x"]}],
      "skills": {"active": [{"name": "One", "supports": []}, {"name": "Two", "supports": []}]},
      "pactspirits": [{"name": "P", "level": 6, "fates": {"0": {"name": "F", "values": [1]}, "1": {"name": "G", "values": []}}}],
      "slates": [{"name": "S", "lines": ["+3 x"], "cell": [0, 0]}, {"name": "T", "lines": ["+4 x"], "cell": [2, 2]}],
      "talents": [{"board": "Q", "core": ["C1", "C2"], "nodes": []}],
      "follower": {"name": "W", "innate": {"name": "I", "supports": ["a"]}, "skills": [{"name": "K", "supports": []}]}})");
    json b = a;
    b["items"] = json::parse(R"([{"slot": "Belt", "name": "C", "lines": ["+1 x"]}])");
    b["skills"]["active"] = json::parse(R"([{"name": "Two", "supports": [null]}, {"name": "Three", "supports": []}])");   // Two moved up
    b["pactspirits"][0]["fates"] = json::parse(R"({"0": {"name": "H", "values": []}, "1": {"name": "G", "values": []}})");
    b["slates"][0] = json::parse(R"({"name": "U", "lines": ["+5 x"], "cell": [0, 0]})");
    b["slates"][1]["cell"] = {3, 3};
    b["talents"][0]["core"] = {"C1", "C3"};
    b["follower"]["innate"]["supports"] = {"b"};
    b["follower"]["skills"][0]["tempered"] = "hot";
    const auto c = versionChanges(a, b);
    auto all = [&](Part part) {
        std::vector<VersionChange> of;
        for (const auto& x : c)
            if (x.part == part) of.push_back(x);
        return of;
    };
    const auto gear = all(Part::Gear);
    REQUIRE(gear.size() == 2);
    CHECK((gear[0].before == "A" && gear[0].after == "C" && gear[0].removed.empty()));   // its line is on both
    CHECK((gear[1].before == "B" && gear[1].atAfter == -1));
    const auto skills = all(Part::ActiveSkill);
    REQUIRE(skills.size() == 2);   // Two is the same in another slot; One and Three are not in the same slot
    CHECK((skills[0].before == "One" && skills[0].after.empty()));
    CHECK((skills[1].before.empty() && skills[1].after == "Three"));
    const auto pacts = all(Part::Pactspirit);
    REQUIRE(pacts.size() == 1);
    REQUIRE(pacts[0].picks.size() == 1);
    CHECK((pacts[0].picks[0].before == "F" && pacts[0].picks[0].after == "H"));
    const auto slates = all(Part::Slate);
    REQUIRE(slates.size() == 2);   // U lies where S lay, but is another slate
    CHECK((slates[0].before == "S" && slates[0].atAfter == -1));
    CHECK((slates[1].atBefore == -1 && slates[1].after == "U"));
    CHECK(all(Part::SlatesMoved).at(0).countAfter == 1);
    CHECK(all(Part::Talents).at(0).picks.size() == 1);
    CHECK(all(Part::FollowerSkill).at(0).picks.at(0).after == "b");
    CHECK(all(Part::FollowerSkill).at(1).picks.at(0).after == "hot");
    CHECK_FALSE(all(Part::FollowerSkill).at(1).settings);
    CHECK(all(Part::Follower).empty());
}

TEST_CASE("Versions: which slate changed and which is another one") {
    const auto of = [](const char* before, const char* after) {
        std::vector<std::pair<int, int>> places;
        for (const auto& x : versionChanges({{"slates", json::parse(before)}}, {{"slates", json::parse(after)}}))
            if (x.part == Part::Slate) places.emplace_back(x.atBefore, x.atAfter);
        return places;
    };
    using Places = std::vector<std::pair<int, int>>;
    // The same kind of slate elsewhere with nothing in common: another slate.
    CHECK(of(R"([{"name": "L", "lines": ["+1 a", "+1 b"], "cell": [0, 2]}])", R"([{"name": "L", "lines": ["+1 c", "+1 d"], "cell": [3, 3]}])") == Places{{0, -1}, {-1, 0}});
    // Half its lines kept: the same slate, inscribed again.
    CHECK(of(R"([{"name": "L", "lines": ["+1 a", "+1 b"], "cell": [0, 2]}])", R"([{"name": "L", "lines": ["+1 a", "+1 d"], "cell": [3, 3]}])") == Places{{0, 0}});
    // In the same cell: changed. A copying slate's lines follow its neighbours.
    CHECK(of(R"([{"name": "L", "lines": ["+1 a"], "cell": [0, 2]}])", R"([{"name": "L", "lines": ["+1 c"], "cell": [0, 2]}])") == Places{{0, 0}});
    CHECK(of(R"([{"name": "P", "kind": "sparks", "lines": ["+1 a"], "cell": [0, 2]}])", R"([{"name": "P", "kind": "sparks", "lines": ["+1 c"], "cell": [3, 3]}])") == Places{{0, 0}});
}

TEST_CASE("Versions: a Fate swapped in its slot is one change, also on another Pactspirit") {
    const json before = json::parse(R"({"pactspirits": [{"name": "Anthem", "fates": {"2": {"name": "Strength", "values": []},
        "3": {"name": "Strength", "values": []}, "4": {"name": "Strength", "values": []}, "5": {"name": "Strength", "values": [13.0]}}}]})");
    json after = before;
    after["pactspirits"][0]["name"] = "Backup Power";
    after["pactspirits"][0]["fates"]["2"]["name"] = "Lightning Resistance";
    const auto c = versionChanges(before, after);
    const auto* pact = find(c, Part::Pactspirit);
    REQUIRE(pact);
    REQUIRE(pact->picks.size() == 1);
    CHECK((pact->picks[0].before == "Strength" && pact->picks[0].after == "Lightning Resistance"));
    CHECK((pact->picks[0].atBefore == 2 && pact->picks[0].atAfter == 2));
}

TEST_CASE("Versions: a moved slate, another board's points, and the same loadout compared") {
    const json before = buildFile("Mia_Sage_2.json");
    json after = before;
    for (auto& s : after["slates"])
        if (s.contains("cell")) {
            s["rotation"] = s.value("rotation", 0) + 1;
            break;
        }
    after["talents"][0]["nodes"].erase(0);
    auto c = versionChanges(before, after);
    REQUIRE(c.size() == 2);
    CHECK(find(c, Part::SlatesMoved)->countAfter == 1);
    CHECK(find(c, Part::Talents)->countBefore == find(c, Part::Talents)->countAfter + 3);
    // The newer one shows its first loadout, the older one was released on its second: first against first.
    const json two = addLoadout(before, "Other", false);
    c = versionChanges(two, switchLoadout(two, 0));
    CHECK(c.empty());
}

TEST_CASE("Versions: nothing of any shape stops the comparison") {
    for (const char* odd : {"{}", R"({"items": 3, "slates": [null, 4], "talents": [null], "skills": [], "config": 1, "traits": null, "follower": "x"})",
                            R"({"items": [null, {"slot": 3}], "skills": {"active": 1, "passive": [3]}, "pactspirits": {"a": 1}, "hero_memories": [[]]})"}) {
        const json b = json::parse(odd);
        CHECK_NOTHROW(versionChanges(b, buildFile("Mia_Sage_2.json")));
        CHECK_NOTHROW(versionChanges(buildFile("Mia_Sage_2.json"), b));
    }
}
