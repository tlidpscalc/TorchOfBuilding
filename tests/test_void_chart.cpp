// The Netherrealm's Void Chart (tob/VoidChart.h) and DPS by monster (MapReport::mobs).
#include "build_fixtures.h"

#include "tob/Netherrealm.h"
#include "tob/VoidChart.h"

#include <algorithm>

using namespace tob;
using namespace buildtest;
using Catch::Approx;

namespace {

const nlohmann::json& chartData() {
    static const nlohmann::json data = [] {
        std::ifstream file(std::string(TOB_DATA_DIR) + "/json/void_chart.json");
        return nlohmann::json::parse(file);
    }();
    return data;
}

const VoidChart& chart() {
    static const VoidChart c(chartData());
    return c;
}

int nodeWith(const std::string& line) {
    for (const auto& c : chart().constellations())
        for (int id : c.nodes)
            if (std::ranges::count(chart().node(id)->lines, line)) return id;
    return 0;
}

std::vector<std::string> linesOf(const VoidChart::Nodes& nodes) {
    std::vector<std::string> out;
    for (int id : nodes) out.insert(out.end(), chart().node(id)->lines.begin(), chart().node(id)->lines.end());
    return out;
}

VoidChart::Nodes reach(VoidChart::Nodes active, int id) {
    for (int n : chart().pathTo(active, id)) active.insert(n);
    return active;
}

} // namespace

TEST_CASE("Void Chart: tlidb's constellations, each a tree from its Initial Node") {
    CHECK(chart().constellations().size() == 27);
    CHECK(chart().starTalents() == 92);
    CHECK(chart().primeStarTalents() == 4);
    for (const auto& c : chart().constellations()) {
        INFO(c.name);
        REQUIRE(c.start);
        for (int id : c.nodes)
            if (id != c.start) CHECK_FALSE(chart().pathTo({}, id).empty());
    }
}

TEST_CASE("Void Chart: a node takes the way to it, and what only it linked goes with it") {
    const int vorax = nodeWith("In Netherrealm stages, -20% additional damage taken by Vorax-infected monsters");
    REQUIRE(vorax);
    const VoidChart::Nodes active = reach({}, vorax);
    CHECK(active.size() > 1);
    CHECK(chart().cost(active).star == static_cast<int>(active.size()));
    CHECK(chart().without(active, vorax).size() == active.size() - 1);
    // The first node of the way: nothing is left without it.
    const int first = chart().pathTo({}, vorax).front();
    CHECK(chart().without(active, first).empty());
    CHECK(chart().pathTo(active, vorax).empty());
}

TEST_CASE("Void Chart: Profound takes Prime Star Talents, and one of its nodes frees the general constellations' links") {
    const int damage = nodeWith("In Netherrealm stages, monsters take -20% additional damage");
    const VoidChart::Nodes active = reach({}, damage);
    CHECK(chart().cost(active).prime == 2);
    CHECK(chart().cost(active).star == 0);
    CHECK(chart().cost(reach({}, 30014)).star == 25);   // "costs 25 additional Star Talent(s)"
    const auto& gear = *std::ranges::find(chart().constellations(), std::string("Gear"), &VoidChart::Constellation::name);
    const int far = *std::ranges::max_element(gear.nodes, {}, [](int id) { return chart().pathTo({}, id).size(); });
    REQUIRE(chart().pathTo({}, far).size() > 2);
    const VoidChart::Nodes free = reach({}, 30018);
    CHECK(chart().pathTo(free, far) == std::vector<int>{far});
    CHECK(chart().without(reach(free, far), 30018).count(far) == 0);
}

TEST_CASE("Void Chart: read back from a map's lines") {
    // Everything of a few constellations, and one half filled: the same lines come back, and links hold.
    VoidChart::Nodes active;
    for (const char* line : {"In Netherrealm stages, -20% additional damage taken by Vorax-infected monsters", "In Netherrealm stages, monsters take -20% additional damage",
                             "In Netherrealm stages, -45% additional damage taken by Stage Final Bosses affected by Trial: Goddess of Hunting"})
        active = reach(active, nodeWith(line));
    std::vector<std::string> lines = linesOf(active);
    lines.push_back("-30% additional Cold Damage for you");
    std::ranges::reverse(lines);
    const VoidChart::Read read = chart().fromLines(lines);
    CHECK(read.left == std::vector<std::size_t>{0});
    auto sorted = [](std::vector<std::string> l) { std::ranges::sort(l); return l; };
    CHECK(sorted(linesOf(read.nodes)) == sorted(linesOf(active)));
    for (int id : read.nodes) CHECK(chart().without(read.nodes, id).size() < read.nodes.size());
    CHECK(chart().without(read.nodes, 0) == read.nodes);   // all of them link up
}

TEST_CASE("Void Chart: every node's line is counted, loot, or left out with its reason") {
    for (const auto& c : chart().constellations())
        for (int id : c.nodes)
            for (const std::string& line : chart().node(id)->lines) {
                INFO(line);
                const MapLine read = readMapLine(line);
                CHECK(read.note != "Depends on the monster");
                CHECK(read.note != "The calculation does not read this wording");
                if (line.find("additional damage taken by") != std::string::npos || line.find("take -") != std::string::npos) CHECK((read.mobs || read.kind == MapLine::Kind::Counted || line.find("(this only applies") != std::string::npos));
            }
}

TEST_CASE("Netherrealm: DPS against each rank and activity (owner, 2026-12-26)") {
    const GameData data = attackData();
    const nlohmann::json build = attackBuild(false, false);
    auto table = [&](std::vector<std::string> lines, std::vector<std::string> activities = {}) { return netherrealmReport(data, build, {0, std::move(lines), std::move(activities)}).mobs; };
    const auto bare = table({}, {"Vorax"});
    REQUIRE(bare.size() == 2);
    CHECK(bare[0].activity.empty());
    REQUIRE(bare[0].dps[2] > 0.0);
    const double plain = bare[0].dps[2];
    for (int r = 0; r < 4; ++r) {
        CHECK(bare[0].dps[r] == Approx(plain));
        CHECK(bare[1].dps[r] == Approx(plain));
    }
    auto shares = [&](const MapReport::Mobs& m) { return std::array{m.dps[0] / plain, m.dps[1] / plain, m.dps[2] / plain, m.dps[3] / plain}; };
    auto is = [&](const MapReport::Mobs& m, std::array<double, 4> want) {
        for (int r = 0; r < 4; ++r) CHECK(shares(m)[r] == Approx(want[r]).margin(1e-9));
    };
    is(table({"In Netherrealm stages, bosses take -50% additional damage"})[0], {1, 1, 1, 0.5});
    is(table({"In Netherrealm stages, monsters take -20% additional damage"})[0], {0.8, 0.8, 0.8, 0.8});
    is(table({"-35% additional damage taken for all Non-Elite enemies within 8 m of a Rare monster."})[0], {0.65, 0.65, 1, 1});
    is(table({"Normal and Magic monster gain 46% Damage Avoidance Chance and take +8% additional Damage Over Time"})[0], {0.54, 0.54, 1, 1});
    is(table({"Rare monsters take -90% additional damage from attacks dealt from more than 6 m away"})[0], {1, 1, 1, 1});   // in reach
    // An activity's own lines leave the map's monsters alone, and add to the map's.
    const auto vorax = table({"In Netherrealm stages, -20% additional damage taken by Vorax-infected monsters", "In Netherrealm stages, -20% additional damage taken by Vorax-infected monsters",
                              "In Netherrealm stages, monsters take -50% additional damage"}, {"Vorax", "Cage"});
    is(vorax[0], {0.5, 0.5, 0.5, 0.5});
    is(vorax[1], {0.32, 0.32, 0.32, 0.32});
    is(vorax[2], {0.5, 0.5, 0.5, 0.5});
    CHECK(vorax[1].factor[0] == Approx(0.64));
    is(table({"In Netherrealm stages, -45% additional damage taken by Stage Final Bosses affected by Trial: Goddess of Hunting"}, {"Hunting"})[1], {1, 1, 1, 0.55});
    // The map's own numbers stay as they were: against a Rare monster.
    CHECK(netherrealmReport(data, build, {0, {"In Netherrealm stages, bosses take -50% additional damage"}}).map.dps == Approx(plain));
}

TEST_CASE("Netherrealm: damage against Elites counts for Rare monsters and bosses only (tlidb)") {
    nlohmann::json build = attackBuild(false, false);
    build["extra_lines"].push_back("+100% additional damage to Elites");
    const auto mobs = netherrealmReport(attackData(), build, {0, {}}).mobs;
    CHECK(mobs[0].dps[2] == Approx(2.0 * mobs[0].dps[0]));
    CHECK(mobs[0].dps[3] == Approx(mobs[0].dps[2]));
    CHECK(mobs[0].dps[1] == Approx(mobs[0].dps[0]));
}

TEST_CASE("Void Chart: the log leaves out God of Machines' echelon lines, and the nodes behind them are still found") {
    const std::string first = "In Netherrealm stages, 2 echelon(s) of Drones will show up to attack the Statue every round during Trial: God of Machines";
    const std::string second = "In Netherrealm stages, 2 additional echelons of Drones will show up every round during Trial: God of Machines";
    const VoidChart::Nodes active = reach({}, nodeWith("In Netherrealm stages, +25% additional Drop Quantity for Drones during Trial: God of Machines"));
    REQUIRE(active.contains(nodeWith(first)));
    REQUIRE(active.contains(nodeWith(second)));
    std::vector<std::string> lines = linesOf(active);
    std::erase_if(lines, [&](const std::string& l) { return l == first || l == second; });
    const VoidChart::Read read = chart().fromLines(lines);
    CHECK(read.left.empty());
    CHECK(read.nodes == active);
}

TEST_CASE("Void Chart: the nodes the log names at logins fill in those without a map line (owner, 2026-12-26)") {
    // The owner's map: Hunting's and Vorax's "chance to appear" nodes have no line, so the lines alone miss them.
    const auto& hunting = *std::ranges::find(chart().constellations(), std::string("Hunting"), &VoidChart::Constellation::name);
    VoidChart::Nodes active;
    for (int id : hunting.nodes)
        if (chart().node(id)->lines.empty() && id != hunting.start) active = reach(active, id);
    active = reach(active, nodeWith("In Netherrealm stages, monsters take -20% additional damage"));
    const std::vector<std::string> lines = linesOf(active);
    const VoidChart::Read alone = chart().fromLines(lines);
    REQUIRE(alone.nodes.size() < active.size());
    // Two logins that name it all between them, with an Initial Node as the game does.
    std::vector<std::vector<int>> logins(2, {hunting.start});
    int at = 0;
    for (int id : active) logins[at++ % 2].push_back(id);
    const VoidChart::Read whole = chart().fromLines(lines, logins);
    CHECK(whole.nodes == active);
    CHECK(whole.left.empty());
    // One of them: what links its nodes is filled in, and never more than was there to find.
    const VoidChart::Read half = chart().fromLines(lines, {logins[0]});
    CHECK(half.left.empty());
    CHECK(half.nodes.size() >= logins[0].size() - 1);
    CHECK(half.nodes.size() <= active.size());
    CHECK(chart().without(half.nodes, 0) == half.nodes);
    // Another plan's: a node the map has no line for rules that login out, and older ones of this plan still count.
    std::vector<int> changed = logins[1];
    changed.push_back(nodeWith("In Netherrealm stages, -20% additional damage taken by Vorax-infected monsters"));
    CHECK(chart().fromLines(lines, {logins[0], changed, logins[1]}).nodes == active);
    CHECK(chart().fromLines(lines, {changed, logins[0]}).nodes == half.nodes);
    CHECK(chart().fromLines(lines, {changed}).nodes == alone.nodes);
}

TEST_CASE("Void Chart: the four damage nodes without a map line count for their monsters") {
    int found = 0;
    for (const auto& c : chart().constellations())
        for (int id : c.nodes) {
            const VoidChart::Node& n = *chart().node(id);
            const auto counted = VoidChart::countedOwn(n, 6);
            if (counted.empty()) continue;
            ++found;
            REQUIRE(counted.size() == 1);
            const auto mobs = readMapLine(counted[0]).mobs;
            REQUIRE(mobs);
            if (c.name == "Overrealm") {
                CHECK(mobs->activity == "Overrealm");
                CHECK(VoidChart::countedOwn(n, 0) == counted);
            } else {
                CHECK(c.name == "Commodities");
                CHECK(mobs->damageFactor == Approx(0.5));
                CHECK(VoidChart::countedOwn(n, 5).empty());   // "if the Base Affix Quantity is 6 or above"
            }
        }
    CHECK(found == 4);
}
