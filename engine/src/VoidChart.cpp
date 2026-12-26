// The Netherrealm's Void Chart (tob/VoidChart.h): its nodes, what one costs to reach, and the chart a game log's lines tell of.
#include "tob/VoidChart.h"

#include "tob/Netherrealm.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <limits>
#include <map>
#include <regex>
#include <tuple>

namespace tob {

VoidChart::VoidChart(const nlohmann::json& data) {
    star_ = data.value("star_talents", 0);
    prime_ = data.value("prime_star_talents", 0);
    static const std::regex kExtra(R"(^Activating of this node costs (\d+) additional Star Talent)");
    const auto charts = data.find("constellations");
    if (charts == data.end()) return;
    for (const nlohmann::json& c : *charts) {
        Constellation chart{c.at("name"), c.value("activity", "")};
        chart.prime = chart.name == "Profound";
        for (const nlohmann::json& n : c.at("nodes")) {
            Node node;
            node.id = n.at("id");
            node.chart = static_cast<int>(constellations_.size());
            node.kind = n.at("kind");
            node.image = n.value("image", "");
            node.x = n.at("x");
            node.y = n.at("y");
            node.size = n.at("size");
            node.lines = n.at("lines").get<std::vector<std::string>>();
            node.own = n.at("own").get<std::vector<std::string>>();
            for (const std::string& line : node.own) {
                if (std::smatch m; std::regex_search(line, m, kExtra)) node.extra = std::stoi(m[1]);
                if (line.find("no longer requires prerequisite nodes") != std::string::npos) freeing_ = node.id;
            }
            if (node.kind == "Initial Node") chart.start = node.id;
            chart.nodes.push_back(node.id);
            nodes_[node.id] = std::move(node);
        }
        for (const nlohmann::json& l : c.at("links")) {
            const int a = l.at(0), b = l.at(1);
            if (!nodes_.contains(a) || !nodes_.contains(b)) continue;
            nodes_[a].links.push_back(b);
            nodes_[b].links.push_back(a);
        }
        constellations_.push_back(std::move(chart));
    }
}

std::vector<std::string> VoidChart::countedOwn(const Node& node, int baseAffixes) {
    static const std::regex kIf(R"(^If the Base Affix Quantity is (\d+) or above\b)");
    std::vector<std::string> out;
    for (const std::string& line : node.own) {
        if (std::smatch m; std::regex_search(line, m, kIf) && baseAffixes < std::stoi(m[1])) return {};
        if (readMapLine(line).mobs) out.push_back(line);
    }
    return out;
}

const VoidChart::Node* VoidChart::node(int id) const {
    const auto it = nodes_.find(id);
    return it == nodes_.end() ? nullptr : &it->second;
}

VoidChart::Cost VoidChart::cost(const Nodes& active) const {
    Cost cost;
    for (int id : active)
        if (const Node* n = node(id)) {
            (constellations_[n->chart].prime ? cost.prime : cost.star) += 1;
            cost.star += n->extra;
        }
    return cost;
}

bool VoidChart::linksFree(const Nodes& active, const Constellation& chart) const {
    return freeing_ && active.contains(freeing_) && chart.activity.empty() && !chart.prime;
}

std::vector<int> VoidChart::pathTo(const Nodes& active, int id) const {
    const Node* target = node(id);
    if (!target || active.contains(id) || constellations_[target->chart].start == id) return {};
    const Constellation& chart = constellations_[target->chart];
    if (linksFree(active, chart)) return {id};
    // Outwards from the node, a step at a time, until an active one.
    std::map<int, int> from{{id, 0}};
    std::vector<int> edge{id};
    while (!edge.empty()) {
        std::vector<int> next;
        for (int at : edge)
            for (int to : nodes_.at(at).links) {
                if (from.contains(to)) continue;
                if (to == chart.start || active.contains(to)) {
                    std::vector<int> path;
                    for (int step = at; step; step = from[step]) path.push_back(step);
                    return path;
                }
                from[to] = at;
                next.push_back(to);
            }
        edge = std::move(next);
    }
    return {};
}

VoidChart::Nodes VoidChart::linked(const Nodes& active, const Constellation& chart) const {
    Nodes reached;
    std::vector<int> edge{chart.start};
    while (!edge.empty()) {
        const int at = edge.back();
        edge.pop_back();
        for (int to : nodes_.at(at).links)
            if (active.contains(to) && reached.insert(to).second) edge.push_back(to);
    }
    return reached;
}

VoidChart::Nodes VoidChart::without(const Nodes& active, int id) const {
    Nodes kept = active;
    kept.erase(id);
    Nodes out;
    for (const Constellation& chart : constellations_) {
        if (linksFree(kept, chart)) {
            for (int n : chart.nodes)
                if (kept.contains(n)) out.insert(n);
        } else if (chart.start) {
            out.merge(linked(kept, chart));
        }
    }
    return out;
}

namespace {

// One constellation being filled from the log's lines.
struct Filling {
    const VoidChart& chart;
    const VoidChart::Constellation& of;
    std::map<std::string, int>& need;   // lines still to place, by text
    VoidChart::Nodes& taken;

    bool wanted(int id) const {
        const VoidChart::Node& n = *chart.node(id);
        return id != of.start && !taken.contains(id) && !n.lines.empty() &&
               std::ranges::all_of(n.lines, [&](const std::string& l) { const auto it = need.find(l); return it != need.end() && it->second > 0; });
    }
    // The log leaves out a few lines (Trial: God of Machines' "2 additional echelons of Drones ..."): such a node is told by its
    // others.
    bool partly(int id) const {
        const VoidChart::Node& n = *chart.node(id);
        if (id == of.start || taken.contains(id)) return false;
        bool some = false, missing = false;
        for (const std::string& l : n.lines) {
            const auto it = need.find(l);
            if (it == need.end()) missing = true;
            else if (it->second > 0) some = true;
            else return false;
        }
        return some && missing;
    }
    // Every node with one of its lines is active: the log has as many.
    bool sure(int id, const std::map<std::string, int>& open) const {
        return std::ranges::any_of(chart.node(id)->lines, [&](const std::string& l) { return need.at(l) >= open.at(l); });
    }
    std::map<std::string, int> open() const {
        std::map<std::string, int> count;
        for (int id : of.nodes)
            if (wanted(id))
                for (const std::string& l : chart.node(id)->lines) ++count[l];
        return count;
    }
    void take(int id) {
        taken.insert(id);
        for (const std::string& l : chart.node(id)->lines)
            if (const auto it = need.find(l); it != need.end()) --it->second;
    }
    // The way from what is active to each node, over wanted ones; one the log cannot show counts as several steps.
    struct Way {
        int steps = std::numeric_limits<int>::max(), before = 0;
    };
    // `whole`: from the Initial Node alone, active nodes free to cross (what is active may not be linked yet).
    std::map<int, Way> ways(bool whole = false) const {
        constexpr int kUnseen = 4;
        std::map<int, Way> found;
        std::set<std::pair<int, int>> edge;
        auto reach = [&](int id, int steps, int before) {
            Way& w = found[id];
            if (steps >= w.steps) return;
            edge.erase({w.steps, id});
            w = {steps, before};
            edge.insert({steps, id});
        };
        reach(of.start, 0, 0);
        for (int id : of.nodes)
            if (!whole && taken.contains(id)) reach(id, 0, 0);
        while (!edge.empty()) {
            const auto [steps, at] = *edge.begin();
            edge.erase(edge.begin());
            for (int to : chart.node(at)->links) {
                if (taken.contains(to)) {
                    if (whole) reach(to, steps, at);
                    continue;
                }
                if (wanted(to)) reach(to, steps + 1, at);
                else if (chart.node(to)->lines.empty() || partly(to)) reach(to, steps + kUnseen, at);
            }
        }
        return found;
    }
    // The way's nodes, if the log has a line for each.
    std::vector<int> path(const std::map<int, Way>& found, int id) const {
        std::vector<int> out;
        std::map<std::string, int> used;
        for (int at = id; at && at != of.start && !taken.contains(at); at = found.at(at).before) {
            out.push_back(at);
            for (const std::string& l : chart.node(at)->lines)
                if (const auto it = need.find(l); it != need.end() && ++used[l] > it->second) return {};
        }
        return out;
    }
    // The nodes that link what the logins named to the Initial Node, the shortest way first.
    void join(int star, int prime) {
        for (;;) {
            const std::map<int, Way> found = ways(true);
            int next = 0;
            for (int id : of.nodes)
                if (const auto w = found.find(id); taken.contains(id) && w != found.end() && w->second.steps > 0 && (!next || w->second.steps < found.at(next).steps)) next = id;
            if (!next) return;
            VoidChart::Nodes with = taken;
            std::vector<int> path;
            for (int at = next; at && at != of.start; at = found.at(at).before)
                if (with.insert(at).second) path.push_back(at);
            const VoidChart::Cost cost = chart.cost(with);
            if (cost.star > star || cost.prime > prime) return;
            for (int id : path) take(id);
        }
    }
    // The next wanted node with the way to it, false when none is left: sure ones first, then those with the rarest text, so
    // the common ones are still there to link them; the nearest among alike.
    bool step() {
        const std::map<std::string, int> count = open();
        if (count.empty()) return rest();
        const std::map<int, Way> found = ways();
        std::vector<int> best;
        std::tuple<bool, int, int> bestKey{};
        int alone = 0;   // one nothing leads to
        for (int id : of.nodes) {
            if (!wanted(id)) continue;
            const bool certain = sure(id, count);
            const auto way = found.find(id);
            std::vector<int> p = way == found.end() ? std::vector<int>{} : path(found, id);
            if (p.empty()) {
                if (certain || !alone) alone = id;
                continue;
            }
            int alike = std::numeric_limits<int>::max();
            for (const std::string& l : chart.node(id)->lines) alike = std::min(alike, count.at(l));
            const std::tuple<bool, int, int> key{!certain, alike, way->second.steps};
            if (best.empty() || key < bestKey) {
                best = std::move(p);
                bestKey = key;
            }
        }
        // Without links: the Profound node that frees them, which the log does not name either.
        if (best.empty() && alone) best = {alone};
        for (int id : best) take(id);
        return !best.empty();
    }
    // What only partly told nodes can have brought.
    bool rest() {
        const std::map<int, Way> found = ways();
        for (int id : of.nodes) {
            if (!partly(id) || !found.contains(id)) continue;
            const std::vector<int> p = path(found, id);
            for (int n : p) take(n);
            if (!p.empty()) return true;
        }
        return false;
    }
};

// Whether the map has a line for each of the nodes, which are then taken off `need`. The log leaves out a few lines (`partly`), and
// may those for higher Timemarks than the map's.
bool agrees(const VoidChart& chart, const VoidChart::Nodes& nodes, std::map<std::string, int>& need) {
    for (int id : nodes) {
        bool told = false, open = false;
        for (const std::string& l : chart.node(id)->lines) {
            const auto it = need.find(l);
            if (it != need.end() && it->second-- <= 0) return false;
            told |= it != need.end();
            open |= l.find("(Timemark") != std::string::npos;
        }
        if (!told && !open && !chart.node(id)->lines.empty()) return false;
    }
    return true;
}

} // namespace

VoidChart::Read VoidChart::fromLines(const std::vector<std::string>& lines, const std::vector<std::vector<int>>& logins) const {
    Read read;
    std::map<std::string, int> need;
    std::set<std::string> known;
    for (const auto& [id, n] : nodes_) known.insert(n.lines.begin(), n.lines.end());
    for (const std::string& l : lines)
        if (known.contains(l)) ++need[l];
    for (const std::vector<int>& login : logins) {
        Nodes added;
        for (int id : login)
            if (const Node* n = node(id); n && constellations_[n->chart].start != id && !read.nodes.contains(id)) added.insert(id);
        std::map<std::string, int> rest = need;
        Nodes all = read.nodes;
        all.insert(added.begin(), added.end());
        if (const Cost c = cost(all); c.star > star_ || c.prime > prime_ || !agrees(*this, added, rest)) continue;
        need = std::move(rest);
        read.nodes = std::move(all);
    }
    for (const Constellation& chart : constellations_) {
        Filling filling{*this, chart, need, read.nodes};
        if (!logins.empty() && !linksFree(read.nodes, chart)) filling.join(star_, prime_);
        while (filling.step()) {
        }
    }
    // Unlinked nodes tell of the one that frees them.
    for (const Constellation& chart : constellations_)
        if (freeing_ && chart.activity.empty() && !chart.prime && !read.nodes.contains(freeing_) &&
            static_cast<std::ptrdiff_t>(linked(read.nodes, chart).size()) < std::ranges::count_if(chart.nodes, [&](int id) { return read.nodes.contains(id); }))
            for (int id : pathTo(read.nodes, freeing_)) read.nodes.insert(id);
    // What is still needed is taken off the end.
    for (std::size_t i = lines.size(); i-- > 0;) {
        const auto it = need.find(lines[i]);
        if (it != need.end() && it->second == 0) continue;
        if (it != need.end()) --it->second;
        read.left.push_back(i);
    }
    std::ranges::reverse(read.left);
    return read;
}

} // namespace tob
