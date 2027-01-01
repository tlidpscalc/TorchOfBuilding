// The circles the skill covers, for the Sheet's Area tab: shown only, the dummy is always inside. Burst's, Vendetta's and
// the Shadows' are added where their radius is worked out (SkillDps.cpp, Sheet.cpp, ShadowStrike.cpp).
// Steps of CalcContext::run (SkillDps.cpp), in its order; CalcContext.h holds what they share.

#include "CalcContext.h"

#include <algorithm>
#include <cmath>

namespace tob::calc {

// Skill Area scales the area, base x (1 + bonuses) x each additional, so the radius by its square root (tlidb's Area manual;
// owner, 2026-12-30, in place of the 2026-11-08 ruling): radiusForArea.
// Only a base radius a source states is drawn: tlidb gives Hound's Fangs' Massive Fang its 8 m and no other skill's; the rest are
// from XD's patch notes or measured from the owner's clips (skill_stats_owner.json).
// Before giving a "Radius" to a skill with a "+X% base radius" support (Hammer of Ash: Upheaval, Ice Shot: Ice Blast,
// Lightning Storm: Surging Thunder ...), those lines must be read here: they are inert in the parser.
void CalcContext::skillAreas() {
    const bool minionArea = std::ranges::any_of(s.minions.skills, [](const auto& m) { return (m.tags & bit(SkillTag::Area)) != 0; });
    r.areaSkill = ((s.tags & bit(SkillTag::Area)) != 0 && !s.noAreaOfItsOwn) || minionArea;
    const double scale = std::max(0.0, (1.0 + db.sum(ModType::Increased, {"SkillArea"}, ctx) / 100.0) * db.more({"SkillArea"}, ctx));
    r.enemyMetres = cfg.varOr("metres from the dummy", 4.0);
    if (s.fanAngle > 0.0) {   // Thunder Slash, Moon Strike: a fan in front of you, and the Steep Strike's strip
        // Skill Area lengthens Thunder Slash's, the fan no wider an angle and the strip no wider (owner and clip, 2027-01-01: the fan x1.47).
        // The strip's length by the square root too: at +108% the edge was x1.39 to 1.43 as far, not x2.08 (clip, same day).
        // Moon Strike's strip gets wider and no longer (owner, same day; its wave is drawn x1.47 as wide at +108%).
        const double length = s.steepAreaWidens ? 1.0 : scale, across = s.steepAreaWidens ? scale : 1.0;
        r.areas.push_back({.name = "Steep Strike", .base = s.steepAreaRadius, .radius = radiusForArea(s.steepAreaRadius, length), .width = radiusForArea(s.steepAreaWidth, across)});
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
    } else if (s.areaRadius > 0.0) r.areas.push_back({"", s.areaRadius, radiusForArea(s.areaRadius, scale)});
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
}

} // namespace tob::calc
