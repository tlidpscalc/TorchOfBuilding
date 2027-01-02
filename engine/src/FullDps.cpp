// Full DPS: the main skill and the skills ticked "Full DPS" (tob/SkillDps.h), and buildDps (tob/Upgrades.h).
#include "FullDps.h"
#include "DpsOnly.h"

#include "tob/Build.h"
#include "tob/GameData.h"
#include "tob/Constants.h"
#include "tob/Defence.h"
#include "tob/SkillDps.h"
#include "tob/Upgrades.h"

#include <algorithm>
#include <atomic>
#include <exception>
#include <functional>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace tob {

namespace {

thread_local bool tOneThread = false;   // useOneThread

// Runs the jobs at the same time, the first on this thread and the others on threads of their own (2026-12-22: a build with
// four ticked skills took 0.3 s for each number, one skill after another). What the jobs read (ConfigReadLog) is added in
// the jobs' order, so the log is the same as one after another. The app's rankings already work out a build on every core:
// all calls together start no more helpers than there are cores, and a job that gets none runs here. Those numbers alone
// (DpsOnly) take half of them at most, so the build on screen gets its helpers while rankings run.
void sideBySide(const std::vector<std::function<void()>>& jobs) {
    static std::atomic<int> helpers{0};
    const bool logged = ConfigReadLog::isOpen(), dpsOnly = tDpsOnly;
    static const int cores = static_cast<int>(std::thread::hardware_concurrency());   // 0: not known
    const int most = tOneThread || cores < 2 ? 0 : dpsOnly ? cores / 2 : cores;
    std::vector<ConfigReadLog::Reads> reads(jobs.size());
    std::vector<std::exception_ptr> errors(jobs.size());
    auto run = [&](std::size_t i) {
        try {
            std::optional<ConfigReadLog> log;
            if (logged && i > 0) log.emplace(reads[i]);
            jobs[i]();
        } catch (...) {
            errors[i] = std::current_exception();
        }
    };
    std::vector<std::thread> threads;
    threads.reserve(jobs.size());
    std::vector<std::size_t> here;
    for (std::size_t i = 0; i < jobs.size(); ++i) {
        bool started = false;
        if (i > 0 && helpers.fetch_add(1) < most) {
            try {
                threads.emplace_back([&, i] {
                    tDpsOnly = dpsOnly;
                    run(i);
                    helpers.fetch_sub(1);
                });
                started = true;
            } catch (const std::system_error&) {   // no more threads to be had: run it here
            }
        }
        if (started) continue;
        if (i > 0) helpers.fetch_sub(1);
        here.push_back(i);
    }
    for (std::size_t i : here) run(i);
    for (std::thread& t : threads) t.join();
    for (const std::exception_ptr& e : errors)
        if (e) std::rethrow_exception(e);
    if (logged)
        for (const auto& r : reads) ConfigReadLog::add(r);
}

// A part's build worked out again: the skill in the main skill's place, with Config vars added.
SkillDpsResult partAgain(const GameData& data, const nlohmann::json& build, const std::string& skill,
                                const std::map<std::string, double>& vars) {
    const std::string main = build.value("skills", nlohmann::json::object()).value("main", "");
    nlohmann::json again = build;
    again["skills"]["main"] = skill;
    if (skill != main) again["skills"]["real_main"] = main;
    for (const auto& [name, value] : vars) again["config"]["vars"][name] = value;
    for (nlohmann::json s : build.value("skills", nlohmann::json::object()).value("passive", nlohmann::json::array()))   // a Spirit Magus part
        if (s.is_object() && s.value("name", "") == skill && skill != main) {
            s["passive"] = true;
            again["skills"]["active"].push_back(std::move(s));
        }
    return calculateMainSkillDps(loadBuild(data, again));
}

// Realm of Mercury with Full DPS (owner, 2026-11-26): a skill only a trigger casts (Thunder Spike on Activation Medium:
// Rhythm) fills no Mercury Pts but is affected by Realm, so it takes the uptime and Pts the skills you use keep up.
// ASSUMED: of several such skills, the one that keeps Realm up longest (each is worked out as if used alone). The Config's
// own "realm of mercury uptime" / "mercury pts" still win.
std::map<std::string, double> sharedRealm(const nlohmann::json& build, const FullDpsResult& out) {
    std::map<std::string, double> vars;
    const FullDpsPart* best = nullptr;
    for (const auto& p : out.parts)
        if (p.result.mercuryPtsMax > 0.0 && !p.result.realmByTrigger && (!best || p.result.realmUptime > best->result.realmUptime))
            best = &p;
    if (!best) return vars;
    const nlohmann::json cfgVars = build.value("config", nlohmann::json::object()).value("vars", nlohmann::json::object());
    if (!cfgVars.contains("realm of mercury uptime")) vars["realm of mercury uptime"] = best->result.realmUptime * 100.0;
    if (!cfgVars.contains("mercury pts")) vars["mercury pts"] = best->result.mercuryPtsHeld;
    return vars;
}

// Focus skills the main skill cannot feed (an Elixir in the main slot, a player's build, 2026-12-30): the skills you use
// for Full DPS hit too, so one of them feeds them. `build` names it ("focus_from") for every later pass. ASSUMED: one
// skill feeds them all, the one whose strikes deal most; two skills' hits are not added together.
void focusFeeder(const GameData& data, nlohmann::json& build, FullDpsResult& out) {
    if (out.parts.size() < 2 || !out.parts[0].main || out.parts[0].result.idleFocus.empty()) return;
    build["skills"]["focus_names"] = out.parts[0].result.idleFocus;
    std::vector<std::optional<SkillDpsResult>> fed(out.parts.size());
    std::vector<std::function<void()>> jobs;
    for (std::size_t i = 1; i < out.parts.size(); ++i) {
        if (out.parts[i].result.castsPerSecond <= 0.0 || out.parts[i].result.hitDps <= 0.0) continue;
        jobs.push_back([&, i] {
            nlohmann::json with = build;
            with["skills"]["focus_from"] = out.parts[i].skill;
            fed[i] = partAgain(data, with, out.parts[i].skill, {});
        });
    }
    sideBySide(jobs);
    std::size_t best = 0;
    for (std::size_t i = 1; i < fed.size(); ++i)
        if (fed[i] && fed[i]->focusDps > (best ? fed[best]->focusDps : 0.0)) best = i;
    if (!best) {
        build["skills"].erase("focus_names");
        return;
    }
    build["skills"]["focus_from"] = out.parts[best].skill;
    out.parts[best].result = std::move(*fed[best]);
    out.parts[best].dps = out.parts[best].result.dps;
}

// Thunder Focus: Tremor's Numbed is on the enemy for every part, not only the one whose hits feed it: the others are worked
// out again with it.
void focusNumbed(const GameData& data, nlohmann::json& build, FullDpsResult& out) {
    const auto from = std::ranges::find_if(out.parts, [](const FullDpsPart& p) { return !p.result.focusNumbed.empty(); });
    if (from == out.parts.end() || out.parts.size() < 2) return;
    nlohmann::json list = nlohmann::json::array();
    for (const auto& n : from->result.focusNumbed)
        list.push_back({{"from", from->skill}, {"skill", n.skill}, {"stacks", n.stacks}, {"per_stack", n.perStack},
                        {"hit_stacks", n.hitStacks}, {"lightning_only", n.lightningOnly}, {"inflicts", n.inflictsPerSecond}});
    build["skills"]["focus_numbed"] = std::move(list);
    std::vector<std::function<void()>> jobs;
    for (FullDpsPart& p : out.parts)
        if (&p != &*from && p.result.dps > 0.0)
            jobs.push_back([&] {
                p.result = partAgain(data, build, p.skill, {});
                p.dps = p.result.dps;
            });
    sideBySide(jobs);
}

// Event Activation Media with Full DPS (owner, 2026-11-22): the buffs and curses they cast are shared, so every part's
// events count. A part whose own events left one short is worked out again with the pooled rate (Config
// "medium events per second: <Medium>"). A part only a trigger casts is worked out again with Realm of Mercury's
// uptime from the others (sharedRealm). A part that fires no ammo is worked out again with the Heat Up of the shots
// (Magazine.cpp; the main skill's, else the first part's that has one). The parts worked out again run side by side.
// `loaded`: each part's build as it was loaded.
void pooledMediumEvents(const GameData& data, const nlohmann::json& build, const std::vector<std::optional<BuildState>>& loaded, FullDpsResult& out) {
    const auto shots = std::ranges::find_if(out.parts, [](const FullDpsPart& p) { return !p.result.heatUpVars.empty(); });
    const std::map<std::string, double> heat = shots == out.parts.end() ? std::map<std::string, double>{} : shots->result.heatUpVars;
    auto takesHeat = [&](const FullDpsPart& p) {
        const std::optional<BuildState>& state = loaded[static_cast<std::size_t>(&p - out.parts.data())];
        if (heat.empty() || !state || (state->main.tags & bit(SkillTag::Projectile))) return false;
        const EvalContext ctx{state->main.tags, 0, &state->config, state->main.name, nullptr};
        return std::ranges::any_of(state->mods.mods(), [&](const Mod& m) { return m.effectStat == "HeatUpEffect" && state->mods.applies(m, ctx); });
    };
    const std::map<std::string, double> realm = out.parts.size() < 2 ? std::map<std::string, double>{} : sharedRealm(build, out);
    auto takesRealm = [&](const FullDpsPart& p) { return !realm.empty() && p.result.realmByTrigger && p.result.mercuryPtsMax > 0.0; };
    const bool short_ = std::ranges::any_of(out.parts, [](const auto& p) { return p.result.mediumEventsShort; });
    if (out.parts.size() < 2 || (!short_ && std::ranges::none_of(out.parts, takesRealm) && std::ranges::none_of(out.parts, takesHeat))) return;
    std::map<std::string, double> pooled;
    if (short_)
        for (const auto& p : out.parts)
            for (const auto& [medium, rate] : p.result.mediumEventRates) pooled[kMediumEventsVar + medium] += rate;
    std::vector<std::function<void()>> jobs;
    for (auto& p : out.parts) {
        if (!p.result.mediumEventsShort && !takesRealm(p) && !takesHeat(p)) continue;
        std::map<std::string, double> vars = p.result.mediumEventsShort ? pooled : std::map<std::string, double>{};
        if (takesRealm(p)) vars.insert(realm.begin(), realm.end());
        if (takesHeat(p)) vars.insert(heat.begin(), heat.end());
        jobs.push_back([&data, &build, &p, vars = std::move(vars)] {
            p.result = partAgain(data, build, p.skill, vars);
            p.dps = p.result.dps;
        });
    }
    sideBySide(jobs);
    out.dps = 0.0;
    for (const auto& p : out.parts) out.dps += p.dps;
}

// Skills you cast by hand in a rotation share your time (owner, 2026-12-04): the Full DPS parts whose slot sets
// "rotation_casts" (the Skills tab's "Casts per rotation"), cast by hand (Hand Cast box on, not on an Activation Medium
// or a trigger), two or more of them. A part's share of the time is its casts x its seconds per cast (1 / its casts a
// second) over the round's; its DPS is scaled by it. Other parts stay at their full rate, as before, except a hand-cast
// Mobility skill (below). ASSUMED: a cast takes 1 / casts a second (triggered extra casts shorten it); one skill's debuffs
// on the dummy are not scaled by the other's share.
// `loaded`: each part's build as it was loaded for its DPS; the main skill's is loaded here when the caller worked it out.
void rotationShares(const GameData& data, const nlohmann::json& build, std::vector<std::optional<BuildState>>& loaded, FullDpsResult& out) {
    if (out.parts.size() < 2) return;
    const nlohmann::json skills = build.value("skills", nlohmann::json::object());
    auto slotOf = [&](const std::string& name) -> nlohmann::json {
        for (const auto& slot : skills.value("active", nlohmann::json::array()))
            if (slot.is_object() && slot.value("name", "") == name) return slot;
        return nlohmann::json::object();
    };
    std::vector<std::size_t> byHand;
    for (std::size_t i = 0; i < out.parts.size(); ++i) {
        const FullDpsPart& p = out.parts[i];
        const nlohmann::json slot = slotOf(p.skill);
        if (!slot.value("hand_cast", true) || slot.value("rotation_casts", 0.0) <= 0.0 || p.result.castsPerSecond <= 0.0) continue;
        if (!loaded[i]) loaded[i] = loadBuild(data, build);
        const BuildState& state = *loaded[i];
        if (state.main.autoCast || state.config.var("triggered casts per second")) continue;
        byHand.push_back(i);
    }
    // A Mobility skill you cast by hand beside the main skill, in no rotation (owner, 2026-12-04: Girth's Thunder Spike
    // with Rumbling Thunder): used as Mobility skills are, once every 4 s ("recently"), not all the time. ASSUMED: its
    // DPS is its full-rate DPS x (1 cast every 4 s / its casts a second); the main skill keeps its time.
    for (std::size_t i = 0; i < out.parts.size(); ++i) {
        FullDpsPart& p = out.parts[i];
        if (p.main || p.result.castsPerSecond <= 0.0) continue;
        const nlohmann::json slot = slotOf(p.skill);
        if (!slot.value("hand_cast", true) || slot.value("rotation_casts", 0.0) > 0.0) continue;
        const BuildState& state = *loaded[i];
        if (!(state.main.tags & bit(SkillTag::Mobility)) || state.main.autoCast || state.config.var("triggered casts per second"))
            continue;
        // The main skill not cast by hand (the Wrathful Vault build): you cast this one all the time, and the main skill's
        // result already holds its DPS (handMobilityDps), so it adds nothing here.
        const FullDpsPart& mainPart = out.parts.front();
        if (mainPart.main && mainPart.result.handMobilityDps > 0.0) {
            p.rotationShare = 0.0;
            p.dps = 0.0;
            continue;
        }
        p.rotationShare = std::min(1.0, 1.0 / (constants::kRecentlySeconds * p.result.castsPerSecond));
        p.dps = p.result.dps * p.rotationShare;
    }
    out.dps = 0.0;
    for (const FullDpsPart& p : out.parts) out.dps += p.dps;
    if (byHand.size() < 2) return;
    double round = 0.0;
    for (std::size_t i : byHand) {
        FullDpsPart& p = out.parts[i];
        p.rotationCasts = slotOf(p.skill).value("rotation_casts", 0.0);
        round += p.rotationCasts / p.result.castsPerSecond;
    }
    if (round <= 0.0) return;
    out.dps = 0.0;
    for (std::size_t i : byHand) {
        FullDpsPart& p = out.parts[i];
        p.rotationShare = p.rotationCasts / p.result.castsPerSecond / round;
        p.dps = p.result.dps * p.rotationShare;
    }
    for (const FullDpsPart& p : out.parts) out.dps += p.dps;
}

bool focusSkill(const nlohmann::json& card) {
    const auto tags = card.find("tags");
    return tags != card.end() && std::ranges::find(*tags, nlohmann::json("Focus")) != tags->end();
}

// A build's skills for Full DPS besides the main skill, as their slots have them. A Spirit Magus sits in a Passive slot and
// is ticked there (owner, 2026-11-04); it is marked "passive".
// A Focus skill in an Active slot (Knowledgeable) is never one: its strikes are in the DPS of the skill that feeds them.
std::vector<nlohmann::json> tickedSkills(const GameData& data, const nlohmann::json& skills, const std::string& main) {
    std::vector<nlohmann::json> out;
    auto take = [&](const nlohmann::json& skill) {
        const std::string name = skill.is_object() && skill.value("full_dps", false) ? skill.value("name", "") : std::string();
        const nlohmann::json* card = name.empty() ? nullptr : data.skill(name);
        if (!name.empty() && name != main && !(card && focusSkill(*card))) out.push_back(skill);
    };
    for (const auto& skill : skills.value("active", nlohmann::json::array())) take(skill);
    for (nlohmann::json skill : skills.value("passive", nlohmann::json::array()))
        if (skill.is_object()) {
            skill["passive"] = true;
            take(skill);
        }
    return out;
}

// While it lives, this thread's loads share `passes` (FullDps.h).
struct SharedPasses {
    NumbedPasses* was = tNumbedPasses;
    explicit SharedPasses(NumbedPasses& passes) { tNumbedPasses = &passes; }
    ~SharedPasses() { tNumbedPasses = was; }
    SharedPasses(const SharedPasses&) = delete;
    SharedPasses& operator=(const SharedPasses&) = delete;
};

// The parts, each worked out side by side. `mainResult`: the main skill's when the caller has it. `noMain`, when given,
// is set when the build has no main skill as loaded, or `look` said no to its defences (the result is then not worth
// anything).
FullDpsResult fullDps(const GameData& data, const nlohmann::json& file, const SkillDpsResult* mainResult, bool* noMain,
                      const std::function<bool(const Defences&)>& look = {}) {
    FullDpsResult out;
    nlohmann::json copiesNamed;   // two copies of a skill are two parts, each with its own supports
    const nlohmann::json& build = *withCopiesNamed(data, file, copiesNamed);
    const nlohmann::json skills = build.value("skills", nlohmann::json::object());
    const std::string main = skills.value("main", "");
    const std::vector<nlohmann::json> ticked = tickedSkills(data, skills, main);
    const std::size_t first = main.empty() ? 0 : 1;
    out.parts.resize(first + ticked.size());
    std::vector<std::optional<BuildState>> loaded(out.parts.size());
    std::vector<std::function<void()>> jobs;
    NumbedPasses passes;
    std::atomic<bool> stop{false};
    if (first) out.parts[0] = {main, 0.0, true, mainResult ? *mainResult : SkillDpsResult{}};
    if (!mainResult && (first || noMain))
        jobs.push_back([&] {
            const SharedPasses shared(passes);
            BuildState state = loadBuild(data, build);
            if (noMain) *noMain = state.main.name.empty();
            stop = noMain && *noMain;
            if (stop && look) look(calculateDefences(state));
            if (!first || stop) return;
            out.parts[0].result = calculateMainSkillDps(state);
            // The finished defences, as the Main tab shows them: Tenacity, Fortitude and buffs are only known here.
            if (look && !look(out.parts[0].result.defences) && noMain) stop = *noMain = true;
            loaded[0] = std::move(state);
        });
    for (std::size_t k = 0; k < ticked.size(); ++k)
        jobs.push_back([&, k] {
            if (stop) return;
            const SharedPasses shared(passes);
            const nlohmann::json& skill = ticked[k];
            const std::string name = skill.value("name", "");
            nlohmann::json other = build;
            other["skills"]["main"] = name;
            if (skill.value("passive", false)) other["skills"]["active"].push_back(skill);   // it stays a Passive skill
            // The build's main skill stays the main skill: "Main Skill" lines are not this skill's (owner, 2026-11-01).
            other["skills"]["real_main"] = main;
            BuildState state = loadBuild(data, other);
            out.parts[first + k] = {name, 0.0, false, calculateMainSkillDps(state)};
            loaded[first + k] = std::move(state);
        });
    sideBySide(jobs);
    if (noMain && *noMain) return out;
    for (FullDpsPart& p : out.parts) p.dps = p.result.dps;
    nlohmann::json shared;   // the build with what one part found for the others, when there is any
    if (std::ranges::any_of(out.parts, [](const FullDpsPart& p) { return !p.result.idleFocus.empty() || !p.result.focusNumbed.empty(); })) {
        shared = build;
        focusFeeder(data, shared, out);
        focusNumbed(data, shared, out);
    }
    const nlohmann::json& settled = shared.is_null() ? build : shared;
    for (const FullDpsPart& p : out.parts) out.dps += p.dps;
    pooledMediumEvents(data, settled, loaded, out);
    rotationShares(data, settled, loaded, out);
    return out;
}

} // namespace

FullDpsResult calculateFullDps(const GameData& data, const nlohmann::json& build, const SkillDpsResult* mainResult) {
    return fullDps(data, build, mainResult, nullptr);
}

void useOneThread() { tOneThread = true; }

Defences buildDefences(const GameData& data, const nlohmann::json& build) {
    const DpsOnly dpsOnly;
    const BuildState state = loadBuild(data, build);
    return state.main.name.empty() ? calculateDefences(state) : calculateMainSkillDps(state).defences;
}

double buildDps(const GameData& data, const nlohmann::json& build) {
    const DpsOnly dpsOnly;   // a number only: no sheet (DpsOnly.h)
    bool noMain = false;
    const FullDpsResult r = fullDps(data, build, nullptr, &noMain);
    if (BreakpointLook* look = BreakpointLook::open(); look && !noMain)
        for (const FullDpsPart& p : r.parts)
            if (!look->found) look->found = p.result.castBreakpoint;
    return noMain ? 0.0 : r.dps;
}

double buildDps(const GameData& data, const nlohmann::json& build, const std::function<bool(const Defences&)>& look) {
    const DpsOnly dpsOnly;
    bool noMain = false, wanted = true;
    const FullDpsResult r = fullDps(data, build, nullptr, &noMain, [&](const Defences& d) { return wanted = look(d); });
    return !wanted ? std::numeric_limits<double>::quiet_NaN() : noMain ? 0.0 : r.dps;
}

} // namespace tob
