#pragma once

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace tob {

// The Netherrealm's Void Chart (owner, 2026-12-26): Talent Constellations whose activated nodes add their lines to every map
// (tlidb: "Affixes on activated Talent Nodes will be added to Netherrealm stages"). Data: void_chart.json.
class VoidChart {
public:
    struct Node {
        int id = 0;
        int chart = 0;                    // its constellation, as constellations() has them
        std::string kind;                 // "Micro Node", "Major Node" or a name of its own ("Crafty - Hunting")
        std::string image;
        int x = 0, y = 0, size = 0;       // its centre and width, as tlidb draws the tree
        std::vector<std::string> lines;   // what the map gets: the game's log lists them on entering one
        std::vector<std::string> own;     // the rest, which the log does not list; four of these nodes are about damage (countedOwn)
        std::vector<int> links;
        int extra = 0;                    // "Activating of this node costs 25 additional Star Talent(s)"
    };
    // A node's lines that count without a map line, on a map with that many base affixes: Overrealm's -10/-20/-30% damage, and
    // Commodities' -50% against bosses "if the Base Affix Quantity is 6 or above".
    static std::vector<std::string> countedOwn(const Node& node, int baseAffixes);
    struct Constellation {
        std::string name;                 // "Vorax"
        std::string activity;             // as a Compass's in netherrealm.json; empty: about drops, no activity
        std::vector<int> nodes;
        int start = 0;                    // the Initial Node: always active, free
        bool prime = false;               // Profound: paid with Prime Star Talents
    };

    explicit VoidChart(const nlohmann::json& data);

    const std::vector<Constellation>& constellations() const { return constellations_; }
    const Node* node(int id) const;
    int starTalents() const { return star_; }        // that a character can have
    int primeStarTalents() const { return prime_; }

    using Nodes = std::set<int>;   // the activated ones, without the Initial Nodes
    struct Cost {
        int star = 0, prime = 0;
    };
    Cost cost(const Nodes& active) const;
    // What activating a node takes: it and the fewest nodes that link it to an active one, that one's neighbour first.
    std::vector<int> pathTo(const Nodes& active, int id) const;
    // The chart without a node and what only it linked.
    Nodes without(const Nodes& active, int id) const;

    // The chart behind a map's lines, as the log gives them: one for each active node, but no word on which, so among nodes with
    // the same text the ones that link up with the fewest steps are taken. A node without a map line is only seen when another
    // needs it. `left`: the lines no node took.
    // `logins`: node ids the log named at logins, the newest first, each only a part of the chart. They are taken as long as they
    // agree with the lines and the talents a character has; one that does not is from another of the game's
    // chart plans, or from before this one was changed, and is passed over: back on a plan, its logins count again (owner, 2026-12-26).
    struct Read {
        Nodes nodes;
        std::vector<std::size_t> left;
    };
    Read fromLines(const std::vector<std::string>& lines, const std::vector<std::vector<int>>& logins = {}) const;

private:
    bool linksFree(const Nodes& active, const Constellation& chart) const;
    Nodes linked(const Nodes& active, const Constellation& chart) const;

    std::vector<Constellation> constellations_;
    std::map<int, Node> nodes_;
    int star_ = 0, prime_ = 0;
    int freeing_ = 0;   // the node after which those of a constellation without an activity need no links
};

} // namespace tob
