// The circles the skill covers, for the Sheet's Area tab: shown only, the dummy is always inside (but for Flame Slash's flames and Hammer of Ash, counted here for the DPS too). Burst's, Vendetta's and
// the Shadows' are added where their radius is worked out (SkillDps.cpp, Sheet.cpp, ShadowStrike.cpp).
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <numbers>
#include <span>
#include <tuple>
#include <utility>

namespace tob::calc {

// Skill Area scales the area, base x (1 + bonuses) x each additional, so the radius by its square root (tlidb's Area manual;
// owner, 2026-12-30, in place of the 2026-11-08 ruling): radiusForArea.
// Only a base radius a source states is drawn: tlidb gives Hound's Fangs' Massive Fang its 8 m and no other skill's; the rest are
// from XD's patch notes or measured from the owner's clips (skill_stats_owner.json).
// Before giving a "Radius" to a skill with a "+X% base radius" support (Ice Shot: Ice Blast ...), those lines must be read here: they are inert in the parser.
// Flame Slash's Steep Strike: flames that fly apart, more of them and 30% farther for each full 115% Area bonus (its card; owner's
// clips, 2027-01-01: 3 flames and 9 m, still 3 at +108%, 5 at +128% and a hit at 10.5 m). 20 degrees from one to the next, by eye;
// the distances at which they stop hitting the dummy fit it.
namespace {
constexpr double kDegreesAFlame = 20.0;
}

CalcContext::Flames CalcContext::steepStrikeFlames() const {
    Flames out{.count = s.steepFlames};
    const double area = std::max(0.0, db.sum(ModType::Increased, {"SkillArea"}, ctx));
    for (const Mod& m : db.mods())
        if (m.stat == "FireTorrentsPerArea" && db.applies(m, ctx) && !m.group.empty()) {
            const double steps = std::floor(area / std::stod(m.group) + 1e-9);
            out.count += m.value * steps;
            out.steps += steps;
        }
    // The middle one flies at the dummy; the others pass beside it (owner, 2027-01-01, in place of "all of them hit"). At +128% all 5 hit
    // at 2.7 m, 3 from 3.9 to 5.4 m and one from 6.6 m: 1.85 to 2.26 m beside its path, the dummy included. ASSUMED: a flame's own
    // width grows by the square root of Skill Area (at 0% one of 3 hits at 5.1 m).
    constexpr double kFlameHalfWidth = 1.1, kDummySize = 0.4;
    const double scale = std::max(0.0, (1.0 + area / 100.0) * db.more({"SkillArea"}, ctx)), metres = cfg.varOr("metres from the dummy", 4.0);
    const double reach = radiusForArea(kFlameHalfWidth, scale) + kDummySize;
    for (double side = (out.count - 1.0) / 2.0; side > -out.count / 2.0; side -= 1.0) {
        const double angle = std::abs(side) * kDegreesAFlame;
        if (metres * (angle < 90.0 ? std::sin(angle * std::numbers::pi / 180.0) : 1.0) <= reach) ++out.onDummy;
        out.angles.push_back(side * kDegreesAFlame);
    }
    out.onDummy = std::clamp(cfg.varOr("fire torrents hitting the dummy", out.onDummy), std::min(1.0, out.count), out.count);
    out.width = 2.0 * radiusForArea(kFlameHalfWidth, scale);
    std::ranges::stable_sort(out.angles, {}, [](double a) { return std::abs(a); });
    return out;
}

// Hammer of Ash, measured at 0% Skill Area (owner's clips, 2027-01-01). The pummel: 3.5 m around a point 2 m in front of you, hits
// with the dummy at 5.61 m and nearer, misses from 5.83 m. One Ember flies straight at the dummy; the others pass beside it and go off
// behind it about 0.5 s after the pummel, 3.5 m each too: hits up to 3.77 m from the dummy, misses from 3.91 m. Next to the dummy they
// fly too far: none of them reaches it at 1.4 m, one or both of 2 at 2.9 m, both from 3.35 m on.
namespace {
constexpr double kPummelAhead = 2.0, kDummyEdge = 0.32;   // the least the other clips leave for the dummy (0.32 to 0.49 m)

// Where the side Embers go off: metres behind the dummy and beside it, measured from nearest to farthest with no Skill Area, and with
// +108% and +204%, where they fly out wider, the same at both (owner's clips, 2027-01-01). Both circles grow as radiusForArea has it:
// at +108% the pummel hits at 6.62 m and misses from 7.56 m, explosions hit to 5.16 m from the dummy and miss from 5.72 m.
// ASSUMED: straight between all of these, by the radius between no Skill Area and +108%.
struct EmberSeen {
    double metres, behind, side;
};
constexpr EmberSeen kNoArea[] = {{1.4, 5.9, 1.6}, {2.9, 2.27, 3.05}, {3.35, 2.45, 2.2}, {4.34, 2.25, 1.3}};
constexpr EmberSeen kMoreArea[] = {{2.2, 4.35, 4.85}, {2.75, 3.25, 5.18}, {3.41, 3.95, 3.8}, {3.98, 3.86, 3.27}, {4.78, 3.65, 2.6}, {5.59, 3.48, 1.88}};
constexpr double kMoreAreaScale = 2.08;

std::pair<double, double> seenAt(std::span<const EmberSeen> seen, double metres) {
    if (metres <= seen[0].metres) return {seen[0].behind, seen[0].side};
    for (std::size_t i = 1; i < seen.size(); ++i)
        if (metres <= seen[i].metres) {
            const EmberSeen &a = seen[i - 1], &b = seen[i];
            const double t = (metres - a.metres) / (b.metres - a.metres);
            return {std::lerp(a.behind, b.behind, t), std::lerp(a.side, b.side, t)};
        }
    return {seen.back().behind, seen.back().side};   // farther off they turn in on the dummy: all land at 7 m too
}

std::pair<double, double> sideEmberAt(double metres, double area) {
    const double wider = std::clamp((std::sqrt(area) - 1.0) / (std::sqrt(kMoreAreaScale) - 1.0), 0.0, 1.0);
    const auto [behind, side] = seenAt(kNoArea, metres);
    const auto [moreBehind, moreSide] = seenAt(kMoreArea, metres);
    return {std::lerp(behind, moreBehind, wider), std::lerp(side, moreSide, wider)};
}
}

CalcContext::AshAreas CalcContext::ashAreas() const {
    const double scale = std::max(0.0, (1.0 + db.sum(ModType::Increased, {"SkillArea"}, ctx) / 100.0) * db.more({"SkillArea"}, ctx));
    const double metres = cfg.varOr("metres from the dummy", 4.0);
    AshAreas a{.pummel = radiusForArea(s.areaRadius, scale), .explosion = radiusForArea(s.explosionRadius * (1.0 + s.explosionRadiusMore / 100.0), scale)};
    if (s.areaRadius > 0.0) a.pummelReaches = metres <= kPummelAhead + a.pummel + kDummyEdge;
    std::tie(a.behind, a.side) = sideEmberAt(metres, scale);
    if (s.explosionRadius > 0.0) a.sideEmbersReach = std::hypot(a.behind, a.side) <= a.explosion + kDummyEdge;
    return a;
}

// The Embers' explosions: the first at the dummy, the others by turns on its two sides. ASSUMED: with more than two of those, each further
// pair as far from the dummy as the first and nearer the line behind it. Blast Quake's are only counted: where each goes off is not known.
AreaCircle CalcContext::emberArea(const AshAreas& a) {
    AreaCircle c{.name = "Ember explosion", .base = s.explosionRadius * (1.0 + s.explosionRadiusMore / 100.0), .radius = a.explosion, .ahead = r.enemyMetres};
    c.thrown = explosionsFired;
    c.hitting = explosionsLanding;
    if (base("BlastQuakeExplosions") > 0.0) return c;
    const int all = static_cast<int>(std::lround(explosionsFired)), landing = static_cast<int>(std::lround(explosionsLanding));
    const int pairs = all / 2;
    const double miss = std::hypot(a.behind, a.side), widest = std::atan2(a.side, a.behind);
    for (int i = 0; i < all; ++i) {
        AreaCircle::Copy copy{.ahead = r.enemyMetres, .hits = i < landing};
        if (i > 0) {
            const double angle = widest * (1.0 - static_cast<double>((i - 1) / 2) / pairs) * (i % 2 ? 1.0 : -1.0);
            copy.ahead += miss * std::cos(angle);
            copy.side = miss * std::sin(angle);
        }
        c.copies.push_back(copy);
    }
    return c;
}

AreaCircle CalcContext::flamesArea() const {
    constexpr double kFartherEachStep = 0.3;
    const Flames f = steepStrikeFlames();
    AreaCircle c{.name = "Steep Strike", .base = s.steepAreaRadius, .radius = s.steepAreaRadius * (1.0 + kFartherEachStep * f.steps), .fan = std::min(360.0, kDegreesAFlame * f.count)};
    c.thrown = f.count;
    c.hitting = f.onDummy;
    for (const double angle : f.angles)
        c.copies.push_back({.angle = angle, .width = f.width, .hits = static_cast<double>(c.copies.size()) + 0.5 < f.onDummy});
    return c;
}

// Frost Impact's waves of Ice Spikes, from the owner's seven clips (2027-01-02), 0% and +108% Skill Area. Chilling Buildup, Chilling Surge and Ice
// Cluster change neither size nor place. Frozen Trajectory lands all four where the first lands, so each one's edge shows: at +108% they
// hit with the dummy up to 5.28, 6.30, 6.87 and 7.87 m from there and miss from 5.45, 6.47, 7.23 and 8.08 m. That is 3.5 m for
// the first, and for each next wave another 40% of the first's area, twice the "+20% additional Skill Area" its card says; the places the others
// walk to and Skill Area by the square root fit the rest. The white discs are drawn larger than what they hit.
// Config "frost impact waves hitting" sets how many hit, the nearest first.
std::vector<AreaCircle::Copy> CalcContext::iceSpikeWaves() const {
    constexpr int kChargedWaves = 3;
    constexpr double kFirstAhead = 1.5, kApart = 3.25, kAreaEachWave = 0.4, kDummySize = 0.35;
    const double scale = std::max(0.0, (1.0 + db.sum(ModType::Increased, {"SkillArea"}, ctx) / 100.0) * db.more({"SkillArea"}, ctx));
    const double metres = cfg.varOr("metres from the dummy", 4.0);
    const int waves = 1 + kChargedWaves + static_cast<int>(db.sum(ModType::Base, {"IceSpikeWaves"}, ctx));
    const auto set = cfg.var("frost impact waves hitting");
    const bool stay = db.flag("IceSpikesStay", ctx);
    std::vector<AreaCircle::Copy> out;
    for (int i = 0; i < waves; ++i) {
        AreaCircle::Copy wave{.ahead = kFirstAhead + (stay ? 0.0 : kApart * i), .radius = radiusForArea(s.areaRadius, scale * (1.0 + kAreaEachWave * i))};
        wave.hits = set ? i < static_cast<int>(*set) : std::abs(wave.ahead - metres) <= wave.radius + kDummySize;
        out.push_back(wave);
    }
    return out;
}

void CalcContext::skillAreas() {
    const bool minionArea = std::ranges::any_of(s.minions.skills, [](const auto& m) { return (m.tags & bit(SkillTag::Area)) != 0; });
    const double scale = std::max(0.0, (1.0 + db.sum(ModType::Increased, {"SkillArea"}, ctx) / 100.0) * db.more({"SkillArea"}, ctx));
    r.enemyMetres = cfg.varOr("metres from the dummy", 4.0);
    if (s.fanAngle > 0.0) {   // a fan in front of you, and the Steep Strike's strip
        // Skill Area lengthens Thunder Slash's and Focused Slash's, the fan no wider an angle and the strip no wider (owner and clip, 2027-01-01: the fan x1.47).
        // The strip's length by the square root too: at +108% the edge was x1.39 to 1.43 as far, not x2.08 (clip, same day).
        // Moon Strike's strip gets wider and no longer (owner, same day; its wave is drawn x1.47 as wide at +108%).
        const double length = s.steepAreaWidens ? 1.0 : scale, across = s.steepAreaWidens ? scale : 1.0;
        if (s.steepFlames > 0.0) r.areas.push_back(flamesArea());
        else r.areas.push_back({.name = "Steep Strike", .base = s.steepAreaRadius, .radius = radiusForArea(s.steepAreaRadius, length), .width = radiusForArea(s.steepAreaWidth, across)});
        r.areas.push_back({.name = "Sweep Slash", .base = s.areaRadius, .radius = radiusForArea(s.areaRadius, scale), .fan = s.fanAngle});
    } else if (s.steepAreaRadius > 0.0) {   // Berserking Blade, Whirlwind: a form that never comes is not drawn
        const bool never = base("NoSteepStrikeChance") > 0.0 || base("NoSteepStrike") > 0.0;
        if (!never) r.areas.push_back({"Steep Strike", s.steepAreaRadius, radiusForArea(s.steepAreaRadius, scale)});
        if (never || base("SteepStrikeChance") < 100.0) r.areas.push_back({"Sweep Slash", s.areaRadius, radiusForArea(s.areaRadius, scale)});
    } else if (s.fissureRadius > 0.0) {   // Groundshaker: a Demolisher Charge spreads the fissure, with its own Skill Area lines
        Config charged = cfg;
        charged.flags["consuming demolisher charge"] = true;
        EvalContext c = ctx;
        c.config = &charged;
        const double spread = std::max(0.0, (1.0 + db.sum(ModType::Increased, {"SkillArea"}, c) / 100.0) * db.more({"SkillArea"}, c));
        constexpr double kSlamAhead = 2.0;   // where it lands, measured in the same clips
        r.areas.push_back({.name = "Fissure at its widest", .base = s.fissureRadius, .radius = radiusForArea(s.fissureRadius, spread), .ahead = kSlamAhead});
        r.areas.push_back({.name = "Fissure", .base = s.areaRadius, .radius = radiusForArea(s.areaRadius, scale), .ahead = kSlamAhead});
    } else if (s.explosionRadius > 0.0) {   // Hammer of Ash: the first Ember goes off at the dummy
        const AshAreas a = ashAreas();
        r.areas.push_back(emberArea(a));
        r.areas.push_back({.name = "Pummel", .base = s.areaRadius, .radius = a.pummel, .ahead = kPummelAhead,
                           .copies = {{.ahead = kPummelAhead, .hits = pummelHits > 0.0}}, .thrown = 1.0, .hitting = pummelHits});
    } else if (s.is("Frost Impact") && s.areaRadius > 0.0) {
        const std::vector<AreaCircle::Copy> waves = iceSpikeWaves();
        const AreaCircle::Copy &first = waves.front(), &last = waves.back();
        const auto hitting = static_cast<double>(std::ranges::count(waves, true, &AreaCircle::Copy::hits));
        r.areas.push_back({.name = "Waves with a Demolisher Charge", .base = s.areaRadius * last.radius / first.radius, .radius = last.radius, .ahead = last.ahead,
                           .copies = waves, .thrown = static_cast<double>(waves.size()), .hitting = hitting});
        r.areas.push_back({.name = "First wave", .base = s.areaRadius, .radius = first.radius, .ahead = first.ahead,
                           .copies = {first}, .thrown = 1.0, .hitting = first.hits ? 1.0 : 0.0});
    } else if (s.fieldRadius > 0.0) {
        // Charged Pummel (owner's clips, 2027-01-02, +108% Skill Area): it lands 1.5 m in front of you; the pummel hits up to 5.46 m from there and misses from
        // 5.86 m, the Electric Field hits up to 6.91 m and misses from 6.94 m. Drastic Shift's "+10% additional Skill Area for the Electric Field per channeled stack" is not drawn.
        constexpr double kPummelLandsAhead = 1.5;
        r.areas.push_back({.name = "Electric Field", .base = s.fieldRadius, .radius = radiusForArea(s.fieldRadius, scale), .ahead = kPummelLandsAhead});
        r.areas.push_back({.name = "Pummel", .base = s.areaRadius, .radius = radiusForArea(s.areaRadius, scale), .ahead = kPummelLandsAhead});
    } else if (s.areaRadius > 0.0) {
        // Blizzard and Fire Burst land where you aim them and a storm moves onto the enemy: drawn round the dummy, every other one round you.
        const double ahead = s.is("Blizzard") || s.is("Fire Burst") || s.is("Lightning Storm") ? r.enemyMetres : 0.0;
        if (stormWidening > 0.0) {   // Surging Thunder: each storm's base radius grows with its age
            const double grown = s.areaRadius * (1.0 + stormWidening / 100.0);
            r.areas.push_back({.name = "Storm at its widest", .base = grown, .radius = radiusForArea(grown, scale), .ahead = ahead});
        }
        r.areas.push_back({.name = "", .base = s.areaRadius, .radius = radiusForArea(s.areaRadius, scale), .ahead = ahead});
    }
    if (s.terraRadius > 0.0) {
        // Haunting Abomination "expands gradually over its duration, gaining +20% additional Skill Area every 1 second, up to
        // +120%". ASSUMED: +20% each on the base, as the card's own cap counts them.
        if (const double steps = std::min(6.0, std::floor(terraLasts)); s.is("Haunting Abomination") && steps > 0.0)
            r.areas.push_back({"Terra at its widest", s.terraRadius, radiusForArea(s.terraRadius, scale * (1.0 + 0.2 * steps))});
        r.areas.push_back({"Terra", s.terraRadius, radiusForArea(s.terraRadius, scale)});
        if (s.fireBombRadius > 0.0) r.areas.push_back({"Fire Bomb", s.fireBombRadius, radiusForArea(s.fireBombRadius, scale)});
    }
    // Thunderbolt Overload's explosion, measured (owner's clips, 2026-12-30; Projectiles.cpp).
    if (s.projectiles.throwJumps > 0.0) r.areas.push_back({"", kThunderboltRadius, thunderboltRadius()});
    if (s.massiveFangRadius > 0.0 && base("VolleyFangs") <= 0.0)   // Volley fires no Massive Fang
        r.areas.push_back({"Massive Fang", s.massiveFangRadius, radiusForArea(s.massiveFangRadius, scale)});
    // A Projectile Skill's own area is left out unless its radius is known (owner, 2027-01-02): never named as not known.
    const bool leftOut = s.noAreaOfItsOwn || ((s.tags & bit(SkillTag::Projectile)) != 0 && r.areas.empty());
    r.areaSkill = ((s.tags & bit(SkillTag::Area)) != 0 && !leftOut) || minionArea;
}

} // namespace tob::calc
