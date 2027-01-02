// The hero: traits, Hero Memories, and the traits worked out from the build (Alternate Spacetime, Special Ammo,
// Cold Pulse, Rehan's Anger).
// Steps of LoadContext::run (Build.cpp), in its order; LoadContext.h holds what they share.

#include "LoadContext.h"
#include "tob/Upgrades.h"

namespace tob::load {

namespace {

const nlohmann::json* nodeNamed(const nlohmann::json& tree, const std::string& name) {
    for (const auto& n : tree["nodes"])
        if (n.value("name", "") == name) return &n;
    return nullptr;
}

// A trait's lines at a level, listed with a reason and counting for nothing.
void listInactive(BuildState& b, const nlohmann::json& node, int level, const std::string& why) {
    for (const auto& lv : node["levels"]) {
        if (lv.value("level", 0) != level) continue;
        for (const char* key : {"affix", "server_affix"})
            for (const auto& line : arr(lv, key))
                if (line.is_string()) b.lines.push_back({"Trait: " + node.value("name", ""), line.get<std::string>(), true, true, why});
    }
}

} // namespace

// With the base trait switched off, the picked traits go with it (owner, 2026-12-08): the build is read with only the
// base trait in `traits.nodes`, the picks moved to `nodes_off`, so nothing that looks a pick up by name (Special Ammo
// slots, Prophecy of Revelation, Swift Stalk, Elixir Ingredients) finds it. Builds without `base_off` are not copied.
const nlohmann::json* withPicksOff(const GameData& data, const nlohmann::json& build, nlohmann::json& copy) {
    if (!build.is_object() || !build.contains("traits") || !build["traits"].is_object() || !build["traits"].value("base_off", false))
        return &build;
    const nlohmann::json* tree = data.traitTree(build["traits"].value("tree", ""));
    if (!tree) return &build;
    copy = build;
    nlohmann::json kept = nlohmann::json::array(), off = nlohmann::json::array();
    for (const auto& n : arr(build["traits"], "nodes")) {
        const nlohmann::json* node = n.is_object() ? nodeNamed(*tree, n.value("name", "")) : nullptr;
        (node && node->value("required_level", 0) > 1 ? off : kept).push_back(n);
    }
    copy["traits"]["nodes"] = kept;
    copy["traits"]["nodes_off"] = off;
    return &copy;
}

namespace {

void loadTraits(BuildState& b, const GameData& data, const nlohmann::json& traits) {
    const std::string slug = traits.value("tree", "");
    const nlohmann::json* tree = data.traitTree(slug);
    // No hero picked: the app's empty tree. Nothing is left out, unless a trait is named all the same.
    if (slug.empty() && std::ranges::none_of(arr(traits, "nodes"), [](const nlohmann::json& n) { return n.is_object() && !n.value("name", "").empty(); }))
        return;
    if (!tree) {
        b.lines.push_back({"Hero trait", slug, false, false, "unknown trait tree"});
        return;
    }
    const bool switchedOff = traits.value("base_off", false);
    // The picks it took out (withPicksOff): listed, inactive.
    for (const auto& want : arr(traits, "nodes_off"))
        if (const nlohmann::json* node = nodeNamed(*tree, want.value("name", "")))
            listInactive(b, *node, want.value("level", 1), "inactive: the base trait is switched off");
    for (const auto& want : arr(traits, "nodes")) {
        const std::string name = want.value("name", "");
        const int level = want.value("level", 1);
        auto node = std::find_if((*tree)["nodes"].begin(), (*tree)["nodes"].end(),
                                 [&](const nlohmann::json& n) { return n.value("name", "") == name; });
        if (node == (*tree)["nodes"].end()) {
            b.lines.push_back({"Hero trait", name, false, false, "unknown trait"});
            continue;
        }
        // The base trait switched off in the Hero tab (`traits.base_off`; absent = on): its lines are listed, inactive.
        if (switchedOff && node->value("required_level", 0) <= 1) {
            listInactive(b, *node, level, "inactive: base trait switched off");
            continue;
        }
        for (const auto& lv : (*node)["levels"]) {
            if (lv.value("level", 0) != level) continue;
            // A base trait's "Artificial Moon:" affixes are listed only at level 5, which needs a Base Trait
            // memory slot (Memory Revival) with an Ultimate memory and "+2 Hero Trait Level" (owner).
            addLines(b, lv["affix"], "Trait: " + name);
            addLines(b, lv["server_affix"], "Trait: " + name);
        }
        if (name == "I Am the Ultimate One") b.tanglesAlwaysAttach = true;
    }
    // Vendetta's Sting replaces the third active skill with Vendetta (tlidb; owner, 2026-11-08), fixed at level 20. Its
    // card: a cooldown, and "+30% additional Attack Damage for the triggered skill".
    // Swift Stalk: "Replace Vendetta with Endless Vendetta" (tlidb). Its card: a cooldown, "Starts with -30% additional
    // Attack Speed, +5% additional Attack Speed per repeat cast. Repeat limit: 30 times" (the casts in all; owner).
    bool swiftStalk = false;
    for (const auto& want : arr(traits, "nodes")) swiftStalk = swiftStalk || want.value("name", "") == "Swift Stalk";
    // Vendetta and Endless Vendetta go with the base trait when it is switched off (owner, 2026-12-08).
    if (slug == "Vendettas_Sting" && swiftStalk && !switchedOff)
        if (const nlohmann::json* card = data.skill("Endless Vendetta")) {
            static const Re kSeconds(R"(([\d.]+) ?s)");
            static const Re kRamp(
                R"(starts with ([+-]?[\d.]+)% additional attack speed, \+?([\d.]+)% additional attack speed per repeat cast\. repeat limit: (\d+))");
            std::smatch m;
            const std::string cooldown = obj(*card, "stats").value("Cooldown", "");
            b.vendetta.endlessCooldown = rxSearch(cooldown, m, kSeconds) ? std::stod(m[1].str()) : 10.0;
            for (const auto& block : arr(*card, "description"))
                for (const auto& line : block)
                    if (line.is_string()) {
                        const std::string text = normalizeText(line.get<std::string>());
                        if (rxSearch(text, m, kRamp)) {
                            b.vendetta.endlessStart = std::stod(m[1].str());
                            b.vendetta.endlessStep = std::stod(m[2].str());
                            b.vendetta.endlessRepeats = std::stoi(m[3].str());
                        }
                    }
        }
    if (slug == "Vendettas_Sting" && !switchedOff)
        if (const nlohmann::json* card = data.skill("Vendetta")) {
            static const Re kSeconds(R"(([\d.]+) ?s)");
            std::smatch m;
            const std::string cooldown = obj(*card, "stats").value("Cooldown", "");
            b.vendetta.cooldown = rxSearch(cooldown, m, kSeconds) ? std::stod(m[1].str()) : 3.0;
            static const Re kBonus(R"(\+(\d+)% additional attack damage for the triggered skill)");
            static const Re kRadius(R"(within ([\d.]+) ?m\b)");
            for (const auto& block : arr(*card, "description"))
                for (const auto& line : block)
                    if (line.is_string()) {
                        const std::string text = normalizeText(line.get<std::string>());
                        if (b.vendetta.radius <= 0.0 && rxSearch(text, m, kRadius)) b.vendetta.radius = std::stod(m[1].str());
                        if (rxSearch(text, m, kBonus))
                            addLine(b, "+" + m[1].str() + "% additional Attack Damage for skills triggered by Vendetta", "Skill: Vendetta");
                    }
        }
}

// What is in the Trait Skill's slot (owner, 2026-12-31). The Trait Skills with one, Charge Calling and Holy Domain, are
// held up all fight (owner, 2026-11-10), so an Activation Medium there changes nothing. Which supports go in it, and what
// they do to the skill, the owner has yet to check in game: until then a support is listed as not counted.
void traitSlotSupport(BuildState& b, const GameData& data, const nlohmann::json& traits) {
    const nlohmann::json* tree = data.traitTree(traits.value("tree", ""));
    const auto slot = tree ? traitSkillSlot(*tree, traits) : std::nullopt;
    if (!slot) return;
    const nlohmann::json& entry = obj(obj(traits, "skill_slots"), slot->skill.c_str());
    const std::string name = entry.value("name", "");
    if (name.empty()) return;
    const std::string source = "Trait Skill: " + slot->skill;
    const nlohmann::json* card = data.skill(name);
    if (!card) b.lines.push_back({source, name, false, false, "unknown support"});
    else if (std::ranges::find(arr(*card, "tags"), nlohmann::json("Activation Medium")) != arr(*card, "tags").end())
        b.lines.push_back({source, name, true, true, "it casts the Trait Skill, which is held up all the time"});
    else b.lines.push_back({source, name, false, false, "supports of a Trait Skill are not counted yet"});
}

} // namespace

void LoadContext::heroTraits() {
    if (!build.contains("traits")) return;
    loadTraits(b, data, build["traits"]);
    traitSlotSupport(b, data, build["traits"]);
}

void LoadContext::heroMemories() {
    for (const auto& mem : arr(build, "hero_memories"))
        addLines(b, arr(mem, "lines"), "Hero Memory: " + mem.value("name", ""));
}

// Alternate Spacetime Youga: per-skill bonuses while Selves of All Realms is active, scaled by
// Selves effect (evaluated with Selves' own supports).
void LoadContext::alternateSpacetime() {
    // Not with the base trait switched off (owner, 2026-12-08).
    if (build.contains("traits") && build["traits"].value("tree", "") == "The_Ultimate_One" &&
        !build["traits"].value("base_off", false) && data.alternateYouga.contains(std::string(baseSkillName(b.main.name)))) {
        // tlidb runs some entries together ("...(unaffected by effects)While Selves of All Realms is active, ...",
        // "...up to 200%While Selves ..."): one line per "While Selves".
        // Lines marked "(unaffected by effects)" are not scaled by Selves effect.
        nlohmann::json lines = nlohmann::json::array(), fixed = nlohmann::json::array();
        auto add = [&](std::string text) {
            static const std::string kFixed = " (unaffected by effects)";
            if (const std::size_t at = text.find(kFixed); at != std::string::npos) {
                fixed.push_back(text.erase(at, kFixed.size()));
                return;
            }
            lines.push_back(text);
        };
        for (const auto& l : data.alternateYouga[std::string(baseSkillName(b.main.name))]) {
            std::string text = l.get<std::string>();
            static const std::string kWhile = "While Selves of All Realms is active";
            for (std::size_t at; (at = text.find(kWhile, 1)) != std::string::npos; text = text.substr(at))
                add(text.substr(0, at));
            add(text);
        }
        addLines(b, lines, "Alternate Spacetime Youga",
                 {.scope = b.main.name, .effectStat = "SelvesEffect", .effectScope = "Selves of All Realms"});
        addLines(b, fixed, "Alternate Spacetime Youga", {.scope = b.main.name});
    }
}

// Ranger of Glory's Special Ammo (owner, 2026-11-08; docs/review/divineshot-questions.md 6-10). Each filled slot holds
// a support; a shot that consumes special ammo gets the supports they carry, once each, and one already linked to the
// skill, or that cannot support it (another skill's Magnificent or Noble), adds nothing. One build per set of supports, with "special ammo consumed" on (Landslide's count at 1).
void LoadContext::specialAmmoSlots() {
    const nlohmann::json ammoSlots = build.contains("traits") && build["traits"].is_object()
                                         ? arr(build["traits"], "special_ammo")
                                         : nlohmann::json::array();
    if (!skills.value("ammo_pass", false) && !skills.contains("real_main") && ammoSlots.is_array() && !ammoSlots.empty()) {
        nlohmann::json linked = nlohmann::json::array();
        const nlohmann::json& active = arr(skills, "active");
        int mainSlot = -1;
        for (std::size_t i = 0; i < active.size(); ++i)
            if (active[i].is_object() && active[i].value("name", "") == b.main.name) {
                mainSlot = static_cast<int>(i);
                linked = arr(active[i], "supports");
            }
        BuildState::SpecialAmmo ammo;
        std::vector<nlohmann::json> entries;   // per entry in `supports`
        // Only the slots the picked traits open count (owner, 2026-11-08): Ammo Expert's 1-2 and Well Prepared's 3, in the
        // Ranger of Glory tree. A slot whose trait is unpicked keeps its support in the file but gives nothing.
        std::set<std::string> pickedTraits;
        if (build["traits"].value("tree", "") == "Ranger_of_Glory")
            for (const auto& n : arr(build["traits"], "nodes"))
                if (n.is_object()) pickedTraits.insert(n.value("name", ""));
        std::vector<std::string> linkedNames;
        for (const auto& s : linked)
            if (s.is_object()) linkedNames.push_back(s.value("name", ""));
        int slotIndex = -1;
        for (const auto& slot : ammoSlots) {
            ++slotIndex;
            const bool open = slotIndex < 2 ? pickedTraits.contains("Ammo Expert") : slotIndex == 2 && pickedTraits.contains("Well Prepared");
            if (!open) continue;
            nlohmann::json entry = slot.is_string() ? nlohmann::json{{"name", slot.get<std::string>()}} : slot;
            if (!entry.is_object() || entry.value("name", "").empty()) continue;
            const std::string name = entry.value("name", "");
            const bool onSkill = std::ranges::any_of(linked, [&](const nlohmann::json& s) { return s.is_object() && s.value("name", "") == name; });
            const bool fits = supportFits(data.skills, b.main.name, name, nullptr, linkedNames) != SupportFit::DoesNotFit;
            int index = -1;
            if (!onSkill && fits) {
                const auto at = std::ranges::find(ammo.supports, name);
                index = static_cast<int>(at - ammo.supports.begin());
                if (at == ammo.supports.end()) {
                    ammo.supports.push_back(name);
                    entries.push_back(entry);
                }
            }
            ammo.slotSupport.push_back(index);
        }
        if (mainSlot >= 0 && !ammo.slotSupport.empty() && ammo.supports.size() <= 3) {
            for (unsigned mask = 0; mask < (1u << ammo.supports.size()); ++mask) {
                nlohmann::json v = build;
                v["skills"] = skills;
                v["skills"]["ammo_pass"] = true;
                nlohmann::json& list = v["skills"]["active"][mainSlot]["supports"];
                if (!list.is_array()) list = nlohmann::json::array();
                for (std::size_t k = 0; k < entries.size(); ++k)
                    if (mask & (1u << k)) list.push_back(entries[k]);
                nlohmann::json& config = v["config"];
                if (!config.is_object()) config = nlohmann::json::object();
                if (!config["flags"].is_array()) config["flags"] = nlohmann::json::array();
                config["flags"].push_back("special ammo consumed");
                if (!config["vars"].is_object()) config["vars"] = nlohmann::json::object();
                config["vars"]["special ammo consumed"] = 1;
                ammo.states.push_back(std::make_shared<BuildState>(loadBuild(data, v)));
            }
            // Each support's level with its "+X Skill Level" modifiers, for the Skills tab ("Special Ammo|<support>"): from the
            // pass carrying them all.
            for (const std::string& name : ammo.supports)
                if (const auto it = ammo.states.back()->skillLevels.find(b.main.name + "|" + name); it != ammo.states.back()->skillLevels.end())
                    b.skillLevels["Special Ammo|" + name] = it->second;
            b.specialAmmo = std::make_shared<const BuildState::SpecialAmmo>(std::move(ammo));
        }
    }
}

// Gemma's Cold Pulse (owner, 2026-11-01). Frostbitten Heart casts it every 4 s when you deal Cold Damage (Dance of
// Frost: -2 s; intervals never scale with Cooldown Recovery Speed), Blooming Frost Flower once more per Frostbite on
// the same target every 2 s; its hits Frostbite the dummy. ASSUMED: the two triggers run apart, and the main skill
// keeps the dummy Frostbitten so Blooming Frost Flower fires every 2 s. Dance of Frost's stacks count the pulse hits
// of their 8 s. The pulse is a fixed-level Spell (+1 Cold Skill Level changed nothing, owner) worked out like a Full
// DPS skill: the rest of the build as it is, no supports, no Spell Burst (a triggered skill).
void LoadContext::coldPulseTrait() {
    {
        const EvalContext character{0, 0, &b.config, "", nullptr};
        const double interval = b.mods.sum(ModType::Base, {"ColdPulseInterval"}, character);
        if (interval > 0.0) {
            const double frostbiteInterval = b.mods.sum(ModType::Base, {"ColdPulseFrostbiteInterval"}, character);
            const double rate = 1.0 / interval + (frostbiteInterval > 0.0 ? 1.0 / frostbiteInterval : 0.0);
            if (b.mods.flag("ColdPulseFrostbite", character)) b.externalAilments.push_back("Frostbite");
            b.config.vars.try_emplace("cold pulse hits recently", 8.0 * rate);
            if (!skills.contains("real_main")) {
                nlohmann::json pulse = build;
                pulse["skills"] = skills;
                pulse["skills"]["main"] = "Cold Pulse";
                pulse["skills"]["real_main"] = realMain;
                if (!pulse["skills"]["active"].is_array()) pulse["skills"]["active"] = nlohmann::json::array();
                pulse["skills"]["active"].push_back(
                    {{"name", "Cold Pulse"}, {"level", kBaseSkillLevel}, {"fixed_level", true}, {"supports", nlohmann::json::array()}});
                pulse["config"]["vars"]["triggered casts per second"] = rate;
                auto state = std::make_shared<BuildState>(loadBuild(data, pulse));
                state->main.autoCast = true;
                state->config.flags["skill triggered"] = true;
                b.coldPulse = std::move(state);
            }
        }
    }
}

// Rehan's Anger (owner, 2026-11-09; docs/review/anger-questions.md): Burst, worked out like Cold Pulse: its card
// (skills_owner.json, from tlidb's hover), level 20 with your level lines (each +10% additional, multiplying), no
// supports, a triggered skill, and the trait's "Burst" lines ("burst skill"). SkillDps times it and adds it.
void LoadContext::rehansAnger() {
    {
        const EvalContext character{0, 0, &b.config, "", nullptr};
        if (!b.mods.flag("BerserkSource", character) || skills.contains("real_main")) return;
        b.berserkCycle = true;
        const std::string burstName = b.mods.flag("BurstBlast", character) && data.skill("Burst Blast") ? "Burst Blast" : "Burst";
        if (b.mods.sum(ModType::Base, {"BurstCooldown"}, character) > 0.0 && data.skill(burstName)) {
            nlohmann::json burst = build;
            burst["skills"] = skills;
            burst["skills"]["main"] = burstName;
            burst["skills"]["real_main"] = realMain;
            burst["skills"]["full_dps"] = nlohmann::json::array();
            if (!burst["skills"]["active"].is_array()) burst["skills"]["active"] = nlohmann::json::array();
            burst["skills"]["active"].push_back({{"name", burstName}, {"level", kBaseSkillLevel}, {"supports", nlohmann::json::array()}});
            auto state = std::make_shared<BuildState>(loadBuild(data, burst));
            state->main.autoCast = true;
            state->config.flags["skill triggered"] = true;
            state->config.flags["burst skill"] = true;
            state->config.flags["berserk"] = true;
            b.burst = std::move(state);
        }
        {
            std::vector<std::string> others;
            const TagMask triggers = bit(SkillTag::Attack) | (b.mods.flag("BurstOnAnyHit", character) ? bit(SkillTag::Spell) : TagMask{0});
            if (!realMain.empty() && realMain != b.main.name) others.push_back(realMain);
            for (const auto& slot : arr(skills, "active")) {
                if (!slot.is_object() || !slot.value("full_dps", false)) continue;
                const std::string name = slot.value("name", "");
                const nlohmann::json* card = data.skill(name);
                if (!name.empty() && name != b.main.name && card && (cardTags(*card) & triggers) &&
                    std::ranges::find(others, name) == others.end())
                    others.push_back(name);
            }
            // Cast only the Mobility skill (handMobilitySkill): its hits fill Rage and trigger Burst as any Attack you use.
            if (b.handMobility && (b.mobility->tags & bit(SkillTag::Attack)) && std::ranges::find(others, b.mobility->name) == others.end()) others.push_back(b.mobility->name);
            for (const std::string& name : others) b.burstTriggers.push_back(usesOnly(name));
        }
        berserkStarters();
        seethingSpirit();
    }
}

// Another skill of the build, worked out for how often you use it.
std::shared_ptr<const BuildState> LoadContext::usesOnly(const std::string& name) const {
    nlohmann::json other = build;
    other["skills"] = skills;
    other["skills"]["main"] = name;
    other["skills"]["real_main"] = realMain;
    other["skills"]["uses_only"] = true;
    return std::make_shared<BuildState>(loadBuild(data, other));
}

// The Melee Attacks that can start Berserk without being ticked for Full DPS (BuildState::berserkStarters). Loaded only when neither
// the main skill nor a ticked one fills Rage.
void LoadContext::berserkStarters() {
    const EvalContext character{0, 0, &b.config, "", nullptr};
    constexpr TagMask kMeleeAttack = bit(SkillTag::Melee) | bit(SkillTag::Attack);
    auto fills = [&](const MainSkill& s) {
        return (s.tags & kMeleeAttack) == kMeleeAttack ||
               ((s.tags & bit(SkillTag::Ranged)) && b.mods.sum(ModType::Base, {"RagePerRangedUse"}, character) > 0.0);
    };
    if (b.mods.flag("RageOnAnyUse", character) || fills(b.main) ||
        std::ranges::any_of(b.burstTriggers, [&](const auto& other) { return fills(other->main); }))
        return;
    for (const auto& slot : arr(skills, "active")) {
        if (!slot.is_object() || !slotUsed(slot)) continue;
        const std::string name = slot.value("name", "");
        const nlohmann::json* card = data.skill(name);
        if (card && name != b.main.name && (cardTags(*card) & kMeleeAttack) == kMeleeAttack) b.berserkStarters.push_back(usesOnly(name));
    }
}

// Seething Silhouette's Seething Spirit (owner, 2026-11-09; seething-silhouette-questions.md 4-8): it casts your main
// skill when that is a Melee Attack, not Mobility or Channeled (tlidb: "Non-Mobility and Non-Channeled Main Melee Attack
// Skills"; owner: only the main skill), else nothing. It casts it as you would (your lines, its supports, your Attack Speed;
// not a minion), with its own "Seething Spirit" lines, while Berserk. With Ritual of Offering you are Disarmed then,
// and so is it: no Dual Wielding or Shield. Nor Gale Slash (owner, 2026-12-04: it needs movement, so only you cast it),
// which moves on all three of its parts but carries no Mobility tag; named alone, as no card line marks it.
void LoadContext::seethingSpirit() {
    const EvalContext character{0, 0, &b.config, "", nullptr};
    if (!b.mods.flag("SeethingSpirit", character)) return;
    const bool ranged = b.mods.flag("SpiritUsesRanged", character);
    auto qualifies = [&](const std::string& name) {
        const nlohmann::json* card = name.empty() ? nullptr : data.skill(name);
        if (!card || name == "Gale Slash") return false;
        const TagMask tags = cardTags(*card);
        // Starfall Wasteland: "Seething Spirit now only uses Ranged Attack Projectile Skills (except Channeled and Parabolic Skills)".
        if (ranged)
            return (tags & bit(SkillTag::Ranged)) && (tags & bit(SkillTag::Attack)) && (tags & bit(SkillTag::Projectile)) &&
                   !(tags & bit(SkillTag::Channeled)) && !(tags & bit(SkillTag::Parabolic));
        return (tags & bit(SkillTag::Melee)) && (tags & bit(SkillTag::Attack)) && !(tags & bit(SkillTag::Mobility)) &&
               !(tags & bit(SkillTag::Channeled));
    };
    const std::string mainName = realMain.empty() ? b.main.name : realMain;
    if (!qualifies(mainName)) return;
    const std::string& cast = mainName;
    nlohmann::json spirit = build;
    spirit["skills"] = skills;
    spirit["skills"]["main"] = cast;
    spirit["skills"]["real_main"] = mainName;
    // The "Hand Cast" box is yours: the Spirit casts the skill whether you do or not (ASSUMED, owner 2026-12-04 to test).
    for (auto& slot : spirit["skills"]["active"])
        if (slot.is_object()) slot.erase("hand_cast");
    auto state = std::make_shared<BuildState>(loadBuild(data, spirit));
    state->config.flags["seething spirit"] = true;
    state->config.flags["berserk"] = true;
    if (b.mods.flag("DisarmedInBerserk", character)) state->config.flags["disarmed"] = true;
    b.seethingSpirit = std::move(state);
}

} // namespace tob::load
