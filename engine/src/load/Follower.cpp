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

// Whether one of its skills keeps the enemy Marked (Tartarus: Forking Thunder: "guaranteed to land Critical Strikes", "This skill
// inflicts Mark on Critical Strike"; a player's clip, 2027-01-01: crits x5.45 of a plain hit, x4.91 without Mark, x5.40 with it). Read
// from the cards: builds saved before the Follower tab kept the line have it only there. Unticked on that tab, it does not count.
static bool marksEnemy(const GameData& data, const nlohmann::json& f) {
    static constexpr const char* kLine = "This skill inflicts Mark on Critical Strike";
    const auto choices = f.find("line_choices");
    auto marks = [&](const nlohmann::json& s) {
        const std::string name = s.is_object() ? s.value("name", "") : "";
        const nlohmann::json* card = name.empty() ? nullptr : data.skill(name);
        if (!card || card->dump().find(kLine) == std::string::npos) return false;
        return choices == f.end() || !choices->is_object() || choices->value(name + "|" + kLine, true);
    };
    const auto innate = f.find("innate");
    return (innate != f.end() && marks(*innate)) || std::ranges::any_of(arr(f, "skills"), marks);
}

// Origin Tartarus: Safeguard Ring: "Removes Ignite, Numbed, Frostbite, and Wilt from all units within Sentry range, inflicting the
// corresponding Curses" with each shockwave. Owner's clip (2027-01-02_2105, 60 fps): one every 1.054 s over 14, both Sentries at once.
// ASSUMED: nothing changes that interval. What it does to the DPS: SkillDps.cpp clearedAilments.
static double clearsAilments(const GameData& data, const nlohmann::json& f) {
    constexpr double kShockwaveSeconds = 1.054;
    auto clears = [&](const nlohmann::json& s) {
        const nlohmann::json* card = s.is_object() ? data.skill(s.value("name", "")) : nullptr;
        return card && card->dump().find("Removes Ignite, Numbed, Frostbite, and Wilt from all units") != std::string::npos;
    };
    const auto innate = f.find("innate");
    return (innate != f.end() && clears(*innate)) || std::ranges::any_of(arr(f, "skills"), clears) ? kShockwaveSeconds : 0.0;
}

// Minions are allies too (owner, 2026-12-31): a buff for "allies" is theirs as well as yours. For the mods one line added, from
// `first` on: a copy for the Minions, a state as their own (CalcContext::minionStates). Debuffs on the enemy reach them already.
// Fervor and Blessings are theirs too (owner, 2026-12-31); how much they hold is in allyBlessings and minionFervor (Troops.cpp).
void alliesToo(BuildState& b, std::size_t first) {
    static constexpr std::pair<std::string_view, std::string_view> kStates[] = {{"Hasten", "MinionHasten"},
                                                                                {"GainAttackAggression", "MinionAttackAggression"},
                                                                                {"GainSpellAggression", "MinionSpellAggression"},
                                                                                {"Ferocity", "MinionFerocity"},
                                                                                {"FervorSource", "MinionFervorSource"},
                                                                                {"FocusBlessingSource", "MinionFocusBlessingSource"},
                                                                                {"AgilityBlessingSource", "MinionAgilityBlessingSource"},
                                                                                {"TenacityBlessingSource", "MinionTenacityBlessingSource"},
                                                                                {"HasProfane", "MinionProfane"}};
    const std::size_t end = b.mods.mods().size();
    for (std::size_t i = first; i < end; ++i) {
        Mod own = b.mods.mods()[i];
        if ((own.requiredTags & bit(SkillTag::Minion)) || own.effectStat == "ProfaneEffect" || own.stat.ends_with("DamageTaken")) continue;
        if (own.type == ModType::Flag && own.stat != "LuckyDamage") {
            const auto state = std::ranges::find(kStates, own.stat, [](const auto& s) { return s.first; });
            if (state == std::end(kStates)) continue;
            own.stat = state->second;   // read as a flag of yours, so without the Minion tag
        } else own.requiredTags |= bit(SkillTag::Minion);
        b.mods.add(std::move(own));
    }
}

static void addFollowerLine(BuildState& b, const std::string& text, const std::string& source, const LineOptions& o = {}) {
    const std::size_t before = b.mods.mods().size();
    addLine(b, text, source, o);
    if (normalizeText(text).find("allies") != std::string::npos) alliesToo(b, before);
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
                addFollowerLine(b, l.get<std::string>(), "Follower: " + f.value("name", ""));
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
            addFollowerLine(b, l.value("text", ""), "Follower: " + f.value("name", ""), {.multiplier = uptime});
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
        // What its Mystic Spread stacks come from (its editor; Buffs.cpp mysticSpread).
        if (const auto circle = f.find("mystic_spread"); circle != f.end() && circle->is_object()) {
            b.config.vars.try_emplace("follower arcane circle interval", circle->value("every", 6.0));
            b.config.vars.try_emplace("follower mystic spread chance", circle->value("chance", 0.5));
            b.config.vars.try_emplace("follower spell burst", circle->value("bursts", true) ? 1.0 : 0.0);
        }
        b.ailmentsClearedEvery = clearsAilments(data, f);
        if (marksEnemy(data, f)) b.externalDebuffs.insert("InflictMark");
        for (const auto& a : arr(f, "ailments")) b.externalAilments.push_back(a.get<std::string>());
    }
}

} // namespace tob::load
