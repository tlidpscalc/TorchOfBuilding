// The same skill's effect from more than one place: a skill slot, gear, a talent, a slate, a Pactspirit, a trait, a follower.
// Only the strongest of them applies, across all sources (owner, 2026-12-30: "only the strongest across all of them should
// apply"); two copies in the active slots are weighed before, by the same measure (SkillCopies.cpp). Each loader that gives a
// Curse, Aura, Focus buff or Origin lists its copy (`copies`); strongestCopies keeps one of each at the end of the load.
// Empower Skills' and Warcries' buffs are weighed before they are averaged (strongestBuffs), Dews by their Elixir Effect.
// Stronger is the higher average: each line x its effect bonuses x the share of the time it is up. A slotted copy's supports
// count for that copy alone. ASSUMED: a weaker copy does not fill in while the stronger one is down; one whose line holds only
// under a condition ("when at Full Mana") does give way to the next while its condition does not hold; a slotted copy that
// loses gives nothing, nor do its supports (a Spirit Magus and a Focus Skill keep theirs, for their own damage).

#include "CalcPasses.h"
#include "LoadContext.h"
#include "tob/Build.h"
#include "tob/GameData.h"

#include <nlohmann/json.hpp>

namespace tob::load {

double upShare(double lasts, double renewed) {
    return lasts > 0.0 && renewed > 0.0 ? std::min(1.0, lasts / renewed) : 1.0;
}

// How much stronger `a` is than `b`: each line's difference as a share of the larger one, so that no line's unit counts for
// more than another's.
double strongerBy(const Effects& a, const Effects& b) {
    double total = 0.0;
    std::set<std::string> stats;
    for (const auto* side : {&a, &b})
        for (const auto& [stat, value] : *side) stats.insert(stat);
    for (const std::string& stat : stats) {
        const double x = a.contains(stat) ? a.at(stat) : 0.0, y = b.contains(stat) ? b.at(stat) : 0.0;
        if (std::max(x, y) > 0.0) total += (x - y) / std::max(x, y);
    }
    return total;
}

namespace {

constexpr const char* kCounted = "inactive: another copy of the skill counts (its effects apply once)";

bool supportOf(const std::string& source, const std::string& skill) {
    return source.starts_with("Support: ") && source.ends_with(" (" + skill + ")");
}

ModDB without(const ModDB& mods, const std::function<bool(const Mod&)>& dropped) {
    ModDB kept;
    for (const Mod& m : mods.mods())
        if (!dropped(m)) kept.add(m);
    return kept;
}

void addEffect(Effects& out, const Mod& m, double value) { out[m.stat + "|" + m.group] += std::abs(value); }

} // namespace

// One of the copies stops counting: its lines give way to one that says why.
void LoadContext::dropCopy(const SkillCopy& copy, const std::string& why) {
    const bool supportsToo = copy.slotted && !copy.keepsSupports;
    b.mods = without(b.mods, [&](const Mod& m) {
        return (m.source == copy.source && (copy.effectStat.empty() || m.effectStat == copy.effectStat)) ||
               (supportsToo && supportOf(m.source, copy.name));
    });
    if (copy.effectStat.empty())
        std::erase_if(b.lines, [&](const LineReport& l) { return l.source == copy.source || (supportsToo && supportOf(l.source, copy.name)); });
    b.lines.push_back({copy.source, copy.name, true, true, why});
}

void LoadContext::strongestOf(std::vector<SkillCopy>& group) {
    const auto slotted = std::ranges::find_if(group, &SkillCopy::slotted);
    const ModDB noSupports = slotted == group.end() ? ModDB{} : without(b.mods, [&](const Mod& m) { return supportOf(m.source, slotted->name); });
    const EvalContext ctx{0, 0, &b.config, "", nullptr};
    std::vector<Effects> effects(group.size());
    for (std::size_t i = 0; i < group.size(); ++i) {
        const ModDB& db = group[i].slotted || slotted == group.end() ? b.mods : noSupports;
        for (const Mod& m : b.mods.mods())
            if (m.source == group[i].source && (group[i].effectStat.empty() || m.effectStat == group[i].effectStat))
                addEffect(effects[i], m, m.value * db.effectScale(m, ctx) * group[i].share);
    }
    // Strongest first; on a tie the slotted one, which its loader lists first.
    std::vector<std::size_t> order, left(group.size());
    std::iota(left.begin(), left.end(), std::size_t{0});
    while (!left.empty()) {
        auto best = left.begin();
        for (auto it = left.begin() + 1; it != left.end(); ++it)
            if (strongerBy(effects[*it], effects[*best]) > 1e-9) best = it;
        order.push_back(*best);
        left.erase(best);
    }
    const SkillCopy& winner = group[order.front()];
    std::vector<Condition> unless;   // the conditions of the stronger copies
    bool always = false;             // one of them holds all the time
    for (std::size_t i : order) {
        const SkillCopy& copy = group[i];
        if (always) {
            dropCopy(copy, copy.lost.empty() ? kCounted : winner.slotted ? "inactive: the slotted copy counts (the same aura counts once)" : copy.lost);
            continue;
        }
        for (Mod& m : b.mods.mutableMods()) {
            const bool own = m.source == copy.source && (copy.effectStat.empty() || m.effectStat == copy.effectStat);
            if (own && !copy.slotted && slotted != group.end() && slotted->keepsSupports) m.effectScope.clear();   // the slotted one's supports stay
            if (own || (copy.slotted && !copy.keepsSupports && supportOf(m.source, copy.name)))
                m.conditions.insert(m.conditions.end(), unless.begin(), unless.end());
        }
        if (copy.conditions.empty()) always = true;
        else if (copy.conditions.size() == 1) {   // every such line has one
            unless.push_back(copy.conditions.front());
            unless.back().negate = !unless.back().negate;
        }
    }
    if (winner.kind == "curse") {
        const auto timing = std::ranges::find(b.curseTimings, winner.name, &BuildState::CurseTiming::name);
        const auto own = std::ranges::find(slottedCurses, winner.name, &BuildState::CurseTiming::name);
        if (winner.slotted && timing != b.curseTimings.end() && own != slottedCurses.end()) {
            *timing = *own;
            std::erase(b.minionCurses, winner.name);
            std::erase(b.followerCurses, winner.name);
        } else if (!winner.slotted) {
            std::erase(b.installedCurses, winner.name);
        }
    }
}

// A Dew a line or a Flash gives and the slotted Elixir Skill of that name: the Elixir's average as the calculation has it.
void LoadContext::strongestDews() {
    for (BuildState::ElixirSkill& e : b.elixirs) {
        for (const char* from : {"Granted: ", "Aquarius Flash: "}) {
            const std::string source = from + std::string(baseSkillName(e.name));
            Effects given, own;
            for (const Mod& m : b.mods.mods())
                if (m.source == source && m.value != 0.0) addEffect(given, m, m.value);
            if (given.empty()) continue;
            Config cfg = b.config;
            Breakdown unused;
            for (const Mod& m : calc::elixirEffects(b, cfg, unused))
                if (m.source == "Elixir: " + e.name && given.contains(m.stat + "|" + m.group)) addEffect(own, m, m.value);
            if (strongerBy(given, own) > 1e-9) {
                // Its Ingredients and healing are the skill's own: only the Elixir Effect's lines go.
                std::erase_if(e.effects, [&](const Mod& m) { return given.contains(m.stat + "|" + m.group); });
                b.lines.push_back({"Elixir: " + e.name, e.name, true, true, kCounted});
            } else {
                dropCopy({.name = e.name, .source = source}, kCounted);
            }
        }
    }
}

void LoadContext::strongestCopies() {
    std::map<std::string, std::vector<SkillCopy>> groups;
    for (SkillCopy& c : copies) groups[c.kind + "|" + c.family].push_back(c);
    for (auto& [key, group] : groups) {
        if (group.size() < 2) continue;
        for (SkillCopy& c : group) {   // how much of the time each Curse is up; none for a slotted one nothing casts
            const auto& timings = c.slotted ? slottedCurses : b.curseTimings;
            const auto timing = std::ranges::find(timings, c.name, &BuildState::CurseTiming::name);
            if (c.kind != "curse" || timing == timings.end()) continue;
            const calc::CurseTimes times = calc::curseTimes(b, *timing);
            c.share *= upShare(times.lasts, std::max({times.cooldown, times.prepare, times.every, timing->triggerCooldown}));
        }
        strongestOf(group);
    }
    strongestDews();
    // Granted auras' sources were told apart by a mark (passiveSkills).
    auto unmark = [](std::string& source) {
        if (const auto at = source.find('\x01'); at != std::string::npos) source.erase(at);
    };
    if (copies.empty()) return;
    for (Mod& m : b.mods.mutableMods()) unmark(m.source);
    for (LineReport& l : b.lines) unmark(l.source);
}

// Of an Empower Skill's, Warcry's or Defensive Skill's buff from several places, the strongest (before empowerUptime averages them).
void LoadContext::strongestBuffs() {
    std::map<std::string, std::vector<std::size_t>> groups;
    for (std::size_t i = 0; i < empowerBuffs.size(); ++i)
        groups[std::string(baseSkillName(empowerBuffs[i].name))].push_back(i);
    std::vector<std::size_t> dropped;
    for (const auto& [name, group] : groups) {
        if (group.size() < 2) continue;
        const ModDB noSupports = without(b.mods, [&, skill = name](const Mod& m) { return supportOf(m.source, skill); });
        std::size_t winner = group.front();
        Effects best;
        for (std::size_t i : group) {
            const EmpowerBuff& buff = empowerBuffs[i];
            const ModDB& db = buff.triggered ? noSupports : b.mods;
            const EvalContext ctx{0, 0, &b.config, "", nullptr};
            BuildState lines;
            lines.config = b.config;
            if (buff.defensive) defensiveLines(lines, buff, 1.0);
            else addLines(lines, buff.lines, "", {.effectStat = buff.warcry ? "WarcryEffect" : "EmpowerEffect", .effectScope = buff.name});
            const double up = switchedOff(buff.condition) ? 0.0 : buffTimes(buff, db).uptime;
            Effects effects;
            for (const Mod& m : lines.mods.mods()) addEffect(effects, m, m.value * db.effectScale(m, ctx) * up);
            const double by = strongerBy(effects, best);
            // On a tie the slotted one.
            if (i == group.front() || by > 1e-9 || (by > -1e-9 && empowerBuffs[winner].triggered && !buff.triggered)) {
                winner = i;
                best = std::move(effects);
            }
        }
        for (std::size_t i : group) {
            if (i == winner) continue;
            dropped.push_back(i);
            const EmpowerBuff& buff = empowerBuffs[i];
            const std::string source = (buff.warcry ? "Warcry: " : buff.defensive ? "Defensive: " : "Empower: ") + buff.name;
            if (buff.triggered) {
                b.lines.push_back({source, buff.name, true, true, kCounted});
                continue;
            }
            dropCopy({.name = buff.name, .source = source, .slotted = true, .keepsSupports = buff.name == b.main.name}, kCounted);
            std::erase(b.installedEmpowers, buff.name);
        }
    }
    std::ranges::sort(dropped, std::greater<>());
    for (std::size_t i : dropped) empowerBuffs.erase(empowerBuffs.begin() + static_cast<std::ptrdiff_t>(i));
}

} // namespace tob::load
