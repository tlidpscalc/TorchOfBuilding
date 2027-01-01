#include "tob/Loadouts.h"
#include "tob/GameData.h"
#include "tob/Upgrades.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <nlohmann/json.hpp>

#include <fstream>

// Build Loadouts (owner, 2026-11-22): tob/Loadouts.h.

using namespace tob;
using json = nlohmann::json;

namespace {

const GameData& gameData() {
    static const GameData data = GameData::load(TOB_DATA_DIR);
    return data;
}

json buildFile(const char* name) {
    std::ifstream in(std::string(TOB_DATA_DIR) + "/builds/" + name);
    return json::parse(in);
}

// A small build with each kind of part: two items worn of three, a memory worn, a slate on the board and one off it,
// a prism installed and one in the inventory, a Pactspirit and Config.
json sample() {
    return json::parse(R"({
      "schema": 1, "character_level": 95, "hero": "Scent Weaver|Sage",
      "inventory": [{"id": 1, "slot": "Helmet", "lines": ["+10% damage"]},
                    {"id": 2, "slot": "Belt", "lines": ["+5% damage"]},
                    {"id": 3, "slot": "Helmet", "lines": ["+20% damage"]}],
      "equipped": {"Helmet": 1, "Belt": 2},
      "items": [{"id": 2, "slot": "Belt", "lines": ["+5% damage"]}, {"id": 1, "slot": "Helmet", "lines": ["+10% damage"]}],
      "memory_inventory": [{"id": 1, "name": "Memory of Origin", "lines": ["+3% damage"]}],
      "memory_equipped": {"Origin": 1},
      "hero_memories": [{"slot": "Origin", "name": "Memory of Origin", "lines": ["+3% damage"]}],
      "slates": [{"kind": "custom", "name": "A", "lines": ["+1% damage"], "cell": [0, 0], "rotation": 1, "flip": true},
                 {"kind": "custom", "name": "B", "lines": ["+2% damage"], "rotation": 0}],
      "talents": [{"board": "Magister", "slot": 1, "nodes": [], "prism": {"name": "P1", "lines": []}}],
      "prism_inventory": [{"name": "P2", "lines": []}],
      "pactspirits": [{"name": "Dreamweaver", "kind": "x", "lines": []}],
      "skills": {"main": "", "active": [], "passive": []},
      "config": {"flags": ["cursed"], "vars": {}}
    })");
}

const json& slate(const json& b, const char* name) {
    for (const auto& s : b["slates"])
        if (s["name"] == name) return s;
    throw std::runtime_error("no slate");
}

} // namespace

TEST_CASE("Loadouts: a build without loadouts is one, Default, and loads as it is") {
    const json b = sample();
    CHECK(loadoutNames(b) == std::vector<std::string>{"Default"});
    CHECK(activeLoadout(b) == 0);
    CHECK(switchLoadout(b, 0) == b);
    CHECK(switchLoadout(b, 1) == b);   // out of range
    CHECK(loadoutBuild(b, 0) == b);
}

TEST_CASE("Loadouts: a copy wears what the active one wears; switching never deletes anything") {
    const json b = sample();
    json two = addLoadout(b, "Boss", true);
    CHECK(loadoutNames(two) == std::vector<std::string>{"Default", "Boss"});
    CHECK(activeLoadout(two) == 1);
    CHECK(two["equipped"] == b["equipped"]);
    CHECK(two["talents"][0]["prism"]["name"] == "P1");
    // Boss swaps its helmet, takes slate A off the board, puts B on, and drops its Pactspirit.
    two["equipped"]["Helmet"] = 3;
    json& slates = two["slates"];
    for (auto& s : slates) {
        if (s["name"] == "A") s.erase("cell");
        else s["cell"] = json::array({2, 2});
    }
    two["pactspirits"] = json::array();
    two["config"]["flags"] = json::array();

    const json back = switchLoadout(two, 0);
    CHECK(activeLoadout(back) == 0);
    CHECK(back["equipped"] == b["equipped"]);
    CHECK(back["items"].size() == 2);
    CHECK(back["inventory"] == b["inventory"]);   // the shared inventory keeps every item
    CHECK(slate(back, "A")["cell"] == json::array({0, 0}));
    CHECK(slate(back, "A")["rotation"] == 1);
    CHECK(!slate(back, "B").contains("cell"));
    CHECK(back["slates"].size() == 2);
    CHECK(back["pactspirits"] == b["pactspirits"]);
    CHECK(back["config"] == b["config"]);
    CHECK(back["character_level"] == 95);

    const json boss = switchLoadout(back, 1);
    CHECK(boss["equipped"]["Helmet"] == 3);
    CHECK(boss["items"][1]["lines"][0] == "+20% damage");   // "items" mirrors what is worn, for the engine
    CHECK(!slate(boss, "A").contains("cell"));
    CHECK(slate(boss, "B")["cell"] == json::array({2, 2}));
    CHECK(boss["pactspirits"].empty());
}

// A deleted entry's number given to a new one put the new one on the loadouts that had the old (found with issue #70).
TEST_CASE("Loadouts: what is made after a deletion is not on the other loadouts") {
    json two = addLoadout(sample(), "Boss", true);
    // Boss deletes slate A, its worn items and its memory, then makes new ones.
    two["slates"] = json::array({{{"kind", "custom"}, {"name", "New"}, {"lines", json::array()}, {"cell", {0, 0}}}});
    two["inventory"] = json::array();
    two["equipped"] = json::object();
    two["memory_inventory"] = json::array();
    two["memory_equipped"] = json::object();
    const long long gear = nextItemId(two, "inventory"), memory = nextItemId(two, "memory_inventory");
    CHECK(gear > 2);
    CHECK(memory == 2);
    two["inventory"].push_back({{"id", gear}, {"slot", "Helmet"}, {"name", "New"}, {"lines", json::array()}});
    const json back = switchLoadout(two, 0);
    CHECK(!slate(back, "New").contains("cell"));
    CHECK(back["equipped"].empty());
    const json boss = switchLoadout(back, 1);
    CHECK(slate(boss, "New").contains("cell"));
}

TEST_CASE("Loadouts: the other loadouts with a slate on their board are named") {
    const json two = addLoadout(sample(), "Boss", true);
    const long long a = slate(two, "A")["uid"], b = slate(two, "B")["uid"];
    CHECK(otherLoadoutsWithSlate(two, a) == std::vector<std::string>{"Default"});
    CHECK(otherLoadoutsWithSlate(two, b).empty());   // in the inventory only
    CHECK(otherLoadoutsWithSlate(two, 0).empty());
    CHECK(otherLoadoutsWithSlate(sample(), 1).empty());
}

TEST_CASE("Loadouts: an empty loadout keeps the hero and wears nothing; the slates go to the inventory") {
    const json fresh = addLoadout(sample(), "Clear", false);
    CHECK(fresh["hero"] == "Scent Weaver|Sage");
    CHECK(fresh["equipped"].empty());
    CHECK(fresh["items"].empty());
    CHECK(!fresh.contains("talents"));
    CHECK(!fresh.contains("pactspirits"));
    CHECK(fresh["slates"].size() == 2);
    for (const auto& s : fresh["slates"]) CHECK(!s.contains("cell"));
    // The prism installed on Default's page went back to the prism inventory.
    CHECK(fresh["prism_inventory"].size() == 2);
    CHECK(fresh["inventory"].size() == 3);
}

// The Notes tab's notes are the build's, not a loadout's (owner, 2026-12-06): a guide's notes stay put while the loadouts
// are switched, added (empty too) and removed, and they are no difference between loadouts.
TEST_CASE("Loadouts: the notes are shared by every loadout") {
    json build = sample();
    build["notes"] = {{"hero", "<p>Take <b>Sage</b></p>"}, {"gear", "<ul><li>Belt first</li></ul>"}};
    const json notes = build["notes"];
    const json copy = addLoadout(build, "Boss", true);
    CHECK(copy["notes"] == notes);
    CHECK(loadoutDifferences(copy, 0, 1).empty());
    const json fresh = addLoadout(copy, "Clear", false);
    CHECK(fresh["notes"] == notes);
    CHECK(switchLoadout(fresh, 0)["notes"] == notes);
    CHECK(loadoutBuild(fresh, 1)["notes"] == notes);
    CHECK(removeLoadout(fresh, 2)["notes"] == notes);
    const json first = switchLoadout(fresh, 0);
    for (const auto& entry : first["loadouts"]["list"])
        CHECK(!entry.value("parts", json::object()).contains("notes"));   // kept once, at the top level
}

// Notes are text for people: a build's DPS is the same with or without them.
TEST_CASE("Loadouts: notes leave the DPS alone") {
    json mia = buildFile("Mia_Sage_2.json");
    const double dps = buildDps(gameData(), mia);
    mia["notes"] = {{"skills", "<p><span style=\"color:#b87a00\">Spell Damage</span> first</p>"}};
    CHECK(buildDps(gameData(), mia) == Catch::Approx(dps).epsilon(1e-12));
}

TEST_CASE("Loadouts: prisms move between their inventory and the pages") {
    json two = addLoadout(sample(), "Boss", true);
    CHECK(two["prism_inventory"].size() == 1);   // P1 is installed again, P2 stays in the inventory
    two["prism_inventory"].push_back(two["talents"][0]["prism"]);   // Boss takes P1 off its page
    two["talents"][0].erase("prism");
    const json back = switchLoadout(two, 0);
    CHECK(back["talents"][0]["prism"]["name"] == "P1");
    CHECK(back["prism_inventory"].size() == 1);
    // A prism deleted from the inventory while another loadout is active leaves its page.
    json gone = switchLoadout(back, 1);
    auto& inv = gone["prism_inventory"];
    inv.erase(std::remove_if(inv.begin(), inv.end(), [](const json& p) { return p["name"] == "P1"; }), inv.end());
    const json without = switchLoadout(gone, 0);
    CHECK(!without["talents"][0].contains("prism"));
}

TEST_CASE("Loadouts: worn gear and memories are read from the shared inventories") {
    json two = addLoadout(sample(), "Boss", true);
    // Edited in Boss: the helmet both wear, and the memory.
    two["inventory"][0]["lines"] = json::array({"+30% damage"});
    two["memory_inventory"][0]["lines"] = json::array({"+9% damage"});
    two["hero_memories"][0]["lines"] = json::array({"+9% damage"});
    json back = switchLoadout(two, 0);
    CHECK(back["items"][1]["lines"][0] == "+30% damage");
    CHECK(back["hero_memories"][0]["lines"][0] == "+9% damage");
    // Deleted from the inventories: no longer worn.
    back["inventory"].erase(0);
    back["memory_inventory"] = json::array();
    const json boss = switchLoadout(back, 1);
    CHECK(!boss["equipped"].contains("Helmet"));
    CHECK(boss["items"].size() == 1);
    CHECK(!boss["memory_equipped"].contains("Origin"));
    CHECK(boss["hero_memories"][0]["lines"].empty());
}

TEST_CASE("Loadouts: rename, duplicate, move and remove keep the active loadout") {
    json b = addLoadout(sample(), "Boss", true);   // Default, Boss*
    b = renameLoadout(b, 0, "Boss");               // taken: made unique
    CHECK(loadoutNames(b)[0] == "Boss (2)");
    b = renameLoadout(b, 0, "Map");
    b = duplicateLoadout(b, 0);   // Map, Map copy, Boss*
    CHECK(loadoutNames(b) == std::vector<std::string>{"Map", "Map copy", "Boss"});
    CHECK(activeLoadout(b) == 2);
    b = moveLoadout(b, 2, 0);   // Boss*, Map, Map copy
    CHECK(loadoutNames(b) == std::vector<std::string>{"Boss", "Map", "Map copy"});
    CHECK(activeLoadout(b) == 0);
    b = removeLoadout(b, 0);   // the active one: the next becomes active
    CHECK(loadoutNames(b) == std::vector<std::string>{"Map", "Map copy"});
    CHECK(activeLoadout(b) == 0);
    CHECK(b["inventory"].size() == 3);
    CHECK(b["slates"].size() == 2);
    CHECK(b["prism_inventory"].size() + (b["talents"][0].contains("prism") ? 1 : 0) == 2);
    b = removeLoadout(b, 1);
    b = removeLoadout(b, 0);   // the last one stays
    CHECK(loadoutNames(b) == std::vector<std::string>{"Map"});
    b = renameLoadout(b, 0, "Default");
    CHECK(!b.contains("loadouts"));   // one loadout named Default is a build without loadouts
}

TEST_CASE("Loadouts: what one loadout wears and picks unlike another") {
    json two = addLoadout(sample(), "Boss", true);
    CHECK(loadoutDifferences(two, 0, 1).empty());
    two["equipped"]["Helmet"] = 3;
    two["equipped"].erase("Belt");
    for (auto& s : two["slates"]) s.erase("cell");
    two["pactspirits"] = json::array();
    two["config"]["flags"] = json::array();
    CHECK(loadoutDifferences(two, 0, 1) == std::vector<std::string>{"2 gear", "1 slate", "Pactspirits", "Config"});
}

TEST_CASE("Loadouts: each loadout's DPS is its own build's") {
    const json mia = buildFile("Mia_Sage_2.json");
    const double dps = buildDps(gameData(), mia);
    const json two = addLoadout(mia, "Bare", false);
    CHECK(buildDps(gameData(), loadoutBuild(two, 0)) == Catch::Approx(dps).epsilon(1e-12));
    const json back = switchLoadout(two, 0);
    CHECK(buildDps(gameData(), back) == Catch::Approx(dps).epsilon(1e-12));
    CHECK(buildDps(gameData(), loadoutBuild(back, 1)) == 0.0);   // no main skill
    // Its own copy: the same DPS.
    const json copy = addLoadout(mia, "Copy", true);
    CHECK(buildDps(gameData(), loadoutBuild(copy, 0)) == Catch::Approx(dps).epsilon(1e-12));
    CHECK(buildDps(gameData(), copy) == Catch::Approx(dps).epsilon(1e-12));
}

TEST_CASE("Loadouts: a version's loadout copied into the build") {
    const json own = buildFile("Mia_Sage_2.json");
    const auto sizes = [](const json& b) {
        std::vector<std::size_t> n;
        for (const char* key : {"inventory", "slates", "prism_inventory", "inverse_inventory"}) n.push_back(b.contains(key) ? b[key].size() : 0);
        return n;
    };
    const double dps = buildDps(gameData(), own);

    // The same build: everything it wears is here already.
    json b = addLoadoutFrom(own, own, "Day 1");
    CHECK(loadoutNames(b) == std::vector<std::string>{"Default", "Day 1"});
    CHECK(activeLoadout(b) == 1);
    CHECK(b["inventory"].size() == own["inventory"].size());
    CHECK(b["slates"].size() == own["slates"].size());
    CHECK(b["equipped"] == own["equipped"]);
    CHECK(buildDps(gameData(), loadoutBuild(b, 1)) == Catch::Approx(dps));

    // An item, a slate and a prism that were different then: each is added, and the build's own stay as they are.
    json then = own;
    const long long worn = then["equipped"]["Main Hand"].get<long long>();
    for (auto& item : then["inventory"])
        if (item["id"] == worn) item["lines"].push_back("+50% additional damage");
    for (auto& item : then["items"])
        if (item["slot"] == "Main Hand") item["lines"].push_back("+50% additional damage");
    for (auto& slate : then["slates"])
        if (slate.contains("cell") && slate.value("kind", "") == "god") {
            slate["lines"].push_back("+40% additional damage");
            break;
        }
    for (auto& page : then["talents"])
        if (page.contains("prism")) page["prism"]["lines"].push_back("+30% additional damage");
    const double was = buildDps(gameData(), then);
    REQUIRE(was > dps * 1.1);
    b = addLoadoutFrom(own, then, "Day 1");
    CHECK(b["inventory"].size() == own["inventory"].size() + 1);
    CHECK(b["slates"].size() == own["slates"].size() + 1);
    CHECK(buildDps(gameData(), loadoutBuild(b, 1)) == Catch::Approx(was));
    CHECK(buildDps(gameData(), loadoutBuild(b, 0)) == Catch::Approx(dps));
    for (std::size_t i = 0; i < own["inventory"].size(); ++i) CHECK(b["inventory"][i] == own["inventory"][i]);

    // Copied a second time: nothing new to add, and the name is made its own.
    const json twice = addLoadoutFrom(b, then, "Day 1");
    CHECK(sizes(twice) == sizes(b));
    CHECK(loadoutNames(twice).back() == "Day 1 (2)");
    CHECK(buildDps(gameData(), loadoutBuild(twice, 2)) == Catch::Approx(was));
}
