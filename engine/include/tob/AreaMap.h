#pragma once

#include "tob/AreaCircle.h"

#include <string>
#include <utility>
#include <vector>

namespace tob {

struct SkillDpsResult;

// The Sheet's Area tab: the circles of every Full DPS skill, at the radius the calculation uses (SkillDpsResult::areas).
struct AreaMap {
    struct Circle {
        std::string skill;     // "Hound's Fangs"; "Burst" and "Vendetta" are skills of their own
        AreaCircle circle;
    };
    std::vector<Circle> circles;         // the biggest first
    std::vector<std::string> unknown;    // skills with an area whose radius is not known
    std::vector<std::string> noArea;     // skills without the Area tag, or with no area to draw (MainSkill::noAreaOfItsOwn)
    std::vector<Circle> unknownParts;    // a form of a skill drawn without it (Thunder Slash's Steep Strike)
    double enemyMetres = 4.0;            // how far the enemy stands from you (Config "metres from the dummy")
};

// The skills by name with their results: the Full DPS parts, or the main skill alone.
AreaMap areaMap(const std::vector<std::pair<std::string, const SkillDpsResult*>>& skills);

} // namespace tob
