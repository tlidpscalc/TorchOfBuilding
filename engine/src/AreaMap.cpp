#include "tob/AreaMap.h"
#include "tob/SkillDps.h"

#include <algorithm>

namespace tob {

AreaMap areaMap(const std::vector<std::pair<std::string, const SkillDpsResult*>>& skills) {
    AreaMap out;
    auto once = [](std::vector<std::string>& list, const std::string& name) {
        if (std::ranges::find(list, name) == list.end()) list.push_back(name);
    };
    auto add = [&](const std::string& skill, const SkillDpsResult& r) {
        bool known = false;
        for (const AreaCircle& c : r.areas) {
            if (c.radius <= 0.0) {
                out.unknownParts.push_back({skill, c});
                continue;
            }
            const std::string& owner = c.ownSkill ? c.name : skill;
            known = known || (!c.ownSkill && c.kind == AreaCircle::Kind::Damage);
            // Each part's calculation has Burst's and Vendetta's; the Seething Spirit may cast a skill you use too.
            const bool listed = std::ranges::any_of(out.circles, [&](const AreaMap::Circle& o) {
                return o.skill == owner && o.circle.name == c.name && (c.ownSkill || o.circle.radius == c.radius);
            });
            if (!listed) out.circles.push_back({owner, c});
        }
        if (!known) once(r.areaSkill ? out.unknown : out.noArea, skill);
    };
    for (const auto& [skill, r] : skills) {
        add(skill, *r);
        out.enemyMetres = r->enemyMetres;
        if (r->seethingSpirit && !r->seethingSpiritSkill.empty()) add(r->seethingSpiritSkill, *r->seethingSpirit);
    }
    std::ranges::stable_sort(out.circles, std::ranges::greater{}, [](const AreaMap::Circle& c) { return c.circle.radius; });
    return out;
}

} // namespace tob
