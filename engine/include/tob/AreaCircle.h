#pragma once

#include <string>
#include <vector>

namespace tob {

// A circle a skill covers, or a fan or a strip in front of you, as the calculation works it out (the Sheet's Area tab).
struct AreaCircle {
    std::string name;      // the part it is ("Massive Fang"), "" for the skill itself; a skill of its own ("Burst")
    double base = 0.0;     // metres
    double radius = 0.0;   // metres, with the bonuses to area
    // Damage: what it hits. Reach: where it looks for enemies around you (Vendetta, the Shadows' Tracking Area).
    enum class Kind { Damage, Reach } kind = Kind::Damage;
    bool ownSkill = false;   // Burst, Vendetta: a skill of its own, the same whichever skill is worked out
    double fan = 0.0;      // degrees in front of you it covers; 0: the whole circle
    double width = 0.0;    // metres: a strip in front of you this wide, radius its length; 0: no strip
    double ahead = 0.0;    // metres in front of you its middle is
    // A part that lands several times at once (Flame Slash's flames, Hammer of Ash's explosions): each one where it lands, and whether it
    // hits the dummy where that stands. Empty: not worked out. thrown, hitting: the DPS' own counts (0: not worked out).
    struct Copy {
        double angle = 0.0;                // a strip from you, width wide: degrees off the dummy
        double ahead = 0.0, side = 0.0;    // a circle's middle, metres from you
        double width = 0.0;                // the strip's; 0: a circle
        double radius = 0.0;               // the circle's; 0: the radius above
        bool hits = false;
    };
    std::vector<Copy> copies;
    double thrown = 0.0, hitting = 0.0;
};

} // namespace tob
