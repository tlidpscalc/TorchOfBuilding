// The follower.
// Steps of LoadContext::run (Build.cpp), in its order; LoadContext.h holds what they share.

#include "LoadContext.h"

namespace tob::load {

// Breakthrough: Adaptive Armor's "Among other skills equipped by Followers: for each Cold Skill" (owner's screenshot,
// 2026-12-25): every skill the follower has but the Frost Shield tempered with it. ASSUMED: its Initial Skill counts too.
static void followerSkillTypes(BuildState& b, const GameData& data, const nlohmann::json& f) {
    std::vector<std::string> names;
    if (const auto innate = f.find("innate"); innate != f.end() && innate->is_object()) names.push_back(innate->value("name", ""));
    for (const auto& s : arr(f, "skills"))
        if (s.is_object()) names.push_back(s.value("name", ""));
    if (const auto own = std::ranges::find_if(names, [](const std::string& n) { return n.starts_with("Origin Tartarus: Frost Shield"); }); own != names.end())
        names.erase(own);
    static constexpr std::pair<const char*, SkillTag> kTypes[] = {
        {"cold", SkillTag::Cold}, {"fire", SkillTag::Fire}, {"lightning", SkillTag::Lightning}, {"erosion", SkillTag::Erosion}};
    for (const auto& [type, tag] : kTypes) {
        const auto count = std::ranges::count_if(names, [&](const std::string& n) {
            const nlohmann::json* card = n.empty() ? nullptr : data.skill(n);
            return card && (cardTags(*card) & bit(tag));
        });
        if (count > 0) b.config.vars.try_emplace(std::string("other follower ") + type + " skills", static_cast<double>(count));
    }
}

// Whether one of its skills gives you Projectile Amplification.
static bool grantsAmplification(const GameData& data, const nlohmann::json& f) {
    auto grants = [&](const nlohmann::json& s) {
        const nlohmann::json* card = s.is_object() ? data.skill(s.value("name", "")) : nullptr;
        return card && card->dump().find("stack of Projectile Amplification") != std::string::npos;
    };
    const auto innate = f.find("innate");
    return (innate != f.end() && grants(*innate)) || std::ranges::any_of(arr(f, "skills"), grants);
}

void LoadContext::followerLines() {
    if (build.contains("follower")) {
        const auto& f = build["follower"];
        followerSkillTypes(b, data, f);
        // A line with an uptime (a follower skill's buff or debuff that is not always up, owner) counts at that
        // share of its value: the time-averaged effect of an independent multiplier. One on its skill's cycle (skill,
        // duration, cooldown) is a timed buff of that skill: the Dummy turns it on and off on the cycle (owner,
        // 2026-12-05) through Config "<skill> uptime", which sets the share for all of the skill's lines.
        for (const auto& l : arr(f, "player_lines")) {
            if (l.is_string()) {
                addLine(b, l.get<std::string>(), "Follower: " + f.value("name", ""));
                continue;
            }
            if (!l.is_object()) continue;
            double uptime = l.value("uptime", 1.0);
            const std::string skill = l.value("skill", "");
            const double duration = l.value("duration", 0.0), cooldown = l.value("cooldown", 0.0);
            if (!skill.empty() && duration > 0.0 && cooldown > 0.0) {
                uptime = std::clamp(b.config.varOr(normalizeText(skill) + " uptime", uptime), 0.0, 1.0);
                if (std::ranges::none_of(b.buffUptimes, [&](const BuildState::BuffUptime& u) { return u.follower && u.name == skill; }))
                    b.buffUptimes.push_back({skill, uptime, duration, cooldown, false, 0.0, "", true});
            }
            addLine(b, l.value("text", ""), "Follower: " + f.value("name", ""), {.multiplier = uptime});
        }
        // Projectile Amplification: its stacks are the Config's (owner, 2026-12-26); older files saved them with the follower.
        if (f.contains("projectile_amplification_stacks")) {
            b.followerAmplification = true;
            b.config.vars.try_emplace("projectile amplification", f["projectile_amplification_stacks"].get<double>());
        }
        b.followerAmplification = b.followerAmplification || grantsAmplification(data, f);
        // Without either, the ones its Ice Shot holds up (its editor, owner 2026-12-26).
        if (f.contains("amplification_held")) b.config.vars.try_emplace("projectile amplification", f["amplification_held"].get<double>());
        // The follower's Steep Strikes and Sweep Slashes in the last 4 s (its editor, owner 2026-11-01); Config overrides.
        if (f.contains("steep_strikes_recently"))
            b.config.vars.try_emplace("follower steep strikes recently", f["steep_strikes_recently"].get<double>());
        if (f.contains("sweep_slashes_recently"))
            b.config.vars.try_emplace("follower sweep slashes recently", f["sweep_slashes_recently"].get<double>());
        if (f.contains("wilt_stacks")) b.config.vars.try_emplace("follower wilt stacks", f["wilt_stacks"].get<double>());
        if (f.contains("max_spell_burst") && !b.config.var("follower max spell burst"))
            b.config.vars["follower max spell burst"] = f["max_spell_burst"].get<double>();
        for (const auto& a : arr(f, "ailments")) b.externalAilments.push_back(a.get<std::string>());
    }
}

} // namespace tob::load
