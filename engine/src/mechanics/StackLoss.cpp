// What a Netherrealm map's affixes take from your stacks (another player's logs, shared with the owner; rulings by the owner,
// 2026-12-25). Blessings.cpp and Buffs.cpp call these where their stacks and ratings are set. As for every other loss, what the
// Config sets stays, permanent "additional" stacks and a fixed Fervor Rating stay ("Permanent Fervor never goes"), and a source
// with no stated rate gives everything back at once. Losses that wait for a monster's hit are not counted (owner: too conditional), nor is
// "at least 70 Fervor Rating, you lose 20 every second" (owner: you keep gaining Rating on a map).

#include "CalcContext.h"

namespace tob::calc {

namespace {
// Group "<Type>,<Type>|...": the types a loss is for, none for all.
bool namesType(const std::string& group, const std::string& type) {
    const std::string types = group.substr(0, group.find('|'));
    return types.empty() || types.find(type) != std::string::npos;
}
constexpr double kBlessingSeconds = 10.0;   // tlidb: every stack refreshed on gaining one
}

// "Every 3 stack(s) of Tenacity Blessing removes 1 stack(s) of Tenacity Blessing.": lost as they are gained (owner), so the share
// of the gains that is kept.
double CalcContext::blessingGainKept(const std::string& t) {
    double kept = 1.0;
    for (const Mod& m : db.mods())
        if (m.stat == "BlessingGainLost" && namesType(m.group, t) && db.applies(m, ctx)) kept *= std::max(0.0, 1.0 - m.value);
    return kept;
}

// "You lose 4 stacks of Blessing every 2 s": 4 of each type (owner). With the gains keeping up, the stacks fall by 4 and fill up
// again evenly; otherwise only what comes in between two losses is ever held. "-58% Blessing Duration for you": a gain refreshes
// every stack, so it only tells when the gains come further apart than the stacks last. ASSUMED: the gains come evenly; the
// Blessing Duration of the build's own items adds up with the map's.
void CalcContext::loseBlessings(const std::string& t, double rate, double gains, bool configured, double& regular) {
    if (configured || regular <= 0.0) return;
    double lost = 0.0, period = 0.0, longer = 0.0;
    for (const Mod& m : db.mods()) {
        if ((m.stat != "BlessingLostEvery" && m.stat != "BlessingDurationOnMap") || !namesType(m.group, t) || !db.applies(m, ctx)) continue;
        if (m.stat == "BlessingDurationOnMap") {
            longer += m.value;
            continue;
        }
        lost += m.value;
        period = std::stod(m.group.substr(m.group.find('|') + 1));
    }
    double more = 1.0;
    for (const Mod& m : db.mods()) {
        if (m.stat != "BlessingDuration" || !namesType(m.group, t) || !db.applies(m, ctx)) continue;
        if (m.type == ModType::Additional) more *= 1.0 + m.value / 100.0;
        else longer += m.value;
    }
    const double seconds = kBlessingSeconds * std::max(0.0, 1.0 + longer / 100.0) * more;
    if (gains > 0.0 && gains * seconds < 1.0) {   // a source without a rate (an Elixir never charged here) is held at max (owner)
        regular = std::min(regular, rate * seconds);
        r.breakdown.add("Buffs", std::format("{} Blessing lasts {:.3g} s, gained {:.2f} times a second: {:.2f} held on average", t, seconds, gains, regular));
    }
    if (lost > 0.0 && period > 0.0) {
        const double taken = std::min(lost, regular);
        regular = rate * period >= taken ? regular - taken * (taken / rate) / (2.0 * period) : rate * period / 2.0;
        r.breakdown.add("Buffs", std::format("{} Blessing: {:g} stacks lost every {:g} s on this map, {:.2f}/s gained, {:.2f} held on average", t, lost, period, rate, regular));
    }
}

// Origin Tartarus: Safeguard Ring: "Removes Tenacity Blessing from all units within Sentry range when this skill releases a shockwave,
// inflicting Timid Curse on all units upon successful removal" (owner asked for it, 2027-01-02). All the regular stacks go at each
// shockwave and come back at the gain a second; the share of the shockwaves that find a stack is what brings Timid (SkillDps.cpp
// clearedAilments). ASSUMED: permanent "additional" stacks stay and bring no Timid, as for a New God's devouring.
void CalcContext::shockwaveTakes(const std::string& t, double rate, bool configured, double& regular) {
    const double every = build.ailmentsClearedEvery;
    if (t != "Tenacity" || every <= 0.0 || regular <= 0.0) return;
    r.tenacityThereAtShockwave = configured ? 1.0 : std::min(1.0, rate * every);
    takeEvery(every, rate, configured, regular);   // NewGod.cpp
    r.breakdown.add("Buffs", std::format("{} Blessing: taken off by Safeguard Ring every {:.2f} s, {:.2f} stacks held on average", t, every, regular));
}

} // namespace tob::calc
